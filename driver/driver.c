#include "driver.h"
#include "gpu.h"
#include "edid.h"

#define DEVICE_NAME     L"\\Device\\HwidSpoofer"
#define SYMLINK_NAME    L"\\DosDevices\\HwidSpoofer"

static UNICODE_STRING g_SymbolicLink = {0};
PDRIVER_OBJECT g_DriverObject = NULL;

DRIVER_UNLOAD SpooferUnload;
DRIVER_DISPATCH SpooferDispatchCreateClose;

_Use_decl_annotations_
NTSTATUS
SpooferDispatchCreateClose(
    PDEVICE_OBJECT DeviceObject,
    PIRP Irp
)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    PAGED_CODE();

    Irp->IoStatus.Status      = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
SpooferUnload(
    PDRIVER_OBJECT DriverObject
)
{
    PAGED_CODE();

    /* tear down hooks in reverse init order */
    CleanupRaidUnitHook();
    CleanupNicHook();
    CleanupMountMgrHook();
    CleanupTpmHook();
    CleanupAudioHook();
    CleanupBtHook();
    CleanupUsbHook();
    CleanupRamHook();
    CleanupEdidHook();
    CleanupGpuHook();
    CleanupCpuidShim();
    CleanupPcieHook();
    CleanupAcpiHook();
    CleanupSmbiosHook();

    IoDeleteSymbolicLink(&g_SymbolicLink);

    if (DriverObject->DeviceObject) {
        IoDeleteDevice(DriverObject->DeviceObject);
    }

    DbgPrint("[HwidSpoofer] SpooferUnload: driver unloaded\n");
}

_Use_decl_annotations_
NTSTATUS
DriverEntry(
    PDRIVER_OBJECT  DriverObject,
    PUNICODE_STRING RegistryPath
)
{
    NTSTATUS       status;
    UNICODE_STRING deviceName;
    PDEVICE_OBJECT deviceObject = NULL;

    UNREFERENCED_PARAMETER(RegistryPath);
    PAGED_CODE();

    g_DriverObject = DriverObject;

    RtlInitUnicodeString(&deviceName, DEVICE_NAME);
    RtlInitUnicodeString(&g_SymbolicLink, SYMLINK_NAME);

    status = IoCreateDevice(
        DriverObject,
        sizeof(DEVICE_EXTENSION),
        &deviceName,
        FILE_DEVICE_UNKNOWN,
        FILE_DEVICE_SECURE_OPEN,
        FALSE,
        &deviceObject
    );

    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] DriverEntry: IoCreateDevice failed 0x%08X\n", status);
        return status;
    }

    status = IoCreateSymbolicLink(&g_SymbolicLink, &deviceName);
    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] DriverEntry: IoCreateSymbolicLink failed 0x%08X\n", status);
        IoDeleteDevice(deviceObject);
        return status;
    }

    DriverObject->MajorFunction[IRP_MJ_CREATE] =
    DriverObject->MajorFunction[IRP_MJ_CLOSE]  = SpooferDispatchCreateClose;
    DriverObject->DriverUnload                  = SpooferUnload;

    /* filter modules attach their own devices; hand them our driver object */
    GpuSetDriverObject(DriverObject);
    EdidSetDriverObject(DriverObject);

    /* load seeds first; hooks read g_Seeds */
    status = InitSeeds();
    if (!NT_SUCCESS(status)) {
        /* InitSeeds is designed non-fatal, but guard anyway */
        DbgPrint("[HwidSpoofer] DriverEntry: InitSeeds failed 0x%08X\n", status);
        goto Cleanup;
    }

#define INIT_HOOK(fn)                                               \
    status = fn();                                                  \
    if (!NT_SUCCESS(status)) {                                      \
        DbgPrint("[HwidSpoofer] DriverEntry: " #fn " failed 0x%08X\n", status); \
        goto Cleanup;                                               \
    }

    INIT_HOOK(InitSmbiosHook);
    INIT_HOOK(InitAcpiHook);
    INIT_HOOK(InitPcieHook);
    INIT_HOOK(InitCpuidShim);
    INIT_HOOK(InitGpuHook);
    INIT_HOOK(InitEdidHook);
    INIT_HOOK(InitRamHook);
    INIT_HOOK(InitUsbHook);
    INIT_HOOK(InitBtHook);
    INIT_HOOK(InitAudioHook);
    INIT_HOOK(InitTpmHook);
    INIT_HOOK(InitMountMgrHook);
    INIT_HOOK(InitNicHook);
    INIT_HOOK(InitRaidUnitHook);

#undef INIT_HOOK

    DbgPrint("[HwidSpoofer] DriverEntry: all hooks installed\n");
    return STATUS_SUCCESS;

Cleanup:
    /* all Cleanup* are safe when their module never initialized */
    CleanupRaidUnitHook();
    CleanupNicHook();
    CleanupMountMgrHook();
    CleanupTpmHook();
    CleanupAudioHook();
    CleanupBtHook();
    CleanupUsbHook();
    CleanupRamHook();
    CleanupEdidHook();
    CleanupGpuHook();
    CleanupCpuidShim();
    CleanupPcieHook();
    CleanupAcpiHook();
    CleanupSmbiosHook();

    IoDeleteSymbolicLink(&g_SymbolicLink);
    IoDeleteDevice(deviceObject);
    return status;
}
