#include "acpi.h"
#include "smbios.h"   /* RegisterFirmwareTableHook, PSYSTEM_FIRMWARE_TABLE_INFORMATION */
#include "seeds.h"

/*
 * ACPI table intercept.  smbios.c owns the NtQuerySystemInformation hook;
 * this module registers PatchAcpiBuffer as a secondary handler so both
 * providers share one hook installation.
 *
 * UEFI NVRAM writes are attempted once at init via ExSetFirmwareEnvironmentVariable
 * (looked up dynamically — skipped silently if not exported on this build).
 */

/* ---- ACPI common description table header (ACPI spec §5.2.3) ---- */

#pragma pack(push, 1)
typedef struct _ACPI_TABLE_HEADER {
    UCHAR  Signature[4];     /* offset  0 */
    ULONG  Length;           /* offset  4 */
    UCHAR  Revision;         /* offset  8 */
    UCHAR  Checksum;         /* offset  9 */
    UCHAR  OemId[6];         /* offset 10 */
    UCHAR  OemTableId[8];    /* offset 16 */
    ULONG  OemRevision;      /* offset 24 */
    UCHAR  CreatorId[4];     /* offset 28 */
    ULONG  CreatorRevision;  /* offset 32 */
                             /* total  36 */
} ACPI_TABLE_HEADER;
#pragma pack(pop)

#define ACPI_HEADER_SIZE  36    /* sizeof(ACPI_TABLE_HEADER) */
#define BGRT_STATUS_OFF   38    /* Status byte: past header(36) + Version(2) */

/* ---- Helpers ---- */

static VOID RecalcChecksum(PUCHAR Table, ULONG Length)
{
    Table[9] = 0;
    UCHAR sum = 0;
    for (ULONG i = 0; i < Length; i++) sum += Table[i];
    Table[9] = (UCHAR)(0 - sum);
}

/*
 * Fill OemId (6 bytes) and OemTableId (8 bytes) from g_Seeds.BoardSerial.
 * Pads with spaces if the seed string is shorter.
 */
static VOID PatchOemFields(ACPI_TABLE_HEADER *h, ULONG BufLen)
{
    ULONG i;

    for (i = 0; i < 6; i++)
        h->OemId[i] = g_Seeds.BoardSerial[i]
                      ? (UCHAR)(g_Seeds.BoardSerial[i] & 0x7F) : ' ';

    for (i = 0; i < 8; i++)
        h->OemTableId[i] = g_Seeds.BoardSerial[i]
                           ? (UCHAR)(g_Seeds.BoardSerial[i] & 0x7F) : ' ';

    ULONG patchLen = h->Length < BufLen ? h->Length : BufLen;
    RecalcChecksum((PUCHAR)h, patchLen);
}

/* ---- Secondary SFTI handler registered with smbios.c ---- */

static VOID PatchAcpiBuffer(PSYSTEM_FIRMWARE_TABLE_INFORMATION Info)
{
    if (Info->ProviderSignature != 'ACPI') return;
    if (Info->Action != 1 /* Get */) return;
    if (Info->TableBufferLength < ACPI_HEADER_SIZE) return;

    ACPI_TABLE_HEADER *h   = (ACPI_TABLE_HEADER *)Info->TableBuffer;
    ULONG              tid = Info->TableID;

    if (tid == 'RSDT' || tid == 'XSDT') {
        PatchOemFields(h, Info->TableBufferLength);

    } else if (tid == 'FACP') {
        PatchOemFields(h, Info->TableBufferLength);
        /* OemRevision already updated inside PatchOemFields; bump once more */
        h->OemRevision += 1;
        ULONG patchLen = h->Length < Info->TableBufferLength
                         ? h->Length : Info->TableBufferLength;
        RecalcChecksum((PUCHAR)h, patchLen);

    } else if (tid == 'BGRT') {
        if (Info->TableBufferLength > BGRT_STATUS_OFF) {
            Info->TableBuffer[BGRT_STATUS_OFF] ^= 0x01;
            ULONG patchLen = h->Length < Info->TableBufferLength
                             ? h->Length : Info->TableBufferLength;
            RecalcChecksum((PUCHAR)h, patchLen);
        }

    } else if (tid == 'WPBT') {
        /* Windows Platform Binary Table — OEM identifier fields */
        PatchOemFields(h, Info->TableBufferLength);

    } else if (tid == 'MSDM') {
        /* Microsoft Data Management table — contains OEM Windows product key.
           Bytes 36-71 (after the standard ACPI header): write a fake key string
           in XXXXX-XXXXX-XXXXX-XXXXX-XXXXX format followed by zero padding. */
        if (Info->TableBufferLength > 72) {
            PUCHAR area = (PUCHAR)h + ACPI_HEADER_SIZE; /* byte 36 */
            ULONG  s    = g_Seeds.PcieSubsysBase ^ g_Seeds.CpuStepping;
            for (ULONG i = 0; i < 29; i++) {
                if (i == 5 || i == 11 || i == 17 || i == 23) {
                    area[i] = '-';
                } else {
                    s = s * 1664525u + 1013904223u;
                    area[i] = (UCHAR)kMsdmAlpha[s % 25];
                }
            }
            area[29] = '\0';
            for (ULONG i = 30; i < 36; i++) area[i] = 0; /* pad to byte 71 */
            ULONG patchLen = h->Length < Info->TableBufferLength
                             ? h->Length : Info->TableBufferLength;
            RecalcChecksum((PUCHAR)h, patchLen);
        }
    }
}

