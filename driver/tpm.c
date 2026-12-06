#include "tpm.h"
#include "driver.h"
#include "seeds.h"
#include <wdm.h>

/*
 * TPM2 device stack filter.
 * Attaches to \Device\TPM.  Intercepts IRP_MJ_DEVICE_CONTROL:
 *   TPM_CC_ReadPublic (0x173) for EK handle 0x81010001 -> return g_Seeds.TpmEkBlob.
 *   TPM_CC_GetCapability (0x17A) / TPM_CAP_HANDLES    -> return empty handle list.
 *   All other commands                                 -> pass through.
 *
 * TPM2 wire format is big-endian throughout.
 */

#define TPM_CC_READ_PUBLIC      0x00000173UL
#define TPM_CC_GET_CAPABILITY   0x0000017AUL
#define TPM_CAP_HANDLES         0x00000001UL
#define EK_PERSISTENT_HANDLE    0x81010001UL

/* Minimum header size to inspect: tag(2) + size(4) + cc(4) + handle(4) */
#define TPM_CMD_MIN_LEN         14

static PDEVICE_OBJECT g_TpmFilter = NULL;
static PDEVICE_OBJECT g_TpmLower  = NULL;

/* Read a big-endian uint32 from a byte array */
static FORCEINLINE ULONG BEU32(const UCHAR *p)
{
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) |
           ((ULONG)p[2] <<  8) |  (ULONG)p[3];
}

/*
 * Empty-handle-list GetCapability response (19 bytes):
 *   [0x80,0x01]           TPM_ST_NO_SESSIONS
 *   [0x00,0x00,0x00,0x13] size = 19
 *   [0x00,0x00,0x00,0x00] TPM_RC_SUCCESS
 *   [0x00]                moreData = FALSE
 *   [0x00,0x00,0x00,0x01] capability = TPM_CAP_HANDLES
 *   [0x00,0x00,0x00,0x00] TPML_HANDLE count = 0
 */
static const UCHAR kEmptyHandleListResp[] = {
    0x80, 0x01,
    0x00, 0x00, 0x00, 0x13,
    0x00, 0x00, 0x00, 0x00,
    0x00,
    0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00
};

static VOID
CompleteIrpWithBuffer(PIRP Irp, PIO_STACK_LOCATION stack,
                      const VOID *data, ULONG dataLen)
{
    ULONG copy = min(dataLen,
                     stack->Parameters.DeviceIoControl.OutputBufferLength);
    RtlCopyMemory(Irp->AssociatedIrp.SystemBuffer, data, copy);
    Irp->IoStatus.Information = copy;
    Irp->IoStatus.Status      = STATUS_SUCCESS;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

NTSTATUS
TpmDevCtrl(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DevObj);

    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG inLen  = stack->Parameters.DeviceIoControl.InputBufferLength;
    const UCHAR *cmd = (const UCHAR *)Irp->AssociatedIrp.SystemBuffer;

    if (inLen >= TPM_CMD_MIN_LEN) {
        ULONG cc = BEU32(cmd + 6);

        if (cc == TPM_CC_READ_PUBLIC) {
            ULONG handle = BEU32(cmd + 10);
            if (handle == EK_PERSISTENT_HANDLE) {
                /* Return the seeded EK blob; do NOT forward to hardware */
                CompleteIrpWithBuffer(Irp, stack,
                                      g_Seeds.TpmEkBlob,
                                      sizeof(g_Seeds.TpmEkBlob));
                return STATUS_SUCCESS;
            }
        } else if (cc == TPM_CC_GET_CAPABILITY && inLen >= 18) {
            ULONG cap = BEU32(cmd + 10);
            if (cap == TPM_CAP_HANDLES) {
                CompleteIrpWithBuffer(Irp, stack,
                                      kEmptyHandleListResp,
                                      sizeof(kEmptyHandleListResp));
                return STATUS_SUCCESS;
            }
        }
    }

    return TpmPassThrough(DevObj, Irp);
}

NTSTATUS
TpmPassThrough(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    UNREFERENCED_PARAMETER(DevObj);
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(g_TpmLower, Irp);
}

NTSTATUS
InitTpmHook(VOID)
{
    UNICODE_STRING tpmName;
    RtlInitUnicodeString(&tpmName, L"\\Device\\TPM");

    PFILE_OBJECT   fileObj = NULL;
    PDEVICE_OBJECT tpmDev  = NULL;
    NTSTATUS status = IoGetDeviceObjectPointer(
        &tpmName, FILE_READ_DATA, &fileObj, &tpmDev);
    if (!NT_SUCCESS(status))
        return status;

    PDEVICE_OBJECT filterDev = NULL;
    status = IoCreateDevice(
        g_DriverObject,
        sizeof(DEVICE_EXTENSION),
        NULL,
        FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &filterDev);

    if (!NT_SUCCESS(status)) {
        ObDereferenceObject(fileObj);
        return status;
    }

    PDEVICE_EXTENSION ext = (PDEVICE_EXTENSION)filterDev->DeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->DeviceObject = filterDev;
    ext->TpmHook      = (PVOID)TpmDevCtrl; /* driver.c casts and calls */

    g_TpmFilter = filterDev;
    g_TpmLower  = IoAttachDeviceToDeviceStack(filterDev, tpmDev);
    ObDereferenceObject(fileObj);   /* safe to release after attach */

    if (!g_TpmLower) {
        IoDeleteDevice(filterDev);
        g_TpmFilter = NULL;
        return STATUS_DEVICE_NOT_CONNECTED;
    }

    filterDev->Flags |= DO_BUFFERED_IO;
    filterDev->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

VOID
CleanupTpmHook(VOID)
{
    if (g_TpmFilter) {
        if (g_TpmLower)
            IoDetachDevice(g_TpmLower);
        IoDeleteDevice(g_TpmFilter);
        g_TpmFilter = NULL;
        g_TpmLower  = NULL;
    }
}
