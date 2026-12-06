#pragma once
#include <ntddk.h>

NTSTATUS InitBtHook(VOID);
VOID     CleanupBtHook(VOID);
