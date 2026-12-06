# cli — C++ Orchestrator

WinAPI binary. Handles IOCTL-based storage serial spoofing, diskpart volume GUID reassignment, and orchestrates core/ and driver/ layers.

Requires Administrator. Build with MSVC or Clang-cl.

## Files

```
cli/
├── main.cpp          entry point, arg parsing, run sequence
├── storage.cpp       NVMe/SSD/HDD serial read + registry spoof
├── storage.h
├── volume.cpp        diskpart wrapper — reassigns Volume/Partition GUIDs
├── volume.h
├── mft.cpp           raw NTFS $LogFile zero + $MFT timestamp patch
├── mft.h
├── ipv6.cpp          IPv6 temporary address enable + rotate
├── ipv6.h
├── mac.cpp           native MAC spoof (no PowerShell dependency)
├── mac.h
├── registry.cpp      native registry ID randomize (mirrors core/)
├── registry.h
├── process.cpp       runs core Spoofer.psm1 as subprocess
├── process.h
└── CMakeLists.txt
```

## What cli Owns

| Target | Method |
|--------|--------|
| NVMe controller serial | `IOCTL_STORAGE_QUERY_PROPERTY` → `StorageDeviceProperty` → write spoof value to `HKLM\SYSTEM\CurrentControlSet\Enum\<device>\Device Parameters` |
| SSD / HDD serial | Same IOCTL path, `SerialNumberOffset` in `STORAGE_DEVICE_DESCRIPTOR` |
| Volume GUID (non-system) | Pipes `select disk N` + `uniqueid disk id=<random>` to `diskpart.exe` |
| Partition GUID | `SetDiskAttributes` + GPT partition entry rewrite via `IOCTL_DISK_SET_PARTITION_INFO_EX` |
| NTFS $MFT & $LogFile | Raw disk handle via `\\.\C:` + `FSCTL_GET_NTFS_FILE_RECORD` → patch `$STANDARD_INFORMATION` timestamps on target entries; zero `$LogFile` via `FSCTL_SET_ZERO_DATA` |
| IPv6 temporary address | `GetAdaptersAddresses` to find temporary addrs + `DeleteUnicastIpAddressEntry` to drop them; `SetNetIPv6Protocol` enables fresh temp addr generation |

## Storage Serial Spoof Detail

Windows doesn't let you write a fake serial directly to the drive. The spoof works at the WMI/Win32_DiskDrive query layer:

1. Read real serial via `IOCTL_STORAGE_QUERY_PROPERTY` (we store it so we can restore)
2. Write a randomized serial string to the device's registry enum key under `FriendlyName` and `HardwareID`
3. Invalidate the WMI cache (`winmgmt /resetrepository` or targeted namespace flush) so `Win32_DiskDrive.SerialNumber` returns the new value

> Real SMART serial on the physical controller is unchanged. Tools reading raw SMART (CrystalDiskInfo, firmware flash utils) see the real one. Software using WMI/Win32 (most apps) sees the spoof.

## Args

```
spoofer.exe [options]

  --all             run everything (storage + volume + mft + ipv6 + registry + mac + core)
  --storage         IOCTL serial spoof only
  --volume          Volume/Partition GUID reassign only
  --mft             NTFS $LogFile zero + $MFT timestamp patch only
  --ipv6            IPv6 temporary address rotate only
  --registry        registry identity only
  --mac             MAC spoof only
  --traces          filesystem trace cleanup only
  --restore         restore from backup written at last spoof run
  --no-core         skip launching core/ PowerShell module
  --dry-run         print what would change, write nothing
```

## Build

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Output: `build/Release/spoofer.exe`

Requires Windows SDK 10.0.22621+. No external dependencies.
