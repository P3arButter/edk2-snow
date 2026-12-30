#!/bin/sh
# Build EDK2 for google-snow and wrap it as a signed ChromeOS kernel partition.
# Usage: ./build.sh [DEBUG|RELEASE] [extra edk2 build args, e.g. -D FB_DEBUG=TRUE]
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd)
TARGET=${1:-DEBUG}
[ $# -gt 0 ] && shift
DTS_TREE=$ROOT/ref/linux-dts
KEYS=${KEYS:-/usr/share/vboot/devkeys}
OUT=$ROOT/out
mkdir -p "$OUT"

for p in "$ROOT"/SnowPkg/Patches/*.patch; do
  git -C "$ROOT/edk2" apply --reverse --check "$p" 2>/dev/null || git -C "$ROOT/edk2" apply "$p"
done

export WORKSPACE="$ROOT" PACKAGES_PATH="$ROOT/edk2:$ROOT" EDK_TOOLS_PATH="$ROOT/edk2/BaseTools"
export GCC_ARM_PREFIX=${GCC_ARM_PREFIX:-arm-linux-gnueabihf-}
[ -x "$EDK_TOOLS_PATH/Source/C/bin/GenFv" ] || make -C "$EDK_TOOLS_PATH" -j"$(nproc)"
cd "$ROOT"
# edksetup.sh parses "$@", so hide our extra build arguments from it.
EXTRA=$*
set --
set +u
. "$ROOT/edk2/edksetup.sh" --reconfig >/dev/null
set -u
build -a ARM -t GCC -b "$TARGET" -p SnowPkg/Snow.dsc -n "$(nproc)" $EXTRA

cp "$ROOT/Build/Snow/${TARGET}_GCC/FV/SNOW_EFI.fd" "$OUT/"
for dtb in exynos5250-snow exynos5250-snow-rev5; do
  cpp -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
      -I "$DTS_TREE/include" -I "$DTS_TREE/arch/arm/boot/dts/samsung" \
      "$DTS_TREE/arch/arm/boot/dts/samsung/$dtb.dts" |
    dtc -q -I dts -O dtb -p 1024 -o "$OUT/$dtb.dtb" -
done
cp "$ROOT/SnowPkg/Image/snow.its" "$OUT/"
(cd "$OUT" && mkimage -f snow.its snow.itb >/dev/null)

echo "console=ttySAC3,115200" > "$OUT/cmdline"
dd if=/dev/zero of="$OUT/bootloader.stub" bs=512 count=1 status=none
futility vbutil_kernel --pack "$OUT/snow-uefi.kpart" \
  --arch arm --version 1 \
  --keyblock "$KEYS/kernel.keyblock" \
  --signprivate "$KEYS/kernel_data_key.vbprivk" \
  --vmlinuz "$OUT/snow.itb" \
  --config "$OUT/cmdline" \
  --bootloader "$OUT/bootloader.stub"
futility vbutil_kernel --verify "$OUT/snow-uefi.kpart" \
  --signpubkey "$KEYS/kernel_subkey.vbpubk" >/dev/null
ls -l "$OUT/snow-uefi.kpart"
