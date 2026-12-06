/*
 * nic.c — NDIS in-memory MAC spoof via ndisGlobalFilterList walk.
 *
 * Patches the live NDIS interface block list directly; changes take effect
 * immediately without adapter reset.  Registry-only MAC spoof (mac.cpp) is
 * still active as a fallback.
 *
 * PatchGuard note: ndisGlobalFilterList is not a PatchGuard-monitored region,
 * but writing to NDIS internal structures is not sanctioned.  Use in test/lab
 * environments only.
 */

#include "nic.h"
#include "seeds.h"
#include "driver.h"
#include <wdm.h>
#include <wdmguid.h>
#include <initguid.h>

/* spinlock guards the NDIS block walk (called from init and PnP callbacks) */
static KSPIN_LOCK  g_NicSpinLock;
static KIRQL       g_NicIrql;

/* cached from init; re-used by PnP arrival callback */
static PVOID       g_NdisBase         = NULL;
static ULONG       g_NdisSize         = 0;
static PLIST_ENTRY g_NdisFilterList   = NULL;
static PVOID       g_NicNotifyHandle  = NULL;

/* GUID_NDIS_LAN_CLASS — fired by NDIS on miniport bind */
DEFINE_GUID(GUID_NDIS_LAN_CLASS_LOCAL,
    0xad498944, 0x762f, 0x11d0,
    0x8d, 0xcb, 0x00, 0xc0, 0x4f, 0xc3, 0x35, 0x8c);

/* ------------------------------------------------------------------ */
/* Step 1 — ZwQuerySystemInformation layout                            */
/* ------------------------------------------------------------------ */

#define SYSMOD_INFO_CLASS 11

#pragma warning(push)
#pragma warning(disable: 4214)  /* non-standard bit-field type */
typedef struct _SYSMOD_ENTRY {
    HANDLE  Section;
    PVOID   MappedBase;
    PVOID   ImageBase;
    ULONG   ImageSize;
    ULONG   Flags;
    USHORT  LoadOrderIndex;
    USHORT  InitOrderIndex;
    USHORT  LoadCount;
    USHORT  OffsetToFileName;
    UCHAR   FullPathName[256];
} SYSMOD_ENTRY;

typedef struct _SYSMOD_LIST {
    ULONG       Count;
    SYSMOD_ENTRY Mods[1];
} SYSMOD_LIST;
#pragma warning(pop)

static BOOLEAN
NameIsNdis(PCHAR name)
{
    /* "ndis.sys" — 8 chars, case-insensitive */
    static const UCHAR target[] = "ndis.sys";
    for (int i = 0; i < 8; i++) {
        UCHAR c = (UCHAR)name[i];
        if (c >= 'A' && c <= 'Z') c = (UCHAR)(c + 32);
        if (c != target[i]) return FALSE;
    }
    return (name[8] == '\0');
}

static NTSTATUS
FindNdisBase(PVOID *BaseOut, ULONG *SizeOut)
{
    ULONG needed = 0;
    NTSTATUS st = ZwQuerySystemInformation(SYSMOD_INFO_CLASS, NULL, 0, &needed);
    if (st != STATUS_INFO_LENGTH_MISMATCH || needed == 0)
        return STATUS_NOT_FOUND;

    needed += 0x1000;   /* guard against module-list growth between calls */
    SYSMOD_LIST *list = ExAllocatePool2(POOL_FLAG_NON_PAGED, needed, 'dniN');
    if (!list) return STATUS_INSUFFICIENT_RESOURCES;

    st = ZwQuerySystemInformation(SYSMOD_INFO_CLASS, list, needed, NULL);
    if (!NT_SUCCESS(st)) { ExFreePoolWithTag(list, 'dniN'); return st; }

    st = STATUS_NOT_FOUND;
    for (ULONG i = 0; i < list->Count; i++) {
        SYSMOD_ENTRY *e = &list->Mods[i];
        PCHAR fname = (PCHAR)e->FullPathName + e->OffsetToFileName;
        if (NameIsNdis(fname)) {
            *BaseOut = e->ImageBase;
            *SizeOut = e->ImageSize;
            st = STATUS_SUCCESS;
            break;
        }
    }

    ExFreePoolWithTag(list, 'dniN');
    return st;
}

/* ------------------------------------------------------------------ */
/* Step 2 — scan ndis.sys .text for ndisGlobalFilterList reference     */
/* ------------------------------------------------------------------ */

/*
 * Scan ±32 KB around NdisRegisterProtocolDriver for a RIP-relative
 * MOV r64,[RIP+disp32] instruction (REX.W 8B /5) whose target lies in
 * ndis.sys .data and validates as a doubly-linked LIST_ENTRY.
 *
 * Instruction encoding: [REX.W] [0x8B] [ModRM: mod=00 rm=101] [disp32]
 *   total 7 bytes; next-PC = p+7; target = (p+7) + disp32
 *
 * shortcut: heuristic only finds one candidate per 7-byte window; a
 * version with multiple candidates ranked by list-walk depth would be
 * more robust — upgrade if false-positives occur in the wild.
 */
