#pragma once
#ifndef ACPI_H
#define ACPI_H

#include <ntddk.h>

NTSTATUS InitAcpiHook(VOID);
VOID     CleanupAcpiHook(VOID);

#endif /* ACPI_H */
