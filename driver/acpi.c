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
    }
}

/* ---- UEFI NVRAM fingerprint variables ---- */

typedef NTSTATUS (*PFN_ExSetFEV)(
    PUNICODE_STRING VariableName,
    LPGUID          VendorGuid,
    PVOID           Value,
    ULONG           ValueSize,
    ULONG           Attributes);

#define EFI_VAR_NV_BS_RT  7u   /* NonVolatile | BootService | RuntimeAccess */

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

/* ---- Init / Cleanup ---- */

NTSTATUS InitAcpiHook(VOID)
{
    RegisterFirmwareTableHook(PatchAcpiBuffer);
    WriteNvramVars();
    return STATUS_SUCCESS;
}

VOID CleanupAcpiHook(VOID)
{
    /* Hook entry is in smbios.c's table; it is cleared by CleanupSmbiosHook.
       No allocations to free here. */
}
