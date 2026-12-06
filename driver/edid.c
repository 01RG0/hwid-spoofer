#include "edid.h"
#include "seeds.h"
#include <ntddk.h>
#include <ntddvdeo.h>  /* IOCTL_VIDEO_QUERY_AVAIL_MODES */

/*
 * IOCTL codes for monitor descriptor / EDID queries.
 * IOCTL_VIDEO_QUERY_AVAIL_MODES is the most common path; some miniports
 * also respond to IOCTL_VIDEO_GET_CHILD_STATE or private IOCTLs for EDID.
 * shortcut: only IOCTL_VIDEO_QUERY_AVAIL_MODES and the standard EDID
 * query are intercepted; private miniport IOCTLs are passed through.
 */
#ifndef IOCTL_VIDEO_QUERY_AVAIL_MODES
#define IOCTL_VIDEO_QUERY_AVAIL_MODES   CTL_CODE(FILE_DEVICE_VIDEO, 0x01, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
/* Intel/AMD/NV miniports use this for the raw EDID blob */
#define IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS  CTL_CODE(FILE_DEVICE_VIDEO, 0x11, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define EDID_SIZE           128
#define EDID_MAGIC_LEN      8
#define EDID_MANUFACTURER   8    /* bytes  8- 9: manufacturer ID  */
#define EDID_PRODUCT        10   /* bytes 10-11: product code      */
#define EDID_SERIAL         12   /* bytes 12-15: serial number     */
#define EDID_CHECKSUM       127  /* byte 127   : checksum          */
#define MAX_EDID_DEVICES    8

static const UCHAR kEdidMagic[EDID_MAGIC_LEN] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00
};

typedef struct _EDID_FILTER_EXT {
    PDEVICE_OBJECT LowerDevice;
    ULONG          Index;
} EDID_FILTER_EXT, *PEDID_FILTER_EXT;

static PDEVICE_OBJECT g_EdidFilterDevices[MAX_EDID_DEVICES];
static ULONG          g_EdidFilterCount = 0;
static PDRIVER_OBJECT g_EdidDriver      = NULL;

/* Called from driver.c (after IoCreateDevice) so filter devices are owned
 * by the spoofer's driver object, not by the video miniport's. */
VOID
EdidSetDriverObject(PDRIVER_OBJECT DriverObject)
{
    g_EdidDriver = DriverObject;
}

/* -----------------------------------------------------------------------
 * Scan a response buffer for EDID blobs and patch them in place.
 * --------------------------------------------------------------------- */
static VOID
PatchEdidBlobs(PUCHAR buf, ULONG len)
{
    /* Walk buffer looking for 128-byte aligned EDID magic */
    for (ULONG off = 0; off + EDID_SIZE <= len; off += EDID_SIZE) {
        PUCHAR edid = buf + off;

        if (RtlCompareMemory(edid, kEdidMagic, EDID_MAGIC_LEN) != EDID_MAGIC_LEN)
            continue;

        /* Manufacturer ID (2 bytes) */
        edid[EDID_MANUFACTURER]     = g_Seeds.EdidSerial[0];
        edid[EDID_MANUFACTURER + 1] = g_Seeds.EdidSerial[1];
        /* Product code (2 bytes) */
        edid[EDID_PRODUCT]     = g_Seeds.EdidSerial[2];
        edid[EDID_PRODUCT + 1] = g_Seeds.EdidSerial[3];
        /* Serial number (4 bytes) */
        edid[EDID_SERIAL]     = g_Seeds.EdidSerial[4];
        edid[EDID_SERIAL + 1] = g_Seeds.EdidSerial[5];
        edid[EDID_SERIAL + 2] = g_Seeds.EdidSerial[6];
        edid[EDID_SERIAL + 3] = g_Seeds.EdidSerial[7];

        /* Recalculate checksum: sum of all 128 bytes must be 0 mod 256 */
        ULONG sum = 0;
        for (ULONG b = 0; b < EDID_CHECKSUM; b++)
            sum += edid[b];
        edid[EDID_CHECKSUM] = (UCHAR)((256 - (sum & 0xFF)) & 0xFF);
    }
}

/* -----------------------------------------------------------------------
 * Completion routine — called after lower device fills the buffer.
 * --------------------------------------------------------------------- */
