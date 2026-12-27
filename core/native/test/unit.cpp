// v2.6 native Host-Unittests (ohne Android): Paritaet mit den Java-Referenzklassen (Vektoren von NativeVectors.java
// auf stdin) sowie Ringpuffer, FFT, Pfad-/SVG-Parser und Absturzmarkierung.
//   NativeVectors | unit <tmpdir>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "../src/car.h"
#include "../src/crash.h"
#include "../src/fft.h"
#include "../src/limit.h"
#include "../src/painter.h"
#include "../src/path.h"
#include "../src/sched.h"
#include <android/choreographer.h>
#include <android/looper.h>
#include <csignal>
#include <thread>

using namespace k706;
static int fails = 0, checks = 0;
static void check(bool ok, const std::string& what) { checks++; if (!ok) { fails++; printf("  FAIL %s\n", what.c_str()); } }
static float bitsF(long long b) { int32_t i = (int32_t)b; float f; memcpy(&f, &i, 4); return f; }

// ---------------------------------------------------------------- v2.6.1 Bildtakt (Astra-Blocker 2)
// Echter Host-Looper + Host-Choreographer (60-Hz-Raster) mit genau dem Planer des Renderers (sched.h).
struct SchedRun { FrameScheduler s; int64_t urgentAt = 0, frameAt = 0; int frames = 0; };
static SchedRun* g_sr = nullptr;
static void schedCb(long, void* data) {
    SchedRun& r = *g_sr;
    if (!r.s.onCallback((uint32_t)(uintptr_t)data)) return;      // veraltet
    int64_t now = nanoTime();
    if (r.s.ready(now)) { r.s.take(); r.frames++; if (!r.frameAt) r.frameAt = now; }
    r.s.arm(now, true);
}
/** pendingMs < 0: kein ausstehender Termin. Ergebnis: Latenz dringende Anforderung -> Bild. */
static void schedLatency(int pendingMs, double& latMs, int64_t& stale, int& frames) {
    std::thread th([&] {
        ALooper_prepare(0);
        SchedRun r; g_sr = &r;
        r.s.post = [](long d, uint32_t gen) {
            AChoreographer_postFrameCallbackDelayed(AChoreographer_getInstance(), schedCb, (void*)(uintptr_t)gen, d);
        };
        int64_t t0 = nanoTime();
        if (pendingMs >= 0) { r.s.want(t0 + pendingMs * 1000000LL); r.s.arm(t0, true); }
        while (nanoTime() - t0 < 30000000LL) ALooper_pollOnce(5, nullptr, nullptr, nullptr);
        r.urgentAt = nanoTime();
        r.s.want(r.urgentAt);                                       // dringend (Touch, Seitenwechsel, Messwert)
        r.s.arm(r.urgentAt, true);
        int64_t end = t0 + (int64_t)(std::max(pendingMs, 0) + 200) * 1000000LL;
        while (nanoTime() < end) ALooper_pollOnce(5, nullptr, nullptr, nullptr);
        latMs = r.frameAt ? (r.frameAt - r.urgentAt) / 1e6 : -1; stale = r.s.stale; frames = r.frames;
        g_sr = nullptr;
    });
    th.join();
}

static int g_saCalls = 0;
static int failingSigaction(int sig, const struct sigaction* a, struct sigaction* o) {
    g_saCalls++;
    if (sig == SIGFPE && a && (a->sa_flags & SA_SIGINFO)) { errno = EINVAL; return -1; }
    return sigaction(sig, a, o);
}

