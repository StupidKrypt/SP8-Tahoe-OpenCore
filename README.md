# OpenCore EFI for Microsoft Surface Pro 8 — macOS Tahoe 26

OpenCore 1.0.8 (DEBUG build) EFI for the **Surface Pro 8 (Intel i5-1135G7, Iris Xe)** running **macOS Tahoe 26.7.3 (25G342)**.
Built and tested on one device: i5-1135G7, 8 GB RAM, 256 GB NVMe, Intel AX201 Wi-Fi/Bluetooth, Surface UEFI 33.106.143.

> **Experimental.** This is a hackintosh on unsupported hardware. Back up Windows and your data first, and keep a
> way to boot Windows. Nothing here is affiliated with Apple, Microsoft or the projects credited below.

## What works

| Hardware | Status | How |
|---|---|---|
| Graphics acceleration (Metal) on the built-in screen | ✅ after a post-install step | [IrisXe driver](https://github.com/zep245/IrisXe-macos-driver) v1.3.0 + `config-irisxe.plist` |
| HiDPI (1440 × 960 "Retina" on 2880 × 1920) | ✅ | IrisXe driver's `nmx-hidpi.sh` |
| Touchscreen | ✅ single touch (tap = click, drag) | SurfaceITHC (new, in this repo) |
| Type Cover keyboard and touchpad, power/volume buttons, battery | ✅ | BigSurface |
| Speakers | ✅ | AppleALC + SimpleHDA |
| Wi-Fi (Intel AX201) | ✅ | itlwm (use the [HeliPort](https://github.com/OpenIntelWireless/HeliPort) app to join networks) |
| Bluetooth, including AirPods | ✅ | IntelBluetoothFirmware + patched BlueToolFixup |
| Multi-finger touch gestures, Surface Pen | ❌ | needs IPTS multitouch support, not written yet |
| Cameras, sleep/wake | ❓ untested | |

Graphics: Apple's own Tiger Lake driver (and WhateverXe) left this panel **black**. The IrisXe driver, a port of
Intel's Linux i915 driver, is what works. Until it is installed the screen runs unaccelerated (`config-base.plist`).

## What's in the box

```
EFI/
  BOOT/BOOTx64.efi
  OC/
    config.plist           active config, ships as a copy of config-base.plist
    config-base.plist      install + first boots: everything except graphics acceleration
    config-irisxe.plist    after the IrisXe driver is installed: + acceleration (AMFI off, see Security)
    ACPI/ Drivers/ Kexts/ Tools/
Utilities/switch-config.sh  switch base <-> irisxe from macOS
Utilities/install-irisxe.sh install the IrisXe graphics driver (post-install)
Source/SurfaceITHC/        source of the touchscreen kext (public domain port of quo/ithc-linux)
Patches/                   the BlueToolFixup patch used for the bundled build
```

SMBIOS: **MacBookPro16,2**. SIP: `csr-active-config 03080000`.

## 1. Generate your own serial numbers (required)

The configs ship with **placeholder** SMBIOS values (`W00000000001`, `M0000000000000001`, zero UUID,
ROM `112233445566`). Never reuse anyone else's.

1. Run [GenSMBIOS](https://github.com/corpnewt/GenSMBIOS) for **MacBookPro16,2**.
2. In **both** `config-base.plist` and `config-irisxe.plist` (and `config.plist`), set under `PlatformInfo > Generic`:
   `SystemSerialNumber`, `MLB`, `SystemUUID`, and `ROM` (6 bytes; your Wi-Fi MAC address works well).
3. Check the serial is **not** valid on Apple's coverage site (you want "invalid serial").

Use [ProperTree](https://github.com/corpnewt/ProperTree) to edit plists; don't use a plain text editor.

## 2. Make the installer USB

Follow Dortania's [OpenCore Install Guide](https://dortania.github.io/OpenCore-Install-Guide/) to make a
macOS Tahoe installer (`macrecovery.py` from OpenCorePkg on Windows/Linux, or a full installer from a Mac).
Format the stick GPT + FAT32 and copy this repo's `EFI` folder to the root of the stick.

## 3. Surface UEFI settings

1. Shut down. Hold **Volume Up**, press **Power**, keep holding until Surface UEFI opens.
2. **Security > Secure Boot > None** (the red bar at boot afterwards is normal).
3. **Boot configuration**: turn on *Enable boot from USB devices* and *Enable alternate boot sequence*.
4. If Windows uses BitLocker, have its recovery key ready: booting Windows through OpenCore can ask for it once.

## 4. Install macOS

1. Attach the Type Cover. A USB hub with a mouse is a good backup during setup.
2. Shut down. Hold **Volume Down**, press **Power**, keep holding until the screen changes: it boots the USB.
3. Pick the installer in the OpenCore menu. Verbose text (`-v`) scrolls by on purpose; first boots are slow.
4. Erase a partition as APFS in Disk Utility and install. Pick **Macintosh HD** in the menu after each restart.

## 5. Graphics acceleration (post-install)

1. Download `nmxgpu-macos-15.zip`, `nmx-vulkan-macos-15-intel.zip` and `IrisXe.Manager.app.zip` from the
   [IrisXe driver v1.3.0 release](https://github.com/zep245/IrisXe-macos-driver/releases/tag/v1.3.0) into one folder, then,
   booted with `config-base.plist`: `sudo bash Utilities/install-irisxe.sh ~/Downloads/<that folder>`.
   It runs the driver's own installer with the options used on the tested device. The boot-args in `config-irisxe.plist`
   that go with it: `nmxintel=1 nmxaccel=1 -nmintelfboff nmxws=1 nmxcopyfwd=1 nmxautoarm=1 nmxmodern=1 nmxintelfb=1 -nmxnosnap`.
2. If macOS reports a blocked extension: **System Settings > Privacy & Security > Allow**, then restart.
3. Switch to the acceleration config and restart:
   `sudo bash Utilities/switch-config.sh irisxe /Volumes/<your EFI or USB volume>`
4. Sharper text: `sudo bash "/Library/Application Support/IrisXe/install-1.3.0/nmxgpu/out/nmx-hidpi.sh" on`, restart,
   then pick **1440 × 960 (HiDPI)** in System Settings > Displays.
5. Only apps on `/Library/GPUBundles/nvmtl-allow.txt` get Metal; others draw on the CPU. Add apps there as needed.

If the screen goes black, hold Power, boot again and pick the other config — or from Windows/the USB copy
`config-base.plist` over `config.plist`. The IrisXe driver stays off with `config-base.plist` (`-nvoff`).

## 6. Boot without the USB (optional)

Copy `EFI/OC` to the internal EFI partition (`EFI/OC`, next to Windows' `EFI/Microsoft`; **don't touch
`EFI/Microsoft` or `EFI/BOOT`**) and add a firmware boot entry for `\EFI\OC\OpenCore.efi`, e.g. from an administrator
PowerShell in Windows:

```
bcdedit /copy {bootmgr} /d "OpenCore"
bcdedit /set {<id printed above>} path \EFI\OC\OpenCore.efi
bcdedit /set {fwbootmgr} displayorder {<id>} /addfirst
```

The 200 MB Surface EFI partition has room for this EFI (about 40 MB). Undo by deleting `EFI\OC` and the entry
(`bcdedit /delete {<id>}`). Alternatively set `Misc > Boot > LauncherOption` to `Full` once OpenCore lives there.

## Security

- **`config-irisxe.plist` turns AMFI (code-signing enforcement) off** (`amfi_get_out_of_my_way=0x1 amfi=0x80` + AMFIPass).
  The IrisXe driver requires it. This weakens macOS security; `config-base.plist` keeps AMFI on.
- SIP is partly disabled (`03080000`), Secure Boot is off in Surface UEFI, and OpenCore's `SecureBootModel` is `Disabled`.

## Fixes specific to this build

- **Bluetooth on Tahoe 26.7.3**: NVRAM `bluetoothExternalDongleFailed = 00` and `bluetoothInternalControllerInfo =
  00×14` plus boot-arg `-btlfxallowanyaddr` stop bluetoothd's "Can't obtain vendorID and productID" loop
  ([IntelBluetoothFirmware#513](https://github.com/OpenIntelWireless/IntelBluetoothFirmware/issues/513)).
  BlueToolFixup **2.7.3** is BrcmPatchRAM master `eea2846` built with `Patches/btlfx-pagein.patch` from
  [acidanthera/bugtracker#2575](https://github.com/acidanthera/bugtracker/issues/2575), which stops bluetoothd from
  crashing (SIGBUS) when a device connects. IntelBTPatcher is not used.
- **Battery**: ACPI patch FADT power profile tablet → mobile, so BigSurface's battery driver loads.
- **Touchscreen (SurfaceITHC 0.2.0)**: drives the Intel Touch Host Controller (`8086:A0D0`) in legacy THC mode, reads the
  touch IC's single-touch report (ID 0x40) and presents it as an absolute pointer. Boot-args: `-ithcoff` (disable),
  `-ithcdbg` (verbose log), `-ithcraw` (publish the raw touch IC instead, for multitouch development), `-ithcpoll`.
  Debug info without root: `ioreg -rc SurfaceITHC -d1` (`DebugLog`, `LiveRegs`, counters).

## Troubleshooting

- Stuck boot: take a photo of the last verbose lines. Try `config-base.plist`.
- Bluetooth off: do a full Shut Down (not Restart), wait 10 s, start again.
- OpenCore logging: set `Misc > Debug > Target` to `67` to write `opencore-*.txt` logs to the EFI partition.

## Credits and licenses

Bundled binaries keep their own licenses; source for each is at the links.

| Component | Version | Source | License |
|---|---|---|---|
| OpenCore | 1.0.8 | [acidanthera/OpenCorePkg](https://github.com/acidanthera/OpenCorePkg) | BSD-3-Clause |
| Lilu, VirtualSMC/SMCProcessor, AppleALC, RestrictEvents, NVMeFix | 1.7.2, 1.3.8, 1.9.8, 1.1.6, 1.1.3 | [acidanthera](https://github.com/acidanthera) | BSD-3-Clause |
| BlueToolFixup (patched) | 2.7.3 | [acidanthera/BrcmPatchRAM](https://github.com/acidanthera/BrcmPatchRAM) `eea2846` + `Patches/` | GPL-2.0 |
| itlwm, IntelBluetoothFirmware | 2.3.0, 2.4.0 | [OpenIntelWireless](https://github.com/OpenIntelWireless) | GPL-2.0 / GPL-3.0 |
| BigSurface, BigSurfaceHIDDriver, VoodooGPIO, VoodooSerial, VoodooInput | 1.2.0 / 1.0.0 / 1.2.0 / 1.2 / 1.1.3 | [Xiashangning/BigSurface](https://github.com/Xiashangning/BigSurface) (community Surface Laptop 4 Tiger Lake build, "SL4-TGL-Input-Working-v1"), [VoodooI2C](https://github.com/VoodooI2C), [acidanthera/VoodooInput](https://github.com/acidanthera/VoodooInput) | GPL |
| SimpleHDA | 1.0.2 | [laobamac/SimpleHDA](https://github.com/laobamac/SimpleHDA) | see upstream |
| AMFIPass | 1.4.1 | [dortania/OpenCore-Legacy-Patcher](https://github.com/dortania/OpenCore-Legacy-Patcher) payloads | see upstream |
| SurfaceITHC | 0.2.0 | `Source/SurfaceITHC`, port of [quo/ithc-linux](https://github.com/quo/ithc-linux) | public domain (CC0), like ithc-linux |
| IrisXe driver (not bundled) | 1.3.0 | [zep245/IrisXe-macos-driver](https://github.com/zep245/IrisXe-macos-driver) | PolyForm Noncommercial 1.0.0 |

Also thanks to [linux-surface](https://github.com/linux-surface/linux-surface) and
[Dortania](https://dortania.github.io/).
