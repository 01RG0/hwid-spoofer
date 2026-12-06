#include "testsign.h"
#include <windows.h>
#include <stdio.h>
#include <shellapi.h>

static bool RunBcdedit(const wchar_t* args) {
    wchar_t cmd[256];
    swprintf_s(cmd, L"bcdedit /set testsigning %s", args);

    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = L"cmd.exe";
    sei.lpParameters = cmd;
    sei.nShow = SW_HIDE;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;

    if (!ShellExecuteExW(&sei)) {
        printf("[testsign] failed to launch bcdedit (error=%lu)\n", GetLastError());
        return false;
    }

    DWORD exitCode = 1;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        GetExitCodeProcess(sei.hProcess, &exitCode);
        CloseHandle(sei.hProcess);
    }

    if (exitCode != 0) {
        printf("[testsign] bcdedit returned exit code %lu\n", exitCode);
        return false;
    }
    return true;
}

static void PromptReboot() {
    printf("\n[testsign] Reboot required. Reboot now? [y/N]: ");
    int ch = getchar();
    if (ch == 'y' || ch == 'Y') {
        printf("[testsign] Initiating reboot...\n");
        if (!InitiateSystemShutdownW(nullptr, nullptr, 0, TRUE, TRUE)) {
            printf("[testsign] InitiateSystemShutdownW failed: %lu\n", GetLastError());
        }
    }
}

bool EnableTestSigning() {
    printf("[testsign] Enabling test signing...\n");
    if (RunBcdedit(L"on")) {
        printf("[testsign] Test signing enabled.\n");
        PromptReboot();
        return true;
    }
    return false;
}

bool DisableTestSigning() {
    printf("[testsign] Disabling test signing...\n");
    if (RunBcdedit(L"off")) {
        printf("[testsign] Test signing disabled.\n");
        PromptReboot();
        return true;
    }
    return false;
}
