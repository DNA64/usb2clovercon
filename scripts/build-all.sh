#!/usr/bin/env bash
# Build all four boards into dist/, with SHA256SUMS.  Usage: scripts/build-all.sh [VERSION]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
for board in pico pico_w pico2 pico2_w; do
  bash "$root/scripts/build.sh" "$board" "${1:-}"
done
cd "$root/dist" && sha256sum *.uf2 > SHA256SUMS && cat SHA256SUMS
