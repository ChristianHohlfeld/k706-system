#!/bin/bash
# Baut libk706.so (nativer Cockpit-Renderer + Datenkern) aus core/native/src fuer die K706-ABIs.
#   ops/build-native.sh <ndk-dir> <out-dir>      -> <out-dir>/lib/<abi>/libk706.so
# Die ABI des K706 ist nicht per ADB geprueft (Zugriff verboten) – daher beide ARM-ABIs; Android waehlt
# beim Installieren die passende. Keine vorgebauten Binaerdateien im Repo: die .so entsteht immer hier.
set -euo pipefail
NDK=$1; OUT=$2
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SRC="$ROOT/core/native/src"
TC="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
[ -x "$TC/bin/clang++" ] || { echo "NDK-Toolchain fehlt: $TC"; exit 1; }
API=28
JOBS=${K706_BUILD_JOBS:-2}
[[ "$JOBS" =~ ^[12]$ ]] || { echo "K706_BUILD_JOBS muss 1 oder 2 sein"; exit 2; }
for ABI in arm64-v8a armeabi-v7a; do
  case $ABI in
    arm64-v8a) TGT=aarch64-linux-android$API; EXTRA="" ;;
    armeabi-v7a) TGT=armv7a-linux-androideabi$API; EXTRA="-mthumb" ;;
  esac
  O="$OUT/obj/$ABI"; L="$OUT/lib/$ABI"; mkdir -p "$O" "$L"
  CXXFLAGS="--target=$TGT $EXTRA -std=c++17 -O2 -fPIC -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections \
    -fno-exceptions -fno-rtti -Wall -Wno-unused-parameter -Wno-deprecated-declarations -ffile-prefix-map=$ROOT=. -DNDEBUG"
  # 3D-Fahrt (2.21): eigener C++20-Teil, gleiche .so und statische libc++.
  . "$ROOT/core/native/kern/third_party/musl_math/flags.sh"
  MATHFLAGS=$(kern_math_flags "$TC/bin/clang++")
  python3 -I "$ROOT/ops/build-fahrt.py" --cxx "$TC/bin/clang++" --cc "$TC/bin/clang" --ar "$TC/bin/llvm-ar" --objcopy "$TC/bin/llvm-objcopy" \
    --out "$OUT/fahrt/$ABI" --flags="--target=$TGT $EXTRA -O2 -fPIC -ffunction-sections -fdata-sections -fvisibility=hidden -ffp-contract=off $MATHFLAGS -DNDEBUG -ffile-prefix-map=$ROOT=."
  CXXFLAGS="$CXXFLAGS -DK706_FAHRT"
  ls "$SRC"/*.cpp | xargs -P "$JOBS" -I{} sh -c '"$0/bin/clang++" $1 -c "$2" -o "$3/$(basename "$2" .cpp).o"' "$TC" "$CXXFLAGS" {} "$O"
  "$TC/bin/clang++" --target=$TGT $EXTRA -shared -o "$L/libk706.so" "$O"/*.o "$OUT/fahrt/$ABI/libfahrt.a" -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,--version-script,"$ROOT/core/native/libk706.map" \
    -Wl,--gc-sections -Wl,--threads=2 -Wl,--no-undefined -Wl,-z,relro -Wl,-z,now -Wl,-z,max-page-size=16384 -Wl,--build-id=sha1 \
    -landroid -lEGL -lGLESv3 -llog -lz -lm
  "$TC/bin/llvm-strip" --strip-unneeded "$L/libk706.so"
  echo "OK $ABI: $(stat -c %s "$L/libk706.so") Bytes"
done
