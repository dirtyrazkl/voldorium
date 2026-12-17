#!/bin/bash
# Builds the hello-headset APK and installs it on the Quest (USB, developer mode).
# Usage: ./build.sh [noinstall]
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
SDK=~/Android/Sdk; NDK=$SDK/ndk/28.2.13676358; BT=$SDK/build-tools/35.0.0; JAVA_HOME=~/Android/jdk
CC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android32-clang
XR=~/Android/openxr/aar
OUT="$HERE/out"; rm -rf "$OUT"; mkdir -p "$OUT/lib/arm64-v8a"
GLUE=$NDK/sources/android/native_app_glue
$CC -O2 -Wall -fPIC -shared -I "$GLUE" -I "$XR/prefab/modules/headers/include" \
  "$HERE/main.c" "$GLUE/android_native_app_glue.c" \
  -L "$XR/jni/arm64-v8a" -lopenxr_loader -landroid -llog -lEGL -lGLESv3 -lm \
  -u ANativeActivity_onCreate -o "$OUT/lib/arm64-v8a/libhello.so"
cp "$XR/jni/arm64-v8a/libopenxr_loader.so" "$OUT/lib/arm64-v8a/"
$BT/aapt2 link -o "$OUT/base.apk" --manifest "$HERE/AndroidManifest.xml" -I $SDK/platforms/android-34/android.jar
(cd "$OUT" && zip -qr base.apk lib)
$BT/zipalign -p -f 4 "$OUT/base.apk" "$OUT/aligned.apk"
KS=~/Android/debug.keystore
[ -f $KS ] || $JAVA_HOME/bin/keytool -genkeypair -keystore $KS -storepass android -keypass android \
  -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1
JAVA_HOME=$JAVA_HOME PATH=$JAVA_HOME/bin:$PATH $BT/apksigner sign --ks $KS --ks-pass pass:android --out "$OUT/hello.apk" "$OUT/aligned.apk"
echo "built $OUT/hello.apk ($(du -h "$OUT/hello.apk" | cut -f1))"
[ "$1" = noinstall ] && exit 0
adb install -r "$OUT/hello.apk"
echo "installed: open 'SC Hello Headset' from Unknown Sources in the Quest library"
