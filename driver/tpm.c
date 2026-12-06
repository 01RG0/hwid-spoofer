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
#define TPM_CAP_TPM_PROPERTIES  0x00000006UL
#define EK_PERSISTENT_HANDLE    0x81010001UL

/* TPM_PT property selectors for manufacturer/vendor info */
#define TPM_PT_MANUFACTURER       0x00000105UL
#define TPM_PT_VENDOR_STRING_1    0x00000106UL
#define TPM_PT_VENDOR_STRING_2    0x00000107UL
#define TPM_PT_FIRMWARE_VERSION_1 0x00000108UL

/* Windows TPM driver IOCTL codes to block at the IOCTL dispatch level */
#define IOCTL_TPM_GET_INFO          0x22C194
#define IOCTL_TPM_READ_DATA         0x22C004
#define IOCTL_TPM_GET_VERSION       0x22C010
#define IOCTL_TPM_GET_CAPABILITY_IO 0x22C014  /* distinct from TPM_CC_GET_CAPABILITY */
#define IOCTL_TPM_EXECUTE_COMMAND   0x22C00C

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

/* Build a 27-byte TPM2 GetCapability/TPM_PROPERTIES response for one property */
static VOID
BuildTpmPropResponse(UCHAR resp[27], ULONG property, ULONG value)
{
    resp[0]  = 0x80; resp[1]  = 0x01;          /* TPM_ST_NO_SESSIONS */
    resp[2]  = 0x00; resp[3]  = 0x00;
    resp[4]  = 0x00; resp[5]  = 0x1B;          /* size = 27 */
    resp[6]  = 0x00; resp[7]  = 0x00;
    resp[8]  = 0x00; resp[9]  = 0x00;          /* TPM_RC_SUCCESS */
    resp[10] = 0x00;                            /* moreData = FALSE */
    resp[11] = 0x00; resp[12] = 0x00;
    resp[13] = 0x00; resp[14] = 0x06;          /* capability = TPM_CAP_TPM_PROPERTIES */
    resp[15] = 0x00; resp[16] = 0x00;
    resp[17] = 0x00; resp[18] = 0x01;          /* count = 1 */
    resp[19] = (UCHAR)(property >> 24);
    resp[20] = (UCHAR)(property >> 16);
    resp[21] = (UCHAR)(property >>  8);
    resp[22] = (UCHAR)(property);
    resp[23] = (UCHAR)(value >> 24);
    resp[24] = (UCHAR)(value >> 16);
    resp[25] = (UCHAR)(value >>  8);
    resp[26] = (UCHAR)(value);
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
    ULONG ioCode = stack->Parameters.DeviceIoControl.IoControlCode;
    ULONG inLen  = stack->Parameters.DeviceIoControl.InputBufferLength;
    const UCHAR *cmd = (const UCHAR *)Irp->AssociatedIrp.SystemBuffer;

    /* Block these IOCTL codes before they reach the TPM command parser */
    switch (ioCode) {
    case IOCTL_TPM_GET_INFO:
    case IOCTL_TPM_READ_DATA:
    case IOCTL_TPM_GET_VERSION:
    case IOCTL_TPM_GET_CAPABILITY_IO:
    case IOCTL_TPM_EXECUTE_COMMAND:
        Irp->IoStatus.Status = STATUS_DEVICE_NOT_READY;
        Irp->IoStatus.Information = 0;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_DEVICE_NOT_READY;
    }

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
            } else if (cap == TPM_CAP_TPM_PROPERTIES) {
                ULONG prop = BEU32(cmd + 14);
                ULONG val = 0;
                BOOLEAN known = TRUE;
                switch (prop) {
                case TPM_PT_MANUFACTURER:       val = 0x4D534654UL; break; /* "MSFT" */
                case TPM_PT_VENDOR_STRING_1:    val = 0x20202020UL; break;
                case TPM_PT_VENDOR_STRING_2:    val = 0x20202020UL; break;
                case TPM_PT_FIRMWARE_VERSION_1: val = 0x00020000UL; break; /* 2.0 */
                default:                        known = FALSE;      break;
                }
                if (known) {
                    UCHAR resp[27];
                    BuildTpmPropResponse(resp, prop, val);
                    CompleteIrpWithBuffer(Irp, stack, resp, sizeof(resp));
                    return STATUS_SUCCESS;
                }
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
