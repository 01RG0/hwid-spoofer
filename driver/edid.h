#pragma once
#include <ntddk.h>

NTSTATUS InitEdidHook(VOID);
VOID     CleanupEdidHook(VOID);
