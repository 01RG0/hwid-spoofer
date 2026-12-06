#pragma once
#ifndef SMBIOS_H
#define SMBIOS_H

#include <ntddk.h>

/* Not in all WDK header sets; value is documented in Windows SDK */
#ifndef SystemFirmwareTableInformation
#define SystemFirmwareTableInformation ((SYSTEM_INFORMATION_CLASS)76)
#endif

typedef struct _SYSTEM_FIRMWARE_TABLE_INFORMATION {
    ULONG  ProviderSignature;
    ULONG  Action;             /* 1 = Get */
    ULONG  TableID;
    ULONG  TableBufferLength;
    UCHAR  TableBuffer[1];
} SYSTEM_FIRMWARE_TABLE_INFORMATION, *PSYSTEM_FIRMWARE_TABLE_INFORMATION;

/*
 * Secondary handler registered by other modules (e.g. acpi.c) and called
 * from the NtQuerySystemInformation hook for every successful SFTI call.
 * smbios.c owns the hook; acpi.c registers with it here.
 */
typedef VOID (*PFN_SFTI_HOOK)(PSYSTEM_FIRMWARE_TABLE_INFORMATION Info);
VOID RegisterFirmwareTableHook(PFN_SFTI_HOOK Fn);

NTSTATUS InitSmbiosHook(VOID);
VOID     CleanupSmbiosHook(VOID);
VOID     PatchSmbiosBuffer(PVOID Buffer, ULONG BufferLen);

#endif /* SMBIOS_H */