static PVOID
FindNdisFilterList(PVOID ndisBase, ULONG ndisSize)
{
    UNICODE_STRING sym;
    RtlInitUnicodeString(&sym, L"NdisRegisterProtocolDriver");
    PUCHAR anchor = (PUCHAR)MmGetSystemRoutineAddress(&sym);
    if (!anchor) return NULL;

    PUCHAR base = (PUCHAR)ndisBase;
    PUCHAR end  = base + ndisSize;

    /* clamp scan window to ndis .text (skip PE header / first 64 KB as .data heuristic) */
    PUCHAR sStart = anchor - 0x8000;
    PUCHAR sEnd   = anchor + 0x8000;
    if (sStart < base + 0x1000) sStart = base + 0x1000;
    if (sEnd   > end  - 7     ) sEnd   = end  - 7;

    for (PUCHAR p = sStart; p < sEnd; p++) {
        /* REX.W (48 or 4C) + MOV (8B) + ModRM with mod=00, rm=101 */
        if ((p[0] == 0x48 || p[0] == 0x4C) &&
             p[1] == 0x8B &&
            (p[2] & 0xC7) == 0x05)
        {
            LONG disp = *(PLONG)(p + 3);
            PUCHAR target = (p + 7) + disp;   /* RIP = p+7 for this 7-byte insn */

            /* target must be in ndis .data (heuristic: RVA > 64 KB means past .text) */
            if (target < base + 0x10000 || target + sizeof(LIST_ENTRY) > end)
                continue;

            PLIST_ENTRY le = (PLIST_ENTRY)target;

            /* validate LIST_ENTRY invariant: Flink->Blink == le */
            if ((PUCHAR)le->Flink < base || (PUCHAR)le->Flink + sizeof(LIST_ENTRY) > end)
                continue;
            if ((PUCHAR)le->Blink < base || (PUCHAR)le->Blink + sizeof(LIST_ENTRY) > end)
                continue;
            if (le->Flink->Blink != le)
                continue;

            return le;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Step 3 — walk list and patch MAC fields                             */
/* ------------------------------------------------------------------ */

/*
 * Scan the first 1024 bytes of an NDIS interface block for fields that
 * look like a unicast Ethernet MAC (non-zero, non-broadcast, unicast bit
 * clear) and overwrite them with a locally-administered seed MAC.
 *
 * Both ifPhysAddress and ifPermanentPhysAddress are patched (the first
 * two matching 6-byte windows).
 */
static VOID
PatchNdisBlockMac(PUCHAR block, ULONG idx)
{
    UCHAR newMac[6];
    RtlCopyMemory(newMac, g_Seeds.BluetoothAddr, 6);
    newMac[0] |= 0x02;              /* locally-administered */
    newMac[0] &= ~0x01;             /* unicast */
    newMac[5] ^= (UCHAR)(idx & 0xFF); /* differentiate per interface */

    ULONG hits = 0;
    for (ULONG off = 0; off < 1018 && hits < 2; off++) {
        PUCHAR m = block + off;
        /* unicast, non-zero first byte */
        if ((m[0] & 0x01) || m[0] == 0x00 || m[0] == 0xFF)
            continue;
        /* at least one non-zero byte in bytes 1-5 */
        ULONG nz = 0;
        for (int i = 1; i < 6; i++) nz |= m[i];
        if (!nz) continue;

        RtlCopyMemory(m, newMac, 6);
        hits++;
    }
}

static VOID
DoNdisPatch(VOID)
{
    if (!g_NdisFilterList) return;

    KeAcquireSpinLock(&g_NicSpinLock, &g_NicIrql);

    ULONG idx = 0;
    PLIST_ENTRY cur = g_NdisFilterList->Flink;
    while (cur != g_NdisFilterList && idx < 64) {
        /* only touch entries within ndis.sys address range */
        if ((PUCHAR)cur >= (PUCHAR)g_NdisBase &&
            (PUCHAR)cur + 1024 <= (PUCHAR)g_NdisBase + g_NdisSize)
        {
            PatchNdisBlockMac((PUCHAR)cur, idx);
        }
        cur = cur->Flink;
        idx++;
    }

    KeReleaseSpinLock(&g_NicSpinLock, g_NicIrql);

    if (idx > 0)
        DbgPrint("[HwidSpoofer] NIC: patched %lu interface block(s)\n", idx);
}

/* ------------------------------------------------------------------ */
/* Step 4 — PnP notification: re-patch when a new NIC arrives          */
/* ------------------------------------------------------------------ */

static NTSTATUS
NicInterfaceArrival(PVOID NotificationStructure, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    PDEVICE_INTERFACE_CHANGE_NOTIFICATION notif =
        (PDEVICE_INTERFACE_CHANGE_NOTIFICATION)NotificationStructure;
    if (IsEqualGUID(&notif->Event, &GUID_DEVICE_INTERFACE_ARRIVAL))
        DoNdisPatch();
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

NTSTATUS
InitNicHook(VOID)
{
    KeInitializeSpinLock(&g_NicSpinLock);

    NTSTATUS st = FindNdisBase(&g_NdisBase, &g_NdisSize);
    if (!NT_SUCCESS(st)) {
        DbgPrint("[HwidSpoofer] NIC: ndis.sys not found (0x%08X); skipping in-memory patch\n", st);
        return STATUS_SUCCESS;   /* non-fatal: registry spoof still active */
    }

    g_NdisFilterList = (PLIST_ENTRY)FindNdisFilterList(g_NdisBase, g_NdisSize);
    if (!g_NdisFilterList) {
        DbgPrint("[HwidSpoofer] NIC: ndisGlobalFilterList not found; skipping in-memory patch\n");
        return STATUS_SUCCESS;
    }

    DoNdisPatch();

    /* watch for new NIC binds so they get patched too */
    return IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_NDIS_LAN_CLASS_LOCAL,
        g_DriverObject,
        NicInterfaceArrival,
        NULL,
        &g_NicNotifyHandle);
}

VOID
CleanupNicHook(VOID)
{
    if (g_NicNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_NicNotifyHandle);
        g_NicNotifyHandle = NULL;
    }
    /* NDIS patches are in-memory and clear on reboot — no restore needed */
}
