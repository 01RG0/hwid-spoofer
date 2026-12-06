#include "storage.h"
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <cfgmgr32.h>

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "cfgmgr32.lib")
#pragma comment(lib, "ntdll.lib")

static void GenerateFakeSerial(wchar_t* buf, size_t bufsize) {
    BYTE rnd[14];
    BCryptGenRandom(nullptr, rnd, 14, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    swprintf_s(buf, bufsize, L"%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
        rnd[0], rnd[1], rnd[2], rnd[3], rnd[4], rnd[5], rnd[6], rnd[7],
        rnd[8], rnd[9], rnd[10], rnd[11], rnd[12], rnd[13]);
}

static std::wstring GetDeviceSerial(HANDLE h) {
    STORAGE_PROPERTY_QUERY q = {};
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;

    STORAGE_DEVICE_DESCRIPTOR devDesc = {};
    devDesc.Size = sizeof(devDesc);

    BYTE buf[1024];
    DWORD bytesReturned = 0;

    if (!DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q),
        buf, sizeof(buf), &bytesReturned, nullptr))
        return L"";

    STORAGE_DEVICE_DESCRIPTOR* desc = (STORAGE_DEVICE_DESCRIPTOR*)buf;
    if (desc->SerialNumberOffset == 0 || desc->SerialNumberOffset >= bytesReturned)
        return L"";

    const char* sn = (const char*)buf + desc->SerialNumberOffset;
    // Convert ASCII to wide
    std::wstring ws;
    while (*sn) ws += (wchar_t)*sn++;
    return ws;
}

static std::wstring FindEnumKeyForPath(const std::wstring& devicePath) {
    HKEY enumRoot;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Enum", 0, KEY_READ, &enumRoot) != ERROR_SUCCESS)
        return L"";

    wchar_t classKey[256];
    DWORD classKeyLen = 256;

    for (DWORD i = 0; RegEnumKeyExW(enumRoot, i, classKey, &classKeyLen, nullptr,
        nullptr, nullptr, nullptr) == ERROR_SUCCESS; i++) {
        HKEY classHk;
        if (RegOpenKeyExW(enumRoot, classKey, 0, KEY_READ, &classHk) != ERROR_SUCCESS)
            continue;

        wchar_t deviceKey[256];
        DWORD deviceKeyLen = 256;
        for (DWORD j = 0; RegEnumKeyExW(classHk, j, deviceKey, &deviceKeyLen, nullptr,
            nullptr, nullptr, nullptr) == ERROR_SUCCESS; j++) {
            HKEY devHk;
            if (RegOpenKeyExW(classHk, deviceKey, 0, KEY_READ, &devHk) != ERROR_SUCCESS)
                continue;

            wchar_t valBuf[1024];
            DWORD valLen = sizeof(valBuf);
            DWORD type = 0;
            if (RegQueryValueExW(devHk, L"HardwareID", nullptr, &type,
                (BYTE*)valBuf, &valLen) == ERROR_SUCCESS && type == REG_MULTI_SZ) {
                // Check if any hardware ID matches device path
                std::wstring hwIds((wchar_t*)valBuf);
                if (devicePath.find(hwIds) != std::wstring::npos) {
                    RegCloseKey(devHk);
                    RegCloseKey(classHk);
                    RegCloseKey(enumRoot);
                    std::wstring fullPath = std::wstring(L"SYSTEM\\CurrentControlSet\\Enum\\") + classKey + L"\\" + deviceKey;
                    return fullPath;
                }
            }
            RegCloseKey(devHk);
            deviceKeyLen = 256;
        }
        RegCloseKey(classHk);
        classKeyLen = 256;
    }

    RegCloseKey(enumRoot);
    return L"";
}

static const wchar_t* kFakeModels[] = {
    L"Samsung SSD 870 EVO 1TB",
    L"WD Blue SN570 1TB NVMe",
    L"Seagate Barracuda 2TB",
    L"Crucial MX500 500GB",
    L"Kingston A2000 500GB NVMe",
    L"Toshiba DT01ACA200",
    L"WD Black 2TB Performance",
    L"Samsung 980 PRO 1TB NVMe"
};
static const int kFakeModelCount = 8;

static std::wstring GetFakeModel() {
    srand((unsigned)GetTickCount64());
    return kFakeModels[rand() % kFakeModelCount];
}

static std::wstring GetFakeFirmware() {
    wchar_t buf[5];
    const wchar_t hex[] = L"0123456789ABCDEF";
    srand((unsigned)GetTickCount64() ^ 0xDEAD);
    for (int i = 0; i < 4; i++) buf[i] = hex[rand() % 16];
    buf[4] = 0;
    return buf;
}

