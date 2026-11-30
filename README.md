# A64CorePkg

A modular, configuration-driven EDK II UEFI bootloader package for booting ARM64e Darwin / XNU kernels on generic AArch64 UEFI platforms.

> [!WARNING]
> `A64CorePkg` is in early alpha development. Interfaces, `config.plist` schema, and boot/handoff behavior are not yet finalized and may change without notice.

## Components

- **`Application/Bootstrap`** (`Bootstrap.efi` / `BOOTAA64.EFI`) -- Locates and launches `\EFI\AC\A64Core.efi`.
- **`Application/A64Core`** (`A64Core.efi`) -- Main UEFI bootloader.
- **`Platform/AcApfsDxe`** (`AcApfsDxe.efi`) -- Read-only APFS UEFI filesystem driver.
- **`Library/`** -- Modular C libraries: `AcAcpiLib` (ACPI/AML), `AcAdtLib` (ADT), `AcApfsLib` (APFS), `AcConfigurationLib` (Plist/config), `AcImg4Lib` (IMG4/LZFSE/LZSS), `AcMachoLib` (Mach-O/Fileset patching & kext prelinking), `AcHandoffLib` (EL2 / SecureLaunch handoff), and `AcMainLib` (boot menu & orchestration).
- **`Tests/`** -- Synthetic host unit test suites.

## ESP Layout

```text
EFI/
├── BOOT/
│   └── BOOTAA64.EFI              # Copy of Bootstrap.efi
└── AC/
    ├── A64Core.efi
    ├── config.plist              # Top-level dicts: UEFI, Boot, Video, Platform, Kernel, ADT, Debug
    ├── Drivers/
    │   └── AcApfsDxe.efi         # UEFI.Drivers
    ├── Kexts/                    # Kernel.Add (Kexts/<BundlePath>/...)
    ├── Monitor/
    │   └── A64CoreMonitor.bin    # Default Boot.MonitorPath
    └── TcbLaunch/
        └── tcblaunch.exe         # Default Boot.TcbLaunchPath (optional, Slbounce mode)
```

Additional files referenced by `Kernel.TrustCaches` and `ADT.Files` are also resolved relative to `EFI/AC/`. All platform identity, kernel patches, kext injection, and ADT overlays are read from `config.plist`; no machine-specific configuration is built into the EFI binaries.

## Build & Test

Requires Linux or macOS with LLVM/Clang (`clang`, `lld`, `llvm-objcopy`, `llvm-ar`), `make`, `python3`, `git`, and `uuid-dev` (Debian/Ubuntu). `./build.sh` automatically initializes the required minimal `ThirdParty/edk2` submodules.

```bash
./build.sh debug       # Build AARCH64 DEBUG targets
./build.sh release     # Build AARCH64 RELEASE targets
./build.sh all         # Build both DEBUG and RELEASE
./build.sh test        # Run host unit tests
./build.sh fmt-check   # Check clang-format compliance
./build.sh clean       # Remove Build/ and Conf/
```

Outputs are written to `Build/A64CorePkg/<TARGET>_CLANGDWARF/AARCH64/` (`Bootstrap.efi`, `A64Core.efi`, `AcApfsDxe.efi`). Set `CLANGDWARF_BIN` to override the LLVM binary directory.

## Credits

- [OpenCorePkg](https://github.com/acidanthera/OpenCorePkg) -- Bootloader architecture and binary patch schema inspiration (`BSD-3-Clause`).
- [EDK II](https://github.com/tianocore/edk2) -- UEFI build framework (`ThirdParty/edk2`, `BSD-2-Clause-Patent`).
- [slbounce](https://github.com/TravMurav/slbounce) -- Qualcomm SecureLaunch EL2 handoff mechanism (`BSD-3-Clause`).
- [lzfse](https://github.com/lzfse/lzfse) -- LZFSE decompression reference (`BSD-3-Clause`).

## License

Licensed under the **BSD 3-Clause License**. See [LICENSE](LICENSE) for details.

> **Disclaimer**: Independent open-source project for research and educational use. Not affiliated with Apple Inc., Qualcomm Incorporated, or TianoCore. No proprietary OS images, firmware, or keys are distributed here.
