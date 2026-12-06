#pragma once
#include <ntddk.h>

NTSTATUS InitEdidHook(VOID);
VOID     CleanupEdidHook(VOID);
VOID     EdidSetDriverObject(PDRIVER_OBJECT DriverObject);
