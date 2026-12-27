#!/usr/bin/env bash
# K706 v2.6.1 (2345f4be99fef8d1c1a36e19292d5640b049091d)
# Zwei Zusatztests zum bestehenden Host-Test. Im Repo-Stamm ausführen
#   bash K706-v2.6.1-Hosttests.sh "$ANDROID_NDK"
# Linux x86_64, JDK 17+, g++, Python 3, Mesa libEGL.so.1 und libGLESv2.so.2.
# Das Skript benutzt GLES-Header aus dem NDK oder aus /usr/include.
# Es ändert nur eine temporäre Kopie der Host-Testhaken. Produktionsquellen
# werden direkt aus dem Checkout kompiliert. Kein ADB, kein Start auf dem Radio.
# Exit 0 = beide bestanden, 1 = Regression, 2 = Testaufbau fehlgeschlagen.
# Erwartung für 2345f4b: beide rot. Host-Zeiten sind keine UIS7862S-Messungen.
set -euo pipefail
export LC_ALL=C.UTF-8
D=$(mktemp -d)
trap 'rm -rf -- "$D"' EXIT
trap 'exit 2' ERR
test -f core/native/src/renderer.cpp
if [[ -n ${JAVA_HOME:-} ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
J=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
NDK=${1:-${ANDROID_NDK:-}}
if [[ -n "$NDK" ]]; then
    GL="$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include"
else
    GL=/usr/include
fi
mkdir -p "$D"/{inc,cls,obj}
for sub in EGL GLES3 KHR; do cp -r "$GL/$sub" "$D/inc/"; done
if [[ -d "$GL/GLES2" ]]; then cp -r "$GL/GLES2" "$D/inc/"; fi
cp -r core/native/test/host "$D/host"
# host_jni.cpp bindet den Renderer mit einem relativen Pfad ein.
python3 - "$D/host" <<'PY'
from pathlib import Path
import sys
h = Path(sys.argv[1])
def change(name, old, new):
    p = h / name
    s = p.read_text()
    if s.count(old) != 1:
        raise SystemExit("Testhaken prüfen, Quelle hat sich geändert: " + name)
    p.write_text(s.replace(old, new))
change("host_jni.cpp", '"../../src/renderer.h"', '"src/renderer.h"')
change("host_hooks.h", "struct Faults {", "struct Faults {\n    std::atomic<int> queryDelayOnce{0};")
change("host_jni.cpp", 'if (n == "ctxFail")', '''if (n == "queryDelayOnce") f.queryDelayOnce = v;
    else if (n == "ctxFail")''')
# Die echte Abfrage ist erfolgt, ihre Rückgabe wird verzögert. Der Hostzähler
# registriert nur NEUE Aufrufe nach destroyWindow(). 2 kennzeichnet den Teststopp.
change("host_egl.cpp", "    return r_eglQuerySurface(d, s, a, v);", """
    EGLBoolean ok = r_eglQuerySurface(d, s, a, v);
    auto& f = hosttest::faults();
    if (a == EGL_HEIGHT) {
        int delay = f.queryDelayOnce.exchange(0);
        if (delay > 0) {
            f.inSwap.store(2);
            sleepMs(delay);
            f.inSwap.store(0);
        }
    }
    return ok;""")
PY
cat >"$D/Review43.java" <<'JAVA'
package local.k706.guard;
import android.content.Context;
import java.io.File;
import static local.k706.guard.NativeJniTest.*;
import static local.k706.guard.NativeTestHooks.*;

public final class Review43 {
    private static void setup(boolean ok, String reason) {
        if (!ok) { System.err.println("SETUP " + reason); System.exit(2); }
    }
    public static void main(String[] args) {
        try {
            File dir = new File(args[1]);
            setup(dir.mkdirs(), "Testverzeichnis");
            Native.init(new Context(dir));
            setup(Native.active, Native.why);
            fonts();
            RenderWatch w = new RenderWatch();
            setup(show(1280,720), "Surface");
            setup(watchUntil(w,5000,null)[0] == RenderWatch.OK, "erstes Bild");
            boolean query = args[0].equals("query");
            fault(query ? "queryDelayOnce" : "swapDelayOnce", query ? 2850 : 6800);
            Native.touch(0,200,600);
            long start = now();
            int goal = query ? 2 : 1;
            while (inSwap() != goal && now() - start < 3000) sleep(1);
            setup(inSwap() == goal, "Fehlerinjektion nicht erreicht");
            boolean passed;
            if (query) {
                long t = now();
                boolean ack = Native.setSurface(null);
                long dt = now()-t, refs = openRefs();
                destroyWindow();
                long sw = swaps();
                w.step(now(),false);
                sleep(1600);
                long after = swaps()-sw;
                System.out.printf("query: ack=%b, wait=%d ms, refsAtReturn=%d, lateCalls=%d, lateSwaps=%d, refsEnd=%d%n",
                    ack,dt,refs,violations(),after,openRefs());
                passed = violations()==0 && after==0 && openRefs()==0 && (ack || !Native.active);
            } else {
                long initial=winFrames(), t=now();
                int result=RenderWatch.OK;
                for (int k=0;k<5 && Native.active;k++) {
                    Native.setStatus(false,true,false,false,0);
                    sleep(1000);
                    result=w.step(now(),true);
                }
                System.out.printf("late: wait=%d ms, frames=%d->%d, inSwap=%d, watch=%d, native=%b%n",
                    now()-t,initial,winFrames(),inSwap(),result,Native.active);
                setup(!Native.active || (inSwap()==1 && initial==winFrames()), "kein anhaltender Stillstand");
                // Abnahmekriterium dieses Zusatztests: Ausstehendes, sichtbares Bild muss
                // auch nach erfolgreichem Erstbild innerhalb von 4 s + 1 Tick abgesichert sein.
                passed = !Native.active && result==RenderWatch.FALLBACK;
            }
            System.exit(passed ? 0 : 1);
        } catch (Throwable t) { t.printStackTrace(); System.exit(2); }
    }
}
JAVA
export D J
printf '%s\n' 'Baue Linux-Hostbibliothek und Java-Testklassen …'
printf '%s\0' core/native/src/*.cpp "$D"/host/*.cpp | xargs -0 -P 3 -n 1 bash -c '
    exec g++ -std=c++17 -O1 -fPIC -fvisibility=hidden -DUSE_OZONE -I core/native -I "$D/host" -I "$D/inc" -I "$J/include" -I "$J/include/linux" -c "$1" -o "$D/obj/$(basename "$1" .cpp).o"
' _
g++ -shared -o "$D/libk706.so" "$D"/obj/*.o -l:libEGL.so.1 -l:libGLESv2.so.2 -lpthread -ldl
S=core/src/local/k706/guard
mapfile -t STUBS < <(find core/test/stubs -name '*.java')
javac -encoding UTF-8 -d "$D/cls" "${STUBS[@]}" "$S"/{Native,BuildInfo,Fft,CockpitTypeData,FramePacer,LimitGate,RenderWatch}.java core/test/Native{Vectors,JniTest,TestHooks}.java "$D/Review43.java"
export EGL_PLATFORM=surfaceless
result=0
for sc in query late; do
    rc=0
    timeout 22s java -XX:-CreateCoredumpOnCrash -XX:ErrorFile="$D/hs_err_%p.log" -Djava.library.path="$D" -cp "$D/cls" local.k706.guard.Review43 "$sc" "$D/case-$sc" || rc=$?
    case $rc in
        0) echo "PASS $sc";;
        1) echo "FAIL $sc"; if [[ $result == 0 ]]; then result=1; fi;;
        *) echo "SETUP $sc (rc $rc)"; result=2;;
    esac
done
exit "$result"
