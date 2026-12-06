#include "usb.h"
#include "seeds.h"
#include <wdm.h>
#include <wdmguid.h>
#include <initguid.h>

/*
 * USB HardwareID patch via PnP notification.
 * Preserves VID_ and PID_, randomises REV_ (fingerprint-unique revision field).
 * CompatibleIDs: randomises the last _XXXX numeric suffix where present.
 * Uses PcieSubsysBase as the XOR key — same session-stable seed as PCIe.
 */

/* GUID_DEVINTERFACE_USB_DEVICE = {A5DCBF10-6530-11D2-901F-00C04FB951ED} */
DEFINE_GUID(GUID_DEVINTERFACE_USB_DEVICE_LOCAL,
    0xa5dcbf10, 0x6530, 0x11d2,
    0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed);

static PVOID g_UsbNotifyHandle = NULL;

static const WCHAR kHex[] = L"0123456789ABCDEF";

/*
 * PatchHexSuffix — locate prefix in buf, XOR the following nDigits hex chars
 * with xorMask (low nDigits*4 bits used).  Returns TRUE if modified.
 */
static BOOLEAN
PatchHexSuffix(PWCHAR buf, ULONG lenChars,
               const WCHAR *prefix, ULONG prefixLen,
               ULONG nDigits, ULONG xorMask)
{
    for (ULONG i = 0; i + prefixLen + nDigits <= lenChars; i++) {
        if (RtlCompareMemory(&buf[i], prefix,
                             prefixLen * sizeof(WCHAR)) != prefixLen * sizeof(WCHAR))
            continue;

        PWCHAR field = &buf[i + prefixLen];
        ULONG  val   = 0;
        for (ULONG d = 0; d < nDigits; d++) {
            WCHAR c = field[d];
            ULONG n;
            if      (c >= L'0' && c <= L'9') n = c - L'0';
            else if (c >= L'A' && c <= L'F') n = c - L'A' + 10;
            else if (c >= L'a' && c <= L'f') n = c - L'a' + 10;
            else return FALSE;
            val = (val << 4) | n;
        }

        val ^= (xorMask & ((1UL << (nDigits * 4)) - 1));

        for (ULONG d = 0; d < nDigits; d++) {
            field[nDigits - 1 - d] = kHex[val & 0xF];
            val >>= 4;
        }
        return TRUE;
    }
    return FALSE;
}

static VOID
PatchUsbIds(PDEVICE_OBJECT devObj)
{
    ULONG    bufLen  = 0;
    NTSTATUS status;

    /* --- HardwareIDs: randomise REV_ (4 hex digits) --- */
    IoGetDeviceProperty(devObj, DevicePropertyHardwareID, 0, NULL, &bufLen);
    if (bufLen > 0 && bufLen <= 4096) {
        PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'bsuH');
        if (buf) {
            status = IoGetDeviceProperty(devObj, DevicePropertyHardwareID,
                                         bufLen, buf, &bufLen);
            if (NT_SUCCESS(status)) {
                BOOLEAN mod = FALSE;
                for (PWCHAR p = buf; *p; p += wcslen(p) + 1)
                    if (PatchHexSuffix(p, (ULONG)wcslen(p),
                                       L"REV_", 4, 4,
                                       g_Seeds.PcieSubsysBase))
                        mod = TRUE;

                if (mod)
                    IoSetDevicePropertyData(devObj, &DEVPKEY_Device_HardwareIds,
                                            LOCALE_NEUTRAL, 0,
                                            DEVPROP_TYPE_STRING_LIST,
                                            bufLen, buf);
            }
            ExFreePoolWithTag(buf, 'bsuH');
        }
    }

    /* --- CompatibleIDs: randomise last _XXXX numeric suffix --- */
    bufLen = 0;
    IoGetDeviceProperty(devObj, DevicePropertyCompatibleIDs, 0, NULL, &bufLen);
    if (bufLen > 0 && bufLen <= 4096) {
        PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'bsuC');
        if (buf) {
            status = IoGetDeviceProperty(devObj, DevicePropertyCompatibleIDs,
                                         bufLen, buf, &bufLen);
            if (NT_SUCCESS(status)) {
                BOOLEAN mod = FALSE;
                for (PWCHAR p = buf; *p; p += wcslen(p) + 1) {
                    /* Find last '&' or '_' preceding a 4-hex-digit run */
                    ULONG len = (ULONG)wcslen(p);
                    for (LONG j = (LONG)len - 5; j >= 0; j--) {
                        if ((p[j] == L'&' || p[j] == L'_') &&
                            PatchHexSuffix(p + j + 1, len - (ULONG)j - 1,
                                           L"", 0, 4,
                                           g_Seeds.PcieSubsysBase ^ 0xA5A5)) {
                            mod = TRUE;
                            break;
                        }
                    }
                }
                if (mod)
                    IoSetDevicePropertyData(devObj, &DEVPKEY_Device_CompatibleIds,
                                            LOCALE_NEUTRAL, 0,
                                            DEVPROP_TYPE_STRING_LIST,
                                            bufLen, buf);
            }
            ExFreePoolWithTag(buf, 'bsuC');
        }
    }
}

static NTSTATUS
UsbDeviceArrival(PVOID NotificationStructure, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);

    PDEVICE_INTERFACE_CHANGE_NOTIFICATION notif =
        (PDEVICE_INTERFACE_CHANGE_NOTIFICATION)NotificationStructure;

    if (!IsEqualGUID(&notif->Event, &GUID_DEVICE_INTERFACE_ARRIVAL))
        return STATUS_SUCCESS;

    PFILE_OBJECT   fileObj = NULL;
    PDEVICE_OBJECT devObj  = NULL;
    NTSTATUS status = IoGetDeviceObjectPointer(
        notif->SymbolicLinkName, FILE_READ_DATA, &fileObj, &devObj);
    if (!NT_SUCCESS(status))
        return STATUS_SUCCESS;

    PatchUsbIds(devObj);

    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

NTSTATUS
InitUsbHook(VOID)
{
    return IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_DEVINTERFACE_USB_DEVICE_LOCAL,
        WdmLibGetDriverObject(),
        UsbDeviceArrival,
        NULL,
        &g_UsbNotifyHandle);
}

VOID
CleanupUsbHook(VOID)
{
    if (g_UsbNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_UsbNotifyHandle);
        g_UsbNotifyHandle = NULL;
    }
}
