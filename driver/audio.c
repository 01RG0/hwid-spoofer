#include "audio.h"
#include "seeds.h"
#include "driver.h"
#include <wdm.h>
#include <wdmguid.h>
#include <initguid.h>

/*
 * Audio device instance path patch via PnP notification.
 * Randomises the trailing component (after the last '\') of DEVPKEY_Device_InstanceId.
 * The unique GUID/instance suffix is XOR-masked using PcieSubsysBase.
 * Class and device nodes before the last '\' are left intact so audio drivers bind.
 */

/*
 * KSCATEGORY_AUDIO = {6994AD04-93EF-11D0-A3CC-00A0C9223196}
 */
DEFINE_GUID(KSCATEGORY_AUDIO_LOCAL,
    0x6994ad04, 0x93ef, 0x11d0,
    0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96);

static PVOID g_AudioNotifyHandle = NULL;

static const WCHAR kHex[] = L"0123456789ABCDEF";

/*
 * XorHexRuns — walk a string and XOR every contiguous run of hex chars with
 * successive 4-bit nibbles derived from seed.  Leaves non-hex chars in place.
 * This randomises every hex token in the suffix while preserving separators.
 */
static VOID
XorHexRuns(PWCHAR s, ULONG len, ULONG seed)
{
    ULONG rot = seed;
    for (ULONG i = 0; i < len; i++) {
        WCHAR c = s[i];
        ULONG n;
        if      (c >= L'0' && c <= L'9') n = c - L'0';
        else if (c >= L'A' && c <= L'F') n = c - L'A' + 10;
        else if (c >= L'a' && c <= L'f') n = c - L'a' + 10;
        else { rot = (rot >> 1) | (rot << 31); continue; }

        n ^= (rot & 0xF);
        rot = (rot >> 4) | (rot << 28);
        s[i] = kHex[n & 0xF];
    }
}

static VOID
PatchAudioInstanceId(PDEVICE_OBJECT devObj)
{
    /* Read DEVPKEY_Device_InstanceId as a string */
    ULONG    bufLen = 0;
    DEVPROPTYPE propType;
    NTSTATUS status;

    /* Probe size */
    status = IoGetDevicePropertyData(devObj,
                                     &DEVPKEY_Device_InstanceId,
                                     LOCALE_NEUTRAL, 0,
                                     0, NULL, &bufLen, &propType);
    /* STATUS_BUFFER_TOO_SMALL is expected on probe */
    if (bufLen == 0 || bufLen > 1024)
        return;

    PWCHAR buf = (PWCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, bufLen, 'uAdI');
    if (!buf) return;

    status = IoGetDevicePropertyData(devObj,
                                     &DEVPKEY_Device_InstanceId,
                                     LOCALE_NEUTRAL, 0,
                                     bufLen, buf, &bufLen, &propType);
    if (!NT_SUCCESS(status) || propType != DEVPROP_TYPE_STRING) {
        ExFreePoolWithTag(buf, 'uAdI');
        return;
    }

    /* Find last '\' — randomise everything after it */
    ULONG len = (ULONG)(bufLen / sizeof(WCHAR));
    LONG  sep = -1;
    for (LONG i = (LONG)len - 1; i >= 0; i--) {
        if (buf[i] == L'\\') { sep = i; break; }
    }

    if (sep < 0 || sep + 1 >= (LONG)len) {
        ExFreePoolWithTag(buf, 'uAdI');
        return;
    }

    PWCHAR suffix    = buf + sep + 1;
    ULONG  suffixLen = len - (ULONG)sep - 1;

    XorHexRuns(suffix, suffixLen,
               g_Seeds.PcieSubsysBase ^ (ULONG)g_Seeds.EdidSerial[0]);

    IoSetDevicePropertyData(devObj,
                            &DEVPKEY_Device_InstanceId,
                            LOCALE_NEUTRAL, 0,
                            DEVPROP_TYPE_STRING,
                            bufLen, buf);

    ExFreePoolWithTag(buf, 'uAdI');
}

static NTSTATUS
AudioDeviceArrival(PVOID NotificationStructure, PVOID Context)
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

    PatchAudioInstanceId(devObj);

    ObDereferenceObject(fileObj);
    return STATUS_SUCCESS;
}

NTSTATUS
InitAudioHook(VOID)
{
    return IoRegisterPlugPlayNotification(
        EventCategoryDeviceInterfaceChange,
        PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES,
        (PVOID)&KSCATEGORY_AUDIO_LOCAL,
        WdmLibGetDriverObject(),
        AudioDeviceArrival,
        NULL,
        &g_AudioNotifyHandle);
}

VOID
CleanupAudioHook(VOID)
{
    if (g_AudioNotifyHandle) {
        IoUnregisterPlugPlayNotificationEx(g_AudioNotifyHandle);
        g_AudioNotifyHandle = NULL;
    }
}
