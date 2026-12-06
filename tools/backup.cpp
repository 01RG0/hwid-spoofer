// backup.cpp — HWID Spoofer identity backup / restore
// Usage: backup.exe save
//        backup.exe restore [<path>]
//        backup.exe list

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

// ── helpers ─────────────────────────────────────────────────────────────────

static void SetColor(WORD attr) {
    SetConsoleTextAttribute(GetStdHandle(STD_OUTPUT_HANDLE), attr);
}
static void ResetColor() { SetColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE); }

static bool GetProjectRoot(wchar_t* out, DWORD cch) {
    wchar_t exePath[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH)) return false;
    wchar_t* last = wcsrchr(exePath, L'\\');
    if (!last) return false;
    *last = L'\0';
    last = wcsrchr(exePath, L'\\');
    if (!last) return false;
    *last = L'\0';
    wcsncpy_s(out, cch, exePath, _TRUNCATE);
    return true;
}

// Run  powershell … Import-Module '<root>\core\Spoofer.psm1' -Force; <psCmd>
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

    wchar_t* args = GetCommandLineW();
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

// ── backup dir ──────────────────────────────────────────────────────────────

static bool GetBackupDir(wchar_t* out, DWORD cch) {
    wchar_t pd[MAX_PATH];
    if (!ExpandEnvironmentStringsW(L"%ProgramData%\\HwidSpoofer", pd, MAX_PATH))
        return false;
    wcsncpy_s(out, cch, pd, _TRUNCATE);
    return true;
}

// ── list subcommand ──────────────────────────────────────────────────────────

static void DoList() {
    SetConsoleOutputCP(CP_UTF8);

    wchar_t backupDir[MAX_PATH];
    if (!GetBackupDir(backupDir, _countof(backupDir))) {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "ERROR: cannot resolve %%ProgramData%%\n");
        ResetColor();
        return;
    }

    wchar_t pattern[MAX_PATH];
    swprintf_s(pattern, _countof(pattern), L"%s\\backup-*.json", backupDir);

    // Collect entries
    struct Entry { wchar_t name[MAX_PATH]; FILETIME ft; };
    static Entry entries[256];
    int count = 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        SetColor(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
        printf("No backups found in %ls\n", backupDir);
        ResetColor();
        return;
    }
    do {
        if (count < 256) {
            wcsncpy_s(entries[count].name, fd.cFileName, _TRUNCATE);
            entries[count].ft = fd.ftCreationTime;
            count++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    // Sort descending by creation time (newest first) — simple bubble sort, small N
    for (int i = 0; i < count - 1; i++)
        for (int j = i + 1; j < count; j++)
            if (CompareFileTime(&entries[i].ft, &entries[j].ft) < 0) {
                Entry tmp = entries[i]; entries[i] = entries[j]; entries[j] = tmp;
            }

    // Header
    SetColor(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("\n\xE2\x95\x94\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x97\n");
    printf("\xE2\x95\x91  Backups in %-43ls\xE2\x95\x91\n", backupDir);
    printf("\xE2\x95\xa0\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\xa3\n");

    for (int i = 0; i < count; i++) {
        // Convert FILETIME to local SYSTEMTIME for display
        FILETIME local;
        SYSTEMTIME st;
        FileTimeToLocalFileTime(&entries[i].ft, &local);
        FileTimeToSystemTime(&local, &st);

        ResetColor();
        printf("\xE2\x95\x91  #%-3d %-36ls [%04d-%02d-%02d %02d:%02d]  \xE2\x95\x91\n",
               i + 1,
               entries[i].name,
               st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute);
    }

    SetColor(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("\xE2\x95\x9A\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x90\xE2\x95\x9D\n\n");
    ResetColor();
}

// ── find newest backup ───────────────────────────────────────────────────────

// Writes full path of newest backup-*.json into 'out'. Returns false if none.
static bool FindNewestBackup(wchar_t* out, DWORD cch) {
    wchar_t backupDir[MAX_PATH];
    if (!GetBackupDir(backupDir, _countof(backupDir))) return false;

    wchar_t pattern[MAX_PATH];
    swprintf_s(pattern, _countof(pattern), L"%s\\backup-*.json", backupDir);

    wchar_t bestName[MAX_PATH] = {};
    FILETIME bestTime = {};

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (CompareFileTime(&fd.ftCreationTime, &bestTime) > 0) {
            bestTime = fd.ftCreationTime;
            wcsncpy_s(bestName, fd.cFileName, _TRUNCATE);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);

    if (!bestName[0]) return false;
    swprintf_s(out, cch, L"%s\\%s", backupDir, bestName);
    return true;
}

// ── main ─────────────────────────────────────────────────────────────────────

int wmain(int argc, wchar_t* argv[]) {
    SetConsoleOutputCP(CP_UTF8);

    if (!IsElevated()) {
        RelaunchElevated();
        return 0;
    }

    if (argc < 2) {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "Usage: backup.exe save | restore [<path>] | list\n");
        ResetColor();
        return 1;
    }

    wchar_t root[MAX_PATH];
    if (!GetProjectRoot(root, _countof(root))) {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "ERROR: cannot determine project root\n");
        ResetColor();
        return 1;
    }

    bool ok = false;

    if (_wcsicmp(argv[1], L"save") == 0) {
        printf("Saving identity snapshot...\n");
        ok = RunPS(L"Export-IdentitySnapshot", root);

    } else if (_wcsicmp(argv[1], L"restore") == 0) {
        wchar_t psCmd[4096];
        if (argc >= 3) {
            // explicit path provided
            swprintf_s(psCmd, _countof(psCmd),
                L"Import-IdentitySnapshot -Path '%s'", argv[2]);
        } else {
            // find newest
            wchar_t newest[MAX_PATH];
            if (!FindNewestBackup(newest, _countof(newest))) {
                SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
                fprintf(stderr, "ERROR: no backup files found in %%ProgramData%%\\HwidSpoofer\\\n");
                ResetColor();
                return 1;
            }
            printf("Restoring from: %ls\n", newest);
            swprintf_s(psCmd, _countof(psCmd),
                L"Import-IdentitySnapshot -Path '%s'", newest);
        }
        ok = RunPS(psCmd, root);

    } else if (_wcsicmp(argv[1], L"list") == 0) {
        DoList();
        return 0;

    } else {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "Unknown command: %ls\n", argv[1]);
        fprintf(stderr, "Usage: backup.exe save | restore [<path>] | list\n");
        ResetColor();
        return 1;
    }

    if (!ok) {
        SetColor(FOREGROUND_RED | FOREGROUND_INTENSITY);
        fprintf(stderr, "ERROR: PowerShell command failed\n");
        ResetColor();
        return 1;
    }

    SetColor(FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    printf("Done.\n");
    ResetColor();
    return 0;
}
