#include "process.h"
#include <windows.h>
#include <shellapi.h>
#include <string>

#pragma comment(lib, "shell32.lib")

bool RunPowerShellCore(const std::wstring& scriptPath) {
    std::wstring args = L"-NonInteractive -ExecutionPolicy Bypass -File \"" + scriptPath + L"\"";

    // If already elevated, use CreateProcess directly
    BOOL elevated = FALSE;
    HANDLE hToken = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        TOKEN_ELEVATION elev = {};
        DWORD returnLen = 0;
        GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &returnLen);
        elevated = elev.TokenIsElevated;
        CloseHandle(hToken);
    }

    if (elevated) {
        wchar_t cmd[MAX_PATH + 512];
        swprintf_s(cmd, L"powershell.exe %s", args.c_str());

        STARTUPINFOW si = {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi = {};

        if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE,
            CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
            return false;

        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return exitCode == 0;
    }

    // Not elevated: use ShellExecuteEx with runas
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = L"runas";
    sei.lpFile = L"powershell.exe";
    sei.lpParameters = args.c_str();
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) return false;

    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);
    return exitCode == 0;
}
