#include "seeds.h"
#include <bcrypt.h>
#include <stdio.h>
#include <string>
#pragma comment(lib, "bcrypt.lib")

#define REG_PATH L"SYSTEM\\CurrentControlSet\\Services\\HwidSpoofer\\Seeds"

static BCRYPT_ALG_HANDLE s_rngAlg = nullptr;

static bool RngOpen() {
    if (s_rngAlg) return true;
    return BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&s_rngAlg, BCRYPT_RNG_ALGORITHM, nullptr, 0));
}

static bool RandBytes(void* buf, ULONG len) {
    return RngOpen() && BCRYPT_SUCCESS(BCryptGenRandom(s_rngAlg, (PUCHAR)buf, len, 0));
}

// Format 16 random bytes as a GUID string: {XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}
static std::wstring RandomGuid() {
    BYTE b[16];
    if (!RandBytes(b, 16)) return L"";
    wchar_t buf[48];
    swprintf_s(buf, L"{%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
        b[0],b[1],b[2],b[3], b[4],b[5], b[6],b[7],
        b[8],b[9], b[10],b[11],b[12],b[13],b[14],b[15]);
    return buf;
}

bool GenerateAndWriteSeeds() {
    if (!RngOpen()) return false;

    // --- generate all seed data ---
    std::wstring boardSerial   = RandomGuid();
    std::wstring biosSerial    = RandomGuid();
    std::wstring chassisSerial = RandomGuid();
    std::wstring systemUUID    = RandomGuid();
    std::wstring gpuUUID       = RandomGuid();

    BYTE edidSerial[8];
    if (!RandBytes(edidSerial, 8)) return false;

    // TPM2B_PUBLIC skeleton: 2-byte size + blob; set algType=0x0023 (TPM_ALG_RSA) at bytes 2-3
    BYTE tpmEkBlob[280] = {};
    if (!RandBytes(tpmEkBlob, 280)) return false;
    tpmEkBlob[0] = 0x01; tpmEkBlob[1] = 0x16; // size = 278
    tpmEkBlob[2] = 0x00; tpmEkBlob[3] = 0x23; // TPM_ALG_RSA
    tpmEkBlob[4] = 0x00; tpmEkBlob[5] = 0x0B; // TPM_ALG_SHA256 nameAlg
    tpmEkBlob[6] = 0x00; tpmEkBlob[7] = 0x06; // fixedTPM|fixedParent objectAttributes (high byte)

    DWORD cpuStepping;
    if (!RandBytes(&cpuStepping, 4)) return false;
    cpuStepping &= 0xF; // only low 4 bits meaningful

    DWORD pcieSubsys;
    if (!RandBytes(&pcieSubsys, 4)) return false;

    BYTE btAddr[6];
    if (!RandBytes(btAddr, 6)) return false;
    btAddr[0] |= 0x02; // locally-administered bit

    // --- write to registry ---
    HKEY hKey;
    DWORD disp;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, REG_PATH, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &hKey, &disp) != ERROR_SUCCESS)
        return false;

    auto ws = [&](const wchar_t* name, const std::wstring& val) {
        return RegSetValueExW(hKey, name, 0, REG_SZ,
            (const BYTE*)val.c_str(), (DWORD)((val.size()+1)*sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    auto wb = [&](const wchar_t* name, const BYTE* data, DWORD len) {
        return RegSetValueExW(hKey, name, 0, REG_BINARY, data, len) == ERROR_SUCCESS;
    };
    auto wd = [&](const wchar_t* name, DWORD val) {
        return RegSetValueExW(hKey, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val)) == ERROR_SUCCESS;
    };

    bool ok = ws(L"BoardSerial",   boardSerial)
           && ws(L"BiosSerial",    biosSerial)
           && ws(L"ChassisSerial", chassisSerial)
           && ws(L"SystemUUID",    systemUUID)
           && ws(L"GpuUUID",       gpuUUID)
           && wb(L"EdidSerial",    edidSerial, 8)
           && wb(L"TpmEkBlob",     tpmEkBlob, 280)
           && wd(L"CpuStepping",   cpuStepping)
           && wd(L"PcieSubsysBase",pcieSubsys)
           && wb(L"BluetoothAddr", btAddr, 6);

    RegCloseKey(hKey);
    BCryptCloseAlgorithmProvider(s_rngAlg, 0);
    s_rngAlg = nullptr;
    return ok;
}

static void PrintHex(const BYTE* data, DWORD len) {
    for (DWORD i = 0; i < len; i++) printf("%02X", data[i]);
}

static bool Sha256(const BYTE* data, DWORD len, BYTE out[32]) {
    BCRYPT_ALG_HANDLE hAlg;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
        return false;
    BCRYPT_HASH_HANDLE hHash;
    bool ok = BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0)) &&
              BCRYPT_SUCCESS(BCryptHashData(hHash, (PUCHAR)data, len, 0)) &&
              BCRYPT_SUCCESS(BCryptFinishHash(hHash, out, 32, 0));
    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

bool PrintSeedHashes() {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, REG_PATH, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        printf("[seeds] registry key not found\n");
        return false;
    }

    auto hashStr = [&](const wchar_t* name) {
        wchar_t val[128]; DWORD sz = sizeof(val); DWORD type;
        if (RegQueryValueExW(hKey, name, nullptr, &type, (BYTE*)val, &sz) != ERROR_SUCCESS) return;
        BYTE hash[32];
        if (Sha256((BYTE*)val, sz, hash)) {
            wprintf(L"  %-20s ", name); PrintHex(hash, 32); printf("\n");
        }
    };
    auto hashBin = [&](const wchar_t* name) {
        BYTE val[280]; DWORD sz = sizeof(val); DWORD type;
        if (RegQueryValueExW(hKey, name, nullptr, &type, val, &sz) != ERROR_SUCCESS) return;
        BYTE hash[32];
        if (Sha256(val, sz, hash)) {
            wprintf(L"  %-20s ", name); PrintHex(hash, 32); printf("\n");
        }
    };
    auto hashDw = [&](const wchar_t* name) {
        DWORD val; DWORD sz = sizeof(val); DWORD type;
        if (RegQueryValueExW(hKey, name, nullptr, &type, (BYTE*)&val, &sz) != ERROR_SUCCESS) return;
        BYTE hash[32];
        if (Sha256((BYTE*)&val, 4, hash)) {
            wprintf(L"  %-20s ", name); PrintHex(hash, 32); printf("\n");
        }
    };

    printf("[seeds] SHA-256 hashes:\n");
    hashStr(L"BoardSerial");   hashStr(L"BiosSerial");
    hashStr(L"ChassisSerial"); hashStr(L"SystemUUID"); hashStr(L"GpuUUID");
    hashBin(L"EdidSerial");    hashBin(L"TpmEkBlob");
    hashBin(L"BluetoothAddr");
    hashDw(L"CpuStepping");    hashDw(L"PcieSubsysBase");

    RegCloseKey(hKey);
    return true;
}
