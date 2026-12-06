#pragma once
#include <ntddk.h>
NTSTATUS InitMountMgrHook(VOID);
VOID CleanupMountMgrHook(VOID);
