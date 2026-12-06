#include "usbcache.h"
#include "seeds.h"

/*
 * CleanUsbSerialCache — remove or anonymize persisted USB serial numbers from
 * the registry Enum trees so they cannot be read back after a spoofed session.
 *
 * Covers HKLM\SYSTEM\CurrentControlSet\Enum\USB and \USBSTOR.
 * For disconnected devices: ZwDeleteKey (removes the cached serial entirely).
 * For connected devices: overwrite HardwareID hex runs with LCG-derived values.
 */

#define CONFIGFLAG_REMOVED  0x00000004u

static const WCHAR kHexCaps[] = L"0123456789ABCDEF";

/* Fill nChars of WCHAR buf with pseudo-random uppercase hex chars */
static VOID FakeHexW(PWCHAR buf, ULONG n, ULONG mix)
{
    /* shortcut: LCG driven by g_Seeds, not cryptographically random;
       upgrade to a CSPRNG if collision resistance is required. */
    ULONG s = (g_Seeds.PcieSubsysBase ^ g_Seeds.CpuStepping) + mix;
    for (ULONG i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        buf[i] = kHexCaps[(s >> 16) & 0xF];
    }
}

/*
 * Returns TRUE if the instance key name looks like a real serial.
 * Generic location-based instance IDs consist entirely of decimal digits
 * (e.g. "0000", "0001").  Anything with a non-digit character is treated
 * as a real serial worth cleaning.
 */
static BOOLEAN IsRealSerial(PWCHAR name, ULONG nChars)
{
    for (ULONG i = 0; i < nChars; i++)
        if (name[i] < L'0' || name[i] > L'9') return TRUE;
    return FALSE;
}

/*
 * Open the instance key, check ConfigFlags, then either delete it (removed
 * device) or randomize hex runs in its HardwareID value (connected device).
 * Returns TRUE if the key was deleted (caller must restart enumeration).
 */
static BOOLEAN ProcessInstance(HANDLE classKey, PWCHAR instName,
                                ULONG instNameChars, ULONG mix)
{
    UNICODE_STRING instStr = {
        (USHORT)(instNameChars * sizeof(WCHAR)),
        (USHORT)(instNameChars * sizeof(WCHAR)),
        instName
    };
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &instStr,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               classKey, NULL);

    HANDLE key = NULL;
    if (!NT_SUCCESS(ZwOpenKey(&key, KEY_READ | KEY_WRITE | DELETE, &oa)))
        return FALSE;

    /* ---- Check ConfigFlags for CONFIGFLAG_REMOVED ---- */
    UNICODE_STRING cfgName = RTL_CONSTANT_STRING(L"ConfigFlags");
    UCHAR          kviB[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    ULONG          rLen = 0;
    KEY_VALUE_PARTIAL_INFORMATION *kvi = (KEY_VALUE_PARTIAL_INFORMATION *)kviB;
    BOOLEAN removed = FALSE;

    if (NT_SUCCESS(ZwQueryValueKey(key, &cfgName, KeyValuePartialInformation,
                                   kvi, sizeof(kviB), &rLen))
        && kvi->Type == REG_DWORD && kvi->DataLength >= sizeof(ULONG))
        removed = (*(PULONG)kvi->Data & CONFIGFLAG_REMOVED) != 0;

    if (removed) {
        ZwDeleteKey(key);
        ZwClose(key);
        DbgPrint("hwid-spoofer: usbcache deleted disconnected device key\n");
        return TRUE;
    }

    /* ---- Connected device: randomize hex runs in HardwareID ---- */
    UNICODE_STRING hwIdName = RTL_CONSTANT_STRING(L"HardwareID");
    ULONG hwLen = 0;
    ZwQueryValueKey(key, &hwIdName, KeyValuePartialInformation, NULL, 0, &hwLen);

    if (hwLen > 8 && hwLen <= 1024) {
        PVOID buf = ExAllocatePool2(POOL_FLAG_NON_PAGED, hwLen, 'wHCU');
        if (buf) {
            if (NT_SUCCESS(ZwQueryValueKey(key, &hwIdName, KeyValuePartialInformation,
                                           buf, hwLen, &hwLen))) {
                KEY_VALUE_PARTIAL_INFORMATION *kh = (KEY_VALUE_PARTIAL_INFORMATION *)buf;
                if (kh->Type == REG_SZ || kh->Type == REG_MULTI_SZ) {
                    PWCHAR data   = (PWCHAR)kh->Data;
                    ULONG  nChars = kh->DataLength / sizeof(WCHAR);
                    BOOLEAN mod   = FALSE;

                    /* Replace every 8+ char hex run with generated chars */
                    for (ULONG i = 0; i < nChars; ) {
                        WCHAR c = data[i];
                        BOOLEAN isH = (c >= L'0' && c <= L'9') ||
                                      (c >= L'A' && c <= L'F') ||
                                      (c >= L'a' && c <= L'f');
                        if (isH) {
                            ULONG start = i;
                            while (i < nChars &&
                                   ((data[i] >= L'0' && data[i] <= L'9') ||
                                    (data[i] >= L'A' && data[i] <= L'F') ||
                                    (data[i] >= L'a' && data[i] <= L'f')))
                                i++;
                            if (i - start >= 8) {
                                FakeHexW(&data[start], i - start, mix + start);
                                mod = TRUE;
                            }
                        } else {
                            i++;
                        }
                    }

                    if (mod)
                        ZwSetValueKey(key, &hwIdName, 0,
                                      kh->Type, kh->Data, kh->DataLength);
                }
            }
            ExFreePoolWithTag(buf, 'wHCU');
        }
    }

    ZwClose(key);
    return FALSE;
}

