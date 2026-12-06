# HWID Spoofer

Full hardware identity refresh for Windows. Replaces every machine-unique identifier that anti-cheat software, DRM systems, and fingerprinting platforms read — from registry GUIDs down to SMBIOS DMI tables and PCIe subsystem IDs — without permanently modifying hardware.

---

## Architecture

```
┌─────────────────────────────────────────────────────────────┐
│  core/  PowerShell module                                   │
│  Registry GUIDs · MAC · IPv6 · ARP · Event logs · Amcache  │
│  Enum history · Credential tokens · USN journal · Prefetch  │
│  Shadow copies · UPnP/SSDP cache · Backup/restore · Session │
├─────────────────────────────────────────────────────────────┤
│  cli/  C++ binary (WinAPI)                                  │
│  NVMe/SSD/HDD serial · Volume/Partition GUIDs · Boot GUIDs  │
│  NTFS $MFT/$LogFile · IPv6 rotate · TUI orchestrator        │
├─────────────────────────────────────────────────────────────┤
│  driver/  WDM kernel driver                                 │
│  SMBIOS/DMI · PCIe SUBSYS_ · ACPI/UEFI NVRAM · CPUID shim  │
│  GPU UUID · Monitor EDID · RAM SPD · USB · Bluetooth        │
│  Audio instance paths · TPM EK · MountManager · NIC · RAID  │
│  USB cached serials                                         │
├─────────────────────────────────────────────────────────────┤
│  loader/  Driver loader                                     │
│  Test-sign · BYOVD · DSE patch · Seed generation · Session  │
└─────────────────────────────────────────────────────────────┘
```

Each layer is usable independently. `core/` runs with zero build requirements. The driver adds firmware-level coverage that user-mode cannot reach.

---

## Coverage

### Hardware — Kernel Driver

| Target | Method | Status |
|--------|--------|--------|
| SMBIOS UUID, board serial, BIOS serial, chassis serial | DMI table intercept via `NtQuerySystemInformation` hook (Types 0/1/2/3/17) | ✅ |
| PCIe bus topology — NVMe, USB HC, audio, Ethernet, Wi-Fi | PnP HardwareID patch via `IoSetDevicePropertyData`; randomizes `SUBSYS_` only, keeps `VEN_`/`DEV_` | ✅ |
| GPU serial / UUID | PCIe display adapter PDO filter + `DxgkDdiQueryAdapterInfo` intercept | ✅ |
| Monitor EDID (manufacturer, product code, serial) | DDC/CI device stack filter; checksum recalculated | ✅ |
| RAM DIMM serials | SMBIOS Type 17 (via SMBIOS hook) + SMBus SPD `IOCTL_SMBUS_ACCESS` intercept | ✅ |
| USB hardware IDs (mice, keyboards, controllers) | PnP arrival callback + `IoSetDevicePropertyData` on USB PDOs | ✅ |
| Cached USB device serials | USB serial cache intercept (`usbstor` / `usbccgp` descriptor cache) | ✅ |
| Bluetooth adapter MAC + hardware IDs | BTH PDO filter — `DEVPKEY_Bluetooth_DeviceAddress` + HardwareID patch | ✅ |
| Audio device instance paths | PnP notification on `KSCATEGORY_AUDIO`; patches GUID suffix in `DEVPKEY_Device_InstanceId` | ✅ |
| ACPI tables (RSDT, XSDT, FACP, BGRT) | `NtQuerySystemInformation(SystemFirmwareTableInformation)` ACPI provider intercept | ✅ |
| UEFI NVRAM variables / EFI UUIDs | `ExSetFirmwareEnvironmentVariable` — randomizes `PlatformLang`, `CurrentMCS`, board `SerialNumber` vars | ✅ |
| ExpBootEnvironmentInformation | UEFI NVRAM intercept — boot environment GUID fields patched | ✅ |
| MountManager volume UUIDs | `MountManager` device stack filter — `IOCTL_MOUNTMGR_QUERY_POINTS` response patched | ✅ |
| NIC hardware identity (storahci path / onboard NIC serials) | NIC PDO filter — hardware serial property override | ✅ |
| storahci RaidUnit serial | `RaidUnit` device stack filter — `IOCTL_STORAGE_QUERY_PROPERTY` response patched for AHCI controllers | ✅ |
| CPU microcode version / CPUID stepping | Hypervisor shim (VMXON) — `VM_EXIT_REASON_CPUID` handler patches leaves `0x1` and `0x4` | ✅ |
| TPM 2.0 EK (fTPM / AMD fTPM / Intel PTT) | TPM device stack filter — `TPM_CC_ReadPublic` returns seeded-random `TPM2B_PUBLIC` blob | ⚠️ partial |

