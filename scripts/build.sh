#!/usr/bin/env bash
# Build one firmware variant and copy its .uf2 into dist/.
#
#   scripts/build.sh BOARD [VERSION]
#
# BOARD   pico | pico_w | pico2 | pico2_w   -> dist/usb2clovercon-<board>.uf2
#
# Needs PICO_SDK_PATH (SDK 2.x with lib/tinyusb, plus lib/cyw43-driver for W boards),
# cmake, ninja and arm-none-eabi-gcc.
set -euo pipefail

board="${1:?usage: scripts/build.sh BOARD [VERSION]}"
version="${2:-}"
root="$(cd "$(dirname "$0")/.." && pwd)"

case "$board" in
  pico)    short=pico ;;
  pico_w)  short=picow ;;
  pico2)   short=pico2 ;;
  pico2_w) short=pico2w ;;
  *) echo "unknown board: $board" >&2; exit 2 ;;
esac

name="usb2clovercon-$short"
args=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DPICO_BOARD="$board")
[ -n "$version" ] && args+=(-DUSB2CLOVERCON_VERSION="$version")

build="$root/build/$name"
cmake -S "$root" -B "$build" "${args[@]}"
cmake --build "$build"

mkdir -p "$root/dist"
cp "$build/usb2clovercon.uf2" "$root/dist/$name.uf2"
echo "built dist/$name.uf2"
