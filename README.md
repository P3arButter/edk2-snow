# EDK2 (UEFI) for google-snow (Samsung Chromebook XE303C12, Exynos 5250)

## How it boots
Stock ChromeOS U-Boot (read-only firmware, untouched) -> vboot kernel partition
signed with the public developer keys -> FIT image (EDK2 as the "kernel" plus
both Snow device trees) -> EDK2 at 0x40200000, `r2` = device tree.

## Status
Seen working on real hardware: boot from USB, screen, UEFI shell, built-in
keyboard, ACPI, both CPU cores (ACPI parking protocol), the quiet RELEASE
build, and booting an OS: Windows XP for ARM (xparm) starts to its desktop.
All with the eMMC/SD drivers left out (`-D MMC_ENABLE=FALSE`).

Not yet confirmed on hardware:
- eMMC and SD card. eMMC is exposed read/write: be careful with disk tools.
- The 32 kHz clock for the Wi-Fi chip (one bit in the MAX77686 power chip).
- The boot logo.
- Reset/power off.

Known problem: one unexplained hang while enumerating USB at startup.

Not implemented:
- USB 3.0 port.
- Persistent UEFI variables: boot entries are lost on reboot.
- Real-time clock.
- Low/full-speed USB devices plugged straight in (no OHCI); use a hub.

## Build (Debian)
    apt install gcc-arm-linux-gnueabihf vboot-kernel-utils cgpt dosfstools mtools \
                u-boot-tools device-tree-compiler uuid-dev acpica-tools

    git clone https://github.com/P3arButter/edk2-snow && cd edk2-snow
    git submodule update --init --depth 1 edk2
    git -C edk2 submodule update --init --depth 1 \
        BaseTools/Source/C/BrotliCompress/brotli \
        MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
        MdePkg/Library/MipiSysTLib/mipisyst MdePkg/Library/BaseFdtLib/libfdt
    git clone --depth 1 --filter=blob:none --sparse -b v6.18.63-exynos5-lts \
        https://gitlab.com/exynos5-mainline/linux.git ref/linux-dts
    git -C ref/linux-dts sparse-checkout set arch/arm/boot/dts/samsung \
        include/dt-bindings include/uapi/linux scripts/dtc/include-prefixes

    ./build.sh RELEASE                    # quiet -> out/snow-uefi.kpart
    ./build.sh RELEASE -D MMC_ENABLE=FALSE   # without the eMMC/SD drivers
    ./build.sh DEBUG -D FB_DEBUG=TRUE     # firmware log on the screen
    ./make-img.sh                         # -> out/snow-uefi-usb.img (needs a RELEASE build)

`-D SMP_ENABLE=FALSE` gives the OS one core only.
`-D FB_OFF_AT_EXIT=TRUE` turns the display off at ExitBootServices, for Linux.
By default the OS inherits the live framebuffer.

`edk2/` is edk2-stable202508, the last with 32-bit ARM. `ref/linux-dts/` is only
used for the two Snow device trees.

The boot logo is `SnowPkg/Drivers/SnowLogoDxe/Logo.bmp` (24-bit BMP).

## Run from a USB stick
1. Developer mode: Esc+Refresh+Power, then Ctrl+D.
2. In ChromeOS, as root: `crossystem dev_boot_usb=1 dev_boot_signed_only=0`
3. `dd if=out/snow-uefi-usb.img of=/dev/sdX bs=4M conv=fsync` (erases the stick)
4. Stick in the USB 2.0 (black) port, then Ctrl+U at the developer screen.

The image's second partition is a FAT ESP; replace `EFI/BOOT/BOOTARM.EFI` with
your own loader. The "OS verification is OFF" screen belongs to the read-only
ChromeOS firmware and is not something this package can change.

## Notes for an OS port
- ARMv7, CPU handed over in secure SVC mode; the second core waits in the ACPI
  parking protocol's loop, its mailbox is in the MADT.
- GOP framebuffer: 1366x768, 32-bit XRGB at 0x41000000, reserved memory.
- DRAM at 0x40000000 (2 GiB); GICv2 at 0x10481000 / 0x10482000.

## Keyboard chip (EC) warnings
The built-in keyboard hangs off the ChromeOS EC. If the EC's I2C handling
stalls, its watchdog reboots the whole machine. See the comments in
`SnowPkg/Drivers/SnowKeyboardDxe/CrosEc.c` before changing bus timing.
`gBS->Stall` rounds up to 100 us on this platform.

## Layout
- `SnowPkg/` - the platform: libraries, drivers, DSC/FDF, FIT source.
- `SnowPkg/Patches/` - one EDK2 fix (32-bit PeilessSec passed garbage as the
  Transfer List pointer); applied by `build.sh`.
- `test/` - QEMU machine and runner. Copy `qemu_snow_stub.c` into QEMU 10.0
  `hw/arm/`, add `arm_ss.add(files('qemu_snow_stub.c'))` to its meson.build,
  then `python3 test/run.py <qemu> --usb disk.img`. It has no MMC or EC model.
