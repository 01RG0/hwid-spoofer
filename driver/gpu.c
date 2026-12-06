#include "gpu.h"
#include "seeds.h"
#include <ntddk.h>
#include <ntddvdeo.h>  /* VIDEO_MODE_INFORMATION, IOCTL_VIDEO_QUERY_CURRENT_MODE */

/*
 * GPU UUID lives at a known offset inside VIDEO_MODE_INFORMATION.
 * The structure has no GUID field in the public header, so we patch
 * at byte offset VIDEO_GPU_UUID_OFFSET.  Adjust if the miniport differs.
 * shortcut: offset is empirical for common WDDM 2.x miniports; verify
 *           against actual miniport structs, upgrade when targeting new hardware.
 */
#define VIDEO_GPU_UUID_OFFSET   64
#define MAX_VIDEO_DEVICES        8

typedef struct _GPU_FILTER_EXT {
    PDEVICE_OBJECT  LowerDevice;
    ULONG           Index;          /* 0 = Video0, 1 = Video1, … */
} GPU_FILTER_EXT, *PGPU_FILTER_EXT;

static PDEVICE_OBJECT g_FilterDevices[MAX_VIDEO_DEVICES];
static ULONG          g_FilterCount = 0;
static PDRIVER_OBJECT g_GpuDriver   = NULL; /* set by InitGpuHook */

/* Called from driver.c (after IoCreateDevice) so filter devices are owned
 * by the spoofer's driver object, not by the video miniport's. */
VOID
GpuSetDriverObject(PDRIVER_OBJECT DriverObject)
{
    g_GpuDriver = DriverObject;
}

/* -----------------------------------------------------------------------
 * Scan buffer for a known GPU vendor prefix and replace with generic name.
 * shortcut: matches only at WCHAR-aligned positions; misses unaligned embeds.
 * --------------------------------------------------------------------- */
static VOID
PatchGpuDescription(PVOID buffer, ULONG length)
{
    static const WCHAR *vendors[] = { L"NVIDIA", L"AMD", L"Radeon", L"GeForce", L"Intel" };
    static const ULONG  vendorLens[] = { 6, 3, 6, 7, 5 };
    static const WCHAR  fake[] = L"Display Adapter";
    static const ULONG  fakeLen = 15; /* wcslen(fake) */

    PWCHAR scan = (PWCHAR)buffer;
    ULONG  wcharCount = length / sizeof(WCHAR);

    for (ULONG i = 0; i + 64 < wcharCount; i++) {
        for (int v = 0; v < 5; v++) {
            ULONG vlen = vendorLens[v];
            if (wcharCount - i < vlen) continue;
            /* case-insensitive prefix match (ASCII range only) */
            BOOLEAN match = TRUE;
            for (ULONG k = 0; k < vlen && match; k++) {
                WCHAR a = scan[i + k], b = vendors[v][k];
                if (a >= L'a' && a <= L'z') a -= 32;
                if (b >= L'a' && b <= L'z') b -= 32;
                if (a != b) match = FALSE;
            }
            if (!match) continue;
            /* measure existing string length */
            ULONG existing = 0;
            while (i + existing < wcharCount && scan[i + existing]) existing++;
            ULONG copyLen = fakeLen < existing ? fakeLen : existing;
            RtlCopyMemory(scan + i, fake, copyLen * sizeof(WCHAR));
            if (copyLen < existing)
                RtlZeroMemory(scan + i + copyLen, (existing - copyLen) * sizeof(WCHAR));
            return;
        }
    }
}

/* -----------------------------------------------------------------------
 * IRP completion routine — patch the response buffer before returning
 * to the caller.
 * --------------------------------------------------------------------- */
static NTSTATUS
GpuIoCompleteRoutine(PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Context);

    if (NT_SUCCESS(Irp->IoStatus.Status) &&
        Irp->IoStatus.Information >= VIDEO_GPU_UUID_OFFSET + 16)
    {
        PUCHAR buf = (PUCHAR)Irp->AssociatedIrp.SystemBuffer;
        if (buf) {
            RtlCopyMemory(buf + VIDEO_GPU_UUID_OFFSET, &g_Seeds.GpuUUID, 16);
            PatchGpuDescription(buf, (ULONG)Irp->IoStatus.Information);
        }
    }

    /* If pending was returned, mark it so the caller waits correctly */
    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);

    return STATUS_SUCCESS;
}

