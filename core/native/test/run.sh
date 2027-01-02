#!/bin/bash
# v2.6 native Tests auf dem Host (ohne Android-Geraet): bash core/native/test/run.sh <ndk-dir>
#  1. unit.cpp: Paritaet mit den Java-Referenzklassen (FramePacer, LimitGate, canTtl), Ringpuffer, FFT, SVG, Absturzmarkierung
#  2. NativeJniTest: die echte libk706 (gleicher Quelltext, fuer den Host gebaut) per JNI auf der Host-JVM –
#     NativeGate-Rueckfall (alle Sperrfaelle, echter Signalabsturz), CAN-Auswertung, Tempowarnung, Drehmoment,
#     FFT gleich Java, Offscreen-Rendering ueber EGL/GLES 3 (Mesa) inkl. Seitensteuerung.
#  3. v2.6.1 (Astra-Cross-Check): Bildtakt-Planer (unit), GL-Rueckfall bei Init-/Swap-Fehler und ausbleibendem
#     Bild, synchroner Surface-Abbau – Host-Fenster als pbuffer mit Fehlerinjektion (host_egl.cpp, NativeTestHooks).
#  4. v2.6.2 (Astra-Full-Review): Treiberhaenger in eglQuerySurface/Swap beim Surface-Abbau, Stillstand nach dem ersten
#     Bild, Waechter beim Verbergen, versionierte Markierungen, atomare Sperren, FBO-Pruefung, redraw bei setStatus;
#     dazu Astras Regressionsskript astra-v2.6.1-hosttests.sh unveraendert (SHA-256-gepinnt).
# Braucht: g++ (C++17), JDK 17 (JAVA_HOME oder PATH), libEGL/libGLESv2 (Mesa), GL-Header aus dem NDK.
set -euo pipefail
NDK=${1:-${ANDROID_NDK:-}}
[ -n "$NDK" ] || { echo "NDK-Pfad fehlt"; exit 1; }
cd "$(dirname "$0")"
T=$(pwd); C=$(cd ../.. && pwd)
J=${JAVA_HOME:-}; [ -n "$J" ] && PATH=$J/bin:$PATH
J=${J:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
if [ -n "${NATIVE_TEST_OUT:-}" ]; then W=$NATIVE_TEST_OUT; mkdir -p "$W"; else W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; fi
SYS="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
mkdir -p "$W/inc"
for d in EGL GLES2 GLES3 KHR; do cp -r "$SYS/$d" "$W/inc/"; done
# USE_OZONE: NDK-eglplatform.h mit zeigergrossen Typen ohne X11-Header (Runner ohne libx11-dev)
CXX="g++ -std=c++17 -O1 -g -fPIC -fvisibility=hidden -DUSE_OZONE -Wall -Wno-unused-parameter -Wno-misleading-indentation -I $T/host -I $W/inc -I $J/include -I $J/include/linux"
LIBS="-Wl,--gc-sections -l:libEGL.so.1 -l:libGLESv2.so.2 -lpthread -ldl -lz"
# 3D-Fahrt (2.21): compile once, link into both actual host binaries.
. ../kern/third_party/musl_math/flags.sh
MF=$(kern_math_flags g++)
python3 -I "$C/../ops/build-fahrt.py" --cxx g++ --cc gcc --ar ar --out "$W/fahrt" \
  --flags="-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -DUSE_OZONE -I$W/inc -ffp-contract=off $MF"
CXX="$CXX -DK706_FAHRT"
FAHRT="$W/fahrt/libfahrt.a"

echo "== Host-Build libk706 (Test; Host-Fenster/EGL-Fehlerinjektion nur hier: host_egl.cpp, host_jni.cpp)"
# Compile production sources once for the shared library and unit executable.
# Optional persistent output is only for local, offline tests; CI remains temporary.
objects=(); unitobjects=()
for f in ../src/*.cpp host/host_android.cpp host/host_egl.cpp host/host_jni.cpp; do
  o="$W/$(basename "$f" .cpp).o"
  if [[ ! -f "$o" || "$f" -nt "$o" || ! -f "$W/flags" || "$(cat "$W/flags")" != "$CXX" ]] || [[ -n "$(find ../src ../app-fahrt host -name '*.h' -newer "$o" -print -quit 2>/dev/null)" ]]; then
    $CXX -c "$f" -o "$o"
  fi
  objects+=("$o")
  [[ "$f" = */jni.cpp || "$f" = */host_jni.cpp ]] || unitobjects+=("$o")
