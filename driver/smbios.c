#include "smbios.h"
#include "seeds.h"
#include <intrin.h>

/*
 * Inline hook on NtQuerySystemInformation using a 14-byte JMP [RIP+0] patch.
 * shortcut: assumes the first 14 bytes contain no RIP-relative instructions;
 *           upgrade with a mini-disassembler (e.g. hde64) for portability.
 * shortcut: CR0.WP clear is per-CPU; patching is not SMP-safe across CPUs.
 *           Upgrade with IPI broadcast if multi-CPU race is a concern.
 * PatchGuard will detect the kernel text modification — caller must disable it
 * (test signing + DSE bypass or BYOVD) before loading this driver.
 */

#define HOOK_SIZE        14   /* FF 25 00 00 00 00 + 8-byte absolute target */
#define TRAMPOLINE_SIZE  (HOOK_SIZE * 2)

typedef NTSTATUS (NTAPI *PFN_NtQSI)(
    SYSTEM_INFORMATION_CLASS, PVOID, ULONG, PULONG);

static UCHAR     g_OrigBytes[HOOK_SIZE];
static PVOID     g_HookTarget;   /* &NtQuerySystemInformation in ntoskrnl */
static PUCHAR    g_Trampoline;   /* NonPagedPool: orig bytes + JMP back    */
static PFN_NtQSI g_Original;    /* = (PFN_NtQSI)g_Trampoline              */

#define MAX_SFTI_HOOKS 4
static PFN_SFTI_HOOK g_SftiHooks[MAX_SFTI_HOOKS];
static ULONG         g_SftiHookCount = 0;

VOID RegisterFirmwareTableHook(PFN_SFTI_HOOK Fn)
{
    if (g_SftiHookCount < MAX_SFTI_HOOKS)
        g_SftiHooks[g_SftiHookCount++] = Fn;
}

/* ---- Low-level write to read-only kernel text via CR0.WP clear ---- */

static VOID PatchWrite(PVOID Dst, const VOID *Src, SIZE_T Len)
{
    ULONG_PTR cr0 = __readcr0();
    _disable();
    __writecr0(cr0 & ~0x10000ULL);  /* clear WP bit */
    RtlCopyMemory(Dst, Src, Len);
    __writecr0(cr0);
    _enable();
}

static VOID BuildAbsJmp(PUCHAR Buf, PVOID Target)
{
    /* FF 25 00 00 00 00 <8-byte-addr> — JMP [RIP+0] */
    Buf[0] = 0xFF; Buf[1] = 0x25;
    Buf[2] = 0x00; Buf[3] = 0x00; Buf[4] = 0x00; Buf[5] = 0x00;
    *(PVOID *)(Buf + 6) = Target;
}

/* ---- SMBIOS DMI helpers ---- */

static UCHAR HexNibble(WCHAR c)
{
    if (c >= L'0' && c <= L'9') return (UCHAR)(c - L'0');
    if (c >= L'A' && c <= L'F') return (UCHAR)(c - L'A' + 10);
    if (c >= L'a' && c <= L'f') return (UCHAR)(c - L'a' + 10);
    return 0;
}

static VOID ParseUuid(LPCWSTR Str, UCHAR Out[16])
{
    ULONG idx = 0;
    for (ULONG i = 0; Str[i] && idx < 16; i++) {
        if (Str[i] == L'-') continue;
        if (!Str[i + 1]) break;
        Out[idx++] = (UCHAR)((HexNibble(Str[i]) << 4) | HexNibble(Str[i + 1]));
        i++;
    }
}

/* Convert a WCHAR seed string to narrow ASCII (strips high byte). */
static VOID SeedToAnsi(LPCWSTR Src, PCHAR Dst, ULONG MaxLen)
{
    ULONG i;
    for (i = 0; i < MaxLen - 1 && Src[i]; i++)
        Dst[i] = (CHAR)(Src[i] & 0x7F);
    Dst[i] = '\0';
}