/* -----------------------------------------------------------------------
 * Dispatch — intercept IOCTL_VIDEO_QUERY_CURRENT_MODE; pass everything else.
 * --------------------------------------------------------------------- */
static NTSTATUS
GpuDispatchDeviceControl(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    PGPU_FILTER_EXT    ext   = (PGPU_FILTER_EXT)DeviceObject->DeviceExtension;

    if (stack->Parameters.DeviceIoControl.IoControlCode ==
            IOCTL_VIDEO_QUERY_CURRENT_MODE)
    {
        IoCopyCurrentIrpStackLocationToNext(Irp);
        IoSetCompletionRoutine(Irp, GpuIoCompleteRoutine, NULL, TRUE, TRUE, TRUE);
        return IoCallDriver(ext->LowerDevice, Irp);
    }

    /* Pass through */
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

/* Default pass-through for every other major function */
static NTSTATUS
GpuDispatchPassThrough(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PGPU_FILTER_EXT ext = (PGPU_FILTER_EXT)DeviceObject->DeviceExtension;
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(ext->LowerDevice, Irp);
}

/* -----------------------------------------------------------------------
 * Attach a filter to \Device\VideoN
 * --------------------------------------------------------------------- */
static NTSTATUS
AttachToVideoDevice(ULONG index)
{
    WCHAR nameBuf[32];
    UNICODE_STRING devName;

    RtlStringCbPrintfW(nameBuf, sizeof(nameBuf), L"\\Device\\Video%lu", index);
    RtlInitUnicodeString(&devName, nameBuf);

    PFILE_OBJECT  fileObj;
    PDEVICE_OBJECT targetDev;
    NTSTATUS status = IoGetDeviceObjectPointer(&devName, FILE_READ_DATA,
                                               &fileObj, &targetDev);
    if (!NT_SUCCESS(status))
        return status;   /* device does not exist — stop iterating */

    PDEVICE_OBJECT filterDev = NULL;
    status = IoCreateDevice(g_GpuDriver,
                            sizeof(GPU_FILTER_EXT),
                            NULL,          /* no name needed */
                            targetDev->DeviceType,
                            0, FALSE,
                            &filterDev);
    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(fileObj);
        return status;
    }

    PGPU_FILTER_EXT ext = (PGPU_FILTER_EXT)filterDev->DeviceExtension;
    ext->Index = index;

    filterDev->Flags |= DO_BUFFERED_IO;
    filterDev->Flags &= ~DO_DEVICE_INITIALIZING;

    ext->LowerDevice = IoAttachDeviceToDeviceStack(filterDev, targetDev);
    if (!ext->LowerDevice) {
        IoDeleteDevice(filterDev);
        ObDereferenceObject(fileObj);
        return STATUS_UNSUCCESSFUL;
    }

    g_FilterDevices[g_FilterCount++] = filterDev;
    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

/* -----------------------------------------------------------------------
 * Public API
 * --------------------------------------------------------------------- */
NTSTATUS
InitGpuHook(VOID)
{
    /* g_GpuDriver must be set by the caller (DriverEntry) before this call */
    if (!g_GpuDriver)
        return STATUS_INVALID_PARAMETER;

    /* Wire dispatch routines on the driver object */
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++)
        g_GpuDriver->MajorFunction[i] = GpuDispatchPassThrough;
    g_GpuDriver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = GpuDispatchDeviceControl;

    /* Attach to Video0 .. VideoN until IoGetDeviceObjectPointer fails */
    for (ULONG i = 0; i < MAX_VIDEO_DEVICES; i++) {
        if (!NT_SUCCESS(AttachToVideoDevice(i)))
            break;
    }
    return STATUS_SUCCESS;
}

VOID
CleanupGpuHook(VOID)
{
    for (ULONG i = 0; i < g_FilterCount; i++) {
        PGPU_FILTER_EXT ext = (PGPU_FILTER_EXT)g_FilterDevices[i]->DeviceExtension;
        IoDetachDevice(ext->LowerDevice);
        IoDeleteDevice(g_FilterDevices[i]);
        g_FilterDevices[i] = NULL;
    }
    g_FilterCount = 0;
}
