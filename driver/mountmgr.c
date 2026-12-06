#include "mountmgr.h"
#include <wdm.h>

/* ObReferenceObjectByName is an undocumented NTOSKRNL export */
extern POBJECT_TYPE *IoDriverObjectType;

NTSYSAPI NTSTATUS NTAPI ObReferenceObjectByName(
    PUNICODE_STRING ObjectName,
    ULONG           Attributes,
    PACCESS_STATE   AccessState,
    ACCESS_MASK     DesiredAccess,
    POBJECT_TYPE    ObjectType,
    KPROCESSOR_MODE AccessMode,
    PVOID           ParseContext,
    PVOID          *Object
);

/* Define IOCTLs inline — avoids pulling in WDK mountmgr.h and its deps */
#ifndef IOCTL_MOUNTDEV_QUERY_UNIQUE_ID
#define IOCTL_MOUNTDEV_QUERY_UNIQUE_ID  CTL_CODE(0x0000004d, 1, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif
#ifndef IOCTL_MOUNTMGR_QUERY_POINTS
#define IOCTL_MOUNTMGR_QUERY_POINTS     CTL_CODE(0x0000006d, 2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif

/* Minimal struct definitions — avoids WDK mountmgr.h include chain */
typedef struct _MOUNTDEV_UNIQUE_ID {
    USHORT UniqueIdLength;
    UCHAR  UniqueId[1];
} MOUNTDEV_UNIQUE_ID, *PMOUNTDEV_UNIQUE_ID;

typedef struct _MOUNTMGR_MOUNT_POINT {
    ULONG  SymbolicLinkNameOffset;
    USHORT SymbolicLinkNameLength;
    USHORT Reserved1;
    ULONG  UniqueIdOffset;
    USHORT UniqueIdLength;
    USHORT Reserved2;
    ULONG  DeviceNameOffset;
    USHORT DeviceNameLength;
    USHORT Reserved3;
} MOUNTMGR_MOUNT_POINT, *PMOUNTMGR_MOUNT_POINT;

typedef struct _MOUNTMGR_MOUNT_POINTS {
    ULONG                Size;
    ULONG                NumberOfMountPoints;
    MOUNTMGR_MOUNT_POINT MountPoints[1];
} MOUNTMGR_MOUNT_POINTS, *PMOUNTMGR_MOUNT_POINTS;

static PDRIVER_DISPATCH g_OriginalMountMgrControl = NULL;

static NTSTATUS
MountMgrCompletionRoutine(PDEVICE_OBJECT DeviceObject, PIRP Irp, PVOID Context)
{
    ULONG ioctl = (ULONG)(ULONG_PTR)Context;

    UNREFERENCED_PARAMETER(DeviceObject);

    if (NT_SUCCESS(Irp->IoStatus.Status)) {
        if (ioctl == IOCTL_MOUNTDEV_QUERY_UNIQUE_ID) {
            PMOUNTDEV_UNIQUE_ID uid =
                (PMOUNTDEV_UNIQUE_ID)Irp->AssociatedIrp.SystemBuffer;
            if (MmIsAddressValid(uid)) {
                RtlZeroMemory(uid->UniqueId, uid->UniqueIdLength);
                uid->UniqueIdLength = 0;
            }
        } else if (ioctl == IOCTL_MOUNTMGR_QUERY_POINTS) {
            PMOUNTMGR_MOUNT_POINTS pts =
                (PMOUNTMGR_MOUNT_POINTS)Irp->AssociatedIrp.SystemBuffer;
            ULONG outLen = (ULONG)Irp->IoStatus.Information;
            /* validate buffer covers the header + all entries before iterating */
            if (MmIsAddressValid(pts) &&
                outLen >= FIELD_OFFSET(MOUNTMGR_MOUNT_POINTS, MountPoints) &&
                pts->NumberOfMountPoints > 0 &&
                outLen >= FIELD_OFFSET(MOUNTMGR_MOUNT_POINTS, MountPoints) +
                          pts->NumberOfMountPoints * sizeof(MOUNTMGR_MOUNT_POINT)) {
                for (ULONG i = 0; i < pts->NumberOfMountPoints; i++) {
                    pts->MountPoints[i].UniqueIdOffset = 0;
                    pts->MountPoints[i].UniqueIdLength = 0;
                }
            }
        }
    }

    if (Irp->PendingReturned)
        IoMarkIrpPending(Irp);
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS
MountMgrControlHook(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG ioctl = stack->Parameters.DeviceIoControl.IoControlCode;

    if (ioctl == IOCTL_MOUNTDEV_QUERY_UNIQUE_ID ||
        ioctl == IOCTL_MOUNTMGR_QUERY_POINTS) {
        IoSetCompletionRoutine(Irp, MountMgrCompletionRoutine,
                               (PVOID)(ULONG_PTR)ioctl,
                               TRUE, TRUE, TRUE);
    }

    return g_OriginalMountMgrControl(DeviceObject, Irp);
}

static NTSTATUS
GetMountMgrDriver(PDRIVER_OBJECT *OutDriver)
{
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"\\Driver\\mountmgr");
    return ObReferenceObjectByName(&name, OBJ_CASE_INSENSITIVE, NULL, 0,
                                   *IoDriverObjectType, KernelMode, NULL,
                                   (PVOID *)OutDriver);
}

NTSTATUS
InitMountMgrHook(VOID)
{
    PDRIVER_OBJECT mountmgrDriver = NULL;
    NTSTATUS status = GetMountMgrDriver(&mountmgrDriver);
    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] InitMountMgrHook: ObReferenceObjectByName failed 0x%08X\n",
                 status);
        return status;
    }

    g_OriginalMountMgrControl =
        mountmgrDriver->MajorFunction[IRP_MJ_DEVICE_CONTROL];
    mountmgrDriver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = MountMgrControlHook;
    ObDereferenceObject(mountmgrDriver);

    DbgPrint("[HwidSpoofer] InitMountMgrHook: mountmgr DeviceControl hooked\n");
    return STATUS_SUCCESS;
}

VOID
CleanupMountMgrHook(VOID)
{
    if (!g_OriginalMountMgrControl)
        return;

    PDRIVER_OBJECT mountmgrDriver = NULL;
    NTSTATUS status = GetMountMgrDriver(&mountmgrDriver);
    if (NT_SUCCESS(status)) {
        mountmgrDriver->MajorFunction[IRP_MJ_DEVICE_CONTROL] =
            g_OriginalMountMgrControl;
        ObDereferenceObject(mountmgrDriver);
    } else {
        DbgPrint("[HwidSpoofer] CleanupMountMgrHook: ObReferenceObjectByName failed 0x%08X\n",
                 status);
    }

    g_OriginalMountMgrControl = NULL;
}