/*
 * Replace the string at index Idx (1-based) in the SMBIOS string area
 * [Strings, End).  Patches in-place: truncates to fit, pads with spaces.
 */
static VOID SmbiosReplaceString(PUCHAR Strings, PUCHAR End, UCHAR Idx,
                                LPCSTR NewVal)
{
    if (Idx == 0 || !NewVal || !*NewVal) return;

    PUCHAR p = Strings;
    for (UCHAR i = 1; i < Idx; i++) {
        while (p < End && *p) p++;
        if (p >= End) return;
        p++;
    }
    if (p >= End || !*p) return;

    /* Measure existing slot length */
    ULONG slotLen = 0;
    while (p + slotLen < End && p[slotLen]) slotLen++;
    if (slotLen == 0) return;

    ULONG srcLen = 0;
    while (NewVal[srcLen]) srcLen++;

    ULONG copyLen = srcLen < slotLen ? srcLen : slotLen;
    RtlCopyMemory(p, NewVal, copyLen);
    for (ULONG i = copyLen; i < slotLen; i++) p[i] = ' ';
}

/* ---- PatchSmbiosBuffer ---- */

#pragma pack(push, 1)
typedef struct _RAW_SMBIOS_DATA {
    UCHAR  UsedCallingMethod;
    UCHAR  MajorVersion;
    UCHAR  MinorVersion;
    UCHAR  DmiRevision;
    ULONG  Length;        /* byte count of Data[] */
    UCHAR  Data[1];
} RAW_SMBIOS_DATA;
#pragma pack(pop)

#define RAW_SMBIOS_HDR FIELD_OFFSET(RAW_SMBIOS_DATA, Data)  /* 8 */

VOID PatchSmbiosBuffer(PVOID Buffer, ULONG BufferLen)
{
    if (!Buffer || BufferLen < RAW_SMBIOS_HDR + 4) return;

    RAW_SMBIOS_DATA *raw = (RAW_SMBIOS_DATA *)Buffer;
    if (raw->Length < 4 || raw->Length > BufferLen - RAW_SMBIOS_HDR) return;

    PUCHAR base = raw->Data;
    PUCHAR end  = base + raw->Length;

    /* Prepare ANSI representations of seed strings */
    CHAR boardSerial[64], biosSerial[64], chassisSerial[64];
    SeedToAnsi(g_Seeds.BoardSerial,   boardSerial,   sizeof(boardSerial));
    SeedToAnsi(g_Seeds.BiosSerial,    biosSerial,    sizeof(biosSerial));
    SeedToAnsi(g_Seeds.ChassisSerial, chassisSerial, sizeof(chassisSerial));
    CHAR skuBuf[11];
    SeedToAnsi(g_Seeds.BoardSerial, skuBuf, sizeof(skuBuf));  /* truncated to 10 chars */

    UCHAR uuid[16] = {0};
    ParseUuid(g_Seeds.SystemUUID, uuid);

    PUCHAR cur = base;
    while (cur + 4 <= end) {
        UCHAR type     = cur[0];
        UCHAR fixedLen = cur[1];
        if (type == 127) break;    /* End-of-Table marker */
        if (fixedLen < 4) break;   /* malformed */

        PUCHAR strings = cur + fixedLen;
        if (strings > end) break;

        switch (type) {
        case 0: /* BIOS Information: Version@5, Release Date@8 */
            if (fixedLen > 5) SmbiosReplaceString(strings, end, cur[5], biosSerial);
            if (fixedLen > 8) SmbiosReplaceString(strings, end, cur[8], "01/01/2024");
            break;

        case 1: /* System Information: Serial@7, UUID@8..23, SKU@0x19, Family@0x1A */
            if (fixedLen > 7)    SmbiosReplaceString(strings, end, cur[7],    boardSerial);
            if (fixedLen >= 24)  RtlCopyMemory(cur + 8, uuid, 16);
            if (fixedLen > 0x19) SmbiosReplaceString(strings, end, cur[0x19], skuBuf);
            if (fixedLen > 0x1A) SmbiosReplaceString(strings, end, cur[0x1A], "To be filled by O.E.M.");
            break;

        case 2: /* Baseboard: Serial@7 */
            if (fixedLen > 7) SmbiosReplaceString(strings, end, cur[7], boardSerial);
            break;

        case 3: /* Chassis: Serial@7 */
            if (fixedLen > 7) SmbiosReplaceString(strings, end, cur[7], chassisSerial);
            break;

        case 16: /* Physical Memory Array: MaxCapacity@7, NumMemoryDevices@0x0D */
            if (fixedLen < 15) break;
            {
                static const ULONG plausible[] = {8388608, 16777216, 33554432, 67108864};
                *(PULONG)(cur + 7)    = plausible[g_Seeds.PcieSubsysBase % 4];
                *(PUSHORT)(cur + 0x0D) = (USHORT)((g_Seeds.CpuStepping % 3) + 1); /* 1-3 slots */
            }
            break;
        }

        /* Advance past strings: scan for double-null terminator */
        PUCHAR p = strings;
        while (p + 1 < end && !(p[0] == 0 && p[1] == 0)) p++;
        cur = p + 2;
    }
}

