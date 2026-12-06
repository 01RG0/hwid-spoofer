#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <string>
#include <cstring>

#include "registry.h"
#include "mac.h"
#include "storage.h"
#include "volume.h"
#include "mft.h"
#include "bootguid.h"
#include "ipv6.h"
#include "process.h"
#include "backup.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

enum Color { GREEN = FOREGROUND_GREEN, RED = FOREGROUND_RED, YELLOW = FOREGROUND_RED | FOREGROUND_GREEN };

static HANDLE g_hCon = INVALID_HANDLE_VALUE;

static void Print(const wchar_t* tag, Color c, const wchar_t* msg) {
    if (g_hCon == INVALID_HANDLE_VALUE)
        g_hCon = GetStdHandle(STD_OUTPUT_HANDLE);

    SetConsoleTextAttribute(g_hCon, (WORD)c | FOREGROUND_INTENSITY);
    wprintf(L"[%s]", tag);
    SetConsoleTextAttribute(g_hCon, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
    wprintf(L" %s\n", msg);
}

#define OK(msg)   Print(L"OK",   GREEN,  msg)
#define FAIL(msg) Print(L"FAIL", RED,    msg)
#define SKIP(msg) Print(L"SKIP", YELLOW, msg)

static bool HasArg(int argc, wchar_t* argv[], const wchar_t* flag) {
    for (int i = 1; i < argc; i++)
        if (wcscmp(argv[i], flag) == 0) return true;
    return false;
}

static const wchar_t* GetArg(int argc, wchar_t* argv[], const wchar_t* flag) {
    for (int i = 1; i < argc - 1; i++)
        if (wcscmp(argv[i], flag) == 0) return argv[i + 1];
    return nullptr;
}

int wmain(int argc, wchar_t* argv[]) {
    // Elevation check
    if (!IsUserAnAdmin()) {
        fwprintf(stderr, L"Error: must be run as Administrator.\n");
        return 1;
    }

    bool doAll     = HasArg(argc, argv, L"--all");
    bool doStorage = doAll || HasArg(argc, argv, L"--storage");
    bool doVolume    = doAll || HasArg(argc, argv, L"--volume");
    bool doBootGuids = doAll || HasArg(argc, argv, L"--bootguids");
    bool doMft       = doAll || HasArg(argc, argv, L"--mft");
    bool doIpv6    = doAll || HasArg(argc, argv, L"--ipv6");
    bool doReg     = doAll || HasArg(argc, argv, L"--registry");
    bool doMac     = doAll || HasArg(argc, argv, L"--mac");
    bool doRestore = HasArg(argc, argv, L"--restore");
    bool noCore    = HasArg(argc, argv, L"--no-core");
    bool dryRun    = HasArg(argc, argv, L"--dry-run");
    const wchar_t* backupArg = GetArg(argc, argv, L"--backup");

    if (!doAll && !doStorage && !doVolume && !doBootGuids && !doMft && !doIpv6 && !doReg && !doMac && !doRestore && !backupArg) {
        wprintf(
            L"Usage: spoofer.exe [--all] [--registry] [--mac] [--storage] [--volume]\n"
            L"                   [--bootguids] [--mft] [--ipv6] [--backup <path>] [--restore]\n"
            L"                   [--no-core] [--dry-run]\n");
        return 0;
    }

    if (dryRun) SKIP(L"Dry-run mode: no changes will be written");

    // --backup <path>: save snapshot now (before any spoofing)
    if (backupArg) {
        if (SaveBackup(backupArg))
            OK(L"Identity snapshot saved");
        else
            FAIL(L"Snapshot save failed");
        if (!doAll) return 0;
    }

    if (doRestore) {
        std::wstring bp = GetDefaultBackupPath();
        if (RestoreBackup(bp))
            OK(L"Identity restored from backup");
        else
            FAIL(L"Restore failed (no backup at default path?)");
        return 0;
    }

    // --all: auto-save to default path before spoofing if no backup exists yet
    if (doAll && !dryRun && !backupArg) {
        std::wstring bp = GetDefaultBackupPath();
        if (GetFileAttributesW(bp.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (SaveBackup(bp))
                OK(L"Auto-saved identity backup");
            else
                FAIL(L"Auto-backup failed (continuing)");
        } else {
            SKIP(L"Backup already exists, skipping auto-save");
        }
    }

    // --all ordering: registry -> mac -> storage -> volume -> bootguids -> mft -> ipv6
    if (doReg) {
        if (!dryRun && RandomizeRegistryIdentity())
            OK(L"Registry identities randomized");
        else if (dryRun)
            SKIP(L"Registry [dry-run]");
        else
            FAIL(L"Registry randomization failed");
    }

    if (doMac) {
        if (!dryRun && SpoofMacAddresses())
            OK(L"MAC addresses spoofed");
        else if (dryRun)
            SKIP(L"MAC [dry-run]");
        else
            FAIL(L"MAC spoofing failed");
    }

    if (doStorage) {
        if (SpoofStorageSerials(dryRun))
            OK(dryRun ? L"Storage serials [dry-run ok]" : L"Storage serials spoofed");
        else
            FAIL(L"Storage serial spoof failed");
    }

    if (doVolume) {
        if (SpoofVolumeGuids(dryRun))
            OK(dryRun ? L"Volume GUIDs [dry-run ok]" : L"Volume GUIDs spoofed");
        else
            FAIL(L"Volume GUID spoof failed");
    }

    if (doBootGuids) {
        if (SpoofBootGuids(dryRun))
            OK(dryRun ? L"BCD GUIDs [dry-run ok]" : L"BCD entry descriptions normalized");
        else
            FAIL(L"BCD GUID spoof failed");
    }

    if (doMft) {
        wchar_t sysDrive[16];
        DWORD driveLen = GetEnvironmentVariableW(L"SystemDrive", sysDrive, 16);
        if (driveLen == 0) wcscpy_s(sysDrive, L"C:");
        std::wstring vol(sysDrive);

        if (PatchNtfsMetadata(vol, dryRun))
            OK(dryRun ? L"MFT metadata [dry-run ok]" : L"NTFS MFT metadata patched");
        else
            FAIL(L"MFT metadata patch failed");

        NormalizeSuspiciousFileTimes(dryRun);
    }

    if (doIpv6) {
        if (!dryRun && RotateIPv6TemporaryAddresses())
            OK(L"IPv6 temporary addresses rotated");
        else if (dryRun)
            SKIP(L"IPv6 [dry-run]");
        else
            SKIP(L"IPv6: no temporary addresses found");
    }

    // Core PS script (unless --no-core)
    if (doAll && !noCore && !dryRun) {
        wchar_t exeDir[MAX_PATH];
        GetModuleFileNameW(nullptr, exeDir, MAX_PATH);
        // Strip filename
        for (int i = (int)wcslen(exeDir) - 1; i >= 0; i--) {
            if (exeDir[i] == L'\\') { exeDir[i+1] = 0; break; }
        }
        std::wstring scriptPath = std::wstring(exeDir) + L"core.ps1";

        if (RunPowerShellCore(scriptPath))
            OK(L"Core PowerShell script executed");
        else
            FAIL(L"Core PowerShell script failed");
    } else if (doAll && noCore) {
        SKIP(L"Core script (--no-core)");
    }

    return 0;
}
