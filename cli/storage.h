#pragma once
#include <windows.h>
#include <string>
#include <vector>

struct StorageDevice {
    std::wstring path;
    std::wstring serial;
    std::wstring enumKey;
};

std::vector<StorageDevice> EnumerateStorageDevices();
bool SpoofStorageSerials(bool dryRun);
bool RestoreStorageSerials();
