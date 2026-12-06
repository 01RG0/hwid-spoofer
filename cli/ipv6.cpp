#include "ipv6.h"
#include <windows.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

bool RotateIPv6TemporaryAddresses() {
    ULONG bufSize = 15000;
    std::vector<BYTE> buf(bufSize);
    PIP_ADAPTER_ADDRESSES addrs = (PIP_ADAPTER_ADDRESSES)buf.data();

    ULONG ret = GetAdaptersAddresses(AF_INET6,
        GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
        nullptr, addrs, &bufSize);

    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufSize);
        addrs = (PIP_ADAPTER_ADDRESSES)buf.data();
        ret = GetAdaptersAddresses(AF_INET6,
            GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
            nullptr, addrs, &bufSize);
    }

    if (ret != NO_ERROR) return false;

    bool anyDeleted = false;
    std::vector<MIB_UNICASTIPADDRESS_ROW> toDelete;

    for (auto* a = addrs; a; a = a->Next) {
        for (auto* ua = a->FirstUnicastAddress; ua; ua = ua->Next) {
            // IpSuffixOriginRandom = 3 — temporary/privacy address
            if (ua->SuffixOrigin == IpSuffixOriginRandom) {
                MIB_UNICASTIPADDRESS_ROW row = {};
                InitializeUnicastIpAddressEntry(&row);
                row.InterfaceIndex = a->IfIndex;
                row.InterfaceLuid = a->Luid;
                row.Address = *(SOCKADDR_INET*)ua->Address.lpSockaddr;
                toDelete.push_back(row);
            }
        }
    }

    for (auto& row : toDelete) {
        if (DeleteUnicastIpAddressEntry(&row) == NO_ERROR) {
            anyDeleted = true;
        }
    }

    // Trigger fresh temporary address generation by cycling privacy extensions
    // netsh interface ipv6 set privacy state=disabled / enabled
    // We do it programmatically via registry
    if (anyDeleted) {
        // Toggle UseTemporaryAddresses to force new address generation
        HKEY hk;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\Tcpip6\\Parameters",
            0, KEY_SET_VALUE | KEY_READ, &hk) == ERROR_SUCCESS)
        {
            DWORD val = 0;
            RegSetValueExW(hk, L"UseTemporaryAddresses", 0, REG_DWORD,
                (BYTE*)&val, sizeof(val));
            val = 2; // default: enabled
            RegSetValueExW(hk, L"UseTemporaryAddresses", 0, REG_DWORD,
                (BYTE*)&val, sizeof(val));
            RegCloseKey(hk);
        }
    }

    return anyDeleted;
}
