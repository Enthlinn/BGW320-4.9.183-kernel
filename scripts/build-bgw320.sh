#!/usr/bin/env bash
# Build BGW320-505 Image and DTB without relying on a sibling vendor tree.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
TOOLROOT=${TOOLROOT:?"Set TOOLROOT to the extracted toolchain-v1 directory"}
OUT_DIR=${OUT_DIR:-"$ROOT/out"}
KBUILD_OUTPUT=${KBUILD_OUTPUT:-"$OUT_DIR/kbuild"}
CROSS_COMPILE="$TOOLROOT/gcc-5.5.0-nolibc/aarch64-linux/bin/aarch64-linux-"
HOSTCC=${HOSTCC:-gcc-11}
JOBS=${JOBS:-$(nproc)}
# Kernel 4.19 scripts/setlocalversion appends "+" when the source tree is a
# git checkout without an annotated tag unless LOCALVERSION is explicitly set
# (even with CONFIG_LOCALVERSION_AUTO=n).  The rootfs modules and all vendor
# modules use vermagic "4.19.183", and kmodloader looks in /lib/modules/$(uname -r),
# so force a clean, exact release string.
export LOCALVERSION=

export LD_LIBRARY_PATH="$TOOLROOT/hostlibs/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

[[ -x ${CROSS_COMPILE}gcc ]] || { echo "Missing cross compiler: ${CROSS_COMPILE}gcc" >&2; exit 1; }
[[ -f $ROOT/configs/bgw320_505_defconfig ]] || { echo "Missing BGW320 defconfig" >&2; exit 1; }

mkdir -p "$OUT_DIR" "$KBUILD_OUTPUT"
cp "$ROOT/configs/bgw320_505_defconfig" "$KBUILD_OUTPUT/.config"

make -C "$ROOT" O="$KBUILD_OUTPUT" ARCH=arm64 \
  CROSS_COMPILE="$CROSS_COMPILE" HOSTCC="$HOSTCC" olddefconfig
make -C "$ROOT" O="$KBUILD_OUTPUT" ARCH=arm64 \
  CROSS_COMPILE="$CROSS_COMPILE" HOSTCC="$HOSTCC" quiet=quiet_ \
  -j"$JOBS" Image dtbs

kernel_release=$(cat "$KBUILD_OUTPUT/include/config/kernel.release")
if [ "$kernel_release" != "4.19.183" ]; then
  echo "FATAL: kernel release is '$kernel_release', expected '4.19.183'" >&2
  exit 1
fi

cp "$KBUILD_OUTPUT/arch/arm64/boot/Image" "$OUT_DIR/Image"
cp "$KBUILD_OUTPUT/System.map" "$OUT_DIR/System.map"
cp "$KBUILD_OUTPUT/arch/arm64/boot/dts/broadcom/bgw320-505.dtb" "$OUT_DIR/bgw320-505.dtb"
cp "$KBUILD_OUTPUT/.config" "$OUT_DIR/.config"

artifacts=(Image System.map bgw320-505.dtb .config)
if [[ -n ${CMPLZMA:-} ]]; then
  [[ -x $CMPLZMA ]] || { echo "cmplzma is not executable: $CMPLZMA" >&2; exit 1; }
  [[ -x $(dirname "$CMPLZMA")/lzmacmd ]] || { echo "cmplzma requires lzmacmd in the same directory" >&2; exit 1; }
  "$CMPLZMA" -k -2 -lzma "$KBUILD_OUTPUT/vmlinux" \
    "$KBUILD_OUTPUT/arch/arm64/boot/Image" "$OUT_DIR/vmlinux.lz"
  artifacts+=(vmlinux.lz)
fi

for artifact in "${artifacts[@]}"; do
  [[ -s $OUT_DIR/$artifact ]] || { echo "Empty or missing artifact: $OUT_DIR/$artifact" >&2; exit 1; }
done

(
  cd "$OUT_DIR"
  sha256sum "${artifacts[@]}" > SHA256SUMS
  sha256sum -c SHA256SUMS
  stat -c '%n %s bytes' "${artifacts[@]}" SHA256SUMS
)
