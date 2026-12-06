#include "scm.h"
#include <windows.h>
#include <stdio.h>

#define DRIVER_NAME L"HwidSpoofer"
#define DRIVER_DISP L"HWID Spoofer Driver"

bool LoadDriver(const std::wstring& driverPath) {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!hScm) {
        printf("[scm] OpenSCManager failed: %lu\n", GetLastError());
        return false;
    }

    SC_HANDLE hSvc = CreateServiceW(hScm, DRIVER_NAME, DRIVER_DISP,
        SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
        SERVICE_ERROR_NORMAL, driverPath.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr);

    if (!hSvc) {
        if (GetLastError() == ERROR_SERVICE_EXISTS) {
            hSvc = OpenServiceW(hScm, DRIVER_NAME, SERVICE_ALL_ACCESS);
        }
        if (!hSvc) {
            printf("[scm] Create/OpenService failed: %lu\n", GetLastError());
            CloseServiceHandle(hScm);
            return false;
        }
    }

    if (!StartServiceW(hSvc, 0, nullptr)) {
        if (GetLastError() != ERROR_SERVICE_ALREADY_RUNNING) {
            printf("[scm] StartService failed: %lu\n", GetLastError());
            CloseServiceHandle(hSvc);
            CloseServiceHandle(hScm);
            return false;
        }
    }

    printf("[scm] driver loaded successfully\n");
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return true;
}

bool UnloadDriver() {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!hScm) {
        printf("[scm] OpenSCManager failed: %lu\n", GetLastError());
        return false;
    }

    SC_HANDLE hSvc = OpenServiceW(hScm, DRIVER_NAME, SERVICE_ALL_ACCESS);
    if (!hSvc) {
        printf("[scm] OpenService failed: %lu\n", GetLastError());
        CloseServiceHandle(hScm);
        return false;
    }

    SERVICE_STATUS st;
    if (!ControlService(hSvc, SERVICE_CONTROL_STOP, &st)) {
        printf("[scm] ControlService(STOP) failed: %lu\n", GetLastError());
    } else {
        printf("[scm] driver stopped\n");
    }

    if (!DeleteService(hSvc)) {
        printf("[scm] DeleteService failed: %lu\n", GetLastError());
    } else {
        printf("[scm] driver deleted\n");
    }

    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return true;
}

bool IsDriverRunning() {
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return false;

    SC_HANDLE hSvc = OpenServiceW(hScm, DRIVER_NAME, SERVICE_QUERY_STATUS);
    if (!hSvc) { CloseServiceHandle(hScm); return false; }

    SERVICE_STATUS st = {};
    bool running = QueryServiceStatus(hSvc, &st) && st.dwCurrentState == SERVICE_RUNNING;

    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    return running;
}
