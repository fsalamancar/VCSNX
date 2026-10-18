#!/usr/bin/env bash
# Runs the Mac test bench build against the user's own PSP_DATA (spec H2).
# Usage: tools/run_mac.sh <path to PSP_DATA>   (extra PSPRECOMP_* variables pass through)
# VCSNX_BUILD_DIR (default build/mac) and VCSNX_MAC_EXE (default vcsnx) pick another build or executable;
# VCSNX_MAC_INI another VCSNative.ini (default config/VCSNative.ini), e.g. one with the console's effects.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DATA="${1:?usage: tools/run_mac.sh <path to PSP_DATA>}"
BIN="${VCSNX_BUILD_DIR:-$ROOT/build/mac}/bin"
EXE="${VCSNX_MAC_EXE:-vcsnx}"
[ -x "$BIN/$EXE" ] || { echo "build first: cmake --build --preset mac ($BIN/$EXE)" >&2; exit 3; }
if [ ! -f "$DATA/EBOOT.BIN" ] && [ ! -f "$DATA/PSP_GAME/SYSDIR/BOOT.BIN" ]; then
    echo "no decrypted ELF under $DATA" >&2; exit 4
fi
ln -sfn "$DATA" "$BIN/PSP_DATA"
cp "${VCSNX_MAC_INI:-$ROOT/config/VCSNative.ini}" "$BIN/VCSNative.ini"
cd "$BIN"
PSPRECOMP_FRAME_TIME_DIAG=1 exec "$BIN/$EXE"