static NTSTATUS
EdidIoCompleteRoutine(PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Context);

    if (NT_SUCCESS(Irp->IoStatus.Status) && Irp->IoStatus.Information > 0) {
        PUCHAR buf = (PUCHAR)Irp->AssociatedIrp.SystemBuffer;
        if (buf)
            PatchEdidBlobs(buf, (ULONG)Irp->IoStatus.Information);
    }

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    return STATUS_SUCCESS;
}

/* -----------------------------------------------------------------------
 * Dispatch — intercept EDID-carrying IOCTLs.
 * --------------------------------------------------------------------- */
static NTSTATUS
EdidDispatchDeviceControl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION  stack = IoGetCurrentIrpStackLocation(Irp);
    PEDID_FILTER_EXT    ext   = (PEDID_FILTER_EXT)DeviceObject->DeviceExtension;
    ULONG               code  = stack->Parameters.DeviceIoControl.IoControlCode;

    if (code == IOCTL_VIDEO_QUERY_AVAIL_MODES ||
        code == IOCTL_VIDEO_QUERY_DISPLAY_BRIGHTNESS)
    {
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, EdidIoCompleteRoutine, NULL, TRUE, TRUE, TRUE);
        return IoCallDriver(ext->LowerDevice, Irp);
    }

    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

static NTSTATUS
EdidDispatchPassThrough(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PEDID_FILTER_EXT ext = (PEDID_FILTER_EXT)DeviceObject->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

/* -----------------------------------------------------------------------
 * Attach to \Device\VideoN
 * --------------------------------------------------------------------- */
static NTSTATUS
AttachToEdidDevice(ULONG index)
{
    WCHAR nameBuf[32];
    UNICODE_STRING devName;

    RtlStringCbPrintfW(nameBuf, sizeof(nameBuf), L"\\Device\\Video%lu", index);
    RtlInitUnicodeString(&devName, nameBuf);

    PFILE_OBJECT   fileObj;
    PDEVICE_OBJECT targetDev;
    NTSTATUS status = IoGetDeviceObjectPointer(&devName, FILE_READ_DATA,
                                               &fileObj, &targetDev);
    if (!NT_SUCCESS(status))
        return status;

    PDEVICE_OBJECT filterDev = NULL;
    status = IoCreateDevice(g_EdidDriver,
                            sizeof(EDID_FILTER_EXT),
                            NULL,
                            targetDev->DeviceType,
                            0, FALSE,
                            &filterDev);
    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(fileObj);
        return status;
    }

    PEDID_FILTER_EXT ext = (PEDID_FILTER_EXT)filterDev->DeviceExtension;
    ext->Index = index;
    filterDev->Flags |= DO_BUFFERED_IO;
    filterDev->Flags &= ~DO_DEVICE_INITIALIZING;

    ext->LowerDevice = IoAttachDeviceToDeviceStack(filterDev, targetDev);
    if (!ext->LowerDevice) {
        IoDeleteDevice(filterDev);
        ObDereferenceObject(fileObj);
        return STATUS_UNSUCCESSFUL;
    }

    g_EdidFilterDevices[g_EdidFilterCount++] = filterDev;
    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

/* -----------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------- */
NTSTATUS
InitEdidHook(VOID)
{
    if (!g_EdidDriver)
        return STATUS_INVALID_PARAMETER;

    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        g_EdidDriver->MajorFunction[i] = EdidDispatchPassThrough;
    g_EdidDriver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = EdidDispatchDeviceControl;

    for (ULONG i = 0; i < MAX_EDID_DEVICES; i++) {
        if (!NT_SUCCESS(AttachToEdidDevice(i)))
            break;
    }
    return STATUS_SUCCESS;
}

VOID
CleanupEdidHook(VOID)
{
    for (ULONG i = 0; i < g_EdidFilterCount; i++) {
        PEDID_FILTER_EXT ext =
            (PEDID_FILTER_EXT)g_EdidFilterDevices[i]->DeviceExtension;
        IoDetachDevice(ext->LowerDevice);
        IoDeleteDevice(g_EdidFilterDevices[i]);
        g_EdidFilterDevices[i] = NULL;
    }
    g_EdidFilterCount = 0;
}
