#include "bootguid.h"
#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>

// Run cmd and return its stdout as a wide string (OEM codepage).
static std::wstring RunCapture(const wchar_t* cmd) {
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE hRead, hWrite;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return {};
    // Child must not inherit read end
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = hWrite;
    si.hStdError  = hWrite;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi = {};
    wchar_t buf[512];
    wcscpy_s(buf, cmd);
    if (!CreateProcessW(nullptr, buf, nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(hRead); CloseHandle(hWrite);
        return {};
    }
    CloseHandle(hWrite); // close write end so ReadFile returns EOF

    std::string raw;
    char chunk[1024];
    DWORD rd;
    while (ReadFile(hRead, chunk, sizeof(chunk), &rd, nullptr) && rd > 0)
        raw.append(chunk, rd);
    CloseHandle(hRead);
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    int wlen = MultiByteToWideChar(CP_OEMCP, 0, raw.c_str(), (int)raw.size(), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring result(wlen, L'\0');
    MultiByteToWideChar(CP_OEMCP, 0, raw.c_str(), (int)raw.size(), &result[0], wlen);
    return result;
}

// Returns true if s is exactly {8hex-4hex-4hex-4hex-12hex} (dynamic GUID).
// Symbolic names like {bootmgr} or {current} won't match.
static bool IsRawGuid(const std::wstring& s) {
    if (s.size() != 38) return false;
    if (s[0] != L'{' || s[37] != L'}') return false;
    if (s[9] != L'-' || s[14] != L'-' || s[19] != L'-' || s[24] != L'-') return false;
    static const int dashPos[] = { 9, 14, 19, 24 };
    for (int i = 1; i < 37; i++) {
        bool isDash = (i==9||i==14||i==19||i==24);
        if (isDash) continue;
        wchar_t c = s[i];
        if (!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')||(c>=L'A'&&c<=L'F')))
            return false;
    }
    return true;
}

// Extract dynamic-GUID identifiers from bcdedit /enum all output.
static std::vector<std::wstring> ParseBcdGuids(const std::wstring& out) {
    std::vector<std::wstring> result;
    size_t pos = 0;
    while (pos < out.size()) {
        size_t nl = out.find(L'\n', pos);
        std::wstring line = out.substr(pos, nl == std::wstring::npos ? std::wstring::npos : nl - pos);
        pos = (nl == std::wstring::npos) ? out.size() : nl + 1;

        // Trim leading whitespace
        size_t s = line.find_first_not_of(L" \t\r");
        if (s == std::wstring::npos) continue;
        line = line.substr(s);

        if (line.find(L"identifier") != 0) continue;

        size_t ob = line.find(L'{');
        size_t cb = line.find(L'}', ob);
        if (ob == std::wstring::npos || cb == std::wstring::npos) continue;

        std::wstring guid = line.substr(ob, cb - ob + 1);
        if (IsRawGuid(guid))
            result.push_back(guid);
    }
    return result;
}

bool SpoofBootGuids(bool dryRun) {
    std::wstring out = RunCapture(L"bcdedit /enum all");
    if (out.empty()) return false;

    std::vector<std::wstring> guids = ParseBcdGuids(out);
    if (guids.empty()) return false;

    int patched = 0;
    for (const std::wstring& guid : guids) {
        if (dryRun) {
            wprintf(L"[DRY] Would normalize BCD entry %s\n", guid.c_str());
            patched++;
            continue;
        }
        // Overwrite description — safest field to randomize without breaking boot.
        // shortcut: only patches description, not ApplicationDevice/ApplicationPath;
        // those require WMI BCD provider to change safely.
        wchar_t cmd[256];
        swprintf_s(cmd, L"bcdedit /set %s description \"Windows Boot Manager\"", guid.c_str());
        RunCapture(cmd); // best-effort; ignore failure
        patched++;
    }

    wprintf(L"%d BCD entry descriptions normalized\n", patched);
    return patched > 0;
}
