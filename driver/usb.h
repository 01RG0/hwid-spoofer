#pragma once
#include <ntddk.h>

NTSTATUS InitUsbHook(VOID);
VOID     CleanupUsbHook(VOID);