> TPM partial: EK blob as a UID is spoofed. Chain validation against AMD/Intel root CA intentionally fails.

---

### Storage & Volumes — CLI

| Target | Method | Status |
|--------|--------|--------|
| NVMe / SSD / HDD controller serials | `IOCTL_STORAGE_QUERY_PROPERTY` read + registry enum key `HardwareID`/`FriendlyName` patch + WMI cache flush | ✅ |
| Volume / Partition GUIDs (non-system) | `diskpart uniqueid` + `IOCTL_DISK_SET_PARTITION_INFO_EX` for GPT partition entries | ✅ |
| Boot GUIDs (BCD store entries) | BCD store manipulation via `bcdedit` + registry patch on `HKLM\BCD00000000` | ✅ |
| NTFS $MFT & $LogFile metadata | Raw disk IOCTL — zero `$LogFile` via `FSCTL_SET_ZERO_DATA`, patch `$STANDARD_INFORMATION` timestamps in `$MFT` | ✅ |

---

### Registry & Filesystem — Core (PowerShell)

| Target | Method | Status |
|--------|--------|--------|
| MachineGuid, HwProfileGuid | Registry write | ✅ |
| ProductId, InstallDate | Registry write (BuildLabEx untouched — breaks WU) | ✅ |
| SQMClient MachineId | `HKLM\SOFTWARE\Microsoft\SQMClient\MachineId` | ✅ |
| MountedDevices partition signatures | Registry wipe + rebuild from current mounts on reboot | ✅ |
| `HKLM\CurrentControlSet\Enum` device history | Selective purge of disconnected device entries | ✅ |
| Amcache.hve (SHA-1 hashes, file paths, timestamps) | Hive unload → entry purge → unload; hive structure preserved | ✅ |
| AppCompatCache / Shimcache | Registry key delete + re-create empty | ✅ |
| Windows Event Logs (System, Security, Application) | `wevtutil cl` + targeted Event ID scrub (7045, 7000, 6005/6006, 4688) | ✅ |
| System Volume Shadow Copies | VSS snapshot enumeration + deletion via `IVssBackupComponents` | ✅ |
| UPnP/SSDP device cache (USNs) | SSDP service cache flush + `%LOCALAPPDATA%\Microsoft\Windows\UPnP` wipe | ✅ |
| Files containing HWIDs (device_*.json, cached manifests) | Pattern sweep of `%APPDATA%` and `%LOCALAPPDATA%` | ✅ |
| Prefetch, Temp (all 4 paths), ProgramData cache | File delete | ✅ |
| AppData / LocalAppData token & device cache | Targeted path sweep | ✅ |
| Driver store .sys leftovers | `System32\drivers\*.tmp` purge | ✅ |
| USN Journal | `fsutil usn deletejournal /d C:` + recreate | ✅ |
| Windows Credential Manager (Xbox / MS Store tokens) | `cmdkey /delete` sweep + `CredDelete` via PS interop | ✅ |

---

### Network — Core + CLI

| Target | Method | Status |
|--------|--------|--------|
| MAC — Ethernet + Wi-Fi | NIC registry `NetworkAddress` + inline adapter reset | ✅ |
| Bluetooth adapter MAC | Handled by driver layer (BTH address property) | ✅ |
| IPv6 temporary address | `Set-NetIPv6Protocol -UseTemporaryAddresses Enabled` + rotate | ✅ |
| ARP cache / gateway neighbor MAC | `arp -d *` flush + static entry with randomized neighbor MAC | ✅ |
| Router MACs (cached neighbor table) | Gateway ARP entry replaced with randomly generated locally-administered MAC | ✅ |
| Public IP / ISP ASN | Out of scope — requires VPN/proxy | ❌ |

