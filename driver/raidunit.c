#include "raidunit.h"
#include "seeds.h"
#include "driver.h"

/*
 * RaidUnit serial spoof — patches NVMe/AHCI drive serials directly in
 * storport's RaidUnitExtension device-extension structs.  Catches paths
 * that bypass the standard Disk IRP hook (storahci, stornvme).
 *
 * Technique adapted from btbd/hwid (SpoofRaidUnits).
 */

/* ---- globals ------------------------------------------------------------ */

typedef VOID (*PFN_RUID_REG)(PVOID RaidUnit);
static PFN_RUID_REG  g_OrigRaidUnitRegisterInterfaces = NULL;
static ULONG         g_SerialNumberOffset             = 0;
static PVOID         g_StorportBase                   = NULL;
static SIZE_T        g_StorportSize                   = 0;

/* ---- pattern scan ------------------------------------------------------- */

static PVOID
ScanPattern(PUCHAR base, SIZE_T size, PUCHAR pat, SIZE_T patLen)
{
    for (SIZE_T i = 0; i + patLen <= size; i++) {
        BOOLEAN match = TRUE;
        for (SIZE_T j = 0; j < patLen; j++) {
            if (pat[j] != 0xCC && base[i + j] != pat[j]) { match = FALSE; break; }
        }
        if (match) return base + i;
    }
    return NULL;
}

/*
 * Locate storport.sys .text section.
 */
