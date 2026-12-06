#include "seeds.h"
#include <ntstrsafe.h>

SPOOFER_SEEDS g_Seeds = {0};

static NTSTATUS
ReadRegSz(
    _In_ HANDLE KeyHandle,
    _In_ PCWSTR ValueName,
    _Out_writes_bytes_to_(BufferSize, *ResultSize) PWCHAR Buffer,
    _In_ ULONG BufferSize,
    _Out_ PULONG ResultSize
)
{
    UNICODE_STRING valueName;
    UCHAR          keyInfo[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(g_Seeds.BoardSerial)];
    PKEY_VALUE_PARTIAL_INFORMATION kvi = (PKEY_VALUE_PARTIAL_INFORMATION)keyInfo;
    ULONG          actualSize;
    NTSTATUS       status;

    RtlInitUnicodeString(&valueName, ValueName);

    status = ZwQueryValueKey(
        KeyHandle,
        &valueName,
        KeyValuePartialInformation,
        kvi,
        sizeof(keyInfo),
        &actualSize
    );

    if (!NT_SUCCESS(status)) {
        *ResultSize = 0;
        return status;
    }

    if (kvi->Type != REG_SZ) {
        return STATUS_OBJECT_TYPE_MISMATCH;
    }

    actualSize = kvi->DataLength;
    if (actualSize > BufferSize) {
        actualSize = BufferSize;
    }

    RtlCopyMemory(Buffer, kvi->Data, actualSize);
    *ResultSize = actualSize;
    return STATUS_SUCCESS;
}

static NTSTATUS
ReadRegBinary(
    _In_ HANDLE KeyHandle,
    _In_ PCWSTR ValueName,
    _Out_writes_bytes_(BufferSize) PVOID Buffer,
    _In_ ULONG BufferSize
)
{
    UNICODE_STRING valueName;
    UCHAR          keyInfo[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512];
    PKEY_VALUE_PARTIAL_INFORMATION kvi = (PKEY_VALUE_PARTIAL_INFORMATION)keyInfo;
    ULONG          actualSize;
    NTSTATUS       status;

    RtlInitUnicodeString(&valueName, ValueName);

    status = ZwQueryValueKey(
        KeyHandle,
        &valueName,
        KeyValuePartialInformation,
        kvi,
        sizeof(keyInfo),
        &actualSize
    );

    if (!NT_SUCCESS(status)) {
        RtlZeroMemory(Buffer, BufferSize);
        return status;
    }

    if (kvi->Type != REG_BINARY) {
        RtlZeroMemory(Buffer, BufferSize);
        return STATUS_OBJECT_TYPE_MISMATCH;
    }

    actualSize = kvi->DataLength;
    if (actualSize > BufferSize) {
        actualSize = BufferSize;
    }

    RtlCopyMemory(Buffer, kvi->Data, actualSize);
    return STATUS_SUCCESS;
}

static NTSTATUS
ReadRegDword(
    _In_ HANDLE KeyHandle,
    _In_ PCWSTR ValueName,
    _Out_ PULONG Value
)
{
    UNICODE_STRING valueName;
    UCHAR          keyInfo[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION kvi = (PKEY_VALUE_PARTIAL_INFORMATION)keyInfo;
    ULONG          actualSize;
    NTSTATUS       status;

    RtlInitUnicodeString(&valueName, ValueName);

    status = ZwQueryValueKey(
        KeyHandle,
        &valueName,
        KeyValuePartialInformation,
        kvi,
        sizeof(keyInfo),
        &actualSize
    );

    if (!NT_SUCCESS(status)) {
        *Value = 0;
        return status;
    }

    if (kvi->Type != REG_DWORD || kvi->DataLength < sizeof(ULONG)) {
        *Value = 0;
        return STATUS_OBJECT_TYPE_MISMATCH;
    }

    *Value = *(PULONG)kvi->Data;
    return STATUS_SUCCESS;
}

NTSTATUS
InitSeeds(VOID)
{
    NTSTATUS          status;
    UNICODE_STRING    keyName;
    OBJECT_ATTRIBUTES oa;
    HANDLE            keyHandle = NULL;
    ULONG             dummy;

    RtlInitUnicodeString(&keyName,
        L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\HwidSpoofer\\Seeds");

    InitializeObjectAttributes(
        &oa,
        &keyName,
        OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE,
        NULL,
        NULL
    );

    status = ZwOpenKey(&keyHandle, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) {
        DbgPrint("[HwidSpoofer] InitSeeds: no seed registry key, using defaults (status 0x%08X)\n", status);
        return STATUS_SUCCESS; /* non-fatal */
    }

    /* BoardSerial */
    ReadRegSz(keyHandle, L"BoardSerial",
        g_Seeds.BoardSerial, sizeof(g_Seeds.BoardSerial), &dummy);

    /* BiosSerial */
    ReadRegSz(keyHandle, L"BiosSerial",
        g_Seeds.BiosSerial, sizeof(g_Seeds.BiosSerial), &dummy);

    /* ChassisSerial */
    ReadRegSz(keyHandle, L"ChassisSerial",
        g_Seeds.ChassisSerial, sizeof(g_Seeds.ChassisSerial), &dummy);

    /* SystemUUID */
    ReadRegSz(keyHandle, L"SystemUUID",
        g_Seeds.SystemUUID, sizeof(g_Seeds.SystemUUID), &dummy);

    /* GpuUUID */
    ReadRegSz(keyHandle, L"GpuUUID",
        g_Seeds.GpuUUID, sizeof(g_Seeds.GpuUUID), &dummy);

    /* EdidSerial */
    ReadRegBinary(keyHandle, L"EdidSerial", g_Seeds.EdidSerial, sizeof(g_Seeds.EdidSerial));

    /* TpmEkBlob */
    ReadRegBinary(keyHandle, L"TpmEkBlob", g_Seeds.TpmEkBlob, sizeof(g_Seeds.TpmEkBlob));

    /* CpuStepping */
    ReadRegDword(keyHandle, L"CpuStepping", &g_Seeds.CpuStepping);

    /* PcieSubsysBase */
    ReadRegDword(keyHandle, L"PcieSubsysBase", &g_Seeds.PcieSubsysBase);

    /* BluetoothAddr */
    ReadRegBinary(keyHandle, L"BluetoothAddr",
        g_Seeds.BluetoothAddr, sizeof(g_Seeds.BluetoothAddr));

    ZwClose(keyHandle);

    DbgPrint("[HwidSpoofer] InitSeeds: seeds loaded successfully\n");
    return STATUS_SUCCESS;
}
