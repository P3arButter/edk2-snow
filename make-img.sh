#!/bin/sh
# Make a bootable USB/SD image: signed EDK2 kernel partition + ESP.
# Usage: ./make-img.sh [kpart [system.img]]   (needs cgpt, mkfs.vfat, mtools; run build.sh first)
# system.img: a bootable stick with an MBR and one FAT partition, such as xparm's
# xp-live.img; its partition takes the place of the ESP with the UEFI shell.
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
OUT=$ROOT/out
KPART=${1:-$OUT/snow-uefi.kpart}
SYSTEM=${2:-}
IMG=$OUT/snow-uefi-usb.img
SHELL_EFI=$(find "$ROOT/Build/Snow" -path '*RELEASE*/ARM/Shell.efi' | head -1)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

if [ -n "$SYSTEM" ]; then
  IMG=$OUT/snow-$(basename "$SYSTEM")
  set -- $(od -An -tu4 -j454 -N8 "$SYSTEM")      # start and length of the first partition
  dd if="$SYSTEM" of="$TMP/esp" iflag=skip_bytes,count_bytes bs=1M \
     skip=$(($1 * 512)) count=$(($2 * 512)) status=none
else
  truncate -s 64M "$TMP/esp"
  /usr/sbin/mkfs.vfat -F 32 -n SNOWESP "$TMP/esp" >/dev/null
  mmd -i "$TMP/esp" ::/EFI ::/EFI/BOOT
  mcopy -i "$TMP/esp" "$SHELL_EFI" ::/EFI/BOOT/BOOTARM.EFI
fi
SECTORS=$(($(stat -c %s "$TMP/esp") / 512))

# sectors: kernel at 8192 (4 MiB), ESP at 32768 (16 MiB), backup GPT behind it
rm -f "$IMG"
truncate -s $(((32768 + SECTORS + 2048) * 512)) "$IMG"
cgpt create "$IMG"
cgpt add -i 1 -t kernel -b 8192 -s 16384 -S 1 -T 1 -P 10 -l uefi "$IMG"
cgpt add -i 2 -t efi -b 32768 -s "$SECTORS" -l esp "$IMG"
cgpt boot -p "$IMG" >/dev/null
dd if="$KPART" of="$IMG" bs=512 seek=8192 conv=notrunc status=none
dd if="$TMP/esp" of="$IMG" bs=1M oflag=seek_bytes seek=$((32768 * 512)) conv=notrunc status=none
ls -l "$IMG"
