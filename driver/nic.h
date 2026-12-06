#pragma once
#include <ntddk.h>
NTSTATUS InitNicHook(VOID);
VOID     CleanupNicHook(VOID);