/* ---- ACPI MSDM product-key alphabet (excludes 0,1,O,I per MS key rules) ---- */
static const CHAR kMsdmAlpha[] = "BCDFGHJKMNPQRTVWXY2346789"; /* 25 chars */

/* ---- UEFI NVRAM fingerprint variables ---- */

typedef NTSTATUS (*PFN_ExSetFEV)(
    PUNICODE_STRING VariableName,
    LPGUID          VendorGuid,
    PVOID           Value,
    ULONG           ValueSize,
    ULONG           Attributes);

#define EFI_VAR_NV_BS_RT  7u   /* NonVolatile | BootService | RuntimeAccess */

/* LCG seed helpers — not cryptographic, driven by g_Seeds */
static VOID SeedBytes(PUCHAR out, ULONG len, ULONG mix)
{
    ULONG s = g_Seeds.PcieSubsysBase ^ g_Seeds.CpuStepping ^ mix;
    for (ULONG i = 0; i < len; i++) {
        s = s * 1664525u + 1013904223u;
        out[i] = (UCHAR)(s >> 16);
    }
}

static VOID SeedAscii(PCHAR out, ULONG totalLen, ULONG mix)
{
    static const CHAR kA[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    ULONG s = g_Seeds.PcieSubsysBase ^ g_Seeds.CpuStepping ^ mix;
    for (ULONG i = 0; i < totalLen - 1; i++) {
        s = s * 1664525u + 1013904223u;
        out[i] = kA[s % 36];
    }
    out[totalLen - 1] = '\0';
}

static VOID WriteNvramVars(VOID)
{
    UNICODE_STRING fnName = RTL_CONSTANT_STRING(L"ExSetFirmwareEnvironmentVariable");
    PFN_ExSetFEV fn = (PFN_ExSetFEV)MmGetSystemRoutineAddress(&fnName);
    if (!fn) return;   /* not exported on this build — skip silently */

    /* {8BE4DF61-93CA-11D2-AA0D-00E098032B8C} EFI Global Variable namespace */
    GUID efiGlobal = {
        0x8BE4DF61, 0x93CA, 0x11D2,
        {0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C}
    };

    /* Rotate PlatformLang: pick one of five standard locales by seed */
    static const CHAR * const kLocales[] =
        { "en-US", "en-GB", "fr-FR", "de-DE", "ja-JP" };
    LPCSTR locale = kLocales[g_Seeds.PcieSubsysBase % 5];
    ULONG  localeLen = 0;
    while (locale[localeLen]) localeLen++;
    localeLen++;   /* include null terminator */

    UNICODE_STRING varPlatformLang = RTL_CONSTANT_STRING(L"PlatformLang");
    fn(&varPlatformLang, &efiGlobal,
       (PVOID)locale, localeLen, EFI_VAR_NV_BS_RT);

    /* {77FA9ABD-0359-4D32-BD60-28F4E78F784B} Windows-specific namespace */
    GUID winGuid = {
        0x77FA9ABD, 0x0359, 0x4D32,
        {0xBD, 0x60, 0x28, 0xF4, 0xE7, 0x8F, 0x78, 0x4B}
    };

    /* CurrentMCS: 16-hex-char string (representing 8 random bytes) derived from seed.
       shortcut: not cryptographically random — driven by PcieSubsysBase ^ CpuStepping.
                 Upgrade to a proper PRNG if stronger entropy is required. */
    static const CHAR kHex[] = "0123456789ABCDEF";
    CHAR hexVal[17];
    ULONG seed = g_Seeds.PcieSubsysBase ^ g_Seeds.CpuStepping;
    for (ULONG i = 0; i < 16; i++) {
        hexVal[i] = kHex[(seed >> ((i & 7) * 4)) & 0xF];
        if (i == 7) seed = ~seed ^ g_Seeds.PcieSubsysBase;  /* mix halfway */
    }
    hexVal[16] = '\0';

    UNICODE_STRING varCurrentMcs = RTL_CONSTANT_STRING(L"CurrentMCS");
    fn(&varCurrentMcs, &winGuid, hexVal, sizeof(hexVal), EFI_VAR_NV_BS_RT);
}

/* ---- Extended EFI UUID / identity variable spoofing ---- */

static VOID SpoofEfiUuids(VOID)
{
    UNICODE_STRING fnName = RTL_CONSTANT_STRING(L"ExSetFirmwareEnvironmentVariable");
    PFN_ExSetFEV fn = (PFN_ExSetFEV)MmGetSystemRoutineAddress(&fnName);
    if (!fn) return;

    /* {8BE4DF61-93CA-11D2-AA0D-00E098032B8C} EFI Global Variable namespace */
    GUID efiGlobal = {
        0x8BE4DF61, 0x93CA, 0x11D2,
        {0xAA, 0x0D, 0x00, 0xE0, 0x98, 0x03, 0x2B, 0x8C}
    };
    /* {77FA9ABD-0359-4D32-BD60-28F4E78F784B} Windows namespace */
    GUID winGuid = {
        0x77FA9ABD, 0x0359, 0x4D32,
        {0xBD, 0x60, 0x28, 0xF4, 0xE7, 0x8F, 0x78, 0x4B}
    };
    /* OEM board serial GUID (common across many OEM UEFI implementations) */
    GUID oemGuid = {
        0xEC87D643, 0xEBBC, 0x48CE,
        {0x96, 0x37, 0x2D, 0xC1, 0x4E, 0x3A, 0x87, 0x49}
    };

    UCHAR rand16[16];
    CHAR  randStr[17]; /* 16 chars + null */

/* Write one NVRAM variable; swallow any fault the firmware throws */
#define EFI_WRITE(guid, wname, val, sz) do {                                    \
    UNICODE_STRING _n = RTL_CONSTANT_STRING(wname);                             \
    __try { fn(&_n, (guid), (PVOID)(val), (sz), EFI_VAR_NV_BS_RT);             \
            DbgPrint("hwid-spoofer: wrote EFI " wname "\n"); }                  \
    __except(EXCEPTION_EXECUTE_HANDLER) {}                                      \
} while(0)

    /* SmbiosEntryPoint: randomize last 8 bytes of the entry-point record */
    SeedBytes(rand16, 8, 0x1001u);
    EFI_WRITE(&efiGlobal, L"SmbiosEntryPoint", rand16, 8);

    /* SmbiosTable: randomize OEM fields (16 bytes) */
    SeedBytes(rand16, 16, 0x1002u);
    EFI_WRITE(&efiGlobal, L"SmbiosTable", rand16, 16);

    /* HardwareIdentifier / MachineIdentifier: random 16 bytes each */
    SeedBytes(rand16, 16, 0x2001u);
    EFI_WRITE(&winGuid, L"HardwareIdentifier", rand16, 16);
    SeedBytes(rand16, 16, 0x2002u);
    EFI_WRITE(&winGuid, L"MachineIdentifier", rand16, 16);

    /* OsIndicationsSupported: keep low ULONG (all standard OS indication bits),
       randomize upper 4 bytes so the 64-bit fingerprint changes */
    UCHAR osIndic[8];
    *((ULONG *)osIndic) = 0x0000001Fu; /* bits 0-4: standard supported indications */
    SeedBytes(osIndic + 4, 4, 0x2003u);
    EFI_WRITE(&efiGlobal, L"OsIndicationsSupported", osIndic, 8);

    /* OEM board / chassis / asset identity variables — try all, firmware silently
       ignores writes to absent variables on most implementations */
    SeedAscii(randStr, sizeof(randStr), 0x3001u);
    EFI_WRITE(&oemGuid, L"BoardSerial",   randStr, sizeof(randStr));
    SeedAscii(randStr, sizeof(randStr), 0x3002u);
    EFI_WRITE(&oemGuid, L"SystemSerial",  randStr, sizeof(randStr));
    SeedAscii(randStr, sizeof(randStr), 0x3003u);
    EFI_WRITE(&oemGuid, L"ChassisSerial", randStr, sizeof(randStr));
    SeedAscii(randStr, sizeof(randStr), 0x3004u);
    EFI_WRITE(&oemGuid, L"AssetTag",      randStr, sizeof(randStr));

    /* UUID: random 16-byte GUID */
    SeedBytes(rand16, 16, 0x3005u);
    EFI_WRITE(&oemGuid, L"UUID", rand16, 16);

    /* AuditMode: toggle 0→1→0 to change the secure boot audit log hash */
    {
        UNICODE_STRING auditName = RTL_CONSTANT_STRING(L"AuditMode");
        UCHAR b = 1;
        __try { fn(&auditName, &efiGlobal, &b, 1, EFI_VAR_NV_BS_RT); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
        b = 0;
        __try { fn(&auditName, &efiGlobal, &b, 1, EFI_VAR_NV_BS_RT); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }

#undef EFI_WRITE
}

/* ---- Init / Cleanup ---- */

NTSTATUS InitAcpiHook(VOID)
{
    RegisterFirmwareTableHook(PatchAcpiBuffer);
    WriteNvramVars();
    SpoofEfiUuids();
    return STATUS_SUCCESS;
}

VOID CleanupAcpiHook(VOID)
{
    /* Hook entry is in smbios.c's table; it is cleared by CleanupSmbiosHook.
       No allocations to free here. */
}