done
printf '%s' "$CXX" > "$W/flags"
$CXX -shared -fvisibility=hidden -o "$W/libk706.so" "${objects[@]}" "$FAHRT" $LIBS
$CXX -o "$W/unit" unit.cpp "${unitobjects[@]}" "$FAHRT" $LIBS
echo "== 3D-Fahrt: echte Engine, synthetische Kacheln, GL-Zustand und Bewegung"
$CXX -o "$W/fahrt_test" fahrt_test.cpp ../src/welt3d.cpp ../src/ortung.cpp ../src/strassen.cpp ../src/messung.cpp ../src/drive.cpp "$FAHRT" $LIBS
python3 -I fahrt_fixture.py "$W/fixture"
EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe LP_NUM_THREADS=1 bash fahrt-teile.sh "$W/fahrt_test" "$W/fixture"
echo "== Java-Klassen"
S=$C/src/local/k706/guard
mkdir -p "$W/cls"
javac -encoding UTF-8 -d "$W/cls" $(find "$C/test/stubs" -name '*.java') $S/Native.java $S/BuildInfo.java $S/Fft.java $S/CockpitTypeData.java \
  $S/FramePacer.java $S/LimitGate.java $S/RenderWatch.java "$C/test/NativeVectors.java" "$C/test/NativeJniTest.java" "$C/test/NativeTestHooks.java"
echo "== Nativ: Paritaet + Einheiten"
java -cp "$W/cls" local.k706.guard.NativeVectors | "$W/unit" "$W"
echo "== JNI auf der Host-JVM"
run_id=$(date +%s%N)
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
# Aufwaermen (ohne Frist): auf frischen CI-Runnern dauert das erste Laden von Mesa/LLVM (llvmpipe) sonst gelegentlich
# laenger als die 2,5-s-Startfrist, die die folgenden Szenarien pruefen.
run gl-warmup "$W/$run_id-s-warmup"
for sc in fresh gate-fft gate-loading gate-switch gate-off data render; do run $sc "$W/$run_id-s-$sc"; done
run gate-render "$W/$run_id-s-gr"; run gate-render-again "$W/$run_id-s-gr"
run crash-data "$W/$run_id-s-crash" crash; run after-crash "$W/$run_id-s-crash"
echo "== v2.6.1 Absturz ausserhalb zugeordneter Threads, GL-Rueckfall (Blocker 1), Surface-Abbau (Blocker 3)"
run crash-unbound "$W/$run_id-s-cu" crash; run after-crash-unbound "$W/$run_id-s-cu"
for sc in gl-ok gl-initfail gl-inithang gl-swapfail gl-noframe gl-teardown gl-teardown-hung; do run $sc "$W/$run_id-s-$sc"; done
run gl-pending-dies "$W/$run_id-s-gpd"; run gl-pending-after "$W/$run_id-s-gpd"
echo "== v2.6.2 Astra-Full-Review: Surface-Zugriff nach Zerstoerung (Blocker A), eingefrorenes Cockpit (Blocker B), gelbe Befunde"
for sc in gl-query-hang gl-query-hung gl-teardown-slow gl-freeze gl-steady gl-hidden-pending gl-fbo gl-status-redraw gl-kacheln gate-old-markers gate-install gate-install-late; do run $sc "$W/$run_id-s-$sc"; done
run gate-bans-unwritable "$W/$run_id-s-bu"; run gate-bans-after "$W/$run_id-s-bu"
echo "== v2.11 Gegencheck 11: hoechstens eine entschuldigte Startunterbrechung je Installationsgeneration"
run gate-install "$W/$run_id-s-gi2"; run gate-install-again "$W/$run_id-s-gi2"
run gate-install "$W/$run_id-s-gi3"; run gate-install-newgen "$W/$run_id-s-gi3"
echo "== v2.6.2 Astras Regressionsskript (unveraendert, SHA-256 geprueft): query + late"
(cd "$T" && sha256sum --quiet --check astra-v2.6.1-hosttests.sha256)
# Historical, hash-pinned script requests xargs -P 3. Preserve its bytes but cap this invocation at two compilers.
mkdir -p "$W/limited"
cat > "$W/limited/xargs" <<'LIMIT_XARGS'
#!/bin/bash
args=()
while (($#)); do
  if [[ "$1" = -P && "${2:-}" = 3 ]]; then args+=(-P 2); shift 2
  else args+=("$1"); shift; fi
done
exec /usr/bin/xargs "${args[@]}"
LIMIT_XARGS
chmod +x "$W/limited/xargs"
(cd "$C/.." && PATH="$W/limited:$PATH" bash "$T/astra-v2.6.1-hosttests.sh" "$NDK")
echo "Native Tests OK"
