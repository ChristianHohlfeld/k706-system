#!/bin/bash
set -euo pipefail
ulimit -c 0
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
NDK=${1:?NDK}
W=${2:?output-directory}
mkdir -p "$W/inc"
SYS="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
for d in EGL GLES2 GLES3 KHR; do cp -r "$SYS/$d" "$W/inc/"; done
export EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=1 OMP_NUM_THREADS=1
. "$ROOT/core/native/kern/third_party/musl_math/flags.sh"
MF=$(kern_math_flags g++)
nice -n 19 python3 -I "$ROOT/ops/build-fahrt.py" --cxx g++ --cc gcc --ar ar --out "$W/obj" \
 --flags="-O2 -fPIC -ffunction-sections -fdata-sections -DUSE_OZONE -I$W/inc -ffp-contract=off $MF"
nice -n 19 g++ -std=c++17 -O2 -DUSE_OZONE -DK706_FAHRT -I"$W/inc" -Wl,--gc-sections \
 "$ROOT/core/native/test/fahrt_test.cpp" "$ROOT/core/native/src/welt3d.cpp" "$ROOT/core/native/src/ortung.cpp" "$ROOT/core/native/src/strassen.cpp" "$ROOT/core/native/src/messung.cpp" "$ROOT/core/native/src/drive.cpp" \
 "$W/obj/libfahrt.a" -l:libEGL.so.1 -l:libGLESv2.so.2 -lz -pthread -o "$W/fahrt_test"
nice -n 19 python3 -I "$ROOT/core/native/test/fahrt_fixture.py" "$W/fixture"
nice -n 19 bash "$ROOT/core/native/test/fahrt-teile.sh" "$W/fahrt_test" "$W/fixture"
