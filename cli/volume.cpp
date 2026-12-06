#include "volume.h"
#include <windows.h>
#include <winioctl.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string>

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

bool SpoofVolumeGuids(bool dryRun) {
    std::wstring sysVol = GetSystemVolume();
    bool anyOk = false;
    int volNum = 0;

    wchar_t volName[MAX_PATH];
    HANDLE hFind = FindFirstVolumeW(volName, MAX_PATH);
    if (hFind == INVALID_HANDLE_VALUE) return false;

    do {
        volNum++;

        // Skip system drive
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
    return anyOk;
}
