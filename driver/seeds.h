#pragma once
#ifndef SEEDS_H
#define SEEDS_H

#include <ntddk.h>

typedef struct _SPOOFER_SEEDS {
    WCHAR   BoardSerial[64];
    WCHAR   BiosSerial[64];
    WCHAR   ChassisSerial[64];
    WCHAR   SystemUUID[64];
    WCHAR   GpuUUID[64];
    UCHAR   EdidSerial[8];
    UCHAR   TpmEkBlob[280];
    ULONG   CpuStepping;
    ULONG   PcieSubsysBase;
    UCHAR   BluetoothAddr[6];
} SPOOFER_SEEDS;

NTSTATUS InitSeeds(VOID);

extern SPOOFER_SEEDS g_Seeds;

#endif /* SEEDS_H */
