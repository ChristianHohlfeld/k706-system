// v2.6 native Host-Unittests (ohne Android): Paritaet mit den Java-Referenzklassen (Vektoren von NativeVectors.java
// auf stdin) sowie Ringpuffer, FFT, Pfad-/SVG-Parser und Absturzmarkierung.
//   NativeVectors | unit <tmpdir>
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

using namespace k706;
static int fails = 0, checks = 0;
static void check(bool ok, const std::string& what) { checks++; if (!ok) { fails++; printf("  FAIL %s\n", what.c_str()); } }
static float bitsF(long long b) { int32_t i = (int32_t)b; float f; memcpy(&f, &i, 4); return f; }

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
    // ---------------------------------------------------------------- Absturzmarkierung (ohne echten Absturz)
    {
        std::string m = tmp + "/k706-unit-crash";
        remove(m.c_str());
        crashInstall(m.c_str());
        crashWriteMarker(DOM_RENDER, 11);
        crashWriteMarker(DOM_FFT, 7);
        FILE* fp = fopen(m.c_str(), "r");
        char buf[256] = {0};
        if (fp) { size_t n = fread(buf, 1, sizeof buf - 1, fp); buf[n] = 0; fclose(fp); }
        check(strncmp(buf, "render 11 ", 10) == 0 && strstr(buf, "\nfft 7 ") != nullptr, std::string("Markierung: ") + buf);
        remove(m.c_str());
    }
    printf("%s: %d Pruefungen, %d Fehler\n", fails ? "FEHLER" : "OK", checks, fails);
    return fails ? 1 : 0;
}
