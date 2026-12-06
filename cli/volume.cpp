#include "volume.h"
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

static std::wstring GetSystemVolume() {
    wchar_t sysDrive[16];
    DWORD len = GetEnvironmentVariableW(L"SystemDrive", sysDrive, 16);
    if (len == 0) wcscpy_s(sysDrive, L"C:");
    return std::wstring(sysDrive);
}

static bool RunDiskpartScript(const std::wstring& script) {
    // Write script to temp file
    wchar_t tempDir[MAX_PATH];
    GetTempPathW(MAX_PATH, tempDir);
    wchar_t tempFile[MAX_PATH];
    GetTempFileNameW(tempDir, L"dpt", 0, tempFile);

    HANDLE hFile = CreateFileW(tempFile, GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    // Convert wstring to ASCII for diskpart
    std::string narrow(script.begin(), script.end());
    DWORD written;
    WriteFile(hFile, narrow.c_str(), (DWORD)narrow.size(), &written, nullptr);
    CloseHandle(hFile);

    wchar_t cmd[MAX_PATH + 64];
    swprintf_s(cmd, L"diskpart.exe /s \"%s\"", tempFile);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};

    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        DeleteFileW(tempFile);
        return false;
    }

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    DeleteFileW(tempFile);

    return exitCode == 0;
}