---

### Account — Core

| Target | Method | Status |
|--------|--------|--------|
| Windows Credential Manager tokens | `CredDelete` sweep — `MicrosoftOffice*`, `Xbox*`, `MSA*`, `WindowsLive*`, `virtualapp/didlogical` | ✅ |
| Xbox / Microsoft Store session tokens | Flush `%LOCALAPPDATA%\Packages\Microsoft.GamingApp_*\AC\TokenBroker\Accounts\*` | ✅ |

---

## Requirements

### System Requirements

| Requirement | Detail |
|-------------|--------|
| OS | Windows 10 1903+ or Windows 11 (x64 only) |
| Privileges | Administrator required for all layers |
| CPU | VMX-capable for CPUID shim (all modern x86-64 CPUs); driver skips VMXON gracefully if not available or if already virtualized |
| Driver loading | Test-signed boot **or** BYOVD carrier (user-supplied) **or** DSE patch |
| Hyper-V / WSL2 / VBS | Incompatible with CPUID shim only; all other driver features work normally |

### Build Requirements

| Component | Tool | Version | Notes |
|-----------|------|---------|-------|
| `core/` | PowerShell | 5.1+ | Built-in on Win 10/11 |
| `cli/` | MSVC or Clang-cl | VS 2022+ | |
| `cli/` | CMake | 3.20+ | |
| `cli/` | Windows SDK | 10.0.22621+ | |
| `driver/` | WDK | 10.0.22621+ | Must match SDK version exactly |
| `driver/` | Visual Studio | 2022 | "Desktop development with C++" workload |
| `loader/` | MSVC | VS 2022+ | |
| `loader/` | CMake | 3.20+ | |

---

## Quick Start

### Option A — PowerShell only (no driver, no build)

Covers registry, MAC, event logs, Amcache, shadow copies, UPnP cache, credentials. No build toolchain needed.

```powershell
# Run as Administrator
cd hwid-spoofer
Import-Module .\core\Spoofer.psm1
Invoke-FullSpoof
```

### Option B — Interactive TUI

The CLI binary includes a full-screen interactive TUI for toggling individual spoof targets.

```
# Run as Administrator — build cli/ first (see Building section)
spoofer.exe --tui
```

### Option C — Full spoof (all layers)

1. Build `cli/` and `loader/`:

```bash
cd cli  && cmake -B build -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release
cd loader && cmake -B build -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release
```

2. Build `driver/` (Developer Command Prompt for VS 2022 with WDK):

```bash
cd driver && cmake -B build -S . -DCMAKE_BUILD_TYPE=Release && cmake --build build --config Release
```

