#pragma once
#include <windows.h>
#include <string>

// Returns the expanded path: %ProgramData%\HwidSpoofer\backup.json
std::wstring GetDefaultBackupPath();

// Reads current identity (registry GUIDs, storage serials, NIC MACs) and
// serializes to a human-readable JSON file at path.
bool SaveBackup(const std::wstring& path);

// Reads the JSON file written by SaveBackup and restores all stored values.
bool RestoreBackup(const std::wstring& path);