/*
 * Walk one Enum root (USB or USBSTOR): for each class key enumerate instance
 * keys and call ProcessInstance.  Restart inner enumeration from 0 after any
 * deletion to avoid index-shift skips.
 */
static VOID CleanEnumKey(HANDLE root)
{
    for (ULONG ci = 0; ; ci++) {
        UCHAR  cBuf[sizeof(KEY_BASIC_INFORMATION) + 128 * sizeof(WCHAR)] = {0};
        ULONG  cLen = 0;
        /* shortcut: key names > 128 WCHARs are silently skipped;
           USB/USBSTOR class key names are well under this in practice. */
        NTSTATUS st = ZwEnumerateKey(root, ci, KeyBasicInformation,
                                     cBuf, sizeof(cBuf), &cLen);
        if (st == STATUS_NO_MORE_ENTRIES) break;
        if (!NT_SUCCESS(st)) continue;

        KEY_BASIC_INFORMATION *cki = (KEY_BASIC_INFORMATION *)cBuf;
        UNICODE_STRING cStr = {
            (USHORT)cki->NameLength,
            (USHORT)cki->NameLength,
            cki->Name
        };
        OBJECT_ATTRIBUTES cOa;
        InitializeObjectAttributes(&cOa, &cStr,
                                   OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                   root, NULL);
        HANDLE classKey = NULL;
        if (!NT_SUCCESS(ZwOpenKey(&classKey, KEY_READ | KEY_WRITE | DELETE, &cOa)))
            continue;

        /* Restart inner loop from 0 after each deletion to handle index shift */
        BOOLEAN restart = TRUE;
        while (restart) {
            restart = FALSE;
            for (ULONG ii = 0; ; ii++) {
                UCHAR  iBuf[sizeof(KEY_BASIC_INFORMATION) + 128 * sizeof(WCHAR)] = {0};
                ULONG  iLen = 0;
                st = ZwEnumerateKey(classKey, ii, KeyBasicInformation,
                                    iBuf, sizeof(iBuf), &iLen);
                if (st == STATUS_NO_MORE_ENTRIES) break;
                if (!NT_SUCCESS(st)) continue;

                KEY_BASIC_INFORMATION *iki = (KEY_BASIC_INFORMATION *)iBuf;
                ULONG iNameChars = iki->NameLength / sizeof(WCHAR);
                if (!IsRealSerial(iki->Name, iNameChars)) continue;

                if (ProcessInstance(classKey, iki->Name, iNameChars,
                                    ci * 1000u + ii)) {
                    restart = TRUE; /* index shifted — restart from 0 */
                    break;
                }
            }
        }

        ZwClose(classKey);
    }
}

NTSTATUS CleanUsbSerialCache(VOID)
{
    static const WCHAR kUsb[]     =
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Enum\\USB";
    static const WCHAR kUsbStor[] =
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Enum\\USBSTOR";

    UNICODE_STRING u, us;
    RtlInitUnicodeString(&u,  kUsb);
    RtlInitUnicodeString(&us, kUsbStor);

    OBJECT_ATTRIBUTES oaU, oaUs;
    InitializeObjectAttributes(&oaU,  &u,  OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    InitializeObjectAttributes(&oaUs, &us, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);

    HANDLE h = NULL;
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_READ | KEY_WRITE, &oaU)))
        { CleanEnumKey(h); ZwClose(h); }
    if (NT_SUCCESS(ZwOpenKey(&h, KEY_READ | KEY_WRITE, &oaUs)))
        { CleanEnumKey(h); ZwClose(h); }

    return STATUS_SUCCESS;
}
