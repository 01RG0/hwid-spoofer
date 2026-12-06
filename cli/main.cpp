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
#include "ui.h"

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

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
    PrintBanner();
    PrintHeader();
    PrintSeparator();

    // Elevation check
    if (!IsUserAnAdmin()) {
        PrintFail(L"Must be run as Administrator.");
        return 1;
    }

    bool doAll     = HasArg(argc, argv, L"--all");
    bool doStorage = doAll || HasArg(argc, argv, L"--storage");
    bool doVolume    = doAll || HasArg(argc, argv, L"--volume");
    bool doVolSerial = doAll || HasArg(argc, argv, L"--volserial");
    bool doBootGuids = doAll || HasArg(argc, argv, L"--bootguids");
    bool doMft       = doAll || HasArg(argc, argv, L"--mft");
    bool doTraces    = doAll || HasArg(argc, argv, L"--traces");
    bool doIpv6    = doAll || HasArg(argc, argv, L"--ipv6");
    bool doReg     = doAll || HasArg(argc, argv, L"--registry");
    bool doMac     = doAll || HasArg(argc, argv, L"--mac");
    bool doRestore = HasArg(argc, argv, L"--restore");
    bool noCore    = HasArg(argc, argv, L"--no-core");
    bool dryRun    = HasArg(argc, argv, L"--dry-run");
    const wchar_t* backupArg = GetArg(argc, argv, L"--backup");

    if (!doAll && !doStorage && !doVolume && !doVolSerial && !doBootGuids && !doMft && !doTraces && !doIpv6 && !doReg && !doMac && !doRestore && !backupArg) {
        wprintf(
            L"Usage: spoofer.exe [--all] [--registry] [--mac] [--storage] [--volume]\n"
            L"                   [--volserial] [--bootguids] [--mft] [--traces] [--ipv6]\n"
            L"                   [--backup <path>] [--restore] [--no-core] [--dry-run]\n");
        return 0;
    }

    if (dryRun) PrintWarn(L"Dry-run mode: no changes will be written");

    // --backup <path>: save snapshot now (before any spoofing)
    if (backupArg) {
        if (SaveBackup(backupArg))
            PrintOk(L"Identity snapshot saved");
        else
            PrintFail(L"Snapshot save failed");
        if (!doAll) return 0;
    }

    if (doRestore) {
        PrintSeparator();
        std::wstring bp = GetDefaultBackupPath();
        if (RestoreBackup(bp))
            PrintOk(L"Identity restored from backup");
        else
            PrintFail(L"Restore failed (no backup at default path?)");
        return 0;
    }

    // --all: auto-save to default path before spoofing if no backup exists yet
    if (doAll && !dryRun && !backupArg) {
        std::wstring bp = GetDefaultBackupPath();
        if (GetFileAttributesW(bp.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (SaveBackup(bp))
                PrintOk(L"Auto-saved identity backup");
            else
                PrintFail(L"Auto-backup failed (continuing)");
        } else {
            PrintWarn(L"Backup already exists, skipping auto-save");
        }
    }

    PrintSeparator();

    // step counter for --all progress bar (registry, mac, storage, volume, volserial, bootguids, mft, traces, ipv6 [+ core])
    int step  = 0;
    int total = doAll ? (9 + ((!noCore && !dryRun) ? 1 : 0)) : 0;

    // --all ordering: registry -> mac -> storage -> volume -> bootguids -> mft -> ipv6
    if (doReg) {
        if (doAll) PrintProgress(L"Randomizing registry identities...", ++step, total);
        if (!dryRun && RandomizeRegistryIdentity()) {
            if (doAll) ClearProgress();
            PrintOk(L"Registry identities randomized");
        } else if (dryRun) {
            if (doAll) ClearProgress();
            PrintWarn(L"Registry [dry-run]");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"Registry randomization failed");
        }
    }

    if (doMac) {
        if (doAll) PrintProgress(L"Spoofing MAC addresses...", ++step, total);
        if (!dryRun && SpoofMacAddresses()) {
            if (doAll) ClearProgress();
            PrintOk(L"MAC addresses spoofed");
        } else if (dryRun) {
            if (doAll) ClearProgress();
            PrintWarn(L"MAC [dry-run]");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"MAC spoofing failed");
        }
    }

    if (doStorage) {
        if (doAll) PrintProgress(L"Spoofing storage serials...", ++step, total);
        if (SpoofStorageSerials(dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"Storage serials [dry-run ok]" : L"Storage serials spoofed");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"Storage serial spoof failed");
        }
    }

    if (doVolume) {
        if (doAll) PrintProgress(L"Spoofing volume GUIDs...", ++step, total);
        if (SpoofVolumeGuids(dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"Volume GUIDs [dry-run ok]" : L"Volume GUIDs spoofed");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"Volume GUID spoof failed");
        }
    }

    if (doVolSerial) {
        if (doAll) PrintProgress(L"Spoofing volume serial numbers...", ++step, total);
        if (SpoofVolumeSerialNumbers(dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"Volume serials [dry-run ok]" : L"Volume serial numbers spoofed");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"Volume serial spoof failed");
        }
    }

    if (doBootGuids) {
        if (doAll) PrintProgress(L"Spoofing BCD GUIDs...", ++step, total);
        if (SpoofBootGuids(dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"BCD GUIDs [dry-run ok]" : L"BCD entry descriptions normalized");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"BCD GUID spoof failed");
        }
    }

    if (doMft) {
        if (doAll) PrintProgress(L"Patching NTFS MFT metadata...", ++step, total);
        wchar_t sysDrive[16];
        DWORD driveLen = GetEnvironmentVariableW(L"SystemDrive", sysDrive, 16);
        if (driveLen == 0) wcscpy_s(sysDrive, L"C:");
        std::wstring vol(sysDrive);

        if (PatchNtfsMetadata(vol, dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"MFT metadata [dry-run ok]" : L"NTFS MFT metadata patched");
        } else {
            if (doAll) ClearProgress();
            PrintFail(L"MFT metadata patch failed");
        }

    }

    if (doTraces) {
        if (doAll) PrintProgress(L"Normalizing file timestamps...", ++step, total);
        if (NormalizeSuspiciousFileTimes(dryRun)) {
            if (doAll) ClearProgress();
            PrintOk(dryRun ? L"File traces [dry-run ok]" : L"Suspicious file timestamps normalized");
        } else {
            if (doAll) ClearProgress();
            PrintWarn(L"Traces: no recent files found to normalize");
        }
    }

    if (doIpv6) {
        if (doAll) PrintProgress(L"Rotating IPv6 temporary addresses...", ++step, total);
        if (!dryRun && RotateIPv6TemporaryAddresses()) {
            if (doAll) ClearProgress();
            PrintOk(L"IPv6 temporary addresses rotated");
        } else if (dryRun) {
            if (doAll) ClearProgress();
            PrintWarn(L"IPv6 [dry-run]");
        } else {
            if (doAll) ClearProgress();
            PrintWarn(L"IPv6: no temporary addresses found");
        }
    }

    PrintSeparator();

    // Core PS script (unless --no-core)
    if (doAll && !noCore && !dryRun) {
        PrintProgress(L"Running core PowerShell script...", ++step, total);
        wchar_t exeDir[MAX_PATH];
        GetModuleFileNameW(nullptr, exeDir, MAX_PATH);
        // Strip filename
        for (int i = (int)wcslen(exeDir) - 1; i >= 0; i--) {
            if (exeDir[i] == L'\\') { exeDir[i+1] = 0; break; }
        }
        std::wstring scriptPath = std::wstring(exeDir) + L"core.ps1";
        ClearProgress();

        if (RunPowerShellCore(scriptPath))
            PrintOk(L"Core PowerShell script executed");
        else
            PrintFail(L"Core PowerShell script failed");
    } else if (doAll && noCore) {
        PrintWarn(L"Core script (--no-core)");
    }

    return 0;
}
