#pragma once
#include <ntddk.h>

NTSTATUS InitRaidUnitHook(VOID);
VOID     CleanupRaidUnitHook(VOID);
