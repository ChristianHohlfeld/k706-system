#!/bin/bash
# CI build check (GitHub Actions). Builds an APK from a source dir with the same steps as
# core/build.sh, but with the Android SDK of the runner and a THROWAWAY signing key.
# The resulting APK is only checked, never published or installed.
#   ops/ci-build.sh <src-dir> <expected-package> [native-out-dir]
#   needs: ANDROID_JAR, BUILD_TOOLS (dir with d8, aapt2, zipalign, apksigner), javac 17
#   v2.6: with [native-out-dir] (from ops/build-native.sh) lib/<abi>/libk706.so is packed and checked.
set -euo pipefail
SRC=$1; PKG=$2; NAT=${3:-}
: "${ANDROID_JAR:?}" "${BUILD_TOOLS:?}"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/cls"
javac -encoding UTF-8 -Xlint:-options -source 8 -target 8 -bootclasspath "$ANDROID_JAR:$BUILD_TOOLS/core-lambda-stubs.jar" -d "$W/cls" "$SRC"/src/local/k706/guard/*.java
"$BUILD_TOOLS/d8" --release --min-api 28 --lib "$ANDROID_JAR" --output "$W" $(find "$W/cls" -name '*.class')
"$BUILD_TOOLS/aapt2" link -o "$W/u.apk" -I "$ANDROID_JAR" --manifest "$SRC/AndroidManifest.xml"
python3 -I -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],"a",zipfile.ZIP_DEFLATED); z.write(sys.argv[2],"classes.dex"); z.close()' "$W/u.apk" "$W/classes.dex"
if [ -n "$NAT" ]; then python3 -I "$(dirname "$0")/apk-native.py" "$W/u.apk" "$NAT"; fi
"$BUILD_TOOLS/zipalign" -p -f 4 "$W/u.apk" "$W/a.apk"
keytool -genkeypair -keystore "$W/ci.jks" -storepass ci-only -keypass ci-only -alias ci -keyalg RSA -keysize 2048 -validity 1 -dname CN=ci-throwaway >/dev/null 2>&1
"$BUILD_TOOLS/apksigner" sign --ks "$W/ci.jks" --ks-pass pass:ci-only --out "$W/ci.apk" "$W/a.apk"
"$BUILD_TOOLS/apksigner" verify "$W/ci.apk"
B=$("$BUILD_TOOLS/aapt2" dump badging "$W/ci.apk")
name=$(printf '%s\n' "$B" | grep -m1 -oE "^package: name='[^']+'" | cut -d"'" -f2)
vc=$(printf '%s\n' "$B" | grep -m1 -oE "versionCode='[0-9]+'" | grep -oE '[0-9]+')
vn=$(printf '%s\n' "$B" | grep -m1 -oE "versionName='[^']*'" | cut -d"'" -f2)
[ "$name" = "$PKG" ] || { echo "package is '$name', expected '$PKG'"; exit 1; }
[ -n "$vc" ] || { echo "no versionCode"; exit 1; }
if [ -n "$NAT" ]; then
  libs=$(python3 -I -c 'import sys,zipfile; print(" ".join(sorted(n for n in zipfile.ZipFile(sys.argv[1]).namelist() if n.startswith("lib/"))))' "$W/ci.apk")
  [ "$libs" = "lib/arm64-v8a/libk706.so lib/armeabi-v7a/libk706.so" ] || { echo "native libs missing: '$libs'"; exit 1; }
  "$BUILD_TOOLS/zipalign" -c -p 4 "$W/ci.apk" || { echo "zipalign check failed"; exit 1; }
fi
echo "OK $SRC: $name v$vn (versionCode $vc), $(stat -c %s "$W/ci.apk") bytes${NAT:+, native: arm64-v8a armeabi-v7a}"
