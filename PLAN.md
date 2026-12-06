# Build Plan

## Phase 1 — core/ (PowerShell)

No driver. No build toolchain. Ships and runs standalone right now.

**Files to write:**
- `core/Registry.ps1` — MachineGuid, HwProfileGuid, ProductId, InstallDate, BuildLabEx, SQMClient MachineId, MountedDevices wipe
- `core/Network.ps1` — MAC spoof all physical adapters + inline adapter reset + ARP cache flush + IPv6 temporary address rotation
- `core/Filesystem.ps1` — Prefetch, Temp (all 4 paths), USN journal reset, AppData cache sweep, driver .sys temp cleanup
- `core/EventLogs.ps1` — System/Security/Application .evtx clear + targeted Event ID scrub (7045, 7000, 6005/6006, 4688)
- `core/Amcache.ps1` — Amcache.hve hive load → entry purge → unload + AppCompatCache / Shimcache registry key wipe
- `core/Enum.ps1` — HKLM\CurrentControlSet\Enum selective purge of disconnected/historical device entries
- `core/Accounts.ps1` — Credential Manager CredDelete sweep (Xbox, MSA, WindowsLive, MicrosoftOffice) + MS Store / Xbox app TokenBroker folder flush
- `core/Spoofer.psm1` — module that dot-sources all above, exports 10 functions
- `core/Spoofer.psd1` — manifest (RootModule, FunctionsToExport, RequiredVersion)

**Done when:** `Import-Module .\core\Spoofer.psm1; Invoke-FullSpoof` runs clean on a fresh admin PS session, all registry GUIDs are verifiably changed, Amcache.hve entries are gone, Event Logs are clear.

---

## Phase 2 — cli/ (C++)

Adds storage serial spoofing and volume GUID reassignment. Calls core/ as a subprocess.

**Files to write:**
- `cli/registry.cpp/.h` — mirrors core/Registry.ps1 natively (no PS dependency for --no-core mode)
- `cli/mac.cpp/.h` — native MAC spoof via `SetupDiSetDeviceRegistryProperty`
- `cli/storage.cpp/.h` — `IOCTL_STORAGE_QUERY_PROPERTY` read loop over all physical drives, registry enum key patch, WMI cache flush
- `cli/volume.cpp/.h` — diskpart pipe wrapper + `IOCTL_DISK_SET_PARTITION_INFO_EX` for GPT partition GUIDs
- `cli/mft.cpp/.h` — raw disk IOCTL access to NTFS $LogFile (zero) + $MFT timestamp patch on target entries
- `cli/ipv6.cpp/.h` — `Set-NetIPv6Protocol` wrapper + `DeleteUnicastIpAddressEntry` to rotate current temporary address
- `cli/process.cpp/.h` — launches `powershell.exe -NonInteractive -File core/Spoofer.psm1` as elevated subprocess
- `cli/main.cpp` — arg parsing, run sequence, backup/restore logic
- `cli/CMakeLists.txt`

**Done when:** `spoofer.exe --all --dry-run` lists every target without crashing, `spoofer.exe --storage` changes `Win32_DiskDrive.SerialNumber` as seen by `wmic diskdrive get serialnumber`, `spoofer.exe --mft` completes without error on a live NTFS volume.

---

## Phase 3 — driver/ (C, WDK)

Kernel driver. Covers everything user-mode can't reach.

**Files to write (in this order):**
1. `driver/driver.c/.h` — DriverEntry, device create/close, IRP dispatch skeleton, unload routine
2. `driver/seeds.c/.h` — reads all seed values from registry at DriverEntry, initializes spoof tables
3. `driver/smbios.c/.h` — `NtQuerySystemInformation` hook, DMI table parser + randomizer (Type 0/1/2/3/17)
4. `driver/acpi.c/.h` — ACPI table intercept (RSDT, XSDT, FACP, BGRT OEM fields) + UEFI NVRAM variable spoof via `NtSetSystemEnvironmentValueEx`
5. `driver/pcie.c/.h` — PnP `BusRelations` notification, SUBSYS_ field randomization on all PCI PDOs (NVMe, USB HC, audio, Ethernet, Wi-Fi)
6. `driver/cpuid.c/.h` — VMXON hypervisor shim, `VM_EXIT_REASON_CPUID` handler, stepping/model/cache patch
7. `driver/ram.c/.h` — SMBIOS Type 17 covered by smbios.c + SMBus SPD IOCTL hook for direct SPD readers
8. `driver/gpu.c/.h` — PDO filter on display adapter, IOCTL intercept, UUID patch
9. `driver/edid.c/.h` — Video device stack filter, EDID descriptor byte patch + checksum recalculate
10. `driver/usb.c/.h` — PnP arrival callback, HardwareID + CompatibleID patch on USB PDOs
11. `driver/bluetooth.c/.h` — BTH PDO filter, `DEVPKEY_Bluetooth_DeviceAddress` override + HardwareID patch
12. `driver/audio.c/.h` — KSCATEGORY_AUDIO interface notification, device instance path GUID suffix patch
13. `driver/tpm.c/.h` — TPM device filter, `TPM_CC_ReadPublic` intercept, random EK blob return, persistent handle list spoof
14. `driver/spoofer.inf` — service install manifest
15. `driver/CMakeLists.txt`

**Done when:** Driver loads without BSOD, `wmic csproduct get uuid` returns a different UUID every reseed, GPU-Z shows different adapter GUID, `usbview.exe` shows patched hardware IDs, `Get-PnpDevice | Where Class -eq 'AudioEndpoint'` shows patched instance IDs.

---

## Phase 4 — loader/ (C++)

**Files to write:**
1. `loader/seeds.cpp/.h` — `BCryptGenRandom` seed gen, registry write to `HwidSpoofer\Seeds`
2. `loader/scm.cpp/.h` — `OpenSCManager` → `CreateService` → `StartService` flow + cleanup
3. `loader/testsign.cpp/.h` — `bcdedit /set testsigning on/off` subprocess + reboot prompt
4. `loader/byovd.cpp/.h` — carrier load, kernel R/W primitive setup, manual map of spoofer.sys
5. `loader/main.cpp` — arg parsing, method selection, status print
6. `loader/CMakeLists.txt`

**Done when:** `loader.exe --enable-testsign` + reboot + `loader.exe --load` results in driver running (`sc query HwidSpoofer` shows RUNNING), and `loader.exe --reseed` + reload produces different SMBIOS UUID.

---

## File Count Summary

| Component | Files |
|-----------|-------|
| core/ | 9 |
| cli/ | 12 |
| driver/ | 28 |
| loader/ | 10 |
| **Total** | **59** |

---

## Limitations Accepted

| Item | Decision |
|------|----------|
| TPM EK cert chain validation | Breaks intentionally — we return a valid-format but unsigned blob. Software reading EK as a UID is fooled. |
| Physical NIC MAC (PHY burned-in) | Unchanged. Driver-reported MAC is fully spoofed. Hardware sniffers see real one. |
| System drive Volume GUID | Skipped — changing C: GUID offline only, too risky to boot stability. |
| Real SMART serial (raw controller) | Unchanged. WMI/Win32 path is spoofed. Low-level SMART tools see real serial. |
| BYOVD carrier | User-supplied. Not bundled. Carrier selection is out of scope. |