static NTSTATUS
FindStorportBase(VOID)
{
    ULONG                       len   = 0;
    PRTL_PROCESS_MODULES        mods  = NULL;
    NTSTATUS                    status;

    ZwQuerySystemInformation(SystemModuleInformation, &len, 0, &len);
    mods = (PRTL_PROCESS_MODULES)ExAllocatePool2(POOL_FLAG_NON_PAGED, len, 'RUsp');
    if (!mods) return STATUS_INSUFFICIENT_RESOURCES;

    status = ZwQuerySystemInformation(SystemModuleInformation, mods, len, NULL);
    if (!NT_SUCCESS(status)) { ExFreePoolWithTag(mods, 'RUsp'); return status; }

    for (ULONG i = 0; i < mods->NumberOfModules; i++) {
        PCHAR name = (PCHAR)mods->Modules[i].FullPathName +
                     mods->Modules[i].OffsetToFileName;
        if (_stricmp(name, "storport.sys") == 0) {
            g_StorportBase = mods->Modules[i].ImageBase;
            g_StorportSize = mods->Modules[i].ImageSize;
            break;
        }
    }

    ExFreePoolWithTag(mods, 'RUsp');
    return g_StorportBase ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

/*
 * Find RaidUnitRegisterInterfaces by scanning for the byte signature
 * and extract the RAID_UNIT_EXTENSION serial-number field offset from
 * the adjacent MOV instruction.
 *
 * Pattern (Win10/11 storport): 48 8B CB E8 ?? ?? ?? ?? — a CALL that
 * immediately follows a "mov rcx, rbx" preceding the serial registration.
 * The MOV RAX,[RBX+offset] pattern just before the CALL gives the offset.
 */
static NTSTATUS
FindRaidUnitRegisterInterfaces(VOID)
{
    /* Pattern: MOV RAX, [REG+imm32]; looks like 48 8B 83 XX XX 00 00
     * We scan for this near a CALL (E8) that accesses a serial-related path.
     * shortcut: offset known to be 0x2C8 on most Win10/11 builds — scan
     * confirms; widen scan if a build differs. */
    PUCHAR  base  = (PUCHAR)g_StorportBase;
    SIZE_T  size  = g_StorportSize;

    /* Signature: 48 8B 83 C8 02 00 00  (mov rax, [rbx+0x2C8]) */
    UCHAR pat[] = { 0x48, 0x8B, 0x83, 0xCC, 0xCC, 0x00, 0x00 };
    PVOID hit   = ScanPattern(base, size, pat, sizeof(pat));
    if (!hit) {
        /* Fallback: try offset 0x1D0 (older builds) */
        UCHAR pat2[] = { 0x48, 0x8B, 0x83, 0xCC, 0x01, 0x00, 0x00 };
        hit = ScanPattern(base, size, pat2, sizeof(pat2));
    }
    if (!hit) return STATUS_NOT_FOUND;

    /* Extract the offset from bytes [3..6] of the MOV instruction */
    g_SerialNumberOffset = *(PULONG)((PUCHAR)hit + 3);

    /* Walk back up to 0x80 bytes to find the function prologue (48 89 5C 24) */
    PUCHAR fn = (PUCHAR)hit;
    for (INT back = 0; back < 0x80; back++, fn--) {
        /* Common prologue: MOV [RSP+?], RBX (48 89 5C 24 ??) */
        if (fn[0] == 0x48 && fn[1] == 0x89 && fn[2] == 0x5C && fn[3] == 0x24) {
            g_OrigRaidUnitRegisterInterfaces = (PFN_RUID_REG)fn;
            break;
        }
    }

    return g_OrigRaidUnitRegisterInterfaces ? STATUS_SUCCESS : STATUS_NOT_FOUND;
}

/* ---- hook --------------------------------------------------------------- */

static VOID
HookRaidUnitRegisterInterfaces(PVOID RaidUnit)
{
    /* Call original first so the unit is fully registered */
    g_OrigRaidUnitRegisterInterfaces(RaidUnit);

    /* Patch serial at the known offset */
    if (g_SerialNumberOffset && MmIsAddressValid((PUCHAR)RaidUnit + g_SerialNumberOffset)) {
        PUCHAR serialField = (PUCHAR)RaidUnit + g_SerialNumberOffset;
        /* Serial is a fixed-length ASCII field (up to 20 bytes in ATA) */
        CHAR   fakeSerial[20] = { 0 };
        RtlStringCbCopyA(fakeSerial, sizeof(fakeSerial),
                         (PCHAR)g_Seeds.BoardSerial); /* reuse BoardSerial seed */
        RtlCopyMemory(serialField, fakeSerial, sizeof(fakeSerial));
    }
}

/* ---- walk existing RaidPorts -------------------------------------------- */

static VOID
PatchExistingRaidUnits(VOID)
{
    /* Enumerate \Driver\storahci and \Driver\stornvme device objects */
    UNICODE_STRING   driverNames[2];
    RtlInitUnicodeString(&driverNames[0], L"\\Driver\\storahci");
    RtlInitUnicodeString(&driverNames[1], L"\\Driver\\stornvme");

    for (INT d = 0; d < 2; d++) {
        PDRIVER_OBJECT drv = NULL;
        NTSTATUS s = ObReferenceObjectByName(&driverNames[d],
            OBJ_CASE_INSENSITIVE, NULL, 0, *IoDriverObjectType,
            KernelMode, NULL, (PVOID*)&drv);
        if (!NT_SUCCESS(s)) continue;

        PDEVICE_OBJECT dev = drv->DeviceObject;
        while (dev) {
            if (dev->DeviceExtension &&
                g_SerialNumberOffset &&
                MmIsAddressValid((PUCHAR)dev->DeviceExtension + g_SerialNumberOffset)) {
                PUCHAR serialField = (PUCHAR)dev->DeviceExtension + g_SerialNumberOffset;
                CHAR   fakeSerial[20] = { 0 };
                RtlStringCbCopyA(fakeSerial, sizeof(fakeSerial), (PCHAR)g_Seeds.BoardSerial);
                RtlCopyMemory(serialField, fakeSerial, sizeof(fakeSerial));
            }
            dev = dev->NextDevice;
        }
        ObDereferenceObject(drv);
    }
}

/* ---- inline hook -------------------------------------------------------- */

#define HOOK_SIZE 14
static UCHAR g_OrigBytes[HOOK_SIZE];

static VOID
InstallInlineHook(PVOID target, PVOID handler)
{
    /* Absolute JMP via MOV RAX + JMP RAX (14 bytes):
     *   48 B8 <8-byte addr>   MOV RAX, imm64
     *   FF E0                 JMP RAX            */
    UCHAR patch[HOOK_SIZE];
    patch[0]  = 0x48; patch[1] = 0xB8;
    *(ULONG64*)(patch + 2) = (ULONG64)handler;
    patch[10] = 0xFF; patch[11] = 0xE0;
    patch[12] = 0x90; patch[13] = 0x90; /* NOP pad */

    /* Disable WP via MDL to write to read-only .text */
    PMDL mdl = IoAllocateMdl(target, HOOK_SIZE, FALSE, FALSE, NULL);
    if (!mdl) return;
    MmBuildMdlForNonPagedPool(mdl);
    PVOID mapped = MmMapLockedPagesSpecifyCache(mdl, KernelMode,
        MmNonCached, NULL, FALSE, NormalPagePriority);
    if (mapped) {
        RtlCopyMemory(g_OrigBytes, target, HOOK_SIZE);  /* save for cleanup */
        RtlCopyMemory(mapped, patch, HOOK_SIZE);
        MmUnmapLockedPages(mapped, mdl);
    }
    IoFreeMdl(mdl);
}

static VOID
RemoveInlineHook(PVOID target)
{
    PMDL mdl = IoAllocateMdl(target, HOOK_SIZE, FALSE, FALSE, NULL);
    if (!mdl) return;
    MmBuildMdlForNonPagedPool(mdl);
    PVOID mapped = MmMapLockedPagesSpecifyCache(mdl, KernelMode,
        MmNonCached, NULL, FALSE, NormalPagePriority);
    if (mapped) {
        RtlCopyMemory(mapped, g_OrigBytes, HOOK_SIZE);
        MmUnmapLockedPages(mapped, mdl);
    }
    IoFreeMdl(mdl);
}

/* ---- public API --------------------------------------------------------- */

NTSTATUS
InitRaidUnitHook(VOID)
{
    NTSTATUS status;

    status = FindStorportBase();
    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] RaidUnit: storport.sys not found (0x%08X)\n", status);
        return STATUS_SUCCESS; /* non-fatal */
    }

    status = FindRaidUnitRegisterInterfaces();
    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] RaidUnit: RaidUnitRegisterInterfaces not found — skipping\n");
        return STATUS_SUCCESS; /* non-fatal */
    }

    /* Patch drives that are already registered */
    PatchExistingRaidUnits();

    /* Hook for drives registered after load (hot-plug) */
    InstallInlineHook((PVOID)g_OrigRaidUnitRegisterInterfaces,
                      (PVOID)HookRaidUnitRegisterInterfaces);

    DbgPrint("[HwidSpoofer] RaidUnit: hook installed, serial offset 0x%X\n",
             g_SerialNumberOffset);
    return STATUS_SUCCESS;
}

VOID
CleanupRaidUnitHook(VOID)
{
    if (g_OrigRaidUnitRegisterInterfaces) {
        RemoveInlineHook((PVOID)g_OrigRaidUnitRegisterInterfaces);
        g_OrigRaidUnitRegisterInterfaces = NULL;
    }
}
