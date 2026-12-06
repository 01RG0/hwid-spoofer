# driver — Kernel Driver

WDM kernel-mode driver. Intercepts firmware-level identity reads before they reach user-space.

Requires WDK 10.0.22621+, Visual Studio 2022. Test-signing or BYOVD for loading — see `loader/`.

## Files

```
driver/
├── driver.c          DriverEntry, IRP dispatch, device setup, unload
├── driver.h
├── smbios.c          DMI/SMBIOS table intercept + random table generator
├── smbios.h
├── acpi.c            ACPI table intercept (RSDT, XSDT, FACP, BGRT) + UEFI NVRAM spoof
├── acpi.h
├── pcie.c            PCIe bus topology — PnP HardwareID patch for all PCI PDOs
├── pcie.h
├── cpuid.c           Hypervisor shim (VMXON) — intercepts CPUID leaf returns
├── cpuid.h
├── gpu.c             PCIe display adapter serial/UUID intercept
├── gpu.h
├── edid.c            DDC/CI EDID intercept for monitors
├── edid.h
├── ram.c             SMBIOS Type 17 (covered by smbios.c) + SMBus SPD IOCTL hook
├── ram.h
├── usb.c             PnP HardwareID patch for USB peripherals
├── usb.h
├── bluetooth.c       Bluetooth PDO MAC + HardwareID patch
├── bluetooth.h
├── audio.c           Audio device instance path patch
├── audio.h
├── tpm.c             TPM device stack filter — EK read returns random blob
├── tpm.h
├── seeds.c           Reads seed values from registry, initializes all spoof tables
├── seeds.h
├── spoofer.inf
├── spoofer.rc
└── CMakeLists.txt
```

---

## Intercept Strategy Per Target

### SMBIOS / DMI

Hooks `NtQuerySystemInformation(SystemFirmwareTableInformation)` for the ACPI and RSMB firmware table providers. On call:
1. Let original call execute into a temp buffer
2. Parse the raw DMI blob — walk Structure Type headers
3. Replace string fields in: Type 1 (System, UUID + serial), Type 2 (Baseboard serial), Type 3 (Chassis serial), Type 0 (BIOS version/date)
4. Return patched buffer to caller

Generated values loaded from seeds in `HKLM\SYSTEM\CurrentControlSet\Services\HwidSpoofer\Seeds` at `DriverEntry`.

---

### ACPI Tables (RSDT, XSDT, FACP, BGRT)

Same `NtQuerySystemInformation` hook, ACPI provider (`'ACPI'` signature). Patches:

| Table | Field Patched |
|-------|---------------|
| RSDT / XSDT | OEM ID + OEM Table ID strings |
| FACP | OEM ID, OEM Table ID, OEM Revision |
| BGRT | Reserved / status bytes (fingerprint-relevant, non-functional) |

For tables where changing OEM strings would break ACPI device matching, only the OEM Revision field is incremented by a random delta — changes the fingerprint without breaking hardware enumeration.

### UEFI NVRAM Variables

UEFI NVRAM is writable from kernel via `ExSetFirmwareEnvironmentVariable` (wrapper around `NtSetSystemEnvironmentValueEx`). We target known fingerprint-relevant variables:

| Variable GUID namespace | Variable name | Action |
|------------------------|---------------|--------|
| `{8BE4DF61-...}` (EFI Global) | `PlatformLang` | Rotate to equivalent locale string |
| `{77FA9ABD-...}` (Windows) | `CurrentMCS` | Randomize |
| Board-specific OEM GUID | Any `SerialNumber` variable | Randomize |

Variables that control boot behavior (`BootOrder`, `Boot####`, `SecureBoot`) are never touched.

---

### PCIe Bus Topology

Registers a `PnpDeviceObjectCreated` notification via `IoRegisterPlugPlayNotification` for all `BusRelations` on the PCI bus. On each PCI PDO creation:

1. Read existing `HardwareIDs` multi-string property
2. Parse `PCI\VEN_XXXX&DEV_XXXX&SUBSYS_XXXXXXXX&REV_XX` format
3. Keep VEN_ and DEV_ (changing these breaks drivers), randomize only the SUBSYS_ field (subsystem vendor + subsystem ID — the fingerprint-unique part)
4. Write back via `IoSetDevicePropertyData(DEVPKEY_Device_HardwareIds)`

Covers: NVMe controllers, USB host controllers, onboard audio (HDA), Ethernet controllers, Wi-Fi cards — anything on the PCIe bus.

---

### CPU CPUID / Microcode Intercept

CPUID is a user-accessible instruction — it cannot be intercepted by a plain ring-0 driver without a hypervisor. `cpuid.c` implements a minimal Type-1 hypervisor shim:

