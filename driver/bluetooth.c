#include "bluetooth.h"
#include "seeds.h"
#include "driver.h"
#include <wdm.h>
#include <wdmguid.h>
#include <initguid.h>

/*
 * Bluetooth adapter MAC + HardwareID patch via PnP notification.
 * Patches DEVPKEY_Bluetooth_DeviceAddress (6-byte MAC, locally-administered bit set).
 * Patches DEVPKEY_Device_HardwareIds: randomises the numeric suffix in BTHENUM\ strings.
 * Seed-stable — same values per boot session.
 */

/*
 * GUID_BTHPORT_DEVICE_INTERFACE — Bluetooth HOST adapter (radio).
 * {0850302A-B344-4fda-9BE9-90576B8D46F0}
 */
DEFINE_GUID(GUID_BTHPORT_DEVICE_INTERFACE_LOCAL,
    0x0850302a, 0xb344, 0x4fda,
    0x9b, 0xe9, 0x90, 0x57, 0x6b, 0x8d, 0x46, 0xf0);

/*
 * DEVPKEY_Bluetooth_DeviceAddress — 6-byte binary property on the BT radio PDO.
 * {A92F26CA-EDA7-4B1D-9DB2-27B68AA5A2EB} pid 1  (from bthddi.h)
 * shortcut: GUID confirmed in WDK samples but not formally published; patch may
 * be a no-op on future stack versions — upgrade when bthddi.h is available.
 */
static const DEVPROPKEY DEVPKEY_Bluetooth_DeviceAddress_Local = {
    { 0xa92f26ca, 0xeda7, 0x4b1d,
      { 0x9d, 0xb2, 0x27, 0xb6, 0x8a, 0xa5, 0xa2, 0xeb } }, 1
};

static PVOID       g_BtNotifyHandle = NULL;
static KSPIN_LOCK  g_BtSpinLock;

static const WCHAR kHex[] = L"0123456789ABCDEF";

/*
 * PatchLastHexRun — walk backwards through a string, find the last run of
 * exactly nDigits uppercase hex chars preceded by '&' or '_', XOR it.
 */
static BOOLEAN
PatchLastHexRun(PWCHAR s, ULONG len, ULONG nDigits, ULONG xorMask)
{
    if (len < nDigits) return FALSE;
    for (LONG j = (LONG)len - (LONG)nDigits; j >= 0; j--) {
        if (j > 0 && s[j - 1] != L'&' && s[j - 1] != L'_')
            continue;
        ULONG val = 0;
        ULONG d;
        for (d = 0; d < nDigits; d++) {
            WCHAR c = s[j + d];
            if      (c >= L'0' && c <= L'9') val = (val << 4) | (ULONG)(c - L'0');
            else if (c >= L'A' && c <= L'F') val = (val << 4) | (ULONG)(c - L'A' + 10);
            else break;
        }
        if (d < nDigits) continue;

        val ^= (xorMask & 0xFFFF);
        for (d = 0; d < nDigits; d++) {
            s[j + nDigits - 1 - d] = kHex[val & 0xF];
            val >>= 4;
        }
        return TRUE;
    }
    return FALSE;
}

static VOID
PatchBtAdapter(PDEVICE_OBJECT devObj)
{
    NTSTATUS status;
    ULONG    bufLen;

    /* --- MAC address: write 6 seed bytes with locally-administered bit set --- */
    UCHAR mac[6];
    /* spinlock guards the g_Seeds read only; IoSetDevicePropertyData requires
     * PASSIVE_LEVEL so it runs after the lock is released */
    KIRQL irql;
    KeAcquireSpinLock(&g_BtSpinLock, &irql);
    RtlCopyMemory(mac, g_Seeds.BluetoothAddr, 6);
    KeReleaseSpinLock(&g_BtSpinLock, irql);
    mac[0] |= 0x02;   /* locally-administered bit */
    mac[0] &= ~0x01;  /* unicast */

    IoSetDevicePropertyData(devObj,
                            &DEVPKEY_Bluetooth_DeviceAddress_Local,
                            LOCALE_NEUTRAL, 0,
                            DEVPROP_TYPE_BINARY,
                            sizeof(mac), mac);

    /* --- HardwareIDs: randomise last &XXXX suffix in BTHENUM\ strings --- */
    bufLen = 0;
    IoGetDeviceProperty(devObj, DevicePropertyHardwareID, 0, NULL, &bufLen);
    if (bufLen == 0 || bufLen > 4096)
        return;

    PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'eHtB');
    if (!buf) return;

    status = IoGetDeviceProperty(devObj, DevicePropertyHardwareID,
                                 bufLen, buf, &bufLen);
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(buf, 'eHtB');
        return;
    }

    BOOLEAN mod = FALSE;
    for (PWCHAR p = buf; *p; p += wcslen(p) + 1) {
        ULONG len = (ULONG)wcslen(p);
        if (PatchLastHexRun(p, len, 4, g_Seeds.PcieSubsysBase ^ 0xB1B1))
            mod = TRUE;
    }

    if (mod)
        IoSetDevicePropertyData(devObj, &DEVPKEY_Device_HardwareIds,
                                LOCALE_NEUTRAL, 0,
                                DEVPROP_TYPE_STRING_LIST,
                                bufLen, buf);

    ExFreePoolWithTag(buf, 'eHtB');
}

static NTSTATUS
BtAdapterArrival(PVOID NotificationStructure, PVOID Context)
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

    PatchBtAdapter(devObj);

    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

NTSTATUS
InitBtHook(VOID)
{
    KeInitializeSpinLock(&g_BtSpinLock);
    return IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&GUID_BTHPORT_DEVICE_INTERFACE_LOCAL,
        g_DriverObject,
        BtAdapterArrival,
        NULL,
        &g_BtNotifyHandle);
}

VOID
CleanupBtHook(VOID)
{
    if (g_BtNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_BtNotifyHandle);
        g_BtNotifyHandle = NULL;
    }
}
