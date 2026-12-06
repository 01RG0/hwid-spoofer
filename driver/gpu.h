#pragma once
#include <ntddk.h>

NTSTATUS InitGpuHook(VOID);
VOID     CleanupGpuHook(VOID);
