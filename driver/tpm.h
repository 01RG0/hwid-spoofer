#pragma once
#include <ntddk.h>

NTSTATUS InitTpmHook(VOID);
VOID     CleanupTpmHook(VOID);

/*
 * driver.c IRP dispatch: when DevObj matches the TPM filter device,
 * call TpmDevCtrl for IRP_MJ_DEVICE_CONTROL and TpmPassThrough for all else.
 * DEVICE_EXTENSION.TpmHook stores (PFN_IRP_HANDLER)TpmDevCtrl for routing.
 */
NTSTATUS TpmDevCtrl(PDEVICE_OBJECT DevObj, PIRP Irp);
NTSTATUS TpmPassThrough(PDEVICE_OBJECT DevObj, PIRP Irp);
