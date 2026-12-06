#include "session.h"
#include <windows.h>
#include <stdio.h>

static const wchar_t kRegKey[] = L"SOFTWARE\\HwidSpoofer";

static HKEY OpenOrCreateKey(REGSAM access) {
    HKEY hk = nullptr;
    RegCreateKeyExW(HKEY_LOCAL_MACHINE, kRegKey, 0, nullptr,
        REG_OPTION_NON_VOLATILE, access, nullptr, &hk, nullptr);
    return hk;
}

bool WriteSessionState(bool active) {
    HKEY hk = OpenOrCreateKey(KEY_SET_VALUE);
    if (!hk) return false;

    DWORD val = active ? 1 : 0;
    bool ok = RegSetValueExW(hk, L"SessionActive", 0, REG_DWORD,
        (BYTE*)&val, sizeof(val)) == ERROR_SUCCESS;

    if (active) {
        // Record start time as REG_QWORD FILETIME
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        ULONGLONG qt = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        RegSetValueExW(hk, L"SessionStart", 0, REG_QWORD,
            (BYTE*)&qt, sizeof(qt));
    }

    RegCloseKey(hk);
    return ok;
}

bool ReadSessionState() {
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegKey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS)
        return false;
    DWORD val = 0, len = sizeof(val);
    RegQueryValueExW(hk, L"SessionActive", nullptr, nullptr, (BYTE*)&val, &len);
    RegCloseKey(hk);
    return val != 0;
}

FILETIME GetSessionStart() {
    FILETIME ft = {};
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegKey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS)
        return ft;
    ULONGLONG qt = 0;
    DWORD len = sizeof(qt);
    if (RegQueryValueExW(hk, L"SessionStart", nullptr, nullptr, (BYTE*)&qt, &len) == ERROR_SUCCESS) {
        ft.dwLowDateTime  = (DWORD)(qt & 0xFFFFFFFF);
        ft.dwHighDateTime = (DWORD)(qt >> 32);
    }
    RegCloseKey(hk);
    return ft;
}
