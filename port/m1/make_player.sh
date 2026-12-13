#!/usr/bin/env bash
# Voldorium player build — assembles a folder with the executables, no game module.
# The builder builds sc_game.dll/sc_game.so from the player's disc on first run.
# Usage: ./make_player.sh [output-dir]
set -euo pipefail

OUT="${1:-./player}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$OUT"
cd "$ROOT/port/m1"

echo "[player] building runtime (release) ..."
cc -std=gnu23 -O2 -flto \
   $(sdl3 --cflags 2>/dev/null || echo "-lSDL3") \
   -lm \
   module.c sh4c/port_shim.o ../sh4c/*.o ../../dc/68kdis.o \
   -o "$OUT/voldorium.exe" -Wl,-e,_start

echo "[player] done -> $OUT/"
