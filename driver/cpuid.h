#pragma once
#include <ntddk.h>

NTSTATUS InitCpuidShim(VOID);
VOID     CleanupCpuidShim(VOID);
VOID     PrepareBrandString(VOID);
