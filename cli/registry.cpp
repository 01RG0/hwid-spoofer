#include "registry.h"
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <wchar.h>
#include <string>
#include <stdio.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ole32.lib")

static std::wstring MakeGuid() {
    BYTE b[16];
    BCryptGenRandom(nullptr, b, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    // RFC 4122 variant/version bits
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    wchar_t buf[48];
    swprintf_s(buf, L"{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        b[0],b[1],b[2],b[3], b[4],b[5], b[6],b[7],
        b[8],b[9], b[10],b[11],b[12],b[13],b[14],b[15]);
    return buf;
}

static bool SetRegSZ(HKEY root, LPCWSTR path, LPCWSTR name, const std::wstring& val) {
    HKEY hk;
    if (RegOpenKeyExW(root, path, 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(hk, name, 0, REG_SZ,
        (BYTE*)val.c_str(), (DWORD)((val.size()+1)*sizeof(wchar_t)));
    RegCloseKey(hk);
    return r == ERROR_SUCCESS;
}

static bool WipeMountedDevices() {
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\MountedDevices", 0, KEY_SET_VALUE|KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS)
        return false;
    // enumerate and delete all values
    wchar_t name[256];
    DWORD nameSz;
    while (true) {
        nameSz = 256;
        LONG r = RegEnumValueW(hk, 0, name, &nameSz, nullptr, nullptr, nullptr, nullptr);
        if (r != ERROR_SUCCESS) break;
        RegDeleteValueW(hk, name);
    }
    RegCloseKey(hk);
    return true;
}

bool RandomizeRegistryIdentity() {
    bool ok = true;

    // MachineGuid
    std::wstring guid = MakeGuid();
    // strip braces for MachineGuid
    std::wstring machineGuid = guid.substr(1, guid.size()-2);
    ok &= SetRegSZ(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", machineGuid);

    // HwProfileGuid (keeps braces)
    ok &= SetRegSZ(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\IDConfigDB\\Hardware Profiles\\0001",
        L"HwProfileGuid", MakeGuid());

    // MachineId (SQMClient) - keeps braces
    ok &= SetRegSZ(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient", L"MachineId", MakeGuid());

    // ProductId: 5-3-7-5 format (digits)
    BYTE rb[10];
    BCryptGenRandom(nullptr, rb, 10, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    wchar_t pid[32];
    swprintf_s(pid, L"%05u-%03u-%07u-%05u",
        (rb[0]|(rb[1]<<8)) % 100000,
        (rb[2]|(rb[3]<<8)) % 1000,
        (rb[4]|(rb[5]<<8)|(rb[6]<<16)) % 10000000,
        (rb[7]|(rb[8]<<8)) % 100000);
    ok &= SetRegSZ(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductId", pid);

    ok &= WipeMountedDevices();
    return ok;
}
