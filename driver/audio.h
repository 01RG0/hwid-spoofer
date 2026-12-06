#pragma once
#include <ntddk.h>

NTSTATUS InitAudioHook(VOID);
VOID     CleanupAudioHook(VOID);