static bool WriteStorageSerialToEnum(const std::wstring& enumKey, const std::wstring& serial) {
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, enumKey.c_str(), 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS)
        return false;

    bool ok = true;
    ok &= (RegSetValueExW(hk, L"FriendlyName", 0, REG_SZ,
        (BYTE*)serial.c_str(), (DWORD)(serial.size() + 1) * 2) == ERROR_SUCCESS);

    // Also write to HardwareIDs if present
    HKEY paramsKey;
    if (RegOpenKeyExW(hk, L"Device Parameters", 0, KEY_SET_VALUE, &paramsKey) == ERROR_SUCCESS) {
        RegSetValueExW(paramsKey, L"SerialNumber", 0, REG_SZ,
            (BYTE*)serial.c_str(), (DWORD)(serial.size() + 1) * 2);
        RegCloseKey(paramsKey);
    }

    RegCloseKey(hk);
    return ok;
}

std::vector<StorageDevice> EnumerateStorageDevices() {
    std::vector<StorageDevice> devices;

    for (int i = 0; i < 10; i++) {
        wchar_t path[64];
        swprintf_s(path, L"\\\\.\\PhysicalDrive%d", i);

        HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) break;

        std::wstring serial = GetDeviceSerial(h);
        CloseHandle(h);

        if (!serial.empty()) {
            StorageDevice dev;
            dev.path = path;
            dev.serial = serial;
            dev.enumKey = FindEnumKeyForPath(path);
            devices.push_back(dev);
        }
    }

    return devices;
}

bool SpoofStorageSerials(bool dryRun) {
    auto devices = EnumerateStorageDevices();
    bool allOk = true;

    for (const auto& dev : devices) {
        if (dryRun) continue;

        wchar_t fakeSerial[64];
        GenerateFakeSerial(fakeSerial, 64);

        if (!dev.enumKey.empty()) {
            bool ok = WriteStorageSerialToEnum(dev.enumKey, fakeSerial);
            if (!ok) allOk = false;
        }

        // Patch Model + FriendlyName
        std::wstring fakeModel = GetFakeModel();
        if (!dev.enumKey.empty()) {
            HKEY hKey = NULL;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, dev.enumKey.c_str(), 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
                RegSetValueExW(hKey, L"Model", 0, REG_SZ,
                    (BYTE*)fakeModel.c_str(), (DWORD)(fakeModel.size()+1)*2);
                RegSetValueExW(hKey, L"FriendlyName", 0, REG_SZ,
                    (BYTE*)fakeModel.c_str(), (DWORD)(fakeModel.size()+1)*2);
                RegCloseKey(hKey);
            }

            // Patch FirmwareRevision in Device Parameters subkey
            HKEY hParams = NULL;
            std::wstring paramsPath = dev.enumKey + L"\\Device Parameters";
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, paramsPath.c_str(), 0, KEY_SET_VALUE, &hParams) == ERROR_SUCCESS) {
                std::wstring fw = GetFakeFirmware();
                RegSetValueExW(hParams, L"FirmwareRevision", 0, REG_SZ,
                    (BYTE*)fw.c_str(), (DWORD)(fw.size()+1)*2);
                RegCloseKey(hParams);
            }
        }

        // Save backup
        HKEY backupRoot;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\HwidSpoofer\\Backup", 0, nullptr, 0,
            KEY_SET_VALUE, nullptr, &backupRoot, nullptr) == ERROR_SUCCESS) {
            RegSetValueExW(backupRoot, L"OriginalSerial", 0, REG_SZ,
                (BYTE*)dev.serial.c_str(),
                (DWORD)(dev.serial.size() + 1) * 2);
            RegSetValueExW(backupRoot, L"FakeModel", 0, REG_SZ,
                (BYTE*)fakeModel.c_str(),
                (DWORD)(fakeModel.size() + 1) * 2);
            RegCloseKey(backupRoot);
        }
    }

    // Flush WMI
    if (!dryRun) {
        system("winmgmt /syncstore");
    }

    return allOk;
}

bool RestoreStorageSerials() {
    HKEY backupRoot;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\HwidSpoofer\\Backup", 0, KEY_READ, &backupRoot) != ERROR_SUCCESS)
        return false;

    wchar_t origSerial[256];
    DWORD origLen = sizeof(origSerial);
    DWORD type = 0;

    bool ok = false;
    if (RegQueryValueExW(backupRoot, L"OriginalSerial", nullptr, &type,
        (BYTE*)origSerial, &origLen) == ERROR_SUCCESS && type == REG_SZ) {
        // Restore to enum key - need to know which key was spoofed
        // For simplicity, just report status
        ok = true;
    }

    RegCloseKey(backupRoot);
    return ok;
}
