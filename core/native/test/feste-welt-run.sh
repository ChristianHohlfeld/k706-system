#!/bin/bash
# Complete app Painter + real engine. Outputs/private maps stay outside Git.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
if [[ ${K706_WORLD_SYNTHETIC:-0} != 1 && ( -z ${K706_WORLD_DATA:-} || ! -d ${K706_WORLD_DATA}/cache || ! -f ${K706_WORLD_ORT:-} ) ]]; then
  echo "SKIP feste-welt: K706_WORLD_DATA (mit cache/) und K706_WORLD_ORT fehlen; keine Gebaeudeabnahme."
  exit 0
fi
: "${ANDROID_NDK:?NDK required}"
: "${P32:?Supplied P3.2 directory required}"
: "${WORLD_OUT:?Output outside repository required}"
cd "$ROOT"
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=1 OMP_NUM_THREADS=1 EGL_PLATFORM=surfaceless
export P2_OFFLINE=1 P2_RASTER_M=250
W=${NATIVE_TEST_OUT:-$WORLD_OUT/build}
mkdir -p "$W/inc" "$WORLD_OUT"
SYS="$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
for d in EGL GLES2 GLES3 KHR; do cp -r "$SYS/$d" "$W/inc/"; done
J=${JAVA_HOME:?JDK required}
cxx=(g++ -std=c++17 -O1 -g -fPIC -fvisibility=hidden -DUSE_OZONE -Wall -Wno-unused-parameter -Wno-misleading-indentation -I "$ROOT/core/native/test/host" -I "$W/inc" -I "$J/include" -I "$J/include/linux" -DK706_FAHRT)
CXX=${cxx[*]}
# shellcheck source=/dev/null
. core/native/kern/third_party/musl_math/flags.sh
MF=$(kern_math_flags g++)
nice -n 19 python3 -I ops/build-fahrt.py --cxx g++ --cc gcc --ar ar --out "$W/fahrt" --flags="-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -DUSE_OZONE -I$W/inc -ffp-contract=off $MF"
objects=()
for f in core/native/src/*.cpp core/native/test/host/host_android.cpp core/native/test/host/host_egl.cpp; do
  [[ "$f" = */jni.cpp ]] && continue
  o="$W/$(basename "$f" .cpp).o"
  if [[ ! -f "$o" || "$f" -nt "$o" || ! -f "$W/flags" || $(cat "$W/flags") != "$CXX" ]] || [[ -n $(find core/native/src core/native/fahrt core/native/app-fahrt core/native/test/host -name "*.h" -newer "$o" -print -quit 2>/dev/null) ]]; then
    nice -n 19 "${cxx[@]}" -c "$f" -o "$o"
  fi
  objects+=("$o")
done
printf %s "$CXX" > "$W/flags"
nice -n 19 "${cxx[@]}" core/native/test/feste-welt.cpp "${objects[@]}" "$W/fahrt/libfahrt.a" -Wl,--wrap=glDrawArrays,--wrap=glDrawElements,--wrap=glDrawArraysInstanced,--wrap=glDrawElementsInstanced,--wrap=glBlitFramebuffer -Wl,--gc-sections -l:libEGL.so.1 -l:libGLESv2.so.2 -ldl -lz -pthread -o "$W/feste-welt"
nice -n 19 python3 -I core/native/test/feste-welt-prepare.py "$WORLD_OUT/input"
set +e
nice -n 19 "$W/feste-welt" "$WORLD_OUT/input" "$P32" "$WORLD_OUT"
rc=$?
nice -n 19 "${FLOW_PYTHON:-python3}" -I core/native/test/feste-welt-flow.py "$WORLD_OUT"
flow_rc=$?
# Gegenprobe: ein eingesetzter Sprung muss gemeldet werden, sonst waere der Flusstest blind.
nice -n 19 "${FLOW_PYTHON:-python3}" -I core/native/test/feste-welt-flow.py "$WORLD_OUT" --gegenprobe
probe_rc=$?
set -e
printf "WORLD_EXIT=%s FLOW_EXIT=%s GEGENPROBE_EXIT=%s\n" "$rc" "$flow_rc" "$probe_rc"
[[ "$rc" = 0 && "$flow_rc" = 0 && "$probe_rc" = 0 ]]