int main(int argc, char** argv) {
    std::string tmp = argc > 1 ? argv[1] : "/tmp";
    // ---------------------------------------------------------------- Java-Vektoren
    std::string line; int nP = 0, nE = 0, nT = 0;
    LimitGateC* g = nullptr;
    while (std::getline(std::cin, line)) {
        std::istringstream s(line); std::string k; s >> k;
        if (k == "P") {
            long long a, b, want; s >> a >> b >> want; nP++;
            long long got = framePacerDelay(bitsF(a), bitsF(b));
            if (got != want) check(false, "FramePacer(" + std::to_string(bitsF(a)) + "," + std::to_string(bitsF(b)) + ") = " + std::to_string(got) + " statt " + std::to_string(want));
            else checks++;
        } else if (k == "G") { delete g; g = new LimitGateC(); }
        else if (k == "E") {
            long long now, src, kb, at, ttl, L, us, gen, sp, lim, ex, w, expv; s >> now >> src >> kb >> at >> ttl >> L >> us >> gen >> sp >> lim >> ex >> w >> expv; nE++;
            LimitFrame f = g->eval(now, (int)src, bitsF(kb), at, ttl, (int)L, us != 0, gen);
            bool ok = f.speed == sp && f.limit == lim && f.excess == ex && (f.warning ? 1 : 0) == w && g->expires() == expv;
            if (!ok) check(false, "LimitGate Zeile " + std::to_string(nE) + ": " + line + " -> " + std::to_string(f.speed) + " " + std::to_string(f.warning) + " " + std::to_string(g->expires()));
            else checks++;
        } else if (k == "T") {
            long long b, want; s >> b >> want; nT++;
            if (canTtl(bitsF(b)) != want) check(false, "canTtl " + std::to_string(bitsF(b))); else checks++;
        }
    }
    delete g;
    printf("Java-Paritaet: FramePacer %d, LimitGate %d Schritte, canTtl %d\n", nP, nE, nT);
    check(nP > 100 && nE > 1000 && nT > 10, "Vektoren vollstaendig gelesen");

    // ---------------------------------------------------------------- Ringpuffer (Astra-Fix 2: inkrementelle Kopie)
    {
        static Samples sm;
        int64_t t[Samples::CAP]; float v[Samples::CAP];
        for (int i = 1; i <= 700; i++) sm.add(i * 10, (float)i);
        check(sm.n == Samples::CAP && sm.version == 700, "Ringpuffer voll, Version zaehlt jede Probe");
        int m = sm.copyAfter(6950, t, v, Samples::CAP);
        check(m == 5 && t[0] == 6960 && v[4] == 700.f, "copyAfter liefert nur neue Proben in Reihenfolge");
        m = sm.copyAfter(0, t, v, Samples::CAP);
        check(m == Samples::CAP && t[0] == (700 - Samples::CAP + 1) * 10, "copyAfter(0) = gesamter Puffer");
        check(sm.copyAfter(7000, t, v, Samples::CAP) == 0, "nichts Neues -> 0");
    }
    // ---------------------------------------------------------------- FFT
    {
        FftC f(4096);
        std::vector<int16_t> x(4096); std::vector<float> p(2048);
        for (int i = 0; i < 4096; i++) x[i] = (int16_t)(3000 * std::sin(2 * M_PI * 3000.0 * i / 32000));
        f.power(x.data(), p.data());
        PeakResult r = analyzePeak(p.data(), 4096, 32000);
        int want = (int)std::lround(3000.0 * 4096 / 32000);
        check(std::abs(r.bin - want) <= 1 && r.prominenceDb > 15, "FFT-Spitze bei 3 kHz (bin " + std::to_string(r.bin) + ", " + std::to_string(r.prominenceDb) + " dB)");
        FftC odd(3000);
        check(odd.n > 0 && (odd.n & (odd.n - 1)) == 0, "unzulaessige FFT-Laenge: keine Ausnahme, harmlose 2^k-Laenge");
        float a[] = {5, 1, 4, 2, 3};
        check(selectK(a, 5, 2) == 3, "selectK Median");
    }
    // ---------------------------------------------------------------- SVG-Pfade
    {
        Path pa;
        bool ok = parseSvg("M10 10 L20 10 A5 5 0 0 1 30 10 Z", pa);
        check(ok && !pa.empty(), "SVG-Pfad mit Bogen geparst");
    }
    // ---------------------------------------------------------------- v2.6.1 Bildtakt-Planer (deterministisch)
    {
        FrameScheduler s; std::vector<std::pair<long, uint32_t>> posts;
        s.post = [&](long d, uint32_t g) { posts.push_back({d, g}); };
        int64_t now = 5000000000LL, MS = 1000000;
        s.want(now + 1000 * MS); s.arm(now, true);
        check(posts.size() == 1 && posts[0].first == 1000, "1-s-Termin gestellt");
        s.want(now + 2 * MS); s.arm(now + MS, true);
        check(posts.size() == 2 && posts[1].first <= 1 && posts[1].second == posts[0].second + 1, "frueherer Termin ueberholt sofort (neue Generation)");
        s.want(now + 3 * MS); s.arm(now + MS, true);
        check(posts.size() == 2, "spaeterer Wunsch: laufender Rueckruf bleibt (keine Rueckruf-Flut)");
        check(!s.onCallback(posts[0].second) && s.stale == 1, "veralteter 1-s-Rueckruf wird verworfen");
        check(s.onCallback(posts[1].second) && !s.armed, "aktueller Rueckruf gilt");
        s.take(); s.want(now + 9000 * MS); s.arm(now, true);
        check(posts.size() == 3 && posts[2].first == FrameScheduler::MAX_DELAY_MS, "lange Wartezeit in 2-s-Etappen");
        size_t n = posts.size(); s.want(now); s.arm(now, false);
        check(posts.size() == n, "unsichtbar/ohne Surface: kein Rueckruf");
    }
    // ---------------------------------------------------------------- v2.6.1 Bildtakt-Planer (Echtzeit, Host-Looper)
    {
        double l0, l100, l1000; int64_t s0, s100, s1000; int f0, f100, f1000;
        schedLatency(-1, l0, s0, f0);
        schedLatency(100, l100, s100, f100);
        schedLatency(1000, l1000, s1000, f1000);
        printf("Bildtakt: dringendes Bild ohne ausstehenden Termin %.1f ms, bei 100-ms-Termin %.1f ms, bei 1-s-Termin %.1f ms "
               "(veraltete Rueckrufe verworfen: %lld / %lld)\n", l0, l100, l1000, (long long)s100, (long long)s1000);
        const double LIM = 2 * 16.667 + 3;      // hoechstens zwei Displaytakte
        check(l0 >= 0 && l0 < LIM && s0 == 0 && f0 == 1, "ohne ausstehenden Termin: " + std::to_string(l0) + " ms");
        check(l100 >= 0 && l100 < LIM && s100 == 1 && f100 == 1, "100-ms-Termin ueberholt: " + std::to_string(l100) + " ms, veraltet " + std::to_string(s100));
        check(l1000 >= 0 && l1000 < LIM && s1000 == 1 && f1000 == 1, "1-s-Termin ueberholt: " + std::to_string(l1000) + " ms, veraltet " + std::to_string(s1000));
    }
    // ---------------------------------------------------------------- v2.6.1 Signal-Registrierung wird geprueft
    {
        std::string m = tmp + "/k706-unit-crash";
        struct sigaction before; sigaction(SIGSEGV, nullptr, &before);
        crashSetSigactionForTest(failingSigaction);
        bool r = crashInstall(m.c_str());
        struct sigaction after; sigaction(SIGSEGV, nullptr, &after);
        check(!r && g_saCalls >= 4, "sigaction-Fehler -> crashInstall false");
        check(after.sa_handler == before.sa_handler && (after.sa_flags & SA_SIGINFO) == (before.sa_flags & SA_SIGINFO), "bereits gesetzte Handler zurueckgenommen (SIGSEGV wieder wie vorher)");
        crashSetSigactionForTest(nullptr);
        r = crashInstall(m.c_str());
        sigaction(SIGSEGV, nullptr, &after);
        check(r && (after.sa_flags & SA_SIGINFO) && (after.sa_flags & SA_ONSTACK), "zweiter Versuch: Handler installiert");
        check(crashCodeRangeKnown(), "Adressbereich des eigenen Codes ermittelt (Abstuerze unzugeordneter Threads)");
    }
    // ---------------------------------------------------------------- Absturzmarkierung (ohne echten Absturz)
    {
        std::string m = tmp + "/k706-unit-crash";
        remove(m.c_str());
        crashInstall(m.c_str(), 4242);           // v2.6.2: versionCode in jeder Zeile
        crashWriteMarker(DOM_RENDER, 11);
        crashWriteMarker(DOM_FFT, 7);
        FILE* fp = fopen(m.c_str(), "r");
        char buf[256] = {0};
        if (fp) { size_t n = fread(buf, 1, sizeof buf - 1, fp); buf[n] = 0; fclose(fp); }
        check(strncmp(buf, "render 11 ", 10) == 0 && strstr(buf, "\nfft 7 ") != nullptr, std::string("Markierung: ") + buf);
        const char* nl = strchr(buf, '\n');
        check(nl && nl - buf > 5 && strncmp(nl - 5, " 4242", 5) == 0 && strstr(buf, " 4242\n") != nullptr, "Markierung traegt den versionCode (v2.6.2)");
        remove(m.c_str());
    }
    printf("%s: %d Pruefungen, %d Fehler\n", fails ? "FEHLER" : "OK", checks, fails);
    return fails ? 1 : 0;
}
