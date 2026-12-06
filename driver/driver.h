#ifndef DRIVER_H
#define DRIVER_H

#include <ntddk.h>
#include <wdm.h>

#include "seeds.h"
#include "usbcache.h"
#include "nic.h"
#include "raidunit.h"

/* Global driver object — set by DriverEntry, used by filter modules */
extern PDRIVER_OBJECT g_DriverObject;

typedef struct _DEVICE_EXTENSION {
    PDEVICE_OBJECT  DeviceObject;
    UNICODE_STRING  SymbolicLink;
    SPOOFER_SEEDS  *Seeds;
    /* hook function pointers — populated by each Init*() */
    PVOID           SmbiosHook;
    PVOID           AcpiHook;
    PVOID           PcieHook;
    PVOID           CpuidShim;
    PVOID           GpuHook;
    PVOID           EdidHook;
    PVOID           RamHook;
    PVOID           UsbHook;
    PVOID           BtHook;
    PVOID           AudioHook;
    PVOID           TpmHook;
    PVOID           NicHook;
} DEVICE_EXTENSION, *PDEVICE_EXTENSION;

/* init / cleanup declared in their respective .c files */
NTSTATUS InitSmbiosHook(VOID);
NTSTATUS InitAcpiHook(VOID);
NTSTATUS InitPcieHook(VOID);
NTSTATUS InitCpuidShim(VOID);
NTSTATUS InitGpuHook(VOID);
NTSTATUS InitEdidHook(VOID);
NTSTATUS InitRamHook(VOID);
NTSTATUS InitUsbHook(VOID);
NTSTATUS InitBtHook(VOID);
NTSTATUS InitAudioHook(VOID);
NTSTATUS InitTpmHook(VOID);
NTSTATUS InitMountMgrHook(VOID);
NTSTATUS InitRaidUnitHook(VOID);

VOID CleanupSmbiosHook(VOID);
VOID CleanupAcpiHook(VOID);
VOID CleanupPcieHook(VOID);
VOID CleanupCpuidShim(VOID);
VOID CleanupGpuHook(VOID);
VOID CleanupEdidHook(VOID);
VOID CleanupRamHook(VOID);
VOID CleanupUsbHook(VOID);
VOID CleanupBtHook(VOID);
VOID CleanupAudioHook(VOID);
VOID CleanupTpmHook(VOID);
VOID CleanupMountMgrHook(VOID);
VOID CleanupRaidUnitHook(VOID);

#endif /* DRIVER_H */
