#include "usb.h"
#include "usbcache.h"
#include "seeds.h"
#include "driver.h"
#include <wdm.h>
#include <wdmguid.h>
#include <initguid.h>

/* Device property keys that may not be in all WDK header versions */
DEFINE_DEVPROPKEY(DEVPKEY_Device_BusReportedDeviceDesc_Local,
    0x540b947e, 0x8b40, 0x45bc,
    0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2, 4);
DEFINE_DEVPROPKEY(DEVPKEY_Device_PhysicalDeviceObjectName_Local,
    0xa45c254e, 0xdf1c, 0x4efd,
    0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0, 11);
DEFINE_DEVPROPKEY(DEVPKEY_Device_DeviceDesc_Local,
    0xa45c254e, 0xdf1c, 0x4efd,
    0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0, 2);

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

/* Randomize all 8+ char hex runs in a WCHAR buffer in-place. */
static BOOLEAN RandomizeHexRuns(PWCHAR buf, ULONG nChars, ULONG seed)
{
    BOOLEAN mod = FALSE;
    ULONG   i   = 0;
    while (i < nChars) {
        WCHAR c = buf[i];
        BOOLEAN isHex = (c >= L'0' && c <= L'9') ||
                        (c >= L'A' && c <= L'F') ||
                        (c >= L'a' && c <= L'f');
        if (isHex) {
            ULONG start = i;
            while (i < nChars &&
                   ((buf[i] >= L'0' && buf[i] <= L'9') ||
                    (buf[i] >= L'A' && buf[i] <= L'F') ||
                    (buf[i] >= L'a' && buf[i] <= L'f')))
                i++;
            if (i - start >= 8) {
                ULONG s = seed ^ start;
                for (ULONG k = start; k < i; k++) {
                    s = s * 1664525u + 1013904223u;
                    buf[k] = kHex[(s >> 16) & 0xF];
                }
                mod = TRUE;
            }
        } else {
            i++;
        }
    }
    return mod;
}

/* Read a DEVPROPKEY string property, randomize hex runs, write back. */
static VOID PatchDevPropString(PDEVICE_OBJECT devObj, const DEVPROPKEY *key)
{
    ULONG       reqLen = 0;
    DEVPROPTYPE propType;
    NTSTATUS    st;

    st = IoGetDevicePropertyData(devObj, key, LOCALE_NEUTRAL, 0,
                                 0, NULL, &reqLen, &propType);
    if (st != STATUS_BUFFER_TOO_SMALL || reqLen == 0 || reqLen > 512) return;

    PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, reqLen, 'sPuP');
    if (!buf) return;

    st = IoGetDevicePropertyData(devObj, key, LOCALE_NEUTRAL, 0,
                                 reqLen, buf, &reqLen, &propType);
    if (NT_SUCCESS(st) && propType == DEVPROP_TYPE_STRING
        && RandomizeHexRuns(buf, reqLen / sizeof(WCHAR), g_Seeds.PcieSubsysBase))
        IoSetDevicePropertyData(devObj, key, LOCALE_NEUTRAL, 0,
                                DEVPROP_TYPE_STRING, reqLen, buf);

    ExFreePoolWithTag(buf, 'sPuP');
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

    /* --- BusReportedDeviceDesc / PhysicalDeviceObjectName: may expose USB serial --- */
    PatchDevPropString(devObj, &DEVPKEY_Device_BusReportedDeviceDesc_Local);
    PatchDevPropString(devObj, &DEVPKEY_Device_PhysicalDeviceObjectName_Local);

    /* --- DeviceDescription (legacy property): read via IoGetDeviceProperty,
         write via IoSetDevicePropertyData so both APIs are exercised --- */
    bufLen = 0;
    IoGetDeviceProperty(devObj, DevicePropertyDeviceDescription, 0, NULL, &bufLen);
    if (bufLen > 0 && bufLen <= 512) {
        PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'dsuD');
        if (buf) {
            status = IoGetDeviceProperty(devObj, DevicePropertyDeviceDescription,
                                         bufLen, buf, &bufLen);
            if (NT_SUCCESS(status)
                && RandomizeHexRuns(buf, bufLen / sizeof(WCHAR),
                                    g_Seeds.PcieSubsysBase ^ 0xD5C3u))
                IoSetDevicePropertyData(devObj, &DEVPKEY_Device_DeviceDesc_Local,
                                        LOCALE_NEUTRAL, 0,
                                        DEVPROP_TYPE_STRING, bufLen, buf);
            ExFreePoolWithTag(buf, 'dsuD');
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
    NTSTATUS status = IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_DEVINTERFACE_USB_DEVICE_LOCAL,
        g_DriverObject,
        UsbDeviceArrival,
        NULL,
        &g_UsbNotifyHandle);

    CleanUsbSerialCache();  /* purge persisted USB serials from registry cache */
    return status;
}

VOID
CleanupUsbHook(VOID)
{
    if (g_UsbNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_UsbNotifyHandle);
        g_UsbNotifyHandle = NULL;
    }
}
