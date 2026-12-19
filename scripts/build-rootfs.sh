#!/usr/bin/env bash
# build-rootfs.sh -- assemble the complete 4.19.183 BGW320-505 rootfs image
# (squashfs + OS container with vmlinux.lz and DTB at 0x08000000).
#
# Usage:
#   scripts/build-rootfs.sh [--base FILE] [--kernel-lz FILE] [--dtb FILE]
#                            [--out-dir DIR] [--image-name NAME]
#
# Inputs default to:
#   cache/immortalwrt-25.12.2-armsr-armv8-rootfs.tar.gz  (auto-downloaded via
#                                                         scripts/fetch-base.sh)
#   out/vmlinux.lz                                      (script generates it from
#                                                         out/Image if absent)
#   prebuilt/96858-rdpa419.dtb
#   out-rootfs/
#
# The default output image is
#   immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img
# and is always 201,326,592 bytes. The bootfs partition (p2/p6) is NOT part of
# this package and is never modified by the image or upgrade script.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
OUT_DIR=${OUT_DIR:-$ROOT/out-rootfs}
IMAGE_NAME=${BGW_IMAGE_NAME:-immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img}
BASE=${BGW_BASE_TARBALL:-$ROOT/cache/immortalwrt-25.12.2-armsr-armv8-rootfs.tar.gz}
KERNEL_LZ=${KERNEL_LZ:-$ROOT/out/vmlinux.lz}
DTB=${BGW_DTB:-$ROOT/prebuilt/96858-rdpa419.dtb}

while [ $# -gt 0 ]; do
	case "$1" in
		--base)        BASE="$2"; shift 2 ;;
		--kernel-lz)   KERNEL_LZ="$2"; shift 2 ;;
		--dtb)         DTB="$2"; shift 2 ;;
		--out-dir)     OUT_DIR="$2"; shift 2 ;;
		--image-name)  IMAGE_NAME="$2"; shift 2 ;;
		-h|--help)     sed -n '2,28p' "$0"; exit 0 ;;
		*) echo "unknown argument: $1" >&2; exit 2 ;;
	esac
done

mkdir -p "$OUT_DIR"
if [ ! -f "$BASE" ]; then
	bash "$ROOT/scripts/fetch-base.sh" "$(dirname "$BASE")"
fi
if [ ! -f "$KERNEL_LZ" ]; then
	if [ -f "$ROOT/out/Image" ]; then
		echo "== generating vmlinux.lz from out/Image =="
		python3 "$ROOT/scripts/mk-vmlinux-lz.py" \
			--kernel "$ROOT/out/Image" --out "$OUT_DIR/vmlinux.lz" \
			--la 0x80000 --json "$OUT_DIR/vmlinux-lz.json"
		KERNEL_LZ="$OUT_DIR/vmlinux.lz"
	else
		echo "FATAL: no --kernel-lz and no $ROOT/out/Image; run scripts/build-bgw320.sh first" >&2
		exit 1
	fi
fi
[ -f "$DTB" ] || { echo "FATAL: DTB not found: $DTB" >&2; exit 1; }

bash "$ROOT/rootfs/scripts/build-image.sh" \
	--base "$BASE" --out-dir "$OUT_DIR" --profile sanitized \
	--image-name "$IMAGE_NAME" --kernel-lz "$KERNEL_LZ" --dtb "$DTB"

IMG="$OUT_DIR/$IMAGE_NAME"
[ "$(stat -c%s "$IMG")" = 201326592 ] || { echo "FATAL: image size is not 201326592" >&2; exit 1; }
python3 "$ROOT/scripts/mk-os-container.py" --check "$IMG"
echo "OK  $IMG"
