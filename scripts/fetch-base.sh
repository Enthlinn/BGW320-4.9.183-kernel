#!/usr/bin/env bash
# fetch-base.sh -- download the pinned official ImmortalWrt 25.12.2 armsr/armv8
# rootfs tarball used as the base of the 4.19.183 rootfs image.
#
#   scripts/fetch-base.sh [CACHE_DIR]       # default <repo>/cache
#
# The SHA-256 below is the same gate enforced by rootfs/scripts/build-image.sh.
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
DEST=${1:-${CACHE_DIR:-$ROOT/cache}}
NAME=immortalwrt-25.12.2-armsr-armv8-rootfs.tar.gz
URL=https://downloads.immortalwrt.org/releases/25.12.2/targets/armsr/armv8/$NAME
SHA256=406f7fd685eb33440afa4cbab1bc87a715cad7e4639569e8d31b25333f5c8b36

mkdir -p "$DEST"
if [ -f "$DEST/$NAME" ] && echo "$SHA256  $DEST/$NAME" | sha256sum -c --status -; then
	echo "cached  $DEST/$NAME"
	exit 0
fi
echo "fetch   $URL"
curl -fL --retry 5 --retry-delay 3 -o "$DEST/$NAME.tmp" "$URL"
echo "$SHA256  $DEST/$NAME.tmp" | sha256sum -c -
mv -f "$DEST/$NAME.tmp" "$DEST/$NAME"
echo "base    $DEST/$NAME"
