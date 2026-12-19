#!/bin/bash
# Builds the Quest standalone APK (arm64, OpenGL ES 3.2, OpenXR) and installs it over USB.
#   ./build.sh            build + install
#   ./build.sh noinstall  build only
#   ./build.sh push       also copy the game files (the .gdi in disc/gdi with its tracks, BIOS font)
#                         to the headset (first time)
# Needs the normal build first (rebuild_vr.sh: it makes build/sweep, the translated game code).
# The APK holds the game's translated code: it is for this headset only, never share it.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; V="$(cd "$HERE/../../.." && pwd)"; P="$V/port"
SDK=~/Android/Sdk; NDK=$SDK/ndk/28.2.13676358; BT=$SDK/build-tools/35.0.0; JAVA_HOME=~/Android/jdk
TC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
CC="$TC/aarch64-linux-android32-clang"; CXX="$TC/aarch64-linux-android32-clang++"
XR=~/Android/openxr/aar; GLUE=$NDK/sources/android/native_app_glue
PKG=com.soulcaliburvr.game
W="$V/work/quest"; OBJ="$W/obj"; OUT="$W/apk"; mkdir -p "$OBJ/game" "$OBJ/host" "$W/symfs"
TID=$(cd "$P/sh4c" && python3 -c "
import hashlib
fs=['sh4c.py','sweep.py','extra_entries.txt','hooks.txt','module.c','fsca.c']
print(hashlib.sha1(b''.join(open(f,'rb').read().replace(b'\r\n',b'\n') for f in fs)).hexdigest()[:12])")
# Online Versus lists players of the same build: the PC build's key, as Quest and PC stay in step
BID=$(cd "$V" && python3 -c "import sys; sys.path.insert(0,'tools'); sys.dont_write_bytecode=True; import build; print(build.build_id())")
[ ${#BID} -eq 12 ] || { echo "no build key from tools/build.py"; exit 1; }
# -O2 on the Quest (the PC build uses -O1); QOPT=-O1 ./build.sh for the old setting.
# A change of QOPT rebuilds the game code (the setting is kept in obj/opt).
QOPT=${QOPT:--O2}
CF="$QOPT -ffp-contract=off -fno-strict-aliasing -fPIC -I sh4c -DSH4_TAG_WRITES"
cd "$P"
[ "$(cat "$OBJ/opt" 2>/dev/null)" = "$QOPT" ] || { rm -f "$OBJ"/game/*.o; echo "$QOPT" > "$OBJ/opt"; }
newer() { [ ! -e "$1" ] && return 0; shift; for f in "$@"; do [ "$f" -nt "$1" ] && return 0; done; return 1; }
echo "[1/4] game module (translator $TID)"
jobs=()
for k in 0 1 2 3 4 5 6 7; do
  o=$OBJ/game/all_$k.o
  if [ ! -e $o ] || [ build/sweep/all_$k.c -nt $o ] || [ sh4c/sh4rt.h -nt $o ]; then
    $CC $CF -DSH4_MODULE -w -c -o $o build/sweep/all_$k.c & jobs+=($!)
  fi
done
$CC $CF -DSH4_MODULE -w -c -o $OBJ/game/dispatch.o build/sweep/dispatch.c &
$CC $CF -DSH4_MODULE -w -I "$V/toolchain/flycast/core/hw/sh4" -c -o $OBJ/game/fsca.o sh4c/fsca.c &
$CC $CF -DSH4_MODULE -w -DSH4_TRANSLATOR="\"$TID\"" -c -o $OBJ/game/module.o sh4c/module.c &
wait
$CC -shared -Wl,--no-undefined -o $W/symfs/libsc_game.so $OBJ/game/*.o -lm -Wl,--build-id=none
$TC/llvm-strip -o $OBJ/libsc_game.so $W/symfs/libsc_game.so	# symfs: with names, for the sampler (M1_SAMPLE)
echo "[2/4] runtime (OpenGL ES, OpenXR, AAudio)"
# SDL2 headers: toolchain/linux-deps, else the ones the PC build collected (work/sysinc)
INC=$V/toolchain/linux-deps/include
if [ ! -d "$INC/SDL2" ]; then
  INC=$W/inc; mkdir -p "$INC"; ln -sfn "$V/work/sysinc/SDL2" "$INC/SDL2"
  [ -e "$INC/SDL2/SDL.h" ] || { echo "SDL2 headers not found: run rebuild_vr.sh first"; exit 1; }
fi
HF="$CF -DM1_GLES -I $INC -I $INC/SDL2 -I $XR/prefab/modules/headers/include \
  -I $V/third_party/ggpo/src/include -I m1 -I $GLUE -DSC_BUILD_ID=\"$BID\" -DSC_TRANSLATOR=\"$TID\" -DSDL_MAIN_HANDLED -Wno-unused"
SRC="m1 hw hle threads maple ta tex render state netplay aica arm7 config online artdump artswap png module xr sdl_android android_main sampler"
rm -f $OBJ/host/m1_*.o $OBJ/host/*.err
for n in $SRC; do
  opt=""; [ $n = tex ] && opt=-O2
  ( $CC $HF $opt -c -o $OBJ/host/m1_$n.o m1/$n.c 2> $OBJ/host/$n.err || echo failed >> $OBJ/host/$n.err ) &
done
$CC -O2 -fPIC -I $GLUE -c -o $OBJ/host/glue.o $GLUE/android_native_app_glue.c &
GG=$V/third_party/ggpo/src
for f in $(cd $GG && ls lib/ggpo/*.cpp lib/ggpo/backends/*.cpp lib/ggpo/network/*.cpp | grep -v platform_windows); do
  b=$(basename $f .cpp); o=$OBJ/host/ggpo_$b.o
  [ -e $o ] || (cd $GG && $CXX -O2 -w -fPIC -std=c++14 -I include -I lib/ggpo -c -o $o $f) &
done
wait
if grep -l "error" $OBJ/host/*.err >/dev/null 2>&1; then grep -h "error" $OBJ/host/*.err; echo "BUILD FAILED"; exit 1; fi
$CXX -shared -Wl,--no-undefined -o $OBJ/libmain.so $OBJ/host/*.o -L $XR/jni/arm64-v8a -lopenxr_loader \
  -landroid -llog -lEGL -lGLESv3 -laaudio -lm -ldl -static-libstdc++ -u ANativeActivity_onCreate -Wl,--build-id=none
cp $OBJ/libmain.so $W/symfs/
echo "[3/4] APK"
rm -rf "$OUT"; mkdir -p "$OUT/lib/arm64-v8a"
cp $OBJ/libmain.so $OBJ/libsc_game.so $XR/jni/arm64-v8a/libopenxr_loader.so "$OUT/lib/arm64-v8a/"
# launcher icon: kept OUTSIDE this (public) repo, as it is game art: QICON, default
# <project>/quest_assets/icon.png. Without it the APK has no icon.
QICON=${QICON:-"$V/../quest_assets/icon.png"}
if [ -f "$QICON" ]; then
  mkdir -p "$W/res/mipmap-xxxhdpi"; cp "$QICON" "$W/res/mipmap-xxxhdpi/ic_launcher.png"
  rm -f "$W/res.zip"; $BT/aapt2 compile --dir "$W/res" -o "$W/res.zip"
  sed 's|<application |<application android:icon="@mipmap/ic_launcher" |' "$HERE/AndroidManifest.xml" > "$W/AndroidManifest.xml"
  $BT/aapt2 link -o "$OUT/base.apk" --manifest "$W/AndroidManifest.xml" -I $SDK/platforms/android-34/android.jar "$W/res.zip"
else
  $BT/aapt2 link -o "$OUT/base.apk" --manifest "$HERE/AndroidManifest.xml" -I $SDK/platforms/android-34/android.jar
fi
(cd "$OUT" && zip -qr base.apk lib)
$BT/zipalign -p -f 4 "$OUT/base.apk" "$OUT/aligned.apk"
KS=~/Android/debug.keystore
JAVA_HOME=$JAVA_HOME PATH=$JAVA_HOME/bin:$PATH $BT/apksigner sign --ks $KS --ks-pass pass:android --out "$OUT/soulcalibur-vr.apk" "$OUT/aligned.apk"
echo "built $OUT/soulcalibur-vr.apk ($(du -h "$OUT/soulcalibur-vr.apk" | cut -f1))"
[ "$1" = noinstall ] && exit 0
echo "[4/4] install"
adb install -r "$OUT/soulcalibur-vr.apk" | tail -1
[ "$1" = push ] || { echo "done: open 'SoulCalibur VR' from Unknown Sources. Log: adb logcat -s voldorium"; exit 0; }
D=/sdcard/Android/data/$PKG/files
{
  shopt -s nullglob nocaseglob; GDI=("$V"/disc/gdi/*.gdi); shopt -u nullglob nocaseglob
  [ ${#GDI[@]} -eq 1 ] || { echo "need exactly one .gdi file in $V/disc/gdi (found ${#GDI[@]})"; exit 1; }
  # the app makes its folders at start (folders made by adb are closed to it)
  adb shell am start -n $PKG/android.app.NativeActivity >/dev/null; sleep 4; adb shell am force-stop $PKG
  adb shell ls $D/disc >/dev/null || { echo "the app did not make its folders"; exit 1; }
  adb push "${GDI[0]}" $D/disc/soulcalibur.gdi	# the name the app looks for
  # the tracks it names (quoted names may hold spaces); the game reads only the data at LBA 45000 up
  python3 -c '
import re, sys
for l in open(sys.argv[1]):
    m = re.match(r"\s*\d+\s+(\d+)\s+4\s+2352\s+(?:\"([^\"]+)\"|(\S+))", l)
    if m and int(m[1]) >= 45000: print(m[2] or m[3])
' "${GDI[0]}" > "$W/tracks.txt"
  [ -s "$W/tracks.txt" ] || { echo "no data track in ${GDI[0]}"; exit 1; }
  while IFS= read -r t <&3; do adb push "$(dirname "${GDI[0]}")/$t" $D/disc/; done 3< "$W/tracks.txt"
  adb push "$V/VR-build/biosfont.bin" "$V/VR-build/savestate_ranges.tsv" $D/
  [ -d "$V/VR-build/textures" ] && adb push "$V/VR-build/textures/." $D/textures/
}
echo "done: open 'SoulCalibur VR' from Unknown Sources. Log: adb logcat -s voldorium"
