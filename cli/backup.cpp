#include "backup.h"
#include "storage.h"
#include <windows.h>
#include <iphlpapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <stdio.h>
#include <string>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "shlwapi.lib")

// ---------------------------------------------------------------------------
// String helpers
// ---------------------------------------------------------------------------

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

// Escape only backslash and double-quote — all other chars in our data are ASCII printable.
static std::string JsonEsc(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '"') o += "\\\"";
        else o += c;
    }
    return o;
}

// ---------------------------------------------------------------------------
// Registry helpers
// ---------------------------------------------------------------------------

static std::wstring RegReadStr(HKEY root, const wchar_t* subkey, const wchar_t* name) {
    HKEY hk;
    if (RegOpenKeyExW(root, subkey, 0, KEY_QUERY_VALUE, &hk) != ERROR_SUCCESS)
        return L"";
    wchar_t buf[512] = {};
    DWORD len = sizeof(buf);
    RegQueryValueExW(hk, name, nullptr, nullptr, (BYTE*)buf, &len);
    RegCloseKey(hk);
    return buf;
}

static bool RegWriteStr(HKEY root, const wchar_t* subkey, const wchar_t* name, const std::wstring& val) {
    HKEY hk;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE, &hk) != ERROR_SUCCESS)
        return false;
    bool ok = RegSetValueExW(hk, name, 0, REG_SZ,
        (BYTE*)val.c_str(), (DWORD)(val.size() + 1) * 2) == ERROR_SUCCESS;
    RegCloseKey(hk);
    return ok;
}

// ---------------------------------------------------------------------------
// NIC enumeration (GetAdaptersInfo — iphlpapi, no extra libs)
// ---------------------------------------------------------------------------

struct NicEntry { std::wstring guid; std::wstring mac; };

static std::vector<NicEntry> EnumerateNics() {
    std::vector<NicEntry> result;
    ULONG bufLen = sizeof(IP_ADAPTER_INFO) * 16;
    std::vector<BYTE> buf(bufLen);
    if (GetAdaptersInfo((IP_ADAPTER_INFO*)buf.data(), &bufLen) == ERROR_BUFFER_OVERFLOW)
        buf.resize(bufLen);
    if (GetAdaptersInfo((IP_ADAPTER_INFO*)buf.data(), &bufLen) != ERROR_SUCCESS)
        return result;

    for (IP_ADAPTER_INFO* a = (IP_ADAPTER_INFO*)buf.data(); a; a = a->Next) {
        if (a->AddressLength != 6) continue;
        NicEntry e;
        // AdapterName is the GUID string; on Vista+ it already includes braces.
        std::wstring name = Utf8ToWide(a->AdapterName);
        e.guid = (name.empty() || name[0] == L'{') ? name : (L"{" + name + L"}");
        wchar_t mac[13];
        swprintf_s(mac, L"%02X%02X%02X%02X%02X%02X",
            a->Address[0], a->Address[1], a->Address[2],
            a->Address[3], a->Address[4], a->Address[5]);
        e.mac = mac;
        result.push_back(e);
    }
    return result;
}

// ---------------------------------------------------------------------------
// NIC MAC restore: find the NIC class key whose NetCfgInstanceId matches guid,
// write NetworkAddress back.
// ---------------------------------------------------------------------------

static bool RestoreMac(const std::wstring& adapterGuid, const std::wstring& mac) {
    HKEY classRoot;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}",
        0, KEY_READ, &classRoot) != ERROR_SUCCESS)
        return false;

    bool found = false;
    wchar_t subName[32];
    for (DWORD i = 0; ; i++) {
        DWORD nameLen = 32;
        if (RegEnumKeyExW(classRoot, i, subName, &nameLen,
                nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        HKEY sub;
        if (RegOpenKeyExW(classRoot, subName, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &sub) != ERROR_SUCCESS)
            continue;
        wchar_t instanceId[256] = {};
        DWORD idLen = sizeof(instanceId);
        RegQueryValueExW(sub, L"NetCfgInstanceId", nullptr, nullptr, (BYTE*)instanceId, &idLen);
        if (_wcsicmp(instanceId, adapterGuid.c_str()) == 0) {
            RegSetValueExW(sub, L"NetworkAddress", 0, REG_SZ,
                (BYTE*)mac.c_str(), (DWORD)(mac.size() + 1) * 2);
            found = true;
        }
        RegCloseKey(sub);
        if (found) break;
    }
    RegCloseKey(classRoot);
    return found;
}

// ---------------------------------------------------------------------------
// Minimal JSON value extractor for the exact format SaveBackup writes.
// Only handles the patterns we emit — not a general parser.
// ---------------------------------------------------------------------------

// Finds the first "key": "value" occurrence and returns the value string.
static std::string JStr(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\": \"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return "";
    pos += needle.size();
    // Collect chars, handling \\ and \" escapes
    std::string val;
    for (; pos < json.size(); pos++) {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            char next = json[pos + 1];
            if (next == '"') { val += '"'; pos++; }
            else if (next == '\\') { val += '\\'; pos++; }
            else val += json[pos];
        } else if (json[pos] == '"') {
            break;
        } else {
            val += json[pos];
        }
    }
    return val;
}

