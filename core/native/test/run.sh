#!/bin/bash
# v2.6 native Tests auf dem Host (ohne Android-Geraet): bash core/native/test/run.sh <ndk-dir>
#  1. unit.cpp: Paritaet mit den Java-Referenzklassen (FramePacer, LimitGate, canTtl), Ringpuffer, FFT, SVG, Absturzmarkierung
#  2. NativeJniTest: die echte libk706 (gleicher Quelltext, fuer den Host gebaut) per JNI auf der Host-JVM –
#     NativeGate-Rueckfall (alle Sperrfaelle, echter Signalabsturz), CAN-Auswertung, Tempowarnung, Drehmoment,
#     FFT gleich Java, Offscreen-Rendering ueber EGL/GLES 3 (Mesa) inkl. Seitensteuerung.
#  3. v2.6.1 (Astra-Cross-Check): Bildtakt-Planer (unit), GL-Rueckfall bei Init-/Swap-Fehler und ausbleibendem
#     Bild, synchroner Surface-Abbau – Host-Fenster als pbuffer mit Fehlerinjektion (host_egl.cpp, NativeTestHooks).
# Braucht: g++ (C++17), JDK 17 (JAVA_HOME oder PATH), libEGL/libGLESv2 (Mesa), GL-Header aus dem NDK.
set -euo pipefail
NDK=${1:-${ANDROID_NDK:-}}
[ -n "$NDK" ] || { echo "NDK-Pfad fehlt"; exit 1; }
cd "$(dirname "$0")"
T=$(pwd); C=$(cd ../.. && pwd)
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
J=${J:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
SYS="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
mkdir -p "$W/inc"
for d in EGL GLES2 GLES3 KHR; do cp -r "$SYS/$d" "$W/inc/"; done
# USE_OZONE: NDK-eglplatform.h mit zeigergrossen Typen ohne X11-Header (Runner ohne libx11-dev)
CXX="g++ -std=c++17 -O1 -g -fPIC -DUSE_OZONE -Wall -Wno-unused-parameter -Wno-misleading-indentation -I $T/host -I $W/inc -I $J/include -I $J/include/linux"
LIBS="-l:libEGL.so.1 -l:libGLESv2.so.2 -lpthread -ldl"
echo "== Host-Build libk706 (Test; Host-Fenster/EGL-Fehlerinjektion nur hier: host_egl.cpp, host_jni.cpp)"
$CXX -shared -fvisibility=hidden -o "$W/libk706.so" ../src/*.cpp host/host_android.cpp host/host_egl.cpp host/host_jni.cpp $LIBS
$CXX -o "$W/unit" unit.cpp $(ls ../src/*.cpp | grep -v /jni.cpp) host/host_android.cpp host/host_egl.cpp $LIBS
echo "== Java-Klassen"
S=$C/src/local/k706/guard
mkdir -p "$W/cls"
javac -encoding UTF-8 -d "$W/cls" $(find "$C/test/stubs" -name '*.java') $S/Native.java $S/BuildInfo.java $S/Fft.java $S/CockpitTypeData.java \
  $S/FramePacer.java $S/LimitGate.java $S/RenderWatch.java "$C/test/NativeVectors.java" "$C/test/NativeJniTest.java" "$C/test/NativeTestHooks.java"
echo "== Nativ: Paritaet + Einheiten"
java -cp "$W/cls" local.k706.guard.NativeVectors | "$W/unit" "$W"
echo "== JNI auf der Host-JVM"
run() {   # run <szenario> <ordner> [erwarteter Absturz]
  local sc=$1 dir=$2
  mkdir -p "$dir"
  set +e
  EGL_PLATFORM=surfaceless java -XX:-CreateCoredumpOnCrash -XX:ErrorFile="$W/hs_err_%p.log" -Djava.library.path="$W" -cp "$W/cls" \
    local.k706.guard.NativeJniTest "$sc" "$dir" > "$W/out.txt" 2>&1
  local rc=$?
  set -e
  grep -E '^(  ok|  FAIL|  info|OK |Szenario|[0-9]+ Fehler)' "$W/out.txt" || true
  if [ "${3:-}" = crash ]; then
    [ $rc -ne 0 ] && ! grep -q 'FAIL' "$W/out.txt" && grep -q 'SIGSEGV' "$W/out.txt" || { cat "$W/out.txt"; echo "FEHLER: $sc haette nativ abstuerzen muessen"; exit 1; }
    echo "  ok   Prozess durch nativen Absturz beendet (rc $rc)"
  elif [ $rc -ne 0 ]; then cat "$W/out.txt"; echo "FEHLER in $sc (rc $rc)"; exit 1; fi
}
for sc in fresh gate-fft gate-loading gate-switch gate-off data render; do run $sc "$W/s-$sc"; done
run gate-render "$W/s-gr"; run gate-render-again "$W/s-gr"
run crash-data "$W/s-crash" crash; run after-crash "$W/s-crash"
echo "== v2.6.1 Absturz ausserhalb zugeordneter Threads, GL-Rueckfall (Blocker 1), Surface-Abbau (Blocker 3)"
run crash-unbound "$W/s-cu" crash; run after-crash-unbound "$W/s-cu"
for sc in gl-ok gl-initfail gl-inithang gl-swapfail gl-noframe gl-teardown gl-teardown-hung; do run $sc "$W/s-$sc"; done
run gl-pending-dies "$W/s-gpd"; run gl-pending-after "$W/s-gpd"
echo "Native Tests OK"
