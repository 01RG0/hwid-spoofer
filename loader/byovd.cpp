/*
 * BYOVD: carrier-specific exploit primitives are intentionally left as stubs.
 * See README for documentation on implementing carrier-specific primitives.
 *
 * This module provides:
 *   1. Carrier driver loading via SCM
 *   2. Carrier device handle opening
 *   3. PE payload loading + manual-map scaffolding
 *
 * The actual kernel R/W primitives depend on the specific carrier's vulnerability.
 * This is a skeleton — the user supplies the carrier and its exploit code.
 */
#include "byovd.h"
#include "scm.h"
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <psapi.h>
#include <vector>

/*
 * TODOs — implement based on your carrier:
 *   - DEFINE_NEW_KERNEL_MEM: allocate kernel-mode memory
 *   - WRITE_KERNEL_MEM: write to kernel memory
 *   - READ_KERNEL_MEM: read from kernel memory (optional)
 *   - GET_KERNEL_BASE: resolve ntoskrnl base for import resolution
 *
 * Example for a hypothetical vulnerable driver:
 *   #define DEFINE_NEW_KERNEL_MEM(size) DeviceIoControl(hCarrier, MY_IOCTL_ALLOC, nullptr, 0, outPtr, size, &bytes, nullptr)
 *   #define WRITE_KERNEL_MEM(dst, src, sz) DeviceIoControl(hCarrier, MY_IOCTL_WRITE, src, sz, nullptr, 0, &bytes, nullptr)
 *   #define READ_KERNEL_MEM(src, dst, sz)  DeviceIoControl(hCarrier, MY_IOCTL_READ, src, sz, dst, sz, &bytes, nullptr)
 *   #define GET_KERNEL_BASE() GetKernelBaseAddress()
 */
#define DEFINE_NEW_KERNEL_MEM(size) ((PVOID)nullptr) // TODO: implement
#define WRITE_KERNEL_MEM(dst, src, sz) (false)         // TODO: implement
#define READ_KERNEL_MEM(src, dst, sz)  (false)         // TODO: implement
#define GET_KERNEL_BASE() ((PVOID)nullptr)             // TODO: implement

static bool ReadFileToBuffer(const std::wstring& path, std::vector<char>& buf) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }

    buf.resize((size_t)sz.QuadPart);
    DWORD read = 0;
    bool ok = ReadFile(h, buf.data(), (DWORD)buf.size(), &read, nullptr) && read == buf.size();
    CloseHandle(h);
    return ok;
}

static PIMAGE_NT_HEADERS64 GetNtHeaders(void* base) {
    auto dos = (PIMAGE_DOS_HEADER)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto nt = (PIMAGE_NT_HEADERS64)((char*)base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    return nt;
}

static void* GetKernelBaseAddress() {
    /* TODO: use carrier READ primitive orNtQuerySystemInformation
       Example: return GetKernelBaseFromCarrier(hCarrier); */
    return nullptr;
}

bool ByovdLoad(const std::wstring& carrierPath, const std::wstring& payloadPath) {
    printf("[byovd] loading carrier: %ws\n", carrierPath.c_str());

    // Step 1: load carrier driver
    if (!LoadDriver(carrierPath)) {
        printf("[byovd] failed to load carrier\n");
        return false;
    }

    // Step 2: open carrier device
    /* TODO: replace with actual carrier device path, e.g. L"\\\\.\\MyVulnDriver" */
    wchar_t carrierDevPath[MAX_PATH] = L"\\\\.\\HwidSpooferCarrier";
    HANDLE hCarrier = CreateFileW(carrierDevPath, GENERIC_READ | GENERIC_WRITE,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hCarrier == INVALID_HANDLE_VALUE) {
        printf("[byovd] CreateFileW on carrier device failed: %lu\n", GetLastError());
        UnloadDriver();
        return false;
    }
    printf("[byovd] carrier device opened\n");

    // Step 3: load PE into memory
    std::vector<char> peBuf;
    if (!ReadFileToBuffer(payloadPath, peBuf)) {
        printf("[byovd] failed to read payload: %ws\n", payloadPath.c_str());
        CloseHandle(hCarrier);
        UnloadDriver();
        return false;
    }

    auto nt = GetNtHeaders(peBuf.data());
    if (!nt) {
        printf("[byovd] invalid PE\n");
        CloseHandle(hCarrier);
        UnloadDriver();
        return false;
    }

    SIZE_T imgSize = nt->OptionalHeader.SizeOfImage;
    PVOID payloadBase = DEFINE_NEW_KERNEL_MEM((ULONG_PTR)imgSize);
    if (!payloadBase) {
        printf("[byovd] DEFINE_NEW_KERNEL_MEM failed — implement carrier primitives\n");
        CloseHandle(hCarrier);
        UnloadDriver();
        return false;
    }
    printf("[byovd] kernel memory allocated at %p, size 0x%llX\n", payloadBase, (unsigned long long)imgSize);

    // Step 4: copy PE headers
    if (!WRITE_KERNEL_MEM(payloadBase, peBuf.data(), nt->OptionalHeader.SizeOfHeaders)) {
        printf("[byovd] WRITE_KERNEL_MEM(headers) failed\n");
        CloseHandle(hCarrier);
        UnloadDriver();
        return false;
    }

    // Step 5: copy sections
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        if (sec[i].SizeOfRawData == 0) continue;
        PVOID dst = (PVOID)((ULONG_PTR)payloadBase + sec[i].VirtualAddress);
        PVOID src = peBuf.data() + sec[i].PointerToRawData;
        if (!WRITE_KERNEL_MEM(dst, src, sec[i].SizeOfRawData)) {
            printf("[byovd] WRITE_KERNEL_MEM(section %u) failed\n", i);
            CloseHandle(hCarrier);
            UnloadDriver();
            return false;
        }
    }

    // Step 6: resolve imports against ntoskrnl (TODO)
    printf("[byovd] import resolution against ntoskrnl not implemented — stub\n");

    // Step 7: call DriverEntry (TODO: pass proper DRIVER_OBJECT pointer via carrier)
    printf("[byovd] calling DriverEntry at %p... (stub)\n",
           (PVOID)((ULONG_PTR)payloadBase + nt->OptionalHeader.AddressOfEntryPoint));

    CloseHandle(hCarrier);

    // Step 8: unload carrier
    UnloadDriver();
    printf("[byovd] carrier unloaded\n");
    return true;
}
