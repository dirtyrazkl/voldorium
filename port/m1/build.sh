#!/usr/bin/env bash
# Voldorium build script — Linux (clean-room)
# Usage: ./build.sh [debug|release]
set -euo pipefail

MODE="${1:-release}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="$ROOT/build/$TAG_DIR"
mkdir -p "$BUILD"
cd "$ROOT/port/m1"

case "$MODE" in
  debug)   OPT="-g -O1";        TAG="debug" ;;
  release) OPT="-O2 -flto";     TAG="release" ;;
  *) echo "Usage: $0 [debug|release]"; exit 1 ;;
esac

# --- shaders (glslc compiles GLSL -> SPIR-V for vulkan10) ---
echo "[shaders] compiling GLSL -> SPIR-V"
glslc render.vert.glsl -o "$BUILD/voldorium.vert.spv" --target-env vulkan10 2>/dev/null || true
glslc render.frag.glsl -o "$BUILD/voldorium.frag.spv" --target-env vulkan10 2>/dev/null || true

# --- compile the M1 module (68k->SH4 recompiler + host, SH4_MODULE flavor) ---
echo "[m1] compiling ($TAG)"
cc -std=gnu23 -I sh4c -I ../sh4c -I ../build/xrfix/sysinc $OPT \
   /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 \
   -lm \
   module.c sh4c/port_shim.o ../sh4c/*.o ../../dc/68kdis.o \
   -o "$BUILD/voldorium.elf" -Wl,-e,_start

echo "[m1] done -> $BUILD/voldorium.elf"
