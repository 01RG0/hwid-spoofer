# loader — Driver Loader

Loads `spoofer.sys` via Service Control Manager. Handles test-signing setup and seed generation. Also supports BYOVD (Bring Your Own Vulnerable Driver) path for loading on machines where test-signing is undesirable.

## Files

```
loader/
├── main.cpp          entry, CLI args
├── scm.cpp           SCM-based driver load/unload
├── scm.h
├── testsign.cpp      bcdedit test-sign enable/disable + reboot prompt
├── testsign.h
├── seeds.cpp         generates random seeds, writes to driver registry key
├── seeds.h
├── byovd.cpp         BYOVD loader (uses a known-vulnerable signed driver to get ring-0)
├── byovd.h
└── CMakeLists.txt
```

## Loading Methods

### Method A — Test Signing (simplest)

Enables Windows test-signing boot flag, allows loading of self-signed drivers.

```
loader.exe --enable-testsign
# reboot required
loader.exe --load ..\driver\spoofer.sys
```

Steps performed:
1. `bcdedit /set testsigning on`
2. Prompts for reboot
3. After reboot: creates SCM service entry for `spoofer.sys`, starts the service
4. Generates fresh random seeds into `HKLM\...\HwidSpoofer\Seeds`

Watermark: test-signing leaves a visible desktop watermark (bottom-right corner). Remove with a resource-hacked `user32.dll.mui` or a 3rd-party watermark remover — out of scope for this project.

### Method B — BYOVD (no test-sign watermark)

Uses a signed-but-vulnerable driver to execute arbitrary kernel code, then manually maps `spoofer.sys` into kernel memory without going through SCM.

The BYOVD carrier is not bundled — you supply a `.sys` from the known-vulnerable driver list (e.g., `RTCore64.sys`, `gdrv.sys`). loader.exe uses it to:

1. Load the carrier via SCM (it's legitimately signed, loads fine)
2. Use the carrier's vulnerability to get a kernel read/write primitive
3. Manually map `spoofer.sys` into kernel memory, resolve imports against ntoskrnl, call `DriverEntry`
4. Unload the carrier

```
loader.exe --byovd --carrier C:\path\to\carrier.sys --load ..\driver\spoofer.sys
```

> BYOVD carrier is user-supplied. Carrier path is passed as an argument, never hardcoded.

### Method C — DSE Bypass (CI.dll patch)

Temporarily patches `g_CiEnabled` in `CI.dll` / `CiOptions` in `ntoskrnl` to disable Driver Signature Enforcement for the duration of the load, then restores it. Requires a kernel R/W primitive (from BYOVD or existing ring-0 access).

```
loader.exe --dse-patch --load ..\driver\spoofer.sys
```

## Seed Generation

On first load, generates cryptographically random seeds for every spoofed identity:

```cpp
// seeds.cpp
BCryptGenRandom(NULL, seed, seedLen, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
```

Seeds are written to the driver's registry key before the driver starts so `DriverEntry` can read them and initialize the spoof tables.

Re-generate seeds (new identity every time you want to rotate):

```
loader.exe --reseed
# driver must be reloaded after reseed
loader.exe --unload
loader.exe --load ..\driver\spoofer.sys
```

## Args

```
loader.exe [options]

  --load <path>         load and start the driver
  --unload              stop and remove the driver service
  --reseed              generate new random seeds
  --enable-testsign     run bcdedit, prompt reboot
  --disable-testsign    run bcdedit, prompt reboot
  --byovd               use BYOVD path (requires --carrier)
  --carrier <path>      path to BYOVD carrier .sys
  --dse-patch           use DSE bypass path (requires kernel primitive already available)
  --status              print current load state + active seed hashes
```

## Build

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Output: `build/Release/loader.exe`
