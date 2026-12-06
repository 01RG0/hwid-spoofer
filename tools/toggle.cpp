// toggle.cpp — HWID Spoofer session on/off toggle
// Usage: toggle.exe [on|off|status]
//        (no args) → interactive prompt based on current state

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <conio.h>
#include <stdio.h>
#include <wchar.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

// ── helpers ─────────────────────────────────────────────────────────────────

static void SetColor(WORD attr) {
    SetConsoleTextAttribute(GetStdHandle(STD_OUTPUT_HANDLE), attr);
}
static void ResetColor() { SetColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE); }

// Get the directory two levels above the exe  (tools/../ = project root)
static bool GetProjectRoot(wchar_t* out, DWORD cch) {
    wchar_t exePath[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH)) return false;

    // Strip filename → tools dir
    wchar_t* last = wcsrchr(exePath, L'\\');
    if (!last) return false;
    *last = L'\0';

    // Strip tools dir → project root
    last = wcsrchr(exePath, L'\\');
    if (!last) return false;
    *last = L'\0';

    wcsncpy_s(out, cch, exePath, _TRUNCATE);
    return true;
}

// Run  powershell … Import-Module '<root>\core\Spoofer.psm1' -Force; <psCmd>
// Returns true if PowerShell exits with code 0.
static bool RunPS(const wchar_t* psCmd, const wchar_t* moduleRoot) {
    wchar_t cmd[4096];
    swprintf_s(cmd, _countof(cmd),
        L"powershell.exe -NonInteractive -ExecutionPolicy Bypass -Command \""
        L"Import-Module '%s\\core\\Spoofer.psm1' -Force; %s\"",
        moduleRoot, psCmd);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return false;

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}

// ── registry session state ───────────────────────────────────────────────────

static const wchar_t* kRegPath = L"SOFTWARE\\HwidSpoofer";
static const wchar_t* kRegVal  = L"SessionActive";

static bool IsSessionActive() {
    HKEY hk;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegPath, 0, KEY_READ, &hk) != ERROR_SUCCESS)
        return false;
    DWORD val = 0, sz = sizeof(val);
    RegQueryValueExW(hk, kRegVal, nullptr, nullptr, (LPBYTE)&val, &sz);
    RegCloseKey(hk);
    return val != 0;
}

// ── elevation ───────────────────────────────────────────────────────────────

static bool IsElevated() {
    BOOL elevated = FALSE;
    HANDLE token;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION te;
        DWORD sz = sizeof(te);
        if (GetTokenInformation(token, TokenElevation, &te, sz, &sz))
            elevated = te.TokenIsElevated;
        CloseHandle(token);
    }
    return elevated == TRUE;
}

static void RelaunchElevated() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);

    // Rebuild args string
    wchar_t* args = GetCommandLineW();
    // Skip past exe portion
    bool inQuote = false;
    while (*args) {
        if (*args == L'"') inQuote = !inQuote;
        args++;
        if (!inQuote && *args == L' ') { args++; break; }
    }

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize       = sizeof(sei);
    sei.fMask        = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb       = L"runas";
    sei.lpFile       = exe;
    sei.lpParameters = args;
    sei.nShow        = SW_SHOWNORMAL;
    ShellExecuteExW(&sei);
    if (sei.hProcess) CloseHandle(sei.hProcess);
}

// ── UI ──────────────────────────────────────────────────────────────────────

static void PrintBox(bool active) {
    SetConsoleOutputCP(CP_UTF8);
    printf("\n");
    if (active) {
        SetColor(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
        printf("\xE2\x95\x94\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x97\n");
        printf("\xE2\x95\x91  HWID SPOOFER  \xE2\x94\x82  \xe2\x97\x8f ACTIVE    \xE2\x95\x91\n");
        printf("\xE2\x95\x9A\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x9D\n");
        ResetColor();
        printf("Press [O] to turn OFF, [Q] to quit\n\n");
    } else {
        SetColor(FOREGROUND_RED | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
        printf("\xE2\x95\x94\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x97\n");
        // gray via dim white
        SetColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
        printf("\xE2\x95\x91  HWID SPOOFER  \xE2\x94\x82  \xe2\x97\x8b INACTIVE  \xE2\x95\x91\n");
        SetColor(FOREGROUND_RED | FOREGROUND_BLUE | FOREGROUND_INTENSITY);
        printf("\xE2\x95\x9A\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x9D\n");
        ResetColor();
        printf("Press [O] to turn ON, [Q] to quit\n\n");
    }
}

// ── main ─────────────────────────────────────────────────────────────────────

int wmain(int argc, wchar_t* argv[]) {
    SetConsoleOutputCP(CP_UTF8);

    if (!IsElevated()) {
        RelaunchElevated();
        return 0;
    }

    wchar_t root[MAX_PATH];
    if (!GetProjectRoot(root, _countof(root))) {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "ERROR: cannot determine project root\n");
        ResetColor();
        return 1;
    }

    // ── explicit subcommand ──────────────────────────────────────────────────
    if (argc >= 2) {
        bool ok = false;
        if (_wcsicmp(argv[1], L"on") == 0) {
            printf("Starting spoof session...\n");
            ok = RunPS(L"Start-SpoofSession", root);
        } else if (_wcsicmp(argv[1], L"off") == 0) {
            printf("Stopping spoof session...\n");
            ok = RunPS(L"Stop-SpoofSession", root);
        } else if (_wcsicmp(argv[1], L"status") == 0) {
            ok = RunPS(L"Get-SpoofSessionStatus", root);
        } else {
            SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
            fprintf(stderr, "Usage: toggle.exe [on|off|status]\n");
            ResetColor();
            return 1;
        }
        if (!ok) {
            SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
            fprintf(stderr, "ERROR: PowerShell command failed\n");
            ResetColor();
            return 1;
        }
        return 0;
    }

    // ── interactive mode ─────────────────────────────────────────────────────
    bool active = IsSessionActive();
    PrintBox(active);

    while (true) {
        int ch = _getch();
        if (ch == 'o' || ch == 'O') {
            const wchar_t* psCmd = active ? L"Stop-SpoofSession" : L"Start-SpoofSession";
            printf(active ? "Turning OFF...\n" : "Turning ON...\n");
            bool ok = RunPS(psCmd, root);
            if (!ok) {
                SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
                fprintf(stderr, "ERROR: PowerShell command failed\n");
                ResetColor();
            }
            return ok ? 0 : 1;
        }
        if (ch == 'q' || ch == 'Q' || ch == 27 /* ESC */) {
            printf("Cancelled.\n");
            return 0;
        }
    }
}
