#include "pcie.h"
#include "seeds.h"
#include "driver.h"   /* g_DriverObject */
#include <wdmguid.h>
#include <devpkey.h>

/* PCI bus GUID for IoRegisterPlugPlayNotification */
static const GUID GUID_PCI_BUS_INTERFACE = {
    0xc8b0e28c, 0x9986, 0x11d2,
    { 0xaa, 0x0d, 0x00, 0xe0, 0x98, 0x03, 0x2b, 0x8c }
};

static PVOID g_PnpNotifyHandle = NULL;

/*
 * ParseAndPatchHwId — scan one HardwareID string for SUBSYS_ and XOR-mask it.
 * Returns TRUE if the string was modified.
 */
static BOOLEAN
ParseAndPatchHwId(PWCHAR hwId, ULONG lenChars)
{
    /* Locate "SUBSYS_" (case-sensitive; PnP always uppercases these) */
    static const WCHAR kSubsys[] = L"SUBSYS_";
    const ULONG kPrefixLen = (ULONG)(ARRAYSIZE(kSubsys) - 1); /* exclude NUL */
    const ULONG kFieldChars = 8; /* YYYYYYYY — 8 hex digits */

    for (ULONG i = 0; i + kPrefixLen + kFieldChars <= lenChars; i++) {
        if (RtlCompareMemory(&hwId[i], kSubsys,
                             kPrefixLen * sizeof(WCHAR)) == kPrefixLen * sizeof(WCHAR)) {
            PWCHAR field = &hwId[i + kPrefixLen];

            /* Parse the existing 8-hex-digit value */
            ULONG val = 0;
            for (ULONG d = 0; d < kFieldChars; d++) {
                WCHAR c = field[d];
                ULONG nibble;
                if (c >= L'0' && c <= L'9')      nibble = c - L'0';
                else if (c >= L'A' && c <= L'F') nibble = c - L'A' + 10;
                else if (c >= L'a' && c <= L'f') nibble = c - L'a' + 10;
                else return FALSE; /* malformed */
                val = (val << 4) | nibble;
            }

            val ^= g_Seeds.PcieSubsysBase;

            /* Write back as 8 uppercase hex digits */
            static const WCHAR kHex[] = L"0123456789ABCDEF";
            for (ULONG d = 0; d < kFieldChars; d++) {
                field[kFieldChars - 1 - d] = kHex[val & 0xF];
                val >>= 4;
            }
            return TRUE;
        }
    }
    return FALSE;
}

static NTSTATUS
PciPdoArrivalCallback(PVOID NotificationStructure, PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);

    PDEVICE_INTERFACE_CHANGE_NOTIFICATION notif =
        (PDEVICE_INTERFACE_CHANGE_NOTIFICATION)NotificationStructure;

    /* Only care about arrivals */
    if (!IsEqualGUID(&notif->Event, &GUID_DEVICE_INTERFACE_ARRIVAL))
        return STATUS_SUCCESS;

    /* Get the PDO from the symbolic link */
    PFILE_OBJECT fileObj = NULL;
    PDEVICE_OBJECT devObj = NULL;
    NTSTATUS status = IoGetDeviceObjectPointer(
        notif->SymbolicLinkName,
        FILE_READ_DATA,
        &fileObj,
        &devObj);
    if (!NT_SUCCESS(status))
        return STATUS_SUCCESS;

    /* Read HardwareIds property */
    ULONG bufLen = 0;
    IoGetDeviceProperty(devObj,
                        DevicePropertyHardwareID,
                        0, NULL, &bufLen);

    if (bufLen == 0 || bufLen > 4096)
        goto out;

    PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'eciP');
    if (!buf)
        goto out;

    status = IoGetDeviceProperty(devObj,
                                 DevicePropertyHardwareID,
                                 bufLen, buf, &bufLen);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(buf, 'eciP');
        goto out;
    }

    /* Walk the multi-string (double-NUL terminated) and patch each entry */
    BOOLEAN modified = FALSE;
    PWCHAR p = buf;
    while (*p) {
        ULONG len = (ULONG)wcslen(p);
        if (ParseAndPatchHwId(p, len))
            modified = TRUE;
        p += len + 1;
    }

    if (modified) {
        /* Write patched multi-string back */
        DEVPROPTYPE propType = DEVPROP_TYPE_STRING_LIST;
        IoSetDevicePropertyData(devObj,
                                &DEVPKEY_Device_HardwareIds,
                                LOCALE_NEUTRAL,
                                0,
                                propType,
                                bufLen,
                                buf);
    }

    ExFreePoolWithTag(buf, 'eciP');

out:
    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

NTSTATUS
InitPcieHook(VOID)
{
    return IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_PCI_BUS_INTERFACE,
        g_DriverObject,
        PciPdoArrivalCallback,
        NULL,
        &g_PnpNotifyHandle);
}

VOID
CleanupPcieHook(VOID)
{
    if (g_PnpNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_PnpNotifyHandle);
        g_PnpNotifyHandle = NULL;
    }
}
