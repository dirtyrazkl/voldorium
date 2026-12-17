#!/bin/bash
# PC test build of the GLES (Quest) renderer: render.c + xr.c with -DM1_GLES, the rest from the
# last normal build (work/obj). Output: VR-build/voldorium-gles. Run rebuild_vr.sh first.
set -e
V="$(cd "$(dirname "$0")/../.." && pwd)"; cd $V/port
NDKINC=~/Android/Sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include
GI=$V/work/glesinc; mkdir -p $GI; for d in GLES2 GLES3; do [ -e $GI/$d ] || ln -s $NDKINC/$d $GI/$d; done
export ZIG_GLOBAL_CACHE_DIR=$V/work/zig-cache ZIG_LOCAL_CACHE_DIR=$V/work/zig-cache
ZT=$(grep -oP "^ZIG_TARGET = '\K[^']+" $V/tools/build.py)
CC="$V/toolchain/zig-x86_64-linux-0.14.1/zig cc -target $ZT"
O=$V/work/obj-gles; mkdir -p $O
F="-O1 -ffp-contract=off -fno-strict-aliasing -I sh4c -DSH4_TAG_WRITES -DM1_GLES -I $GI -I $V/work/sysinc -I $V/work/sysinc/SDL2 -D_REENTRANT -I $V/third_party/ggpo/src/include -I m1 -DSC_BUILD_ID=\"gles\" -Wall"
for f in render xr; do $CC $F -c -o $O/m1_$f.o m1/$f.c 2>&1 | grep -E "error|warning" | head -30 & done; wait
OBJS=$(ls $V/work/obj/m1_*.o | grep -v -e m1_render.o -e m1_xr.o) 
$V/toolchain/zig-x86_64-linux-0.14.1/zig c++ -target $ZT -o $V/VR-build/voldorium-gles $OBJS $O/m1_render.o $O/m1_xr.o $V/work/obj/ggpo_*.o \
  -L$V/toolchain/linux-deps/lib -L$V/work/gleslib -lSDL2 -lGLESv2 -lGL -lm -ldl -lpthread -Wl,--allow-shlib-undefined
echo "built $V/VR-build/voldorium-gles"
