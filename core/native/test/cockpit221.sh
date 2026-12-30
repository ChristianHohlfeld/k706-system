#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
: "${P32:?Set P32 to the supplied P3.2 directory}"
: "${COCKPIT_OUT:?Set COCKPIT_OUT to an output directory outside the repository}"
: "${ANDROID_NDK:?Set ANDROID_NDK}"
w=${COCKPIT_BUILD:-$COCKPIT_OUT/build}
mkdir -p "$w"
inc="$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
mkdir -p "$w/inc"
for d in EGL GLES2 GLES3 KHR; do cp -r "$inc/$d" "$w/inc/"; done
JAVA_HOME=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
flags=(-I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" -std=c++17 -O1 -g -fPIC -fvisibility=hidden -DUSE_OZONE -Icore/native/test/host -I"$w/inc" -pthread)
objects=()
for f in core/native/src/*.cpp core/native/test/host/host_android.cpp core/native/test/host/host_egl.cpp; do
  [[ "$f" = */jni.cpp ]] && continue
  o="$w/$(basename "$f" .cpp).o"
  if [[ ! -f "$o" || "$f" -nt "$o" || core/native/src/painter.h -nt "$o" || core/native/src/astra_cockpit.h -nt "$o" || core/native/src/gfx.h -nt "$o" ]]; then nice -n 19 g++ "${flags[@]}" -c "$f" -o "$o"; fi
  objects+=("$o")
done
nice -n 19 g++ "${flags[@]}" core/native/test/cockpit221.cpp "${objects[@]}" -l:libEGL.so.1 -l:libGLESv2.so.2 -ldl -o "$w/cockpit221"
LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=1 EGL_PLATFORM=surfaceless nice -n 19 "$w/cockpit221" "$P32" "$COCKPIT_OUT"
