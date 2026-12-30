#!/bin/bash
# Same offscreen cockpit workload on the exact 2.20.0 commit and current sources.
# Call after feste-welt-run.sh, which builds the current object cache.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
: "${BENCH_OUT:?Output outside repository}"
: "${BENCH_FONTS:?Directory with 0.ttf through 10.ttf}"
: "${NATIVE_TEST_OUT:?Existing current object cache}"
: "${JAVA_HOME:?JDK}"
cd "$ROOT"
export LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=1 OMP_NUM_THREADS=1 EGL_PLATFORM=surfaceless
mkdir -p "$BENCH_OUT/baseline"
BASE=$(realpath "$BENCH_OUT/baseline")
[[ "$BASE" != "$ROOT"/* ]] || { echo "Output must be outside repository"; exit 2; }
git rev-parse 4bba8e0 > "$BENCH_OUT/baseline-commit.txt"
git archive 4bba8e0 | tar -x -C "$BASE"
# Test-only counters; do not change production drawing or submitted geometry.
nice -n 19 python3 - "$BASE" "$ROOT" <<"PY"
from pathlib import Path
import sys
base,root=map(Path,sys.argv[1:])
h=base/"core/native/src/gfx.h";s=h.read_text();assert s.count("int drawCalls = 0;")==1;s=s.replace("int drawCalls = 0;","int triangles = 0; int drawCalls = 0;");h.write_text(s)
f=base/"core/native/src/gfx.cpp";s=f.read_text();s=s.replace("op(O_DRAW, first, (int)fan.size()); drawCalls++;","op(O_DRAW, first, (int)fan.size()); drawCalls++; triangles += fan.size()/3;").replace("op(O_DRAW, first, 6); drawCalls++;","op(O_DRAW, first, 6); drawCalls++; triangles += 2;").replace("op(O_DRAW, first, (int)verts.size());","op(O_DRAW, first, (int)verts.size()); triangles += verts.size()/3;");f.write_text(s)
h=base/"core/native/src/painter.h";s=h.read_text();anchor="    int64_t clockMin = -1; std::string clockText;";assert anchor in s;s=s.replace(anchor, "  public: void setPreviewClock(const std::string& value) { clockMin=INT64_MAX;clockText=value; }\n  private:\n"+anchor);h.write_text(s)
s=(root/"core/native/test/cockpit221-benchmark.cpp").read_text()
(base/"core/native/test/benchmark.cpp").write_text(s)
PY
flags=(-std=c++17 -O1 -g -fPIC -fvisibility=hidden -DUSE_OZONE -I"$BASE/core/native/test/host" -I"$NATIVE_TEST_OUT/inc" -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" -pthread)
libs=("-Wl,--gc-sections" -l:libEGL.so.1 -l:libGLESv2.so.2 -ldl -lz)
sources=()
for f in "$BASE"/core/native/src/*.cpp; do [[ "$f" = */jni.cpp ]] || sources+=("$f"); done
nice -n 19 g++ "${flags[@]}" "$BASE/core/native/test/benchmark.cpp" "${sources[@]}" "$BASE/core/native/test/host/host_android.cpp" "$BASE/core/native/test/host/host_egl.cpp" "${libs[@]}" -o "$BASE/benchmark"
nice -n 19 "$BASE/benchmark" "$BENCH_FONTS" > "$BENCH_OUT/2.20-off.log"
objects=()
for f in core/native/src/*.cpp; do [[ "$f" = */jni.cpp ]] || objects+=("$NATIVE_TEST_OUT/$(basename "$f" .cpp).o"); done
nice -n 19 g++ "${flags[@]}" core/native/test/cockpit221-benchmark.cpp "${objects[@]}" "$NATIVE_TEST_OUT/host_android.o" "$NATIVE_TEST_OUT/host_egl.o" "$NATIVE_TEST_OUT/fahrt/libfahrt.a" "${libs[@]}" -o "$BENCH_OUT/current"
nice -n 19 "$BENCH_OUT/current" "$BENCH_FONTS" > "$BENCH_OUT/2.21-off.log"
cat "$BENCH_OUT/2.20-off.log" "$BENCH_OUT/2.21-off.log"
