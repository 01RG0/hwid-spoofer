#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string>
#include "seeds.h"
#include "scm.h"
#include "testsign.h"
#include "byovd.h"
#include "session.h"

static void Print(const char* color, const char* fmt, ...) {
    printf("%s", color);
    va_list va; va_start(va, fmt); vprintf(fmt, va); va_end(va);
    printf("\033[0m\n");
}

#define GREEN  "\033[32m"
#define RED    "\033[31m"
#define YELLOW "\033[33m"
#define CYAN   "\033[36m"

static void Usage() {
    printf("Usage: loader.exe [OPTIONS]\n"
           "  --load <path>          Load driver (seeds if needed)\n"
           "  --unload               Stop and remove driver\n"
           "  --reseed               Generate new seeds and write to registry\n"
           "  --enable-testsign      Enable Windows test signing (bcdedit)\n"
           "  --disable-testsign     Disable Windows test signing (bcdedit)\n"
           "  --byovd --carrier <p>  BYOVD load with carrier at <p> and driver at --load\n"
           "  --dse-patch            (TODO: DSE disable stub)\n"
           "  --status               Show driver status + seed hashes\n"
           "  --session-start        Mark spoof session active in registry\n"
           "  --session-stop         Mark spoof session inactive in registry\n"
           "  --session-status       Print current session state\n");
}

static bool SeedsExist() {
    HKEY hKey;
    bool ok = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Services\\HwidSpoofer\\Seeds",
        0, KEY_QUERY_VALUE, &hKey) == ERROR_SUCCESS;
    if (ok) RegCloseKey(hKey);
    return ok;
}

int wmain(int argc, wchar_t* argv[]) {
    // Enable ANSI color in Windows terminal
    HANDLE hCon = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode; GetConsoleMode(hCon, &mode);
    SetConsoleMode(hCon, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

    if (!IsUserAnAdmin()) {
        Print(RED, "[!] Must be run as Administrator.");
        return 1;
    }

    if (argc < 2) { Usage(); return 1; }

    std::wstring loadPath, carrierPath;
    bool doLoad = false, doUnload = false, doReseed = false;
    bool doEnableTS = false, doDisableTS = false;
    bool doByovd = false, doDsePatch = false, doStatus = false;
    bool doSessionStart = false, doSessionStop = false, doSessionStatus = false;

    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if      (a == L"--load"            && i+1<argc) { loadPath = argv[++i]; doLoad = true; }
        else if (a == L"--unload"          )             { doUnload = true; }
        else if (a == L"--reseed"          )             { doReseed = true; }
        else if (a == L"--enable-testsign" )             { doEnableTS = true; }
        else if (a == L"--disable-testsign")             { doDisableTS = true; }
        else if (a == L"--byovd"           )             { doByovd = true; }
        else if (a == L"--carrier"  && i+1<argc)         { carrierPath = argv[++i]; }
        else if (a == L"--dse-patch"       )             { doDsePatch = true; }
        else if (a == L"--status"          )             { doStatus = true; }
        else if (a == L"--session-start"   )             { doSessionStart = true; }
        else if (a == L"--session-stop"    )             { doSessionStop = true; }
        else if (a == L"--session-status"  )             { doSessionStatus = true; }
        else { printf("[!] Unknown arg: %ws\n", a.c_str()); Usage(); return 1; }
    }

    if (doSessionStart) {
        if (WriteSessionState(true))
            Print(GREEN, "[+] Session marked active.");
        else
            Print(RED, "[-] Failed to write session state.");
        return 0;
    }

    if (doSessionStop) {
        if (WriteSessionState(false))
            Print(GREEN, "[+] Session marked inactive.");
        else
            Print(RED, "[-] Failed to write session state.");
        return 0;
    }

    if (doSessionStatus) {
        bool active = ReadSessionState();
        Print(active ? GREEN : YELLOW, "[*] Session: %s", active ? "ACTIVE" : "INACTIVE");
        if (active) {
            FILETIME ft = GetSessionStart();
            if (ft.dwLowDateTime || ft.dwHighDateTime) {
                SYSTEMTIME st = {};
                FileTimeToSystemTime(&ft, &st);
                Print(CYAN, "[*] Started: %04d-%02d-%02d %02d:%02d:%02d UTC",
                    st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            }
        }
        return 0;
    }

    if (doStatus) {
        bool running = IsDriverRunning();
        Print(running ? GREEN : RED, "[*] Driver: %s", running ? "RUNNING" : "STOPPED");
        PrintSeedHashes();
        return 0;
    }

    if (doReseed) {
        Print(CYAN, "[*] Generating new seeds...");
        if (GenerateAndWriteSeeds()) Print(GREEN, "[+] Seeds written.");
        else                         Print(RED,   "[-] Seed generation failed.");
        return 0;
    }

    if (doEnableTS)  { EnableTestSigning();  return 0; }
    if (doDisableTS) { DisableTestSigning(); return 0; }

    if (doDsePatch) {
        Print(YELLOW, "[!] --dse-patch not implemented in this build.");
        return 1;
    }

    if (doByovd) {
        if (carrierPath.empty() || loadPath.empty()) {
            Print(RED, "[!] --byovd requires --carrier <path> and --load <payload_path>");
            return 1;
        }
        Print(CYAN, "[*] BYOVD load: carrier=%ws payload=%ws", carrierPath.c_str(), loadPath.c_str());
        return ByovdLoad(carrierPath, loadPath) ? 0 : 1;
    }

    if (doLoad) {
        if (!SeedsExist()) {
            Print(CYAN, "[*] No seeds found, generating...");
            if (!GenerateAndWriteSeeds()) {
                Print(RED, "[-] Seed generation failed.");
                return 1;
            }
            Print(GREEN, "[+] Seeds written.");
        }
        Print(CYAN, "[*] Loading driver: %ws", loadPath.c_str());
        return LoadDriver(loadPath) ? 0 : 1;
    }

    if (doUnload) {
        return UnloadDriver() ? 0 : 1;
    }

    Usage();
    return 1;
}
