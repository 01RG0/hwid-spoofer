#pragma once
#include <ntddk.h>

NTSTATUS InitGpuHook(VOID);
VOID     CleanupGpuHook(VOID);
VOID     GpuSetDriverObject(PDRIVER_OBJECT DriverObject);