/* ---- Hook handler ---- */

static NTSTATUS NTAPI HookedNtQSI(
    SYSTEM_INFORMATION_CLASS Class,
    PVOID Info,
    ULONG Len,
    PULONG RetLen)
{
    NTSTATUS status = g_Original(Class, Info, Len, RetLen);
    if (!NT_SUCCESS(status) || Class != SystemFirmwareTableInformation || !Info)
        return status;

    PSYSTEM_FIRMWARE_TABLE_INFORMATION sfti =
        (PSYSTEM_FIRMWARE_TABLE_INFORMATION)Info;

    if (sfti->Action != 1 /* Get */) return status;

    if (sfti->ProviderSignature == 'RSMB')
        PatchSmbiosBuffer(sfti->TableBuffer, sfti->TableBufferLength);

    /* Dispatch to secondary handlers (e.g. acpi.c) */
    for (ULONG i = 0; i < g_SftiHookCount; i++)
        if (g_SftiHooks[i]) g_SftiHooks[i](sfti);

    return status;
}

/* ---- ExpBootEnvironmentInformation GUID spoof ---- */
/*
 * ExpBootEnvironmentInformation is a 40-byte struct in ntoskrnl.exe
 * containing a 16-byte boot-environment GUID at offset 8 that some
 * anti-cheat engines read directly to track machine identity across
 * SMBIOS resets.  We locate it by pattern and overwrite the GUID field
 * using an MDL-based write (avoids CR0.WP issues on multi-CPU).
 *
 * Technique: btbd/hwid (only public implementation found).
 */