// Returns each { ... } object string inside "key": [ ... ]
static std::vector<std::string> JArray(const std::string& json, const std::string& key) {
    std::vector<std::string> items;
    std::string needle = "\"" + key + "\": [";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return items;
    pos += needle.size();
    size_t end = json.find(']', pos);
    if (end == std::string::npos) return items;
    std::string arr = json.substr(pos, end - pos);
    size_t p = 0;
    while ((p = arr.find('{', p)) != std::string::npos) {
        size_t q = arr.find('}', p);
        if (q == std::string::npos) break;
        items.push_back(arr.substr(p, q - p + 1));
        p = q + 1;
    }
    return items;
}

// ---------------------------------------------------------------------------
// File I/O helpers
// ---------------------------------------------------------------------------

static bool WriteTextFile(const std::wstring& path, const std::string& content) {
    // Ensure parent directory exists (ProgramData\HwidSpoofer is one level deep).
    wchar_t dir[MAX_PATH];
    wcscpy_s(dir, path.c_str());
    PathRemoveFileSpecW(dir);
    SHCreateDirectoryExW(nullptr, dir, nullptr);  // ok if already exists

    HANDLE hf = CreateFileW(path.c_str(), GENERIC_WRITE, 0,
        nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    WriteFile(hf, content.c_str(), (DWORD)content.size(), &written, nullptr);
    CloseHandle(hf);
    return written == (DWORD)content.size();
}

static std::string ReadTextFile(const std::wstring& path) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) return "";
    DWORD sz = GetFileSize(hf, nullptr);
    std::string s(sz, '\0');
    DWORD rd = 0;
    ReadFile(hf, &s[0], sz, &rd, nullptr);
    CloseHandle(hf);
    return (rd == sz) ? s : "";
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

std::wstring GetDefaultBackupPath() {
    wchar_t buf[MAX_PATH];
    ExpandEnvironmentStringsW(L"%ProgramData%\\HwidSpoofer\\backup.json", buf, MAX_PATH);
    return buf;
}

bool SaveBackup(const std::wstring& path) {
    // Registry
    std::wstring machineGuid   = RegReadStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid");
    std::wstring hwProfileGuid = RegReadStr(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\IDConfigDB\\Hardware Profiles\\0001", L"HwProfileGuid");
    std::wstring sqmMachineId  = RegReadStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient", L"MachineId");
    std::wstring productId     = RegReadStr(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductId");

    // Storage
    auto drives = EnumerateStorageDevices();

    // NICs
    auto nics = EnumerateNics();

    // Build JSON
    std::string j = "{\n";
    j += "  \"machineGuid\": \""   + JsonEsc(WideToUtf8(machineGuid))   + "\",\n";
    j += "  \"hwProfileGuid\": \"" + JsonEsc(WideToUtf8(hwProfileGuid)) + "\",\n";
    j += "  \"sqmMachineId\": \""  + JsonEsc(WideToUtf8(sqmMachineId))  + "\",\n";
    j += "  \"productId\": \""     + JsonEsc(WideToUtf8(productId))     + "\",\n";

    j += "  \"drives\": [\n";
    for (size_t i = 0; i < drives.size(); i++) {
        j += "    {\"path\": \"" + JsonEsc(WideToUtf8(drives[i].path))   +
             "\", \"serial\": \"" + JsonEsc(WideToUtf8(drives[i].serial)) + "\"}";
        j += (i + 1 < drives.size()) ? ",\n" : "\n";
    }
    j += "  ],\n";

    j += "  \"nics\": [\n";
    for (size_t i = 0; i < nics.size(); i++) {
        j += "    {\"guid\": \"" + JsonEsc(WideToUtf8(nics[i].guid)) +
             "\", \"mac\": \""   + JsonEsc(WideToUtf8(nics[i].mac))  + "\"}";
        j += (i + 1 < nics.size()) ? ",\n" : "\n";
    }
    j += "  ]\n}\n";

    return WriteTextFile(path, j);
}

bool RestoreBackup(const std::wstring& path) {
    std::string json = ReadTextFile(path);
    if (json.empty()) return false;

    // Registry
    std::wstring machineGuid   = Utf8ToWide(JStr(json, "machineGuid"));
    std::wstring hwProfileGuid = Utf8ToWide(JStr(json, "hwProfileGuid"));
    std::wstring sqmMachineId  = Utf8ToWide(JStr(json, "sqmMachineId"));
    std::wstring productId     = Utf8ToWide(JStr(json, "productId"));

    if (!machineGuid.empty())
        RegWriteStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", machineGuid);
    if (!hwProfileGuid.empty())
        RegWriteStr(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Control\\IDConfigDB\\Hardware Profiles\\0001", L"HwProfileGuid", hwProfileGuid);
    if (!sqmMachineId.empty())
        RegWriteStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient", L"MachineId", sqmMachineId);
    if (!productId.empty())
        RegWriteStr(HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductId", productId);

    // NICs
    for (auto& obj : JArray(json, "nics")) {
        std::wstring guid = Utf8ToWide(JStr(obj, "guid"));
        std::wstring mac  = Utf8ToWide(JStr(obj, "mac"));
        if (!guid.empty() && !mac.empty())
            RestoreMac(guid, mac);
    }

    // shortcut: drive serial restore from JSON not wired; existing RestoreStorageSerials() covers registry backup, upgrade if per-drive JSON restore needed

    return true;
}
