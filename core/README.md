# core — PowerShell Module

User-mode layer. Requires Administrator. No driver, no reboot needed for most ops.

## Files

```
core/
├── Spoofer.psm1          module root — dot-sources all below, exports functions
├── Spoofer.psd1          manifest
├── Registry.ps1          machine GUIDs, ProductId, InstallDate, BuildLabEx, SQMClient, MountedDevices
├── Network.ps1           MAC spoof, IPv6 temp addresses, ARP cache flush
├── Filesystem.ps1        Prefetch, Temp, USN journal, AppData sweep, driver .sys cleanup
├── EventLogs.ps1         System/Security .evtx clear + targeted Event ID scrub
├── Amcache.ps1           Amcache.hve entry deletion + AppCompatCache / Shimcache wipe
├── Enum.ps1              HKLM\CurrentControlSet\Enum disconnected device purge
├── Accounts.ps1          Credential Manager token flush, Xbox/MS Store session wipe
└── README.md
```

## Exported Functions

| Function | What it does |
|----------|-------------|
| `Invoke-FullSpoof` | Runs all modules in sequence |
| `Set-RegistryIdentity` | Randomizes all registry-based machine IDs |
| `Set-MacAddresses` | Spoofs MAC on all physical adapters + resets them |
| `Set-IPv6Temporary` | Enables temporary IPv6 addresses + rotates current one |
| `Clear-ArpCache` | Flushes ARP table, sets randomized static entry for default gateway |
| `Clear-Traces` | Prefetch + Temp + USN journal + AppData cache + driver temp |
| `Clear-EventLogs` | Clears System/Security/Application logs, scrubs hardware Event IDs |
| `Clear-ExecutionHistory` | Amcache.hve + AppCompatCache / Shimcache |
| `Clear-DeviceEnum` | Prunes disconnected device entries from CurrentControlSet\Enum |
| `Clear-AccountTokens` | Credential Manager sweep + Xbox/MS Store session flush |

---

## Registry Targets

### Identity

```
HKLM\SOFTWARE\Microsoft\Cryptography
  MachineGuid                         → new random GUID

HKLM\SYSTEM\CurrentControlSet\Control\IDConfigDB\Hardware Profiles\0001
  HwProfileGuid                       → new random GUID

HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion
  ProductId                           → new random 5-3-7-5 format
  InstallDate                         → random Unix timestamp (90–730 days ago)
  BuildLabEx                          → untouched (changing breaks WU)

HKLM\SOFTWARE\Microsoft\SQMClient
  MachineId                           → new random GUID

HKLM\SYSTEM\MountedDevices
  → wipe all entries, let Windows rebuild from current mounts on reboot
```

### MAC per adapter

```
HKLM\SYSTEM\CurrentControlSet\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\000x
  NetworkAddress                      → random hex (locally-administered bit set)
```

### Execution History

```
HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\AppCompatCache
  AppCompatCache                      → delete value (Windows rebuilds empty on boot)
```

---

## Filesystem Targets

| Path | Action |
|------|--------|
| `%WINDIR%\Prefetch\*` | Delete all |
| `%TEMP%\*` | Delete all |
| `%WINDIR%\Temp\*` | Delete all |
| `%LOCALAPPDATA%\Temp\*` | Delete all |
| `%PROGRAMDATA%\temp\*` | Delete all |
| `%LOCALAPPDATA%\*\Cache\*` | Delete recursively |
| `%APPDATA%\*\device_*.json` | Delete matching pattern |
| `%WINDIR%\System32\drivers\*.tmp` | Delete |
| NTFS USN Journal on C: | `fsutil usn deletejournal /d C:` + recreate |
| `%WINDIR%\System32\winevt\Logs\System.evtx` | `wevtutil cl System` |
| `%WINDIR%\System32\winevt\Logs\Security.evtx` | `wevtutil cl Security` |
| `%WINDIR%\System32\winevt\Logs\Application.evtx` | `wevtutil cl Application` |
| `%WINDIR%\AppCompat\Programs\Amcache.hve` | Unload hive, delete, let Windows recreate empty |

---

## Event Log Scrub Detail

Beyond bulk-clear, `EventLogs.ps1` does targeted scrub of entries that survive a simple `wevtutil cl`:

- **Event ID 7045** — new service installed (driver installs log here)
- **Event ID 7000 / 7009** — service start failures
- **Event ID 6005 / 6006** — system boot/shutdown (timestamp correlation)
- **Event ID 4688** — process creation (Security log, if auditing enabled)

Scrub method: export log to XML, filter out target Event IDs, clear log, re-import filtered events. This keeps non-fingerprint entries intact so the log doesn't look suspiciously empty.

---

## Amcache Detail

`Amcache.hve` is a registry hive at `C:\Windows\AppCompat\Programs\Amcache.hve`. It stores:
- SHA-1 of every executable that ran
- Full file path + compile timestamp
- First/last execution time

Wipe method:
1. `reg unload HKLM\TempAmcache` (if already mounted)
2. `reg load HKLM\TempAmcache C:\Windows\AppCompat\Programs\Amcache.hve`
3. Delete all subkeys under `HKLM\TempAmcache\Root\InventoryApplicationFile`
4. Delete all subkeys under `HKLM\TempAmcache\Root\File`
5. `reg unload HKLM\TempAmcache`

Leaves the hive structure intact so Windows doesn't flag a missing/corrupt hive.

---

## Enum Device History Detail

`HKLM\SYSTEM\CurrentControlSet\Enum` stores every device ever connected — USB drives, controllers, mice, everything. Entries persist even after the device is unplugged.

`Enum.ps1` purges entries where `ConfigFlags` indicates the device is not currently present, keeping only currently-active devices. Prevents reconnected-device fingerprinting.

---

## Account Token Flush

`Accounts.ps1` targets:

```
Credential Manager entries matching:
  MicrosoftOffice*
  Xbox*
  MSA*
  WindowsLive*
  virtualapp/didlogical

%LOCALAPPDATA%\Packages\Microsoft.GamingApp_*\AC\TokenBroker\Accounts\*
%LOCALAPPDATA%\Packages\Microsoft.XboxApp_*\AC\TokenBroker\Accounts\*
%LOCALAPPDATA%\Packages\Microsoft.GamingServices_*\AC\TokenBroker\Accounts\*
%APPDATA%\Microsoft\Credentials\*
%LOCALAPPDATA%\Microsoft\Credentials\*
```

---

## Network Detail

### MAC Spoof
- Writes `NetworkAddress` (hex, no colons) into the NIC's registry class key
- Locally-administered bit: `byte[0] & 0xFE | 0x02`
- Inline `Disable-NetAdapter` / `Enable-NetAdapter` — no reboot needed

### IPv6 Temporary Addresses
```powershell
Set-NetIPv6Protocol -UseTemporaryAddresses Enabled
# Rotate current address
Get-NetIPAddress -AddressFamily IPv6 -PrefixOrigin RouterAdvertisement | Remove-NetIPAddress -Confirm:$false
```

### ARP Cache
```powershell
# Flush entire ARP table
arp -d *
# Add randomized static entry for default gateway (prevents re-learning real gateway MAC for session)
$gw = (Get-NetRoute -DestinationPrefix '0.0.0.0/0').NextHop
$fakeGwMac = New-RandomMac
netsh interface ipv4 add neighbors "Ethernet" $gw $fakeGwMac
```