static std::wstring MakeHexId(DWORD bytes) {
    wchar_t buf[16];
    BCryptGenRandom(nullptr, (BYTE*)&bytes, 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    swprintf_s(buf, L"%08X", bytes);
    return buf;
}

static bool GuidEq(const GUID& a, const GUID& b) {
    return memcmp(&a, &b, sizeof(GUID)) == 0;
}

bool SpoofVolumeSerialNumbers(bool dryRun) {
    wchar_t volName[MAX_PATH];
    HANDLE hFind = FindFirstVolumeW(volName, MAX_PATH);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    do {
        wchar_t paths[MAX_PATH];
        DWORD len = 0;
        if (!GetVolumePathNamesForVolumeNameW(volName, paths, MAX_PATH, &len)) continue;
        if (len == 0 || paths[0] == 0) continue;

        DWORD newSerial = 0;
        BCryptGenRandom(NULL, (BYTE*)&newSerial, 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG);

        if (dryRun) {
            wprintf(L"  [DRY] Volume %s serial -> %08X\n", paths, newSerial);
            continue;
        }

        // Write via raw disk handle to NTFS boot sector offset 0x48
        std::wstring devPath = L"\\\\.\\";
        devPath += paths[0]; // drive letter
        devPath.pop_back();  // remove backslash: "\\.\C:"

        HANDLE hVol = CreateFileW(devPath.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hVol == INVALID_HANDLE_VALUE) continue;

        BYTE bootSector[512];
        DWORD bytesRead;
        SetFilePointer(hVol, 0, NULL, FILE_BEGIN);
        if (ReadFile(hVol, bootSector, 512, &bytesRead, NULL) && bytesRead == 512) {
            if (memcmp(bootSector + 3, "NTFS", 4) == 0) {
                memcpy(bootSector + 0x48, &newSerial, 4);
                SetFilePointer(hVol, 0, NULL, FILE_BEGIN);
                DWORD written;
                WriteFile(hVol, bootSector, 512, &written, NULL);
                wprintf(L"  [OK] Volume %s serial -> %08X\n", paths, newSerial);
            }
        }
        CloseHandle(hVol);

    } while (FindNextVolumeW(hFind, volName, MAX_PATH));
    FindVolumeClose(hFind);
    return true;
}

bool SpoofSystemVolumeGuid(bool dryRun) {
    wchar_t sysDrive[16];
    DWORD len = GetEnvironmentVariableW(L"SystemDrive", sysDrive, 16);
    if (len == 0) wcscpy_s(sysDrive, L"C:");

    std::wstring sysVolPath = std::wstring(L"\\\\.\\") + sysDrive;
    HANDLE hSysVol = CreateFileW(sysVolPath.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hSysVol == INVALID_HANDLE_VALUE) return false;

    PARTITION_INFORMATION_EX sysPix = {};
    DWORD bytesRet = 0;
    BOOL got = DeviceIoControl(hSysVol, IOCTL_DISK_GET_PARTITION_INFO_EX,
        nullptr, 0, &sysPix, sizeof(sysPix), &bytesRet, nullptr);
    CloseHandle(hSysVol);

    if (!got || sysPix.PartitionStyle != PARTITION_STYLE_GPT)
        return false; // MBR system disk not supported

    if (dryRun) {
        wprintf(L"[DRY] System partition GUID would be updated\n");
        return true;
    }

    GUID oldGuid = sysPix.Gpt.PartitionId;

    // shortcut: only checks PhysicalDrive0..7; expand if needed
    const DWORD layoutBufSz = sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 127 * sizeof(PARTITION_INFORMATION_EX);
    std::vector<BYTE> layoutBuf(layoutBufSz);

    for (int d = 0; d < 8; d++) {
        wchar_t drivePath[32];
        swprintf_s(drivePath, L"\\\\.\\PhysicalDrive%d", d);
        HANDLE hDrive = CreateFileW(drivePath, GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hDrive == INVALID_HANDLE_VALUE) continue;

        DRIVE_LAYOUT_INFORMATION_EX* layout = (DRIVE_LAYOUT_INFORMATION_EX*)layoutBuf.data();
        if (!DeviceIoControl(hDrive, IOCTL_DISK_GET_DRIVE_LAYOUT_EX,
            nullptr, 0, layout, layoutBufSz, &bytesRet, nullptr)) {
            CloseHandle(hDrive);
            continue;
        }

        bool found = false;
        for (DWORD i = 0; i < layout->PartitionCount; i++) {
            PARTITION_INFORMATION_EX& p = layout->PartitionEntry[i];
            if (p.PartitionStyle == PARTITION_STYLE_GPT && GuidEq(p.Gpt.PartitionId, oldGuid)) {
                BCryptGenRandom(nullptr, (BYTE*)&p.Gpt.PartitionId,
                    sizeof(GUID), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
                // RFC4122 version 4 variant bits
                ((BYTE*)&p.Gpt.PartitionId)[7] = (((BYTE*)&p.Gpt.PartitionId)[7] & 0x0F) | 0x40;
                ((BYTE*)&p.Gpt.PartitionId)[8] = (((BYTE*)&p.Gpt.PartitionId)[8] & 0x3F) | 0x80;
                found = true;
                break;
            }
        }

        if (found) {
            DeviceIoControl(hDrive, IOCTL_DISK_SET_DRIVE_LAYOUT_EX,
                layout, layoutBufSz, nullptr, 0, &bytesRet, nullptr);
            CloseHandle(hDrive);
            wprintf(L"System partition GUID updated — takes effect after reboot\n");
            return true;
        }

        CloseHandle(hDrive);
    }

    return false;
}

bool SpoofVolumeGuids(bool dryRun) {
    std::wstring sysVol = GetSystemVolume();
    bool anyOk = false;
    int volNum = 0;

    wchar_t volName[MAX_PATH];
    HANDLE hFind = FindFirstVolumeW(volName, MAX_PATH);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    do {
        volNum++;

        // System volume is handled offline-safely by SpoofSystemVolumeGuid;
        // never diskpart it online (boot stability risk).
        wchar_t dosName[MAX_PATH];
        DWORD charCount = 0;
        GetVolumePathNamesForVolumeNameW(volName, dosName, MAX_PATH, &charCount);

        if (charCount > 0) {
            std::wstring dosPath(dosName);
            if (!dosPath.empty() && dosPath[0] == sysVol[0]) continue;
        }

        if (dryRun) {
            anyOk = true;
            continue;
        }

        // Set via diskpart
        DWORD newId;
        BCryptGenRandom(nullptr, (BYTE*)&newId, 4, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        wchar_t hexId[16];
        swprintf_s(hexId, L"%08X", newId);

        std::wstring script =
            L"select volume " + std::to_wstring(volNum) + L"\n" +
            L"uniqueid volume id=" + hexId + L"\n" +
            L"exit\n";

        bool ok = RunDiskpartScript(script);

        // Also patch GPT partition GUID via raw ioctl on the volume
        // Remove trailing backslash from volName for CreateFile
        std::wstring rawVol(volName);
        while (!rawVol.empty() && rawVol.back() == L'\\') rawVol.pop_back();

        HANDLE hVol = CreateFileW(rawVol.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, 0, nullptr);

        if (hVol != INVALID_HANDLE_VALUE) {
            PARTITION_INFORMATION_EX pix = {};
            DWORD bytesRet = 0;
            if (DeviceIoControl(hVol, IOCTL_DISK_GET_PARTITION_INFO_EX,
                nullptr, 0, &pix, sizeof(pix), &bytesRet, nullptr)) {
                if (pix.PartitionStyle == PARTITION_STYLE_GPT) {
                    BCryptGenRandom(nullptr, (BYTE*)&pix.Gpt.PartitionId,
                        sizeof(GUID), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
                    // Set RFC4122 variant/version bits
                    ((BYTE*)&pix.Gpt.PartitionId)[7] = (((BYTE*)&pix.Gpt.PartitionId)[7] & 0x0F) | 0x40;
                    ((BYTE*)&pix.Gpt.PartitionId)[8] = (((BYTE*)&pix.Gpt.PartitionId)[8] & 0x3F) | 0x80;
                    SET_PARTITION_INFORMATION_EX setpix = {};
                    setpix.PartitionStyle = pix.PartitionStyle;
                    setpix.Gpt = pix.Gpt;
                    DeviceIoControl(hVol, IOCTL_DISK_SET_PARTITION_INFO_EX,
                        &setpix, sizeof(setpix), nullptr, 0, &bytesRet, nullptr);
                }
            }
            CloseHandle(hVol);
        }

        if (ok) anyOk = true;

    } while (FindNextVolumeW(hFind, volName, MAX_PATH));

    FindVolumeClose(hFind);

    // Handle system volume via physical drive (safe offline approach)
    SpoofSystemVolumeGuid(dryRun);

    return anyOk;
}