static VOID SpoofExpBootEnvironmentInfo(VOID)
{
    ULONG                len    = 0;
    PRTL_PROCESS_MODULES mods   = NULL;
    PVOID                ntos   = NULL;
    SIZE_T               ntosSize = 0;

    /* Step 1: find ntoskrnl base */
    ZwQuerySystemInformation(SystemModuleInformation, &len, 0, &len);
    mods = (PRTL_PROCESS_MODULES)ExAllocatePool2(POOL_FLAG_NON_PAGED, len, 'EBei');
    if (!mods) return;

    if (NT_SUCCESS(ZwQuerySystemInformation(SystemModuleInformation, mods, len, NULL))
        && mods->NumberOfModules > 0) {
        ntos     = mods->Modules[0].ImageBase;   /* ntoskrnl is always first */
        ntosSize = mods->Modules[0].ImageSize;
    }
    ExFreePoolWithTag(mods, 'EBei');
    if (!ntos) return;

    /* Step 2: scan .data section for the struct signature.
     * The struct starts with a type DWORD (0x00000001) + size DWORD (0x28),
     * followed by 16 bytes of GUID.  Pattern: 01 00 00 00 28 00 00 00 + non-zero GUID bytes. */
    PUCHAR base = (PUCHAR)ntos;
    PVOID  hit  = NULL;
    for (SIZE_T i = 0; i + 24 < ntosSize; i++) {
        if (base[i+0] == 0x01 && base[i+1] == 0x00 &&
            base[i+2] == 0x00 && base[i+3] == 0x00 &&
            base[i+4] == 0x28 && base[i+5] == 0x00 &&
            base[i+6] == 0x00 && base[i+7] == 0x00) {
            /* Verify GUID at [i+8] is non-zero */
            ULONG nonZero = 0;
            for (int k = 8; k < 24; k++) nonZero |= base[i+k];
            if (nonZero) { hit = base + i + 8; break; }
        }
    }
    if (!hit) {
        DbgPrint("[HwidSpoofer] ExpBootEnv: pattern not found\n");
        return;
    }

    /* Step 3: overwrite the 16-byte GUID via MDL (safe, no CR0 needed) */
    UCHAR newGuid[16];
    ParseUuid(g_Seeds.SystemUUID, newGuid);

    PMDL mdl = IoAllocateMdl(hit, 16, FALSE, FALSE, NULL);
    if (!mdl) return;
    MmBuildMdlForNonPagedPool(mdl);
    PVOID mapped = MmMapLockedPagesSpecifyCache(mdl, KernelMode,
        MmNonCached, NULL, FALSE, NormalPagePriority);
    if (mapped) {
        DbgPrint("[HwidSpoofer] ExpBootEnv: patching GUID at %p\n", hit);
        RtlCopyMemory(mapped, newGuid, 16);
        MmUnmapLockedPages(mapped, mdl);
    }
    IoFreeMdl(mdl);
}

/* ---- Init / Cleanup ---- */

NTSTATUS InitSmbiosHook(VOID)
{
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"NtQuerySystemInformation");
    g_HookTarget = MmGetSystemRoutineAddress(&name);
    if (!g_HookTarget) return STATUS_NOT_FOUND;

    /* Trampoline: original bytes + JMP back — must be executable */
    g_Trampoline = (PUCHAR)ExAllocatePool2(
        POOL_FLAG_NON_PAGED_EXECUTE, TRAMPOLINE_SIZE, 'SmBh');
    if (!g_Trampoline) return STATUS_INSUFFICIENT_RESOURCES;

    RtlCopyMemory(g_OrigBytes, g_HookTarget, HOOK_SIZE);

    /* [0 .. HOOK_SIZE)   = original stolen bytes
       [HOOK_SIZE .. end) = JMP back to original+HOOK_SIZE */
    RtlCopyMemory(g_Trampoline, g_OrigBytes, HOOK_SIZE);
    BuildAbsJmp(g_Trampoline + HOOK_SIZE, (PUCHAR)g_HookTarget + HOOK_SIZE);

    g_Original = (PFN_NtQSI)g_Trampoline;

    /* Spoof ExpBootEnvironmentInformation GUID before installing the hook */
    SpoofExpBootEnvironmentInfo();

    /* Patch NtQuerySystemInformation with JMP to our handler */
    UCHAR hook[HOOK_SIZE];
    BuildAbsJmp(hook, HookedNtQSI);
    PatchWrite(g_HookTarget, hook, HOOK_SIZE);

    return STATUS_SUCCESS;
}

VOID CleanupSmbiosHook(VOID)
{
    if (g_HookTarget) {
        PatchWrite(g_HookTarget, g_OrigBytes, HOOK_SIZE);
        g_HookTarget = NULL;
    }
    if (g_Trampoline) {
        ExFreePoolWithTag(g_Trampoline, 'SmBh');
        g_Trampoline = NULL;
    }
    g_Original       = NULL;
    g_SftiHookCount  = 0;
}