3. Enable test signing (or use BYOVD — see [Loading the Driver](#loading-the-driver)):

```
loader\build\Release\loader.exe --enable-testsign
# Reboot when prompted
```

4. After reboot — generate seeds, load driver, run CLI, run PowerShell core:

```powershell
# Generate fresh random identity seeds
loader\build\Release\loader.exe --reseed

# Load the driver
loader\build\Release\loader.exe --load driver\build\Release\spoofer.sys

# Spoof storage serials, volume GUIDs, boot GUIDs, MFT
cli\build\Release\spoofer.exe --all

# Spoof registry, MACs, event logs, filesystem traces (via core/)
# spoofer.exe --all calls core/ automatically unless --no-core is passed
```

---

## Building

### cli/ — spoofer.exe

```bash
cd cli
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
# Output: cli/build/Release/spoofer.exe
```

Requires Windows SDK 10.0.22621+. No external dependencies.

### loader/ — loader.exe

```bash
cd loader
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
# Output: loader/build/Release/loader.exe
```

### driver/ — spoofer.sys

Must be built from a **Developer Command Prompt for VS 2022** with WDK installed.

```
# Start → "Developer Command Prompt for VS 2022"
cd driver
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
# Output: driver/build/Release/spoofer.sys
#         driver/build/Release/spoofer.inf
```

WDK version must match the Windows SDK version. Mismatched versions produce linker errors against `ntoskrnl.lib`.

---

## Loading the Driver

### Method A — Test Signing (simplest)

```
# Step 1: Enable test signing
loader.exe --enable-testsign
# Reboot when prompted

# Step 2 (after reboot): Load driver
loader.exe --reseed
loader.exe --load ..\driver\build\Release\spoofer.sys
```

**Note:** Test signing leaves a visible "Test Mode" watermark in the bottom-right corner of the desktop. Removal is out of scope for this project.

To disable and clean up:

```
loader.exe --unload
loader.exe --disable-testsign
# Reboot when prompted
```

### Method B — BYOVD (no test-sign watermark)

Uses a legitimately-signed but vulnerable driver to gain a kernel read/write primitive, then manually maps `spoofer.sys` without going through SCM.

The carrier driver is **not bundled** — supply a `.sys` from the known-vulnerable driver list (examples: `RTCore64.sys`, `gdrv.sys`).

```
loader.exe --byovd --carrier C:\path\to\carrier.sys --load ..\driver\build\Release\spoofer.sys
```

The loader: loads the carrier via SCM, exploits its vulnerability to get a kernel R/W primitive, manually maps `spoofer.sys`, resolves imports against `ntoskrnl`, calls `DriverEntry`, then unloads the carrier.

### Method C — DSE Bypass

Temporarily patches `g_CiEnabled` in `CI.dll` / `CiOptions` in `ntoskrnl` to disable Driver Signature Enforcement for the duration of the load. Requires an existing kernel R/W primitive (e.g., from a previous BYOVD load).

```
loader.exe --dse-patch --load ..\driver\build\Release\spoofer.sys
```

---

## Usage

### Interactive TUI

Launch the full-screen TUI for per-target control:

```
spoofer.exe --tui
```

```
╔══════════════════════════════════════════════════╗
║           HWID Spoofer  —  Select targets        ║
╠══════════════════════════════════════════════════╣
║  [x] Storage serials (NVMe / SSD / HDD)          ║
║  [x] Volume & partition GUIDs                    ║
║  [x] Boot GUIDs (BCD)                            ║
║  [x] NTFS $MFT / $LogFile                        ║
║  [x] IPv6 temporary address                      ║
║  [x] Registry identity (via core/)               ║
║  [x] MAC addresses (via core/)                   ║
║  [x] Event logs & traces (via core/)             ║
║  [x] Shadow copies                               ║
║  [x] UPnP/SSDP cache                            ║
║  [x] Account tokens                              ║
╠══════════════════════════════════════════════════╣
║  [Space] toggle  [A] all  [N] none  [Enter] run  ║
╚══════════════════════════════════════════════════╝
```

### CLI Reference

#### spoofer.exe

| Flag | Action |
|------|--------|
| `--all` | Run everything — storage, volume, boot GUIDs, MFT, IPv6, registry, MAC, core/ |
| `--storage` | IOCTL serial spoof only (NVMe/SSD/HDD) |
| `--volume` | Volume/Partition GUID reassign only |
| `--bootguid` | BCD boot GUID rotation only |
| `--mft` | NTFS `$LogFile` zero + `$MFT` timestamp patch only |
| `--ipv6` | IPv6 temporary address rotate only |
| `--registry` | Registry identity only |
| `--mac` | MAC spoof only |
| `--traces` | Filesystem trace cleanup only |
| `--restore` | Restore from backup written at last spoof run |
| `--no-core` | Skip launching `core/` PowerShell module |
| `--dry-run` | Print what would change, write nothing |
| `--tui` | Launch interactive full-screen TUI |

#### loader.exe

| Flag | Action |
|------|--------|
| `--load <path>` | Load and start the driver |
| `--unload` | Stop and remove the driver service |
| `--reseed` | Generate new random seeds (requires driver reload to take effect) |
| `--enable-testsign` | Run `bcdedit /set testsigning on`, prompt reboot |
| `--disable-testsign` | Run `bcdedit /set testsigning off`, prompt reboot |
| `--byovd` | Use BYOVD path (requires `--carrier`) |
| `--carrier <path>` | Path to BYOVD carrier `.sys` |
| `--dse-patch` | Use DSE bypass path |
| `--status` | Print current load state and active seed hashes |
| `--session-start` | Start a spoof session (saves snapshot, runs reseed + load) |
| `--session-stop` | Restore original identity and unload driver |

---

### PowerShell Module

```powershell
Import-Module .\core\Spoofer.psm1
```

| Function | Description |
|----------|-------------|
| `Invoke-FullSpoof` | Runs all modules in order — full identity refresh |
| `Set-RegistryIdentity` | Randomizes `MachineGuid`, `HwProfileGuid`, `ProductId`, `InstallDate`, `SQMClient MachineId`, wipes `MountedDevices` |
| `Set-MacAddresses` | Spoofs MAC on all physical adapters + inline disable/enable reset |
| `Set-IPv6Temporary` | Enables temporary IPv6 addresses + rotates the current one |
| `Clear-ArpCache` | Flushes ARP table, sets randomized static entry for default gateway |
| `Clear-Traces` | Prefetch, all Temp paths, USN journal reset, AppData cache sweep, driver `.sys` temps |
| `Clear-EventLogs` | Clears System/Security/Application logs; scrubs Event IDs 7045, 7000, 6005/6006, 4688 |
| `Clear-ExecutionHistory` | Amcache.hve entry purge + AppCompatCache / Shimcache wipe |
| `Clear-DeviceEnum` | Prunes disconnected device entries from `CurrentControlSet\Enum` |
| `Clear-AccountTokens` | Credential Manager sweep + Xbox/MS Store `TokenBroker` folder flush |
| `Clear-ShadowCopies` | Enumerates and deletes all VSS shadow copies via `IVssBackupComponents` |
| `Clear-UPnPCache` | Flushes SSDP service cache + wipes `%LOCALAPPDATA%\Microsoft\Windows\UPnP` |
| `Invoke-HwidScan` | Scans and reports all spoofable identifiers and their current values (read-only audit) |
| `Export-IdentitySnapshot` | Saves current identity values to `%ProgramData%\HwidSpoofer\backup-<timestamp>.json` |
| `Import-IdentitySnapshot` | Restores identity from a snapshot file |
| `Start-SpoofSession` | Saves a snapshot, then runs `Invoke-FullSpoof` — equivalent to VPN "connect" |
| `Stop-SpoofSession` | Restores from the session's snapshot — equivalent to VPN "disconnect" |
| `Get-SpoofSessionStatus` | Reports whether a session is active and when it started |

---

### Session System

The session system works like a VPN toggle: connect to spoof your identity, disconnect to restore it.

```powershell
# Import module as Administrator
Import-Module .\core\Spoofer.psm1

# Start a session — snapshots current identity, then spoofs everything
Start-SpoofSession

# Check status
Get-SpoofSessionStatus
# Session active since: 2026-12-06 14:33:07
# Snapshot: C:\ProgramData\HwidSpoofer\backup-20261206-143307.json

# Restore original identity
Stop-SpoofSession
```

The same start/stop flow is available via the loader for the driver layer:

```
loader.exe --session-start
loader.exe --session-stop
```

---

### Backup & Restore

Manual snapshot management independent of the session system:

```powershell
# Save current identity to a timestamped JSON
Export-IdentitySnapshot
# Wrote: C:\ProgramData\HwidSpoofer\backup-20261206-143307.json

# List available snapshots
Get-ChildItem "$env:ProgramData\HwidSpoofer\backup-*.json"

# Restore from a specific snapshot
Import-IdentitySnapshot -Path "$env:ProgramData\HwidSpoofer\backup-20261206-143307.json"
```

The snapshot covers all registry-based identifiers managed by `core/`. Storage serials and kernel-level seeds are restored by passing the snapshot to `loader.exe --restore`.

---

### Rotating Identity

To generate a completely new identity (different from the last spoof):

```
loader.exe --unload
loader.exe --reseed
loader.exe --load ..\driver\build\Release\spoofer.sys
spoofer.exe --all
```

`--reseed` calls `BCryptGenRandom` for every seed value and writes them to `HKLM\SYSTEM\CurrentControlSet\Services\HwidSpoofer\Seeds` before the driver starts.

---

## Limitations

| Item | Reality |
|------|---------|
| TPM EK cert chain | We return a structurally valid but unsigned random blob. Chain validation (Windows Hello, BitLocker TPM-only) breaks intentionally. Software that reads EK as a UID gets a different blob per reseed. |
| Physical NIC MAC (PHY burned-in) | PHY unchanged. Driver-reported and OS-visible MAC is fully spoofed. Hardware-level sniffers see the real one. |
| System drive Volume GUID | C: GUID change is offline-only — skipped to avoid boot stability risk. Non-system volumes are changed. |
| Raw SMART serial | WMI/Win32 path is spoofed. Low-level SMART tools (CrystalDiskInfo, firmware flash utilities) read the real serial directly from the controller. |
| Public IP / ISP ASN | Requires VPN or proxy. Out of scope. |
| BYOVD carrier | User-supplied. Not bundled. Carrier selection, legality, and detection risk are the user's responsibility. |
| Hyper-V / WSL2 / VBS/HVCI | Incompatible with the CPUID hypervisor shim. `DriverEntry` checks `CPUID.1:ECX.HYPERVISOR` and skips `VMXON` if already virtualized — no crash, no CPUID spoof. |
| Secure Boot + HVCI (Memory Integrity) | HVCI prevents loading unsigned kernel code. All three loading methods require HVCI disabled. |

---

## File Structure

```
hwid-spoofer/
│
├── core/                       PowerShell module — user-mode identity ops
│   ├── Spoofer.psm1            module root — dot-sources all below, exports functions
│   ├── Spoofer.psd1            module manifest
│   ├── Registry.ps1            MachineGuid, HwProfileGuid, ProductId, SQMClient, MountedDevices
│   ├── Network.ps1             MAC spoof, IPv6 temp addresses, ARP cache flush
│   ├── Filesystem.ps1          Prefetch, Temp, USN journal, AppData sweep, driver .sys cleanup
│   ├── EventLogs.ps1           System/Security .evtx clear + targeted Event ID scrub
│   ├── Amcache.ps1             Amcache.hve entry deletion + AppCompatCache / Shimcache wipe
│   ├── Enum.ps1                CurrentControlSet\Enum disconnected device purge
│   ├── Accounts.ps1            Credential Manager token flush, Xbox/MS Store session wipe
│   ├── ShadowCopies.ps1        VSS shadow copy enumeration and deletion
│   ├── UPnP.ps1                SSDP/UPnP device cache flush
│   ├── HwidScan.ps1            Read-only audit — reports all spoofable identifiers
│   ├── Backup.ps1              Export-IdentitySnapshot / Import-IdentitySnapshot
│   ├── Session.ps1             Start-SpoofSession / Stop-SpoofSession / Get-SpoofSessionStatus
│   └── README.md
│
├── cli/                        C++ binary — WinAPI / IOCTL layer
│   ├── main.cpp                entry point, arg parsing, run sequence
│   ├── ui.cpp / ui.h           interactive full-screen TUI (--tui flag)
│   ├── storage.cpp / .h        NVMe/SSD/HDD serial IOCTL spoof
│   ├── volume.cpp / .h         diskpart wrapper — Volume/Partition GUID reassign
│   ├── bootguid.cpp / .h       BCD boot GUID rotation
│   ├── mft.cpp / .h            raw NTFS $LogFile zero + $MFT timestamp patch
│   ├── ipv6.cpp / .h           IPv6 temporary address enable + rotate
│   ├── mac.cpp / .h            native MAC spoof (no PowerShell dependency)
│   ├── registry.cpp / .h       native registry ID randomize (mirrors core/)
│   ├── process.cpp / .h        launches core/ Spoofer.psm1 as subprocess
│   ├── backup.cpp / .h         backup/restore serialization (storage layer)
│   ├── CMakeLists.txt
│   └── README.md
│
├── driver/                     WDM kernel driver — firmware-level intercepts
│   ├── driver.c / .h           DriverEntry, IRP dispatch, device setup, unload
│   ├── seeds.c / .h            reads seed registry key at DriverEntry, init spoof tables
│   ├── smbios.c / .h           DMI table intercept (Types 0/1/2/3/17)
│   ├── acpi.c / .h             ACPI table + UEFI NVRAM variable intercept
│   ├── pcie.c / .h             PnP HardwareID patch for all PCI PDOs
│   ├── cpuid.c / .h            hypervisor shim (VMXON) — CPUID leaf intercept
│   ├── gpu.c / .h              display adapter PDO filter + UUID patch
│   ├── edid.c / .h             DDC/CI EDID descriptor intercept
│   ├── ram.c / .h              SMBus SPD IOCTL hook for DIMM serials
│   ├── usb.c / .h              USB PDO HardwareID patch on arrival
│   ├── usbcache.c / .h         USB serial descriptor cache intercept
│   ├── bluetooth.c / .h        BTH PDO MAC + HardwareID patch
│   ├── audio.c / .h            KSCATEGORY_AUDIO instance path patch
│   ├── tpm.c / .h              TPM device filter — EK read intercept
│   ├── mountmgr.c / .h         MountManager IOCTL intercept — volume UUID patch
│   ├── nic.c / .h              NIC hardware serial property override
│   ├── raidunit.c / .h         storahci RaidUnit IOCTL serial intercept
│   ├── spoofer.inf             driver service install manifest
│   ├── spoofer.rc              version resource
│   ├── CMakeLists.txt
│   └── README.md
│
├── loader/                     Driver loader + seed management
│   ├── main.cpp                entry point, CLI args
│   ├── seeds.cpp / .h          BCryptGenRandom seed generation, registry write
│   ├── scm.cpp / .h            SCM-based driver load/unload
│   ├── testsign.cpp / .h       bcdedit test-sign enable/disable + reboot prompt
│   ├── byovd.cpp / .h          BYOVD carrier load + manual kernel map
│   ├── session.cpp / .h        session start/stop — snapshot + load orchestration
│   ├── CMakeLists.txt
│   └── README.md
│
├── README.md
└── PLAN.md
```

---

## Seed Registry

Seeds are written by `loader.exe --reseed` before the driver starts and are stable across reboots until the next reseed.

```
HKLM\SYSTEM\CurrentControlSet\Services\HwidSpoofer\Seeds
  BoardSerial         REG_SZ       Baseboard serial string
  BiosSerial          REG_SZ       BIOS serial string
  ChassisSerial       REG_SZ       Chassis serial string
  SystemUUID          REG_SZ       System UUID (Type 1)
  GpuUUID             REG_SZ       GPU adapter UUID
  EdidSerial          REG_BINARY   8 bytes — EDID bytes 12–15 + manufacturer/product
  TpmEkBlob           REG_BINARY   280 bytes — full TPM2B_PUBLIC structure
  CpuStepping         REG_DWORD    Stepping ID and Model bits for CPUID leaf 0x1
  PcieSubsysBase      REG_DWORD    XOR mask applied to all SUBSYS_ fields
  BluetoothAddr       REG_BINARY   6 bytes — locally-administered BT address
```

---

## Notes

- All changes survive reboot (registry/filesystem writes persist; driver re-intercepts on next load).
- Running `--all` without the driver loaded still spoofs everything in `core/` and `cli/` — only firmware-level targets are skipped.
- `--dry-run` on `spoofer.exe` prints every change without writing anything. Use it to audit before committing.
- `Invoke-HwidScan` from the PowerShell module is a read-only audit — safe to run any time to see current vs. spoofed values.
