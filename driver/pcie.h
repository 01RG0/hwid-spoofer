#pragma once
#include <ntddk.h>

NTSTATUS InitPcieHook(VOID);
VOID     CleanupPcieHook(VOID);
