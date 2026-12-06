#include "ram.h"
#include "driver.h"
#include "seeds.h"
#include <wdm.h>

/*
 * SMBus SPD serial intercept.
 * Attaches a filter to the SMBus host controller.
 * On IRP_MJ_DEVICE_CONTROL / IOCTL_SMBUS_ACCESS read of SPD serial bytes
 * (DDR3/4 bytes 122-125 at I2C 0x50-0x57), returns seed bytes.
 * Falls back silently if the SMBus device is not found.
 */

/* shortcut: IOCTL_SMBUS_ACCESS value 0x222800 is empirical; upgrade if
 * MS formalises the SMBus miniport IOCTL set in a future WDK header. */
#define IOCTL_SMBUS_ACCESS      0x222800UL
#define SPD_ADDR_MIN            0x50
#define SPD_ADDR_MAX            0x57
#define SPD_SERIAL_FIRST        122
#define SPD_SERIAL_LAST         125
#define SMBUS_PROTO_READ_BYTE   0x04
#define SMBUS_PROTO_READ_BLOCK  0x08
#define SMBUS_MAX_DATA          32
#define TAG_RAM                 'maRf'

#pragma pack(push, 1)
typedef struct _SMBUS_REQUEST {
    UCHAR Protocol;
    UCHAR PecEnable;
    UCHAR Address;    /* 7-bit I2C device address */
    UCHAR Command;    /* byte offset within device */
    UCHAR BlockLength;
    UCHAR Data[SMBUS_MAX_DATA];
} SMBUS_REQUEST, *PSMBUS_REQUEST;
#pragma pack(pop)

static PDEVICE_OBJECT g_RamFilter = NULL;
static PDEVICE_OBJECT g_RamLower  = NULL;

/* Map SPD serial offset [122..125] -> EdidSerial[4..7] */
static FORCEINLINE UCHAR SpdSeedByte(UCHAR off)
{
    return g_Seeds.EdidSerial[4 + (off - SPD_SERIAL_FIRST)];
}

static NTSTATUS
RamReadComplete(PDEVICE_OBJECT DevObj, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DevObj);
    UNREFERENCED_PARAMETER(Context);

    if (NT_SUCCESS(Irp->IoStatus.Status) &&
        Irp->IoStatus.Information >= sizeof(SMBUS_REQUEST)) {

        PSMBUS_REQUEST req = (PSMBUS_REQUEST)Irp->AssociatedIrp.SystemBuffer;

        if (req->Address >= SPD_ADDR_MIN && req->Address <= SPD_ADDR_MAX) {

            if (req->Protocol == SMBUS_PROTO_READ_BYTE &&
                req->Command >= SPD_SERIAL_FIRST && req->Command <= SPD_SERIAL_LAST) {
                /* Single-byte read of a serial byte */
                req->Data[0] = SpdSeedByte(req->Command);

            } else if (req->Protocol == SMBUS_PROTO_READ_BLOCK &&
                       req->Command <= SPD_SERIAL_FIRST) {
                /* Block read spanning the serial range */
                for (UCHAR off = SPD_SERIAL_FIRST; off <= SPD_SERIAL_LAST; off++) {
                    UCHAR idx = off - req->Command;
                    if (idx < req->BlockLength && idx < SMBUS_MAX_DATA)
                        req->Data[idx] = SpdSeedByte(off);
                }
            }
        }
    }

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);
    return STATUS_CONTINUE_COMPLETION;
}

NTSTATUS
RamDevCtrl(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DevObj);
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);

    if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_SMBUS_ACCESS &&
        stack->Parameters.DeviceIoControl.InputBufferLength >= sizeof(SMBUS_REQUEST)) {
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, RamReadComplete, NULL, TRUE, TRUE, TRUE);
        return IoCallDriver(g_RamLower, Irp);
    }
    return RamPassThrough(DevObj, Irp);
}

NTSTATUS
RamPassThrough(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DevObj);
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(g_RamLower, Irp);
}

NTSTATUS
InitRamHook(VOID)
{
    static const WCHAR *const kNames[] = {
        L"\\Device\\SMBUS",
        L"\\Device\\SystemBus",
        NULL
    };

    PFILE_OBJECT   fileObj  = NULL;
    PDEVICE_OBJECT smbusDev = NULL;
    NTSTATUS       status   = STATUS_OBJECT_NAME_NOT_FOUND;

    for (ULONG i = 0; kNames[i]; i++) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, kNames[i]);
        status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &fileObj, &smbusDev);
        if (NT_SUCCESS(status))
            break;
    }
    if (!NT_SUCCESS(status))
        return STATUS_SUCCESS; /* SMBus device absent — no SPD interception */

    PDEVICE_OBJECT filterDev = NULL;
    status = IoCreateDevice(
        g_DriverObject,
        sizeof(DEVICE_EXTENSION),
        NULL,
        FILE_DEVICE_BUS_EXTENDER,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &filterDev);

    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(fileObj);
        return STATUS_SUCCESS; /* graceful fallback */
    }

    PDEVICE_EXTENSION ext = (PDEVICE_EXTENSION)filterDev->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->DeviceObject = filterDev;
    ext->RamHook      = (PVOID)RamDevCtrl; /* driver.c casts and calls */

    g_RamFilter = filterDev;
    g_RamLower  = IoAttachDeviceToDeviceStack(filterDev, smbusDev);
    ObDereferenceObject(fileObj);   /* safe to release after attach */

    if (!g_RamLower) {
        IoDeleteDevice(filterDev);
        g_RamFilter = NULL;
        return STATUS_SUCCESS; /* graceful fallback */
    }

    filterDev->Flags |= DO_BUFFERED_IO;
    filterDev->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

VOID
CleanupRamHook(VOID)
{
    if (g_RamFilter) {
        if (g_RamLower)
            IoDetachDevice(g_RamLower);
        IoDeleteDevice(g_RamFilter);
        g_RamFilter = NULL;
        g_RamLower  = NULL;
    }
}
