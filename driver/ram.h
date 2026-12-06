#pragma once
#include <ntddk.h>

NTSTATUS InitRamHook(VOID);
VOID     CleanupRamHook(VOID);

/*
 * driver.c IRP dispatch: when DevObj matches the SMBus filter device,
 * call RamDevCtrl for IRP_MJ_DEVICE_CONTROL and RamPassThrough for all else.
 * DEVICE_EXTENSION.RamHook stores (PFN_IRP_HANDLER)RamDevCtrl for routing.
 */
NTSTATUS RamDevCtrl(PDEVICE_OBJECT DevObj, PIRP Irp);
NTSTATUS RamPassThrough(PDEVICE_OBJECT DevObj, PIRP Irp);
