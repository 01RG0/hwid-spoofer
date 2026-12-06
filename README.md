# HWID Spoofer

Full hardware identity refresh tool for Windows. Three-layer architecture — user-mode registry/filesystem ops, WinAPI IOCTL storage layer, and a kernel driver for firmware-level identifiers.

## Coverage

### Hardware — Kernel Driver

| Target | Method | Status |
|--------|--------|--------|
| SMBIOS UUID, board serial, BIOS serial, chassis serial | DMI table intercept via `NtQuerySystemInformation` hook | ✅ |
| PCIe bus topology (all PCI\VEN_&DEV_&SUBSYS_ IDs) | PnP HardwareID patch via `IoSetDevicePropertyData` on every PCI PDO | ✅ |
| NVMe / USB host controller / onboard audio PCI IDs | Same PnP patch, enumerated from PCIe bus | ✅ |
| GPU serial / UUID | PCIe config space + display IOCTL intercept | ✅ |
| Monitor EDID strings | DDC/CI device stack filter | ✅ |
| RAM DIMM serials | SMBIOS Type 17 patch + SMBus SPD IOCTL hook | ✅ |
| USB hardware IDs (mice, keyboards, controllers) | PnP arrival callback + `IoSetDevicePropertyData` | ✅ |
| Bluetooth adapter MAC + hardware IDs | Bluetooth PDO HardwareID patch + BTH address property override | ✅ |
| Audio device instance paths (sound cards, mics) | PnP HardwareID patch on audio PDOs | ✅ |
| ACPI tables (RSDT, XSDT, FACP, BGRT) | `NtQuerySystemInformation(SystemFirmwareTableInformation)` intercept for ACPI provider | ✅ |
| UEFI NVRAM variables (SPI flash) | `NtSetSystemEnvironmentValueEx` wrapper — randomize known fingerprint variables | ✅ |
| CPU microcode version / CPUID stepping | Hypervisor shim (VMXON) intercepts `CPUID` leaf returns | ✅ |
| TPM 2.0 EK (fTPM / AMD fTPM / Intel PTT) | TPM device stack filter — returns random blob on `TPM_CC_ReadPublic` | ⚠️ partial |

### Storage & Volumes — CLI

| Target | Method | Status |
|--------|--------|--------|
| NVMe / SSD / HDD controller serials | `IOCTL_STORAGE_QUERY_PROPERTY` + registry enum patch + WMI cache flush | ✅ |
| Volume / Partition GUIDs (non-system) | `diskpart uniqueid` + `IOCTL_DISK_SET_PARTITION_INFO_EX` | ✅ |
| NTFS $MFT & $LogFile metadata | Raw disk IOCTL — zero $LogFile, patch $MFT timestamps on target entries | ✅ |

### Registry & Filesystem — Core (PowerShell)

| Target | Method | Status |
|--------|--------|--------|
| MachineGuid, HwProfileGuid | Registry write | ✅ |
| ProductId, InstallDate, BuildLabEx | Registry write | ✅ |
| SQMClient MachineId | Registry write — `HKLM\SOFTWARE\Microsoft\SQMClient\MachineId` | ✅ |
| MountedDevices partition signatures | Registry wipe + rebuild from current mounts | ✅ |
| `HKLM\CurrentControlSet\Enum` device history | Selective purge of disconnected device entries | ✅ |
| Amcache.hve (SHA-1 hashes, file paths) | Hive unload + selective entry deletion + rehash | ✅ |
| AppCompatCache / Shimcache | Registry key delete + re-create empty | ✅ |
| Windows Event Logs (System.evtx, Security.evtx) | `wevtutil cl` + targeted Event ID scrub (7045, 7000, hardware change) | ✅ |
| Prefetch, Temp, ProgramData cache | File delete | ✅ |
| AppData / LocalAppData token & device cache | Targeted path sweep | ✅ |
| Driver store .sys leftovers | `System32\drivers\*.tmp` purge | ✅ |
| USN Journal | `fsutil usn deletejournal` + recreate | ✅ |
| Windows Credential Manager (Xbox / MS Store tokens) | `cmdkey /delete` sweep + `CredDelete` via PS interop | ✅ |

### Network — Core + CLI

| Target | Method | Status |
|--------|--------|--------|
| MAC — Ethernet + Wi-Fi | NIC registry `NetworkAddress` + adapter reset | ✅ |
| Bluetooth adapter MAC | Handled by driver layer (BTH address property) | ✅ |
| IPv6 temporary address | `Set-NetIPv6Protocol -UseTemporaryAddresses Enabled` + rotate | ✅ |
| ARP cache / gateway neighbor MAC | `arp -d *` flush + static entry with randomized neighbor MAC | ✅ |
| Public IP / ISP ASN | Out of scope — requires VPN/proxy, not a local spoof | ❌ |

### Account — Core

| Target | Method | Status |
|--------|--------|--------|
| Windows Credential Manager tokens | `CredDelete` sweep for `MicrosoftOffice`, `Xbox`, `MSA*` credential targets | ✅ |
| Xbox / Microsoft Store session IDs | Flush `%LOCALAPPDATA%\Packages\Microsoft.GamingApp_*\AC\TokenBroker\Accounts\*` | ✅ |

---

## Structure

```
hwid-spoofer/
├── core/       PowerShell module — registry, MAC, filesystem, event logs, accounts
├── cli/        C++ binary — IOCTL storage, $MFT/$LogFile, IPv6, orchestrator
├── driver/     C kernel driver — SMBIOS, PCIe topology, ACPI, CPUID, GPU, EDID, RAM, USB, BT, audio, TPM
└── loader/     C++ driver loader — test-sign or BYOVD, seed generation
```

## Quick Start

```powershell
# Phase 1 only (no driver, no reboot for most changes)
Import-Module .\core\Spoofer.psm1
Invoke-FullSpoof

# Full spoof (requires driver loaded first)
.\loader\loader.exe --load .\driver\spoofer.sys
.\cli\spoofer.exe --all
```

## Build Prerequisites

| Component | Prereqs |
|-----------|---------|
| `core/` | PowerShell 5.1+, run as Admin |
| `cli/` | MSVC or Clang-cl, CMake 3.20+, Windows SDK 10.0.22621+ |
| `driver/` | WDK 10.0.22621+, Visual Studio 2022, VMX-capable CPU for CPUID shim |
| `loader/` | MSVC, CMake 3.20+ |

## Limitations

| Item | Reality |
|------|---------|
| TPM EK cert chain | We return a valid-format random blob. Chain validation (Windows Hello, BitLocker TPM-only) breaks intentionally. |
| Physical NIC MAC (PHY burned-in) | PHY unchanged. Driver-reported MAC fully spoofed. |
| System drive Volume GUID | Skipped — C: GUID change is offline-only, too risky to boot stability. |
| Raw SMART serial | WMI path spoofed. Low-level SMART tools see real serial. |
| Public IP / ISP ASN | Needs VPN/proxy. Out of scope. |
| BYOVD carrier | User-supplied. Not bundled. |