1. At load: check `CPUID.1:ECX.VMX[bit5]` — abort gracefully if CPU doesn't support VMX
2. `VMXON` to enter VMX root operation
3. Set up minimal VMCS for each logical CPU (via `KeSetSystemAffinityThread` loop)
4. `VM_EXIT_REASON_CPUID` handler:
   - Leaf `0x1` (stepping/model/family): replace Stepping ID and Model bits in EAX with values from seed
   - Leaf `0x11` / `0x4` (cache topology): shuffle cache descriptor bytes
   - Leaf `0x80000002–4` (brand string): leave unchanged (changing it creates obvious inconsistencies)
   - All other leaves: pass through unmodified

> **Note:** Running as a hypervisor is incompatible with Hyper-V, WSL2, and VBS/HVCI on the same machine. `DriverEntry` checks `CPUID.1:ECX.HYPERVISOR[bit31]` and skips VMXON if already virtualized, falling back to no CPUID spoof rather than crashing.

---

### GPU Serial / UUID

Attaches a filter driver to the GPU PDO (enumerated from `Display\VideoController` class). Intercepts:
- `IOCTL_VIDEO_QUERY_CURRENT_MODE` responses — patches adapter GUID field
- `DxgkDdiQueryAdapterInfo(DXGKQAITYPE_UMDRIVERPRIVATE)` — patches UUID in private data block

---

### Monitor EDID

Attaches filter to `\Device\Video0` (and Video1..N). Intercepts DDC/CI monitor descriptor queries. EDID byte map:

| Byte range | Content | Action |
|------------|---------|--------|
| 8–9 | Manufacturer ID | Randomize |
| 10–11 | Product code | Randomize |
| 12–15 | Serial number | Randomize |

Checksum byte (127) recalculated after patch so the EDID still validates.

---

### RAM DIMM Serials

SMBIOS Type 17 structures contain DIMM serial numbers — covered by the SMBIOS intercept above.

For tools that bypass WMI and read SPD data directly via SMBus:
- Hook `IRP_MJ_DEVICE_CONTROL` on the SMBus host controller device
- On `IOCTL_SMBUS_ACCESS` read of SPD address range: replace bytes 122–125 (serial number field per JEDEC SPD spec)

---

### USB Hardware IDs

`IoRegisterPlugPlayNotification` on `GUID_DEVICE_INTERFACE_ARRIVAL` for USB class. On each arrival:
- Patch `DEVPKEY_Device_HardwareIds` and `DEVPKEY_Device_CompatibleIds` on the PDO
- Preserves class/subclass/protocol bytes (breaks HID if changed), randomizes vendor ID suffix in the CompatibleIDs

---

### Bluetooth Adapter MAC + Hardware IDs

Bluetooth adapter MAC is exposed via the BTH (Bluetooth) bus as a device property. On BTH PDO creation:
- Patch `DEVPKEY_Bluetooth_DeviceAddress` with a randomized locally-administered address
- Patch `DEVPKEY_Device_HardwareIds` to randomize the `BTHENUM\` subsystem ID suffix

Seed-stable per boot — the same fake MAC is returned throughout the session.

---

### Audio Device Instance Paths

`IoRegisterPlugPlayNotification` on `KSCATEGORY_AUDIO` interface class. On each audio PDO:
- Patch the GUID suffix in `DEVPKEY_Device_InstanceId` (the unique part after `HDAUDIO\` or `USB\`)
- Leave class/subclass intact so audio drivers still bind correctly

---

### TPM EK Intercept

Attaches filter to `\Device\TPM`. On `IRP_MJ_DEVICE_CONTROL`:

- **`TPM_CC_ReadPublic`** (command code `0x00000173`) for EK handle `0x81010001`:
  - Replace entire `TPM2B_PUBLIC` response with a seeded-random but structurally valid structure
  - Key type field preserved as `TPM_ALG_RSA` / `TPM_ALG_ECC` to match the original so callers don't reject it on type mismatch
- **`TPM_CC_GetCapability`** for `TPM_CAP_HANDLES` / `TPM_HT_PERSISTENT`:
  - Return empty handle list (makes it look like EK hasn't been provisioned)
- All other TPM commands: pass through unmodified

Chain validation against AMD/Intel root CA will fail. Software that reads the EK blob as a unique identifier gets a random blob every reseed.

---

## Seed Registry Location

```
HKLM\SYSTEM\CurrentControlSet\Services\HwidSpoofer\Seeds
  BoardSerial       REG_SZ
  BiosSerial        REG_SZ
  ChassisSerial     REG_SZ
  SystemUUID        REG_SZ
  GpuUUID           REG_SZ
  EdidSerial        REG_BINARY   (8 bytes)
  TpmEkBlob         REG_BINARY   (280 bytes, full TPM2B_PUBLIC)
  CpuStepping       REG_DWORD
  PcieSubsysBase    REG_DWORD    (XOR mask applied to all SUBSYS_ fields)
  BluetoothAddr     REG_BINARY   (6 bytes)
```

Written by `loader.exe --reseed` before driver start. Stable across reboots until next reseed.

## Build

```bash
# Developer Command Prompt for VS 2022 with WDK
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Output: `build/Release/spoofer.sys` + `spoofer.inf`
