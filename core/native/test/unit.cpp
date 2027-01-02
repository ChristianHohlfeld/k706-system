// v2.6 native Host-Unittests (ohne Android): Paritaet mit den Java-Referenzklassen (Vektoren von NativeVectors.java
// auf stdin) sowie Ringpuffer, FFT, Pfad-/SVG-Parser und Absturzmarkierung.
//   NativeVectors | unit <tmpdir>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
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
#include "../src/flow.h"
#include "../src/progress.h"
#include "../src/live.h"
#include "../src/dedup.h"
#include "../fahrt/p2_daten.h"
#include <dirent.h>
#include <array>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/choreographer.h>
#include <android/looper.h>
#include <csignal>
#include <thread>
#include <random>
#include <condition_variable>
#include <mutex>
#include <atomic>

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


// ---------------------------------------------------------------- v2.7 Flow + Garage
static bool flowGl() {
    EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return false;
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig cfg = nullptr; EGLint n = 0;
    if (!eglChooseConfig(d, ca, &cfg, 1, &n) || n < 1) { EGLint none[] = {EGL_NONE}; eglChooseConfig(d, none, &cfg, 1, &n); }
    EGLint cx[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(d, n ? cfg : nullptr, EGL_NO_CONTEXT, cx);
    return ctx != EGL_NO_CONTEXT && eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx);
}

static std::vector<uint8_t> readTarget(const Texture* t) {
    std::vector<uint8_t> px((size_t)t->w * t->h * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return px;
}

/** Unterschiedliche Pixel im Bereich (logisch = Pixel bei 1280 x 720; FBO-Zeilen von unten). */
static int diffRegion(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int l, int t, int r, int bt) {
    int n = 0;
    for (int y = t; y < bt; y++) for (int x = l; x < r; x++) {
        size_t i = ((size_t)(719 - y) * 1280 + x) * 4;
        if (memcmp(&a[i], &b[i], 3) != 0) n++;
    }
    return n;
}

#include "unit_map.inc"
#include "unit_strecke.inc"
#include "unit_lage.inc"
#include "unit_ortung.inc"

static void flowTests() {
    flowAccel().reset();
    // Beschleunigung ausschliesslich aus zeitgestempelten CAN-Proben
    {
        AccelEstimator a;
        check(std::isnan(a.value(1000)), "Beschleunigung: ohne Proben keine Aussage");
        for (int i = 0; i <= 12; i++) a.sample(10000 + i * 100, 50 + 7.2f * i * 0.1f, 1);     // +2 m/s², 10 Hz
        float v = a.value(11250);
        check(std::fabs(v - 2.f) < 0.05f, "Beschleunigung 10 Hz: " + std::to_string(v) + " m/s² (soll 2)");
        check(std::isnan(a.value(11200 + 1600)), "Proben aelter als 1,5 s: keine Aussage");
        a.sample(11200, 99, 1);
        check(std::fabs(a.value(11260) - v) < 1e-4f, "Doppelter Zeitstempel ignoriert");
        a.sample(11300, 60, 2);
        check(std::isnan(a.value(11300)), "Neue CAN-Sitzung: Neubeginn");
        AccelEstimator s;                                                                   // 1 Hz, Bremsen -3 m/s²
        s.sample(0, 100, 1); s.sample(1000, 100 - 10.8f, 1);
        check(std::fabs(s.value(1000) + 3.f) < 0.05f, "Beschleunigung 1 Hz (zwei Proben ueber 1 s): " + std::to_string(s.value(1000)));
        AccelEstimator q; q.sample(0, 50, 1); q.sample(200, 52, 1);
        check(std::isnan(q.value(200)), "Zwei Proben ueber nur 200 ms: keine Aussage");
        AccelEstimator gl; gl.sample(0, 50, 1); gl.sample(400, 90, 1);
        check(std::isnan(gl.value(400)), "Unplausibel (> 8 m/s²): keine Aussage");
        AccelEstimator gp; gp.sample(0, 50, 1); gp.sample(2000, 60, 1); gp.sample(2400, 61, 1);
        check(std::fabs(gp.value(2400) - (1 / 3.6f / 0.4f)) < 0.02f, "Luecke > 1,5 s: nur Proben danach");
    }
    // Grenzen je Stufe, Bewegung reduzieren, Thermik, Bildzeit
    {
        FlowCaps o = flowCaps(FLOW_OFF, false, 0, FLOW_VIVID), d = flowCaps(FLOW_SUBTLE, false, 0, FLOW_VIVID), v = flowCaps(FLOW_VIVID, false, 0, FLOW_VIVID);
        check(!o.any(), "Aus: keine neue Bewegung");
        check(d.fade && d.slide && d.ripple && d.sweep && d.trail && d.impulse && d.edge && !d.particles, "Dezent: ohne Partikel");
        check(v.particles && v.level == FLOW_VIVID, "Lebendig: mit Partikeln");
        FlowCaps c = flowCaps(FLOW_VIVID, true, 0, FLOW_VIVID);
        check(c.fade && !c.slide && !c.ripple && !c.sweep && !c.trail && !c.particles, "Bewegung reduzieren: nur Ueberblendungen");
        FlowCaps m = flowCaps(FLOW_VIVID, false, 2, FLOW_VIVID);
        check(!m.particles && !m.trail && !m.sweep && m.fade, "Thermik MODERATE: keine Partikel, Spuren, Lichtlaeufe");
        check(!flowCaps(FLOW_VIVID, false, 3, FLOW_VIVID).any(), "Thermik SEVERE: keine dekorative Bewegung");
        check(flowCaps(FLOW_VIVID, false, 0, FLOW_SUBTLE).level == FLOW_SUBTLE && !flowCaps(FLOW_VIVID, false, 0, FLOW_OFF).any(), "Bildzeit-Stufe deckelt");
        FlowGovernor g;
        for (int i = 0; i < 89; i++) g.frame(20, true, FLOW_VIVID, 1000 + i * 16);
        check(g.perfCap == FLOW_VIVID, "Waechter: vor vollem Fenster keine Absenkung");
        g.frame(20, true, FLOW_VIVID, 3000);
        check(g.perfCap == FLOW_SUBTLE && g.drops == 1, "Waechter: 90 langsame Effektbilder -> eine Stufe tiefer");
        for (int i = 0; i < 200; i++) g.frame(20, false, FLOW_SUBTLE, 4000 + i * 16);
        check(g.perfCap == FLOW_SUBTLE, "Waechter: Bilder ohne Effekte zaehlen nicht");
        for (int i = 0; i < 90; i++) g.frame(5, true, FLOW_SUBTLE, 10000 + i * 16);
        check(g.perfCap == FLOW_SUBTLE, "Waechter: kein Anheben vor 60 s");
        g.frame(5, false, FLOW_SUBTLE, 3000 + FlowGovernor::RECOVER_MS);
        check(g.perfCap == FLOW_VIVID, "Waechter: nach 60 s Erholung wieder eine Stufe hoeher");
        FlowGovernor h;
        for (int i = 0; i < 90; i++) h.frame(i % 4 == 0 ? 20.f : 4.f, true, FLOW_VIVID, i);
        check(h.perfCap == FLOW_VIVID, "Waechter: 25 % langsame Bilder -> keine Absenkung");
    }
    // Garage: Meilensteine je einmal, nie fuer Fahrverhalten; Stillstand nur aus CAN
    {   // v2.8: Elektronik aus (Platzhalter) und Beifahrer-Zuordnung wie Kombi.java (KombiTest)
        check(kombiPlaceholder((int16_t)0xFE0C) && !kombiPlaceholder(-400) && !kombiPlaceholder(85), "v2.8: -50,0 °C = Platzhalter, -40,0/8,5 = Messwert");
        int code = 2 << 16 | 0x80, inv = 3 << 16 | 0x100 | 0x40;
        check(mappedBit(code, 0x80) == 1 && mappedBit(code, 0) == 0 && mappedBit(code, -1) == -1 && mappedBit(0, 0xff) == -1, "v2.8: Beifahrer-Gurtbit");
        check(mappedBit(inv, 0x40) == 0 && mappedBit(inv, 0) == 1, "v2.8: invertiertes Sitzbit");
        CarData cd; int64_t t = 100000; cd.lastGroup1 = t - 10; cd.body1Extra = (int)0x8011a040u; cd.body1Ok = true;
        check(cd.body1Byte(2, t) == 0x80 && cd.body1Byte(3, t) == 0x11 && cd.body1Byte(5, t) == 0x40 && cd.body1Byte(6, t) == -1, "v2.8: 41/01-Datenbytes 2..5");
        cd.lastGroup1 = t - 20000; check(cd.body1Byte(2, t) == -1, "v2.8: veraltete Gruppe 1 -> unbekannt");
        cd.body24 = 4; cd.last24 = t - 10; check(cd.lights(t) == 1, "v2.8: Licht an (0x24 Bit 2)");
        cd.body24 = 0; check(cd.lights(t) == 0, "v2.8: Licht aus"); cd.last24 = t - 20000; check(cd.lights(t) == -1, "v2.8: Licht unbekannt (veraltet)");
    }
    {   // v2.9 Maxim (Astra Rev. 02): ID 4, Auswahl, Spur, Zahl, Paletten (Tag zuerst) und Warnfarben-Zuordnung
        bool ok = true;
        for (int d = -1; d <= 5; d++) for (int k = -1; k <= 5; k++) for (int n = 0; n < 2; n++) {
            int id = n ? k : d;
            ok &= styleResolve(n == 1, d, k) == (id < 1 || id > 4 ? 0 : id);
        }
        check(ok && styleSanitize(4) == ST_MAXIM && styleSanitize(5) == 0 && styleSanitize(-1) == 0, "v2.9: Maxim = 4, -1/5 verworfen");
        check(styleX(ST_MAXIM, 0) == 56 && styleX(ST_MAXIM, .5f) == 640 && std::fabs(styleX(ST_MAXIM, 108 / 180.f) - 756.8f) < .01f && styleX(ST_MAXIM, 1) == 1224 &&
              styleY(ST_MAXIM, .7f) == 134, "v2.9: Maxim-Spur x = 56 + 1168 u, y = 134");
        bool fit = true; for (int w = 1; w <= 900; w++) fit &= w * fitSpeedX(ST_MAXIM, (float)w) <= 318.001f;
        check(fit && fitSpeedX(ST_MAXIM, 0) == 1.10f && speedTextSize(ST_MAXIM) == 239 && speedBaseline(ST_MAXIM) == 423, "v2.9: grosse Zahl <= 318 px, 239 px, Grundlinie 423");
        check(stylePrimary(ST_MAXIM, true) && !stylePrimary(ST_MAXIM, false), "v2.9: Hauptvariante Nacht");
        check(PAL_PRESET[ST_MAXIM][0].bg == 0xFFF5F1F1 && !PAL_PRESET[ST_MAXIM][0].night && PAL_PRESET[ST_MAXIM][1].bg == 0xFF100B12 && PAL_PRESET[ST_MAXIM][1].night &&
              PAL_PRESET[ST_MAXIM][1].tile == 0xFF4D1821 && PAL_PRESET[ST_MAXIM][1].hint == PAL_NIGHT.hint && PAL_PRESET[ST_MAXIM][0].crit == PAL_DAY.crit,
              "v2.9: Maxim-Palette Tag zuerst, Burgund-Flaeche nachts, over/hint/crit vererbt");
        // PAL_PRESET[style][night ? 1 : 0] gegen OK_RING / OVER_COLORS [night ? 0 : 1] (umgekehrte Lichtreihenfolge, Astra 07)
        check(OK_RING[0] == 0xFF30D158 && OK_RING[1] == 0xFF248A3D && OVER_COLORS[0][0] == 0xFFFF453A && OVER_COLORS[0][1] == 0xFFD70015, "v2.9: Ring/Warnung Nacht zuerst");
        check(std::string(STYLE_NAMES[ST_MAXIM]) == "Maxim" && Painter::THUMB_PASSES >= 3, "v2.15: Name und Offscreen-Budget fuer 3 Familien-Miniaturen");
    }
    {   // v2.9 Tuerstatus (Astra Rev. 2, DoorSignalTest.cpp): Fristen je Gruppe, Haube nur ueber 0x24, Wiederholungsschutz
        using S = DoorSignal;
        bool ok = true; int cases = 0;
        for (unsigned m = 0; m < 64; m++) for (int lo = 0; lo <= 2; lo++) for (int hi = 0; hi <= 2; hi++) {
            const int stamp[] = {0, 1000, 1001};
            auto s = S::read(m, stamp[lo], stamp[hi], 11000);
            ok &= s.known == ((lo == 2 ? 31u : 0) | (hi == 2 ? 32u : 0));
            ok &= s.open == (m & s.known);
            ok &= s.unresolved == (m & ((lo == 1 ? 31u : 0) | (hi == 1 ? 32u : 0)));
            ok &= s.nextMs == (s.open ? 1 : 0);
            ok &= (s.open & s.unresolved) == 0;
            ++cases;
        }
        check(ok && cases == 576, "v2.9 Tuer: 576 Masken/Alter-Kombinationen");
        ok = true;
        for (int m : {-2, -1, 64, 255}) { auto s = S::read(m, 1000, 1000, 1001); ok &= !s.known && !s.open && !s.stale(); }
        check(ok, "v2.9 Tuer: ungueltige Rohwerte -> nichts");
        auto staleHood = S::read(35, 11000, 1000, 11001);
        check(staleHood.stale() && staleHood.open == 3 && staleHood.unresolved == 32 && staleHood.nextMs == 9999, "v2.9 Tuer: Haube veraltet, Tueren frisch");
        auto a = S::read(1, 1000, 700, 1100), b = S::read(3, 1200, 700, 1250);
        check(b.addedSince(a) == 2 && b.addedSince({}) == 0 && a.addedSince(b) == 0 && !b.addedSince(b), "v2.9 Tuer: nur neu geoeffnete Teile bewegen");
        check(!S::read(63, 2000, 2000, 1000).known && S::read(63, 1100, 900, 1200).nextMs == 9700, "v2.9 Tuer: Zukunftsstempel verworfen, naechster Ablauf");
        // Datenweg: 0x24 setzt lastDoor24, 0x41-Gruppen nie (Haube sonst faelschlich frisch)
        CarData x; check(x.lastDoor24 == 0, "v2.9 Tuer: lastDoor24 startet bei 0");
    }
    {
        ProgressInput in; in.targetsSet = 2;
        check(progressUpdate(0, in) == 0, "2 Startkacheln: kein Meilenstein");
        in.targetsSet = 3; uint32_t p = progressUpdate(0, in);
        check(p == MS_TARGETS && progressCount(p) == 1, "3 Startkacheln: Meilenstein");
        ProgressInput none; check(progressUpdate(p, none) == p, "Meilenstein bleibt (zaehlt genau einmal)");
        ProgressInput all; all.targetsSet = 3; all.designsApplied = all.customColor = all.diagOpen = true;
        uint32_t a = progressUpdate(0, all);
        const uint32_t BEDIEN = MS_TARGETS | MS_DAYNIGHT | MS_COLOR | MS_DIAG;
        check(a == BEDIEN && progressCount(a) == 4, "alle vier Bedien-Meilensteine des Renderers");
        // v2.8: Logbuch/Nachtschicht setzt die Java-Huelle (Garage.java); der Renderer behaelt sie und zaehlt sie mit
        uint32_t j = progressUpdate(a | MS_LOGBOOK | MS_NIGHT, none);
        check(j == (uint32_t)MS_ALL && progressCount(j) == MS_COUNT && MS_COUNT == 6, "v2.8: alle sechs Meilensteine (Logbuch, Nachtschicht von Java)");
        check(progressCosmetics(j, MS_ALL, 0) == (COS_RING | COS_SWEEP2 | COS_TWOTONE | COS_COMET | COS_FLAG | COS_GLOW), "v2.8: Zielflagge und Nachtglut");
        check(MILESTONES[4].bit == MS_LOGBOOK && MILESTONES[5].bit == MS_NIGHT, "v2.8: Abzeichen-Reihenfolge");
        check(progressUpdate(a | 0x100, none) == (a | 0x100u), "fremde Bits bleiben erhalten");
        check(progressCosmetics(a, 0, 0) == 0, "Kosmetik erst nach Praesentation in der Garage");
        check(progressCosmetics(a, MS_TARGETS | MS_COLOR, MS_COLOR) == COS_RING, "Kosmetik: gesehen und nicht abgewaehlt");
        check(progressUnseen(a, MS_TARGETS) == (BEDIEN & ~MS_TARGETS), "ungesehene Freischaltungen");
        check(progressUnseen(j, BEDIEN) == (MS_LOGBOOK | MS_NIGHT), "v2.8: neue Abzeichen markiert, bis die Garage sie zeigt");
        // v2.11: Gate auf Empfangszeiten (standSince/lastSample aus CarData); Ablauf mit Telegrammen in carTests()
        StandstillGate st;
        check(!st.update(1000, 1000, false, 1, 1000, 1500) && !st.update(1000, 3999, false, 1, 3999, 1500), "Stillstand: < 3 s gesperrt");
        check(st.update(1000, 4000, false, 1, 4000, 1500), "Stillstand: CAN 0 km/h seit 3 s (Empfangszeit) frei");
        check(!st.update(0, 4100, false, 1, 4100, 1500), "Bewegung (keine Folge) setzt zurueck");
        check(!st.update(1000, 4000, false, 1, 9000, 1500) && !st.update(1000, 4000, false, 1, 20000, 1500), "ohne frische Probe nie frei");
        check(!st.update(1000, 4000, true, 1, 4000, 1500), "Elektronik aus (Platzhalter) nie frei");
        check(!st.update(1000, 4500, false, 2, 4500, 1500), "Sitzungswechsel sperrt");
    }
    // Zeichnen (Mesa): Grenzen, Beruhigung, kein Speicher je Bild, Limitfarben 2.6.4 unberuehrt
    if (!flowGl()) { check(false, "Flow: kein GL-Kontext (Mesa surfaceless)"); return; }
    Gfx g;
    if (!g.init()) { check(false, "Flow: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef tex = g.makeTarget(1280, 720, 0);
    {
        Flow f; f.caps = flowCaps(FLOW_VIVID, false, 0, FLOW_VIVID);
        FlowRail r; FlowBar b{676, 730, 920, 531, 10};
        int64_t t = 100000; int maxP = 0; bool any = false;
        int a0 = -1;
        for (int i = 0; i < 300; i++) {                 // 5 s: Vollgas mit 6 m/s² und schnellem Lastwechsel
            t += 16; f.begin(t);
            f.live(0.2f + i * 0.002f, 6.f, (float)(i % 60) * 4.f, 160, true);
            Canvas c(g, 1280, 720, tex.get());
            c.begin(); c.clear(0xFF000000);
            any |= f.drawBand(c, r); f.drawImpulse(c, 640, 497, 70); f.drawLoad(c, b);
            c.end();
            maxP = std::max(maxP, f.activeParticles());
            if (i == 20) a0 = g.scratchAllocs.load();
        }
        check(any && maxP > 0 && maxP <= FLOW_MAX_PARTICLES, "Lebendig: hoechstens 24 Lichtsegmente (max " + std::to_string(maxP) + ")");
        check(g.scratchAllocs.load() == a0, "Effekte: kein neuer Leinwand-Speicher je Bild");
        t += 400; f.begin(t);
        check(f.activeParticles() == 0, "nach Pause (400 ms): nichts nachgeholt, Partikel verworfen");
        // Konstante Fahrt: nach 0,6 s keine Effektbilder mehr (kein Dauerpuls)
        Flow s; s.caps = flowCaps(FLOW_SUBTLE, false, 0, FLOW_VIVID);
        bool still = true, moving = false;
        for (int i = 0; i < 80; i++) {
            t += 20; s.begin(t);
            float u = i < 20 ? 0.3f + i * 0.01f : 0.5f;
            s.live(u, i < 20 ? 2.f : 0.f, 80, 160, true);
            Canvas c(g, 1280, 720, tex.get());
            c.begin(); c.clear(0xFF000000);
            bool fx = s.drawBand(c, r); fx |= s.drawImpulse(c, 640, 497, 70); fx |= s.drawLoad(c, b);
            c.end();
            if (i < 20) moving |= fx;
            if (i >= 70) still &= !fx;
        }
        check(moving, "Beschleunigen: Spur/Impuls aktiv");
        check(still, "konstante Fahrt: Effekte beruhigt (keine Effektbilder)");
        // Aus: keine Zeichnung, keine Effektbilder
        Flow off; off.caps = flowCaps(FLOW_OFF, false, 0, FLOW_VIVID);
        off.begin(t); off.live(0.5f, 3.f, 100, 160, true);
        Canvas c(g, 1280, 720, tex.get());
        c.begin(); c.clear(0xFF000000);
        int dc0 = c.drawCalls;
        bool fx = off.drawBand(c, r) | off.drawImpulse(c, 640, 497, 70) | off.drawLoad(c, b) | off.drawSweep(c, r) | off.drawRipple(c);
        c.flush();
        check(!fx && c.drawCalls == dc0, "Aus: nichts gezeichnet");
        c.end();
    }
    {
        // v2.15 (Designrevision 3, Abschnitt 4a): Spiel-Ebene ohne Deltas, Pop-Emitter, Combo-Plakette, Echo und Skalenschauer
        Flow f; f.caps = flowCaps(FLOW_VIVID, false, 0, FLOW_VIVID); f.face = &F.bold;
        FlowRail r; FlowAnchors an = flowAnchors(ST_CLUBSPORT);
        int64_t t = 500000; int maxSpark = 0, zoneHits = 0, a0 = -1, silent = 0, frames = 0;
        const float speeds[] = {0, 3, 8, 18, 40, 80, 120, 180};
        for (int i = 0; i < 480; i++) {                 // jede Stufe 1,2 s, dazwischen Spruenge, Gas, Schub
            t += 20; f.begin(t);
            float kmh = speeds[(i / 60) % 8] + ((i % 60) < 30 ? 0.f : 7.f);
            float acc = (i % 60) < 20 ? 2.5f : (i % 60) < 40 ? -3.5f : 0.f;
            f.live(kmh / 180.f, acc, (float)(i % 50) * 3, 160, true);
            f.game(1500 + (i % 100) * 30.f, true, kmh, acc);
            Canvas c(g, 1280, 720, tex.get());
            c.begin(); c.clear(0xFF000000);
            f.drawGame(c, r, an);
            c.end();
            maxSpark = std::max(maxSpark, f.activeSparks());
            if (i == 40) a0 = g.scratchAllocs.load();
            if (i % 10 == 0) {
                std::vector<uint8_t> img = readTarget(tex.get()), blank(img.size(), 0);
                for (size_t k = 3; k < blank.size(); k += 4) blank[k] = 255;
                zoneHits += diffRegion(img, blank, (int)FLOW_ZONE[0], (int)FLOW_ZONE[1], (int)FLOW_ZONE[2], (int)FLOW_ZONE[3]);
                // Anker der frueheren Delta-Einblendungen: dort darf nichts mehr aufspringen (Bandspitze ausgenommen)
                for (int m = 0; m < MET_COUNT; m++) {
                    float tx = r.x(kmh / 180.f), ty = r.y(kmh / 180.f);
                    if (std::fabs(tx - an.x[m]) < 140 && std::fabs(ty - an.y[m]) < 140) continue;
                    frames++;
                    silent += diffRegion(img, blank, (int)an.x[m] - 50, (int)(an.y[m] - an.rise[m] - 30), (int)an.x[m] + 50, (int)an.y[m] + 8) == 0;
                }
            }
        }
        check(maxSpark == 0, "Spiel: kein Pop-Emitter, keine Funkenschauer (max " + std::to_string(maxSpark) + ")");
        check(frames > 0 && silent == frames, "Spiel: kein schwebendes Plus/Minus an den Messwerten (" + std::to_string(silent) + "/" + std::to_string(frames) + ")");
        check(zoneHits == 0, "Spiel: nichts in der Zone von Zahl und Schild (" + std::to_string(zoneHits) + " Pixel)");
        check(g.scratchAllocs.load() == a0, "Spiel: kein neuer Leinwand-Speicher je Bild");
        Flow d0; d0.caps = flowCaps(FLOW_OFF, false, 0, FLOW_VIVID); d0.begin(1000); d0.live(-1, NAN, 0, 160, false); d0.game(0, false, -1, NAN);
        {
            Canvas c(g, 1280, 720, tex.get());
            c.begin(); c.clear(0xFF000000);
            int dc0 = c.drawCalls;
            bool an0 = d0.drawGame(c, r, an);
            c.flush();
            check(!an0 && c.drawCalls == dc0, "Spiel: Flow Aus -> nichts gezeichnet");
            c.end();
        }
    }
    {   // v2.15 (Strom): Bildaufzeichnung – bitgleiche Fensterbilder entfallen, alles andere wird gezeichnet
        Fonts TF; TF.loadSystem("/usr/share/fonts/truetype/dejavu");   // Text nur, wenn der Host eine Schrift hat
        bool haveText = false;
        { Canvas q(g, 1280, 720, nullptr); TextStyle ts; ts.face = &TF.bold; ts.size = 20; haveText = q.measureText("98", ts) > 1; }
        if (!haveText) printf("  info Strom: keine Host-Schrift (DejaVu) – Textfaelle uebersprungen\n");
        TexRef win = g.makeTarget(1280, 720, 0);        // steht fuer das Fenster (Renderer: skippable, shownHash nach dem Swap)
        TexRef lay = g.makeTarget(64, 64, 0);          // Ebene, die das Bild als Textur zeigt
        auto layer = [&](uint32_t col) { Canvas e(g, 64, 64, lay.get()); e.begin(); e.clear(col); e.end(); };
        auto frame = [&](float x, bool withLayer, const char* txt) {
            Canvas c(g, 1280, 720, win.get());
            c.skippable = true;
            c.begin(); c.clear(0xFF101418);
            c.drawRect(x, 20, x + 60, 80, Paint(0xFF30D158));
            c.drawLine(10, 150, 300, 160, Paint::strokeP(0x8038A0FF, 6));
            if (withLayer) c.drawTexture(lay.get(), 200, 20, 264, 84);
            if (txt) { TextStyle ts; ts.face = &TF.bold; ts.size = 28; c.drawText(txt, 20, 130, ts, 0xFFFFFFFF); }
            c.end();
            if (!c.skipped) { g.shownHash = c.frameHash; g.shownValid = c.frameHash != 0; }
            return c.skipped;
        };
        g.shownValid = false;
        layer(0xFFFF0000);
        bool s1 = frame(20, true, "98"), s2 = frame(20, true, "98");
        check(!s1 && s2, "Strom: zweites bitgleiches Fensterbild entfaellt (keine GPU-Arbeit, kein Swap)");
        std::vector<uint8_t> shown = readTarget(win.get());
        check(!frame(21, true, "98"), "Strom: 1 px verschoben -> wird gezeichnet");
        if (haveText) check(!frame(21, true, "99"), "Strom: anderer Text -> wird gezeichnet"); else frame(21, true, "99");
        layer(0xFF0000FF);
        check(!frame(21, true, "99"), "Strom: gleiche Befehle, aber neuer Inhalt der Ebenentextur -> wird gezeichnet");
        std::vector<uint8_t> blue = readTarget(win.get());
        check(diffRegion(shown, blue, 200, 20, 264, 84) > 1000, "Strom: neuer Ebeneninhalt ist im Bild");
        g.shownValid = false;
        check(!frame(21, true, "99"), "Strom: ungueltige Vergleichsbasis (neues Fenster/Swap-Fehler) -> wird gezeichnet");
        // Aufzeichnung = sofortige Ausfuehrung (Referenz: dasselbe Bild ohne Vergleich, eigene Leinwand)
        Canvas r(g, 1280, 720, win.get()); r.begin(); r.clear(0xFF101418); r.drawRect(21, 20, 81, 80, Paint(0xFF30D158));
        r.drawLine(10, 150, 300, 160, Paint::strokeP(0x8038A0FF, 6)); r.drawTexture(lay.get(), 200, 20, 264, 84);
        { TextStyle ts; ts.face = &TF.bold; ts.size = 28; r.drawText("99", 20, 130, ts, 0xFFFFFFFF); }
        r.end();
        check(diffRegion(readTarget(win.get()), blue, 0, 0, 1280, 720) == 0, "Strom: Wiederholung ergibt dasselbe Bild");
        // einzelne gerade Strecke mit flachem Ende: direkt im Stapel, pixelgleich zur gefuellten Flaeche derselben Ecken
        {
            Canvas a(g, 1280, 720, win.get()); a.begin(); a.clear(0xFF000000);
            int dc = a.drawCalls;
            for (int i = 0; i < 12; i++) a.drawLine(20 + 20 * i, 30, 40 + 20 * i, 170, Paint::strokeP(0x9930D158, 5));
            a.flush();
            int calls = a.drawCalls - dc;
            a.end();
            std::vector<uint8_t> la = readTarget(win.get());
            Canvas b(g, 1280, 720, win.get()); b.begin(); b.clear(0xFF000000);
            for (int i = 0; i < 12; i++) {
                float x0 = 20 + 20.f * i, y0 = 30, x1 = 40 + 20.f * i, y1 = 170, dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
                float nx = -dy / l * 2.5f, ny = dx / l * 2.5f;
                Path q; q.moveTo(x0 + nx, y0 + ny); q.lineTo(x1 + nx, y1 + ny); q.lineTo(x1 - nx, y1 - ny); q.lineTo(x0 - nx, y0 - ny); q.close();
                b.drawPath(q, Paint(0x9930D158), true);
            }
            b.end();
            int dd = diffRegion(la, readTarget(win.get()), 0, 0, 1280, 720);
            check(calls == 1 && dd == 0, "Strom: 12 durchscheinende Striche in 1 Draw-Call (" + std::to_string(calls) + "), pixelgleich (" + std::to_string(dd) + ")");
        }
        // Atlas voll mitten im Bild: Aufgezeichnetes wird vorher ausgefuehrt, Text bleibt richtig
        {
            Canvas a(g, 1280, 720, win.get()); a.begin(); a.clear(0xFF000000);
            TextStyle ts; ts.face = &TF.bold; ts.size = 30;
            a.drawText("Tank", 20, 60, ts, 0xFFFFFFFF);
            g.clearAtlas();
            a.drawText("41 L", 20, 140, ts, 0xFFFFFFFF);
            a.end();
            std::vector<uint8_t> x = readTarget(win.get());
            Canvas b(g, 1280, 720, win.get()); b.begin(); b.clear(0xFF000000);
            b.drawText("Tank", 20, 60, ts, 0xFFFFFFFF); b.drawText("41 L", 20, 140, ts, 0xFFFFFFFF); b.end();
            int dd = diffRegion(x, readTarget(win.get()), 0, 0, 1280, 720);
            check(dd == 0 && (!haveText || diffRegion(x, std::vector<uint8_t>(x.size(), 0), 0, 0, 1280, 720) > 0), "Strom: Atlas-Leerung mitten im Bild ohne Textfehler (" + std::to_string(dd) + " Pixel)");
        }
        // Tank: Kantenaenderung unter 0,25 px -> bitgleiche Geometrie (Fensterbild entfaellt), darueber neu
        {
            FluidMask m; m.build(FAM_APEX); FluidView v; FamPal fp = FAM_BASE[0][0];
            auto tank = [&](float qR) {
                FluidState st; st.qR = qR; st.qF = 0.05f;
                Canvas c(g, 1280, 720, win.get()); c.skippable = true; c.begin(); c.clear(0xFF000000);
                c.translate(-m.ox + 40, -m.oy + 20);
                v.draw(c, m, st, 0.5f, true, FAM_APEX, true, fp, 2);
                c.end();
                if (!c.skipped) { g.shownHash = c.frameHash; g.shownValid = true; }
                return c.skipped;
            };
            g.shownValid = false;
            bool t0 = tank(0.100f), t1 = tank(0.1004f), t2 = tank(0.1008f), t3 = tank(0.130f);
            check(!t0 && t1 && t2 && !t3, "Tank: Aenderung < 0,25 px gegenueber dem gezeichneten Stand bleibt aus, groessere wird gezeichnet");
        }
        g.shownValid = false;
    }
    {   // v2.15 (Designrevision 3, Abschnitt 2): genau drei Familien, je Hell und Dunkel, eigener Akzent mit Kontrastschutz
        check(FAM_COUNT == 3 && std::string(FAM_NAME[0]) == "Violett-Neon" && std::string(FAM_NAME[1]) == "Vektor" && std::string(FAM_NAME[2]) == "Flutlicht",
              "Familien: P3.2-Namen in unveraenderten Slots");
        check(famSanitize(-1) == FAM_APEX && famSanitize(3) == FAM_APEX && famSanitize(7) == FAM_APEX && famSanitize(2) == FAM_NITRO,
              "Familien: Alt-IDs adressieren nie ein Dreier-Array");
        check(famParse("apex") == 0 && famParse("maxim") == 1 && famParse("nitro") == 2 && famParse("clubsport") == -1 && famParse("") == -1,
              "Familien: Kennungen apex/maxim/nitro");
        check(FAM_BASE[0][0].a == 0xFF6BF9FF && FAM_BASE[1][0].a == 0xFF66FFAD && FAM_BASE[2][0].a == 0xFF60EDFF &&
              FAM_BASE[0][1].a == 0xFF511DA7 && FAM_BASE[1][1].a == 0xFF00673B && FAM_BASE[2][1].a == 0xFF00627B,
              "Familien: Akzente Dunkel/Hell exakt aus Astra P3.2 (Profile.json)");
        // 2.22.3: Seiten und Cockpit tragen dasselbe Design – gleiche Akzente, Schrift lesbar, Hinweise sichtbar
        for (int f = 0; f < 3; f++) for (int n = 0; n < 2; n++) {
            const FamPal& q = FAM_BASE[f][n]; const AstraColors& co = astraColors(f, n == 0); const std::string nm = std::string(FAM_NAME[f]) + (n ? " hell" : " dunkel");
            check(q.a == co.accent && (n ? q.ink == co.ink : famLuma(q.ink) > 0.9f), "Seiten " + nm + ": Akzent und Schrift wie im Cockpit");
            float text = 99, hinweis = 99;
            for (uint32_t g : {q.bg, q.panel, q.sky}) { text = std::min({text, famContrast(q.ink, g), famContrast(q.sub, g)}); hinweis = std::min({hinweis, famContrast(q.a, g), famContrast(q.caution, g), famContrast(q.danger, g)}); }
            char b[96]; snprintf(b, sizeof b, " (Schrift %.1f, Hinweise %.1f)", text, hinweis);
            check(text >= 4.5f && hinweis >= 4.5f && famContrast(q.bg, q.a) >= 4.5f, "Seiten " + nm + ": Kontrast" + b);
        }
        bool lightDark = true, contrast = true, revs = true;
        for (int f = 0; f < 3; f++) {
            lightDark &= famLuma(FAM_BASE[f][0].bg) < 0.05f && famLuma(FAM_BASE[f][1].bg) > 0.6f;
            for (int n = 0; n < 2; n++) {
                FamResolved r = resolveFamily(f, n ? 2 : 1, false, false, 0);
                revs &= r.fam == f && r.night == (n == 1) && r.p == FAM_BASE[f][n ? 0 : 1];
                for (uint32_t col : {0xFFFFFF00u, 0xFF101010u, 0xFFF0F0F0u, 0xFF2040FFu}) {
                    FamPal q = famPal(f, n == 1, true, col);
                    contrast &= famContrast(q.a, q.bg) >= 2.99f;
                }
            }
            revs &= famRev(f, true, false, 0) != famRev(f, false, false, 0) && famRev(f, true, true, 0xFF2040FF) != famRev(f, true, false, 0);
        }
        check(lightDark, "Familien: jede Familie mit dunklem und hellem Grund");
        check(revs, "Familien: Hell/Dunkel ueber theme, Revision je Familie/Helligkeit/Akzent verschieden");
        check(contrast, "Familien: eigener Akzent haelt auf dem Grund mindestens 3:1 (sonst ink)");
        FamResolved au = resolveFamily(FAM_MAXIM, 0, true, false, 0), ad = resolveFamily(FAM_MAXIM, 0, false, false, 0);
        check(au.night && !ad.night, "Familien: Automatisch folgt der Systemhelligkeit");
    }
    {   // v2.15 (Abschnitt 4a): Kontrollwerte des Geschwindigkeitsflusses
        float c40 = motionCycles(40, 0), c80 = motionCycles(80, 0), c120 = motionCycles(120, 0);
        check(std::fabs(c40 - 0.205f) < 0.0015f && std::fabs(c80 - 0.409f) < 0.0015f && std::fabs(c120 - 0.562f) < 0.0015f,
              "Motion: 40/80/120 km/h -> " + std::to_string(c40) + " / " + std::to_string(c80) + " / " + std::to_string(c120) + " Umlaeufe/s");
        check(motionCycles(0, 0) == 0 && motionCycles(2.9f, 0) == 0, "Motion: Stillstand (< 3 km/h) ohne Fluss");
        FlowMotion m; MotionIn in; in.valid = true; in.level = FLOW_VIVID; in.accel = 0;
        float lastPh = 0; bool mono = true, jump = false;
        for (int i = 0; i < 300; i++) {                  // 6 s, Tempowechsel 60 -> 120 km/h nach 3 s
            in.now = 100000 + i * 20; in.kmh = i < 150 ? 60.f : 120.f;
            m.step(in, FAM_APEX);
            float d = m.phase - lastPh; if (i > 0) { mono &= d >= -1e-5f; jump |= d > 0.05f; }
            lastPh = m.phase;
        }
        check(mono && !jump && m.running(), "Motion: Phase als Integral, kein Sprung beim Tempowechsel");
        int lv = m.lines;
        for (int i = 0; i < 100; i++) { in.now += 20; in.kmh = 0; m.step(in, FAM_APEX); }
        float ph0 = m.phase; for (int i = 0; i < 20; i++) { in.now += 20; m.step(in, FAM_APEX); }
        check(lv > 0 && !m.running() && m.phase == ph0, "Motion: Stillstand beendet den Fluss (kein Takt)");
        FlowMotion off; MotionIn o = in; o.level = FLOW_OFF; o.kmh = 100;
        for (int i = 0; i < 20; i++) { o.now += 20; off.step(o, FAM_NITRO); }
        check(!off.running(), "Motion: Aus -> keine Bewegung");
    }
    {   // v2.16 (Fahrgefuehl): Fahrbahn streng proportional zum Tempo, Schub aus Drehzahl/Last, Schub-Licht im Fluss-Clip
        check(motionRoadRate(0) == 0 && std::fabs(motionRoadRate(120) - 3 * motionRoadRate(40)) < 1e-6f && motionRoadRate(-80) == motionRoadRate(80),
              "Fahrbahn: Rate proportional, 0 im Stand");
        auto roadOver = [](float kmh, int level, bool valid) {   // Fahrbahn-Umlaeufe in 1 s (nach 0,5 s Einlauf)
            FlowMotion m; MotionIn in; in.valid = valid; in.level = level; in.accel = 0; in.kmh = kmh;
            float acc = 0, last = 0;
            for (int i = 0; i < 75; i++) {
                in.now = 200000 + i * 20; m.step(in, FAM_MAXIM);
                float d = m.roadPhase - last; if (d < -0.5f) d += 1; if (i >= 25) acc += d; last = m.roadPhase;
            }
            return acc;
        };
        float r40 = roadOver(40, FLOW_VIVID, true), r80 = roadOver(80, FLOW_VIVID, true), r120 = roadOver(120, FLOW_VIVID, true);
        check(std::fabs(r40 - 0.1f) < 0.002f && std::fabs(r80 - 0.2f) < 0.002f && std::fabs(r120 - 0.3f) < 0.002f,
              "Fahrbahn: 40/80/120 km/h -> " + std::to_string(r40) + " / " + std::to_string(r80) + " / " + std::to_string(r120) + " Umlaeufe/s (1:2:3)");
        check(std::fabs(roadOver(12, FLOW_VIVID, true) - 0.03f) < 0.001f, "Fahrbahn: auch Schritttempo kriecht proportional (kein Sockel)");
        check(roadOver(0, FLOW_VIVID, true) == 0 && roadOver(100, FLOW_OFF, true) == 0 && roadOver(100, FLOW_VIVID, false) == 0,
              "Fahrbahn: Stand, Flow Aus, ungueltige Quelle -> steht");
        {   // Tempowechsel ohne Sprung, nie rueckwaerts
            FlowMotion m; MotionIn in; in.valid = true; in.level = FLOW_SUBTLE; in.accel = 0;
            float last = 0; bool ok = true;
            for (int i = 0; i < 200; i++) {
                in.now = 300000 + i * 20; in.kmh = i < 100 ? 30.f : 160.f; m.step(in, FAM_MAXIM);
                float d = m.roadPhase - last; if (d < -0.5f) d += 1;
                if (i > 0) ok &= d >= 0 && d <= motionRoadRate(160) * 0.02f + 1e-5f;
                last = m.roadPhase;
            }
            check(ok, "Fahrbahn: Integral, kein Sprung beim Tempowechsel 30 -> 160 km/h");
        }
        // Schub: Drehzahlrampe 1000 -> 4000 in 0,5 s, danach konstant; Last; Verzoegern; ohne Quelle
        struct Run { float maxB = 0, b150 = 0, end = 0, maxE = 0; float ph = 0; };
        auto boostRun = [](int mode, int level, bool reverse) {
            // mode 0: Drehzahlrampe hoch, 1: Rampe runter, 2: ohne Drehzahl/Last, 3: Last 1,0, 4: Last 0,3, 5: Leerlauf-Zittern
            FlowMotion m; MotionIn in; in.valid = true; in.level = level; in.accel = 0; in.kmh = 60; in.reverse = reverse;
            Run r; uint32_t rnd = 12345;
            for (int i = 0; i < 150; i++) {
                in.now = 400000 + i * 20;
                float t = i * 0.02f - 0.5f;   // Gas ab 0,5 s
                float up = 1000 + 3000 * std::min(1.f, std::max(0.f, t / 0.5f));
                in.rpm = mode == 0 ? up : mode == 1 ? 5000 - up : mode == 5 ? 850 + (float)((rnd = rnd * 1103515245u + 12345u) >> 16 & 40) - 20 : mode == 2 ? NAN : 2000;
                in.load = mode == 3 ? (t >= 0 ? 1.f : 0.2f) : mode == 4 ? 0.3f : NAN;
                float ph0 = m.phase;
                m.step(in, FAM_NITRO);
                r.maxB = std::max(r.maxB, m.boost); r.maxE = std::max(r.maxE, m.energy);
                if (std::fabs(t - 0.15f) < 0.011f) r.b150 = m.boost;
                if (i >= 100 && i < 110) r.ph += m.phase - ph0;
                r.end = m.boost;
            }
            return r;
        };
        Run up = boostRun(0, FLOW_VIVID, false), dn = boostRun(1, FLOW_VIVID, false), none = boostRun(2, FLOW_VIVID, false);
        Run ld = boostRun(3, FLOW_VIVID, false), lo = boostRun(4, FLOW_VIVID, false), idle = boostRun(5, FLOW_VIVID, false);
        Run off2 = boostRun(0, FLOW_OFF, false), rev = boostRun(0, FLOW_VIVID, true);
        check(up.b150 > 0.5f, "Schub: Gasstoss nach 150 ms sichtbar (" + std::to_string(up.b150) + ")");
        check(up.end < 0.05f, "Schub: klingt bei konstanter Drehzahl ab (" + std::to_string(up.end) + ")");
        check(dn.maxB < 0.01f, "Schub: Verzoegern/Hochschalten ohne Schub (" + std::to_string(dn.maxB) + ")");
        check(none.maxB == 0 && none.maxE == 0, "Schub: ohne Drehzahl/Last keine Aenderung (wie 2.15)");
        check(ld.end > 0.9f && lo.maxB == 0, "Schub: Last 100 % haelt den Schub, Teillast 30 % nicht");
        check(idle.maxB < 0.01f, "Schub: Leerlauf-Zittern +-20 U/min loest nichts aus, kein Takt im Stand (" + std::to_string(idle.maxB) + ")");
        check(off2.maxB == 0 && off2.maxE == 0 && rev.maxB == 0, "Schub: Flow Aus / Rueckwaerts -> keiner");
        check(ld.ph > none.ph * 1.5f && ld.ph < none.ph * 1.65f, "Schub: Fahrspuren laufen bei vollem Schub ~60 % schneller");
        // Schub-Licht: sichtbar, aber nur im Fluss-Clip (Zifferblatt, Zahlflaeche, Blitz pixelgleich)
        const int prot[3][4] = {{480, 200, 800, 480}, {0, 150, 500, 460}, {560, 290, 760, 420}};
        for (int f = 0; f < 3; f++) {
            std::vector<uint8_t> img[2];
            for (int k = 0; k < 2; k++) {
                FlowMotion m; MotionIn in; in.valid = true; in.level = FLOW_VIVID; in.accel = 0; in.kmh = 0; in.rpm = 900;
                in.load = k ? 1.f : NAN;
                for (int i = 0; i < 40; i++) { in.now = 600000 + i * 20; m.step(in, f); }
                check(!m.running() && (k == 0 || m.boosting()) && (k == 1 || !m.boosting()), "Schub-Licht: auch im Stand beim Gasstoss (" + std::string(FAM_NAME[f]) + ")");
                Canvas c(g, 1280, 720, tex.get());
                c.begin(); c.clear(0xFF101010);
                FamPal pal = famPal(f, true, false, 0);
                if (f == FAM_APEX) m.drawApex(c, pal, true); else if (f == FAM_MAXIM) m.drawMaxim(c, pal, true); else m.drawNitro(c, pal, true);
                c.end();
                img[k] = readTarget(tex.get());
            }
            int all = diffRegion(img[0], img[1], 0, 0, 1280, 720), in = diffRegion(img[0], img[1], prot[f][0], prot[f][1], prot[f][2], prot[f][3]);
            check(all > 5000 && in == 0, std::string("Schub-Licht ") + FAM_NAME[f] + ": " + std::to_string(all) + " Pixel heller, geschuetzte Flaeche " + std::to_string(in));
        }
    }
    {   // v2.15 (Abschnitt 4b): Pruefttabelle Tank, Volumen, Achsen
        const float CROSS[3] = {39.5f, 61.5f, 54.0f}, DEPTH[3] = {16.59f, 25.83f, 22.68f};
        for (int f = 0; f < 3; f++) {
            FluidMask m; m.build(f);
            std::string nm = FAM_NAME[f];
            float c = m.solve(0.5f, 0.25f, 0.25f, 0, 0);
            float cross = m.surfaceY(-m.W / 2, 0, c, 0.25f, 0, 0, 0) - m.surfaceY(m.W / 2, 0, c, 0.25f, 0, 0, 0);
            float depth = m.surfaceY(0, -m.D / 2, c, 0, 0.25f, 0, 0) - m.surfaceY(0, m.D / 2, c, 0, 0.25f, 0, 0);
            check(std::fabs(std::fabs(cross) - CROSS[f]) < 0.06f && std::fabs(std::fabs(depth) - DEPTH[f]) < 0.06f,
                  nm + "-Tank: 0,25 g quer " + std::to_string(std::fabs(cross)) + " px, Tiefe " + std::to_string(std::fabs(depth)) + " px");
            float worst = 0;
            for (float k : {0.f, 0.10f, 0.25f, 0.50f, 0.75f, 0.90f, 1.f})
                for (float qr : {0.f, 0.25f, -0.45f}) for (float qf : {0.f, -0.25f, 0.45f}) {
                    float cc = m.solve(k, qr, qf, 0, 0);
                    worst = std::max(worst, std::fabs(m.volume(cc, qr, qf, 0, 0) - k));
                }
            check(worst < 0.001f, nm + "-Tank: Volumenfehler 0..100 % < 0,1 Prozentpunkte (" + std::to_string(worst * 100) + ")");
        }
        auto settle = [](float r, float fw, float u, int ms) {
            FluidState s; FluidIn in; in.level = FLOW_VIVID; in.animate = true;
            for (int t = 0; t <= ms; t += 16) {
                in.now = 200000 + t;
                in.sensor.valid = true; in.sensor.src = FLUID_SENSOR; in.sensor.recvMs = in.now; in.sensor.r = r; in.sensor.f = fw; in.sensor.u = u; in.sensor.count++;
                s.step(in);
            }
            return s;
        };
        FluidState rt = settle(0.25f * 9.81f, 0, 9.81f, 6000), lt = settle(-0.25f * 9.81f, 0, 9.81f, 6000);
        FluidState ac = settle(0, 0.25f * 9.81f, 9.81f, 6000), br = settle(0, -0.25f * 9.81f, 9.81f, 6000);
        FluidMask m; m.build(FAM_APEX);
        auto y = [&](const FluidState& s, float x, float d) { return m.surfaceY(x, d, 0, s.qR, s.qF, 0, 0); };
        check(y(rt, -m.W / 2, 0) < y(rt, m.W / 2, 0), "Tank: Rechtskurve -> links steigt");
        check(y(lt, m.W / 2, 0) < y(lt, -m.W / 2, 0), "Tank: Linkskurve -> rechts steigt");
        check(y(ac, 0, -m.D / 2) < y(ac, 0, m.D / 2), "Tank: Gas/bergauf -> Heck (nah) steigt");
        check(y(br, 0, m.D / 2) < y(br, 0, -m.D / 2), "Tank: Bremse/bergab -> Front (fern) steigt");
        check(std::fabs(ac.qR) * m.W < 0.5f && std::fabs(br.qR) * m.W < 0.5f, "Tank: reiner Laengsreiz aendert quer < 0,5 px (" +
              std::to_string(std::fabs(ac.qR) * m.W) + ")");
        check(std::fabs(rt.qR - 0.25f) < 0.01f && std::fabs(ac.qF - 0.25f) < 0.01f, "Tank: eingeschwungen auf sR/sU bzw. sF/sU");
        FluidState gone = settle(0.25f * 9.81f, 0, 9.81f, 3000);
        FluidIn lost; lost.level = FLOW_VIVID; lost.animate = true;
        for (int t = 0; t <= 4000; t += 16) { lost.now = 203100 + t; gone.step(lost); }
        check(std::fabs(gone.qR) < 0.01f && gone.source == FLUID_NONE, "Tank: Quelle weg -> ruhige Ebene (Rueckfall)");
    }
    {
        // v2.13 Wetter: Codes, Frost aus CAN, Grenzen, Schalter/Bewegung reduzieren
        WeatherInfo w; w.valid = true; w.code = 63; w.rain = 2;
        check((weatherMix(w, 8).flags & WX_RAIN) && !(weatherMix(w, 8).flags & WX_FROST), "Wetter 63: Regen, kein Frost bei 8 °C");
        w.code = 73; check(weatherMix(w, NAN).flags & WX_SNOW, "Wetter 73: Schnee");
        w.code = 77; check(weatherMix(w, NAN).flags & WX_HAIL, "Wetter 77: Graupel");
        w.code = 99; { int fl = weatherMix(w, NAN).flags; check((fl & WX_THUNDER) && (fl & WX_HAIL) && (fl & WX_RAIN), "Wetter 99: Gewitter mit Hagel"); }
        w.code = 45; check(weatherMix(w, NAN).flags & WX_FOG, "Wetter 45: Nebel");
        w.code = 0; w.day = false; check(weatherMix(w, NAN).flags & WX_STARS, "Wetter 0 nachts: Sterne");
        WeatherInfo none; check(weatherMix(none, -4).flags == WX_FROST && weatherMix(none, 6).flags == 0, "ohne Netz: Frost nur aus CAN-Aussentemperatur <= 3 °C");
        Weather wx; int64_t t = 2000000; int maxN = 0; bool anyDraw = false;
        w.code = 99; w.day = true; w.rain = 9; w.wind = 30; w.windDir = 270;
        int a0 = -1;
        for (int i = 0; i < 200; i++) {
            t += 25; wx.step(t, w, 1.f, i < 100 ? 30.f : 140.f, 90, -3, true);
            Canvas c(g, 1280, 720, tex.get());
            c.begin(); c.clear(0xFF000000); anyDraw |= wx.draw(c); c.end();
            maxN = std::max(maxN, wx.active());
            if (i == 30) a0 = g.scratchAllocs.load();
        }
        check(anyDraw && maxN > 40 && maxN <= Weather::WX_MAX, "Wetter: Teilchen im festen Vorrat (max " + std::to_string(maxN) + ")");
        check(g.scratchAllocs.load() == a0, "Wetter: kein neuer Leinwand-Speicher je Bild");
        check(wx.nextMs() > 0 && wx.nextMs() <= FLOW_FRAME_MS, "Wetter: Niederschlag hoechstens 30 Bilder/s");
        t += 25; wx.step(t, w, 0.f, 50, 90, -3, true);
        { Canvas c(g, 1280, 720, tex.get()); c.begin(); c.clear(0xFF000000); check(!wx.draw(c) && wx.active() == 0, "Wetter: Dichte 0 (Schalter aus/Bewegung reduziert) -> nichts"); c.end(); }
        CarData cd0; cd0.speed = 50; cd0.rpm = 2000; cd0.outTemp = -5; cd0.fuel = 30; cd0.lastCan = cd0.lastGroup1 = cd0.lastGroup2 = cd0.lastGroup3 = elapsed() - 50;
        car().testInject(cd0, nullptr, nullptr, 0);
        for (int sw = 0; sw < 3; sw++) {
            Painter p(g, F); p.prefs.theme = 2; p.prefs.flow = FLOW_OFF;
            p.prefs.weatherFx = sw != 0; p.prefs.flowCalm = sw == 2;
            p.host.wx = w;
            int64_t nx = 0;
            { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); }
            std::this_thread::sleep_for(std::chrono::milliseconds(500));      // Tankanzeige laeuft 450 ms ein (Bestand)
            // v2.15 (CI): Uhrtakt (1 Hz, Sekundengrenze + 5 ms) ist kein Wetter-Weckruf – nie kurz vor einer Sekundengrenze messen
            while (wallMs() % 1000 > 600) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            for (int i = 0; i < 3; i++) {
                cd0.lastCan = cd0.lastGroup1 = cd0.lastGroup2 = cd0.lastGroup3 = elapsed() - 50; car().testInject(cd0, nullptr, nullptr, 0);
                Canvas c(g, 1280, 720, tex.get()); nx = p.draw(c, 1280, 720, true, 0);
            }
            check(p.wx.active() == 0 && nx > FLOW_FRAME_MS, "P3.2: keine alten Wetterpartikel oder Wetter-Weckrufe ueber der Welt");
        }
        car().reset();
    }
    {
        // Limitfarben 2.6.4: Zahl, Schild und Ringe pixelgleich mit und ohne Flow (alle Designs, Tag/Nacht, ueber/unter Limit)
        int64_t now = elapsed();
        CarData d; d.speed = 108; d.rpm = 3420; d.volt = 14.2f; d.outTemp = 8.5f; d.fuel = 38;
        d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = now - 50;
        car().testInject(d, nullptr, nullptr, 0);
        int bad = 0, differs = 0, cases = 0;
        for (int st = 0; st < 4; st++) for (int night = 0; night < 2; night++) for (int lim : {100, 120}) {
            std::vector<uint8_t> img[2];
            for (int k = 0; k < 2; k++) {
                Painter p(g, F);
                p.prefs.cockpitDay = p.prefs.cockpitNight = st; p.prefs.theme = night ? 2 : 1;
                p.prefs.flow = k ? FLOW_VIVID : FLOW_OFF; p.previewFlow = k ? 1 : 0; p.previewLimit = lim;
                p.hasPreviewDrive=true;
                d.lastGroup2=elapsed();car().testInject(d,nullptr,nullptr,0);
                p.prefs.garage = p.prefs.garageSeen = MS_ALL;
                p.setPreviewClock("06:27");
                Canvas c(g, 1280, 720, tex.get());
                p.draw(c, 1280, 720, false, 0);
                img[k] = readTarget(tex.get());
            }
            cases++;
            int dn = diffRegion(img[0], img[1], 470, 250, 1000, 480);
            if (dn) { bad++; printf("  info Design %d %s Limit %d: %d Pixel in Zahl/Schild verschieden\n", st, night ? "Nacht" : "Tag", lim, dn); }
            if (diffRegion(img[0], img[1], 0, 0, 1280, 720) > 500) differs++;
        }
        check(bad == 0, "Zahl, Schild, Warn-/Okring pixelgleich mit Flow Lebendig (" + std::to_string(cases) + " Faelle)");
        check(differs == 0, "P3.2: alter Flow-Schalter erzeugt keine kuenstliche Bewegung");
        // Leerlauf ohne Aenderung: keine Effekt-Weckrufe (naechstes Bild erst zur Uhr), Seitenwechsel kurz animiert
        for (int lv = 0; lv < 3; lv++) {
            // v2.10: CAN-Daten je Stufe frisch halten (die Startsequenz verlaengert den Durchlauf ueber die 3-s-Frist)
            d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 50;
            car().testInject(d, nullptr, nullptr, 0);
            Painter p(g, F);
            p.prefs.flow = lv; p.prefs.theme = 2;
            int64_t n1 = 0;
            // erstes Erscheinen: Tankanzeige laeuft 450 ms ein (Bestand), v2.10 Startsequenz (Eigen 700 ms), danach Ruhe
            int64_t n0; { Canvas c(g, 1280, 720, tex.get()); n0 = p.draw(c, 1280, 720, true, 0); }
            check(!p.fx.introRunning(), "P3.2: keine alte Intro-Sequenz beim Erscheinen");
            std::this_thread::sleep_for(std::chrono::milliseconds(flowIntroMs(0) + 60));
            // Uhrtakt (1 Hz, Sekundengrenze + 5 ms) nicht mit dem Effekttakt verwechseln: Messung nie kurz vor einer Sekundengrenze
            auto clockSafe = [] { while (wallMs() % 1000 > 600) std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
            clockSafe();
            for (int i = 0; i < 3; i++) { Canvas c(g, 1280, 720, tex.get()); n1 = p.draw(c, 1280, 720, true, 0); }
            // v2.13 (Chris: Animationen sollen nicht "Standard" werden): mit Live-Daten laeuft der Herzschlag weiter,
            // hoechstens 30 Bilder/s; Aus bleibt ruhig
            if (lv == 0) check(n1 > FLOW_FRAME_MS, "Aus: HOME ohne Aenderung -> naechstes Bild nach " + std::to_string(n1) + " ms");
            else check(n1 > FLOW_FRAME_MS, "P3.2: konstante Werte ohne Weltbewegung haben keinen Dauertakt");
            if (lv > 0) {   // ohne Live-Daten (CAN still, kein GPS): keine Dauer-Bewegung
                CarData st = d; st.lastCan = st.lastGroup1 = st.lastGroup2 = st.lastGroup3 = elapsed() - 60000;
                car().testInject(st, nullptr, nullptr, 0);
                int64_t ns = 0;
                clockSafe();
                for (int i = 0; i < 3; i++) { Canvas c(g, 1280, 720, tex.get()); ns = p.draw(c, 1280, 720, true, 0); }
                check(ns > FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": ohne Live-Daten keine Dauer-Bewegung (" + std::to_string(ns) + " ms)");
                d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 50;
                car().testInject(d, nullptr, nullptr, 0);
            }
            p.mode = Painter::SETTINGS;
            clockSafe();
            int64_t n2; { Canvas c(g, 1280, 720, tex.get()); n2 = p.draw(c, 1280, 720, true, 0); }
            if (lv == 0) check(n2 > FLOW_FRAME_MS, "Aus: Seitenwechsel ohne Animation");
            else check(n2 > 0 && n2 <= FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": Seitenwechsel mit hoechstens 30 Bildern/s (" + std::to_string(n2) + " ms)");
            std::this_thread::sleep_for(std::chrono::milliseconds(FLOW_PAGE_MS + 40));
            clockSafe();
            int64_t n3; { Canvas c(g, 1280, 720, tex.get()); n3 = p.draw(c, 1280, 720, true, 0); }
            check(n3 > FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": nach 180 ms wieder Ruhe (" + std::to_string(n3) + " ms)");
        }
        car().reset();
    }
    {
        // v2.15 (Designrevision 3, Abschnitt 4b): schwappender Tank in allen drei Familien – Pegel folgt dem Tank, nur im Behaelter
        // 2.21: Apex/Nitro zeigen die Tankmenge als Wert unter der Minimap – Text braucht eine Host-Schrift (DejaVu)
        Fonts TF; TF.loadSystem("/usr/share/fonts/truetype/dejavu");
        bool haveText = false;
        { Canvas q(g, 1280, 720, nullptr); TextStyle ts; ts.face = &TF.face[F_INTER_B]; ts.size = 20; haveText = q.measureText("41 L", ts) > 1; }
        if (!haveText) printf("  info Tank: keine Host-Schrift (DejaVu) – Wertzeile Apex/Nitro uebersprungen\n");
        for (int f = 0; f < 3; f++) {
            auto shot = [&](float fuel) {
                CarData d; d.speed = 108; d.rpm = 3420; d.volt = 14.2f; d.outTemp = 8.5f; d.fuel = fuel;
                d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 50;
                car().testInject(d, nullptr, nullptr, 0);
                Painter p(g, f == FAM_MAXIM ? F : TF);
                p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.tankCap = 55;
                p.prefs.garage = p.prefs.garageSeen = MS_ALL;
                p.setPreviewClock("06:27");
                Canvas c(g, 1280, 720, tex.get());
                p.draw(c, 1280, 720, false, 0);
                return readTarget(tex.get());
            };
            const auto& a=astraLayout(f);const auto& m=a.tank;
            int x0=int(m.x*1.25f)-2,y0=int(m.y*1.25f)-2,x1=int((m.x+m.w)*1.25f)+2,y1=int((m.y+m.h)*1.25f)+2;
            auto low=shot(8),high=shot(50),none=shot(-1);
            int level=diffRegion(low,high,x0,y0,x1,y1),vessel=diffRegion(none,high,x0,y0,x1,y1);
            check(level>1000&&vessel>1000,std::string(FAM_NAME[f])+": P3.2-Tankpegel unterscheidet 8/50/fehlend");
            MiniFrame mf=miniFrame(f,false);
            check(diffRegion(low,high,int(mf.l),int(mf.t),int(mf.r),int(mf.b))==0,"P3.2: Tankwert aendert keine Kartenpixel");
            check(diffRegion(low,high,0,96,560,720)==0,"P3.2: Tankwert aendert nicht die linke Bildhaelfte");
        }
        car().reset();
    }
    {
        // v2.11 (Gegencheck 13): geschlossen -> verborgen -> geoeffnet -> sichtbar: erstes Bild zeigt die Endlage (kein Restwinkel)
        // 2.21: Das Tuersymbol steht auf seiner Traegerflaeche im Cockpit (seit 2.22 im 3D-Fenster: AstraLayout doorX/doorY, Feld wie in
        // unit_cockpit221.inc). Das fruehere Feld (530,11)-(590,65) liegt seit 2.21 auf der Uhr: "nach Verbergen" und "neue
        // Sitzung" sahen das Tuersymbol dort nicht mehr und fielen, sobald zwischen Vergleichsbild und Pruefbild die Minute
        // wechselte (CI 31.12.2026, 13:07 -> 13:08: 632 Pixel der Uhr). Deshalb: Vergleich im Feld des Tuersymbols, Uhr fest,
        // und die Gegenprobe "sichtbar" belegt, dass in diesem Feld wirklich der Restwinkel der einschwingenden Tuer liegt.
        auto doorImg = [&](Painter& p, int mask, bool animate) {
            CarData d; d.speed = 0; d.rpm = 800; d.volt = 14.2f; d.outTemp = 8.5f; d.fuel = 38; d.session = 1;
            d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = d.lastDoors = d.lastDoor24 = elapsed() - 20; d.doors = mask;
            car().testInject(d, nullptr, nullptr, 0);
            Canvas c(g, 1280, 720, tex.get());
            p.draw(c, 1280, 720, animate, 0);
            return readTarget(tex.get());
        };
        auto setup = [](Painter& p) { p.prefs.flow = FLOW_VIVID; p.prefs.theme = 2; p.prefs.garage = p.prefs.garageSeen = MS_ALL;
                                      p.setPreviewClock("06:27"); };
        Painter a(g, F); setup(a);
        doorImg(a, 0, true); doorImg(a, 0, true);
        std::vector<uint8_t> live = doorImg(a, 1, true);          // ununterbrochen sichtbar: Tuer schwingt ein
        Painter b(g, F); setup(b);
        doorImg(b, 0, true); doorImg(b, 0, true);
        b.hidden();
        std::vector<uint8_t> resumed = doorImg(b, 1, true);       // nach dem Verbergen
        Painter r(g, F); setup(r);
        std::vector<uint8_t> ref = doorImg(r, 1, false);          // Endlage (keine Bewegung)
        const int tx = (int)(AstraCockpit::doorX(r.fam) * 1.25f), ty = (int)(AstraCockpit::doorY(r.fam) * 1.25f);
        auto tuer = [&](const std::vector<uint8_t>& img) { return diffRegion(img, ref, tx - 45, ty - 45, tx + 45, ty + 45); };
        int dl = diffRegion(live, ref, 530, 11, 590, 65), dw = tuer(live), dr = tuer(resumed);   // dl: Feld des Tuersymbols bis 2.20
        check(dl == 0, "P3.2: kein altes Tuersymbol ueber der abgenommenen Frontplatte");
        check(dw > 0, "13: sichtbar geoeffnete Tuer schwingt im Feld des Tuersymbols ein (" + std::to_string(dw) + " Pixel Restwinkel)");
        check(dr == 0, "13: nach Verbergen erstes Bild = Endlage (" + std::to_string(dr) + " Pixel Abweichung)");
        // Sitzungswechsel: ebenfalls Endlage
        Painter s2(g, F); setup(s2);
        doorImg(s2, 0, true); doorImg(s2, 0, true);
        CarData d; d.speed = 0; d.rpm = 800; d.volt = 14.2f; d.outTemp = 8.5f; d.fuel = 38; d.session = 2; d.doors = 1;
        d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = d.lastDoors = d.lastDoor24 = elapsed() - 20;
        car().testInject(d, nullptr, nullptr, 0);
        { Canvas c(g, 1280, 720, tex.get()); s2.draw(c, 1280, 720, true, 0); }
        int ds = tuer(readTarget(tex.get()));
        check(ds == 0, "13: neue Sitzung -> Endlage (" + std::to_string(ds) + " Pixel Abweichung)");
        car().reset();
    }
    {
        // v2.11 (Gegencheck 08): aktive Warnung -> Elektronik aus -> erste gueltige Daten; danach kein Rest der Warnung/des
        // Platzhalterzustands (Bild = frischer Painter mit denselben Daten), Farben 2.6.4 unberuehrt (Vergleich identisch)
        for (int st = 0; st < 5; st++) {
            auto frame = [&](Painter& p, float kmh, bool off) {
                CarData d; d.speed = kmh; d.rpm = kmh > 0 ? 3000 : 800; d.volt = 14.2f; d.outTemp = off ? NAN : 8.5f; d.fuel = off ? -1 : 38;
                d.kombiOff = off; d.session = 1;
                d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 20;
                car().testInject(d, nullptr, nullptr, 0);
                Canvas c(g, 1280, 720, tex.get());
                p.draw(c, 1280, 720, false, 0);
                return readTarget(tex.get());
            };
            auto setup = [&](Painter& p) { p.prefs.flow = FLOW_OFF; p.prefs.theme = 2; p.prefs.cockpitDay = p.prefs.cockpitNight = st; p.previewLimit = 100;
                                           p.prefs.garage = p.prefs.garageSeen = MS_ALL;
                p.setPreviewClock("06:27"); };
            Painter p(g, F); setup(p);
            std::vector<uint8_t> warn = frame(p, 130, false), off = frame(p, 0, true), back = frame(p, 0, false);
            Painter q(g, F); setup(q);
            std::vector<uint8_t> ref = frame(q, 0, false);
            check(diffRegion(warn, off, 0, 0, 1280, 720) > 0, "08: Design " + std::to_string(st) + " Warnung -> Elektronik aus sichtbar verschieden");
            int dd = diffRegion(back, ref, 0, 90, 1280, 720);     // ohne Kopfzeile (Uhr)
            check(dd == 0, "08: Design " + std::to_string(st) + " erste gueltige Daten nach Elektronik aus = frischer Zustand (" + std::to_string(dd) + " Pixel)");
        }
        car().reset();
    }
    {   // v2.11 (Gegencheck 10): Meine Designs – Loeschen an Zeile + Listenrevision gebunden, beim Loslassen verbraucht
        std::vector<std::pair<int, std::string>> cmds;
        auto mk = [](const char* n, int day, int night, int acc, uint32_t cust) {
            MyDesign d; d.name = n; d.day = day; d.night = night; d.accent = acc; d.surface = 0; d.custom = cust;
            d.family = day % 3; d.colorOn = acc == ACC_CUSTOM; d.color = cust; return d; };   // v2.15: Familie + eigener Akzent
        auto setList = [](Painter& p, const std::vector<MyDesign>& l) {
            p.host.myDesigns = l; p.host.myDesignsRev.clear();
            for (size_t i = 0; i < l.size(); i++) { if (i) p.host.myDesignsRev += '\n'; p.host.myDesignsRev += l[i].name + "|" + std::to_string(l[i].day); }
        };
        Painter p(g, F);
        p.interactive = true;                                           // wie im Render-Thread: Touchflaechen sammeln
        p.sink = [&cmds](int cmd, int arg, const std::string& s) { if (cmd == CMD_DESIGN) cmds.push_back({arg, s}); };
        p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.garage = p.prefs.garageSeen = MS_ALL;
        p.mode = Painter::MYDESIGNS;
        setList(p, {mk("A", 1, 2, 0, 0), mk("B", 3, 4, 0, 0)});
        std::string revAB = p.host.myDesignsRev;
        auto frame = [&]() { Canvas c(g, 1280, 720, tex.get()); return p.draw(c, 1280, 720, true, 0); };
        auto tap = [&](float x, float y) { p.down(x, y); p.release(p.pressed >= 0 && p.hitIndex(x, y) == p.pressed); };
        const float DX = 1154, DY0 = 190;                               // v2.15: Loeschen-Schaltflaeche Zeile 0 (1104..1204, 156 + 76 i)
        frame();
        tap(DX, DY0);                                                   // 1. Tipp: scharf
        check(cmds.empty() && p.delArm == 0, "Meine Designs: erster Tipp schaltet nur scharf");
        int64_t nx = frame();
        check(nx > 0 && nx <= Painter::DEL_ARM_MS + 1, "Meine Designs: Bild zum Ablauf der 4-s-Frist geplant (" + std::to_string(nx) + " ms)");
        tap(DX, DY0); tap(DX, DY0);                                     // zweimal schnell bestaetigen, kein Bild dazwischen
        check(cmds.size() == 1 && cmds[0].first == DESIGN_DELETE * 1000 && cmds[0].second == revAB,
              "Meine Designs: zwei Bestaetigungen ohne Zwischenbild -> genau ein Loeschbefehl (" + std::to_string(cmds.size()) + ")");
        // Java hat A entfernt -> neue Liste; der zweite Tipp hatte nur neu scharf geschaltet, mit alter Revision
        setList(p, {mk("B", 3, 4, 0, 0)});
        frame();
        check(p.delArm == -1, "Meine Designs: Bestaetigung verfaellt mit geaenderter Liste");
        tap(DX, DY0);
        check(cmds.size() == 1 && p.delArm == 0, "Meine Designs: B nach neuem Tipp nur scharf, nicht geloescht");
        p.delArmT -= Painter::DEL_ARM_MS + 100;                         // Ablauf nach 4 s
        tap(DX, DY0);
        check(cmds.size() == 1 && p.delArm == 0, "Meine Designs: nach Ablauf kein Loeschen, nur erneut scharf");
        p.delArmT -= Painter::DEL_ARM_MS + 100; frame();
        check(p.delArm == -1, "Meine Designs: Ablauf beendet die sichtbare Bestaetigung");
        // zwischenzeitlich sortiert: Treffer des alten Bildes tragen die alte Revision -> kein Befehl
        setList(p, {mk("A", 1, 2, 0, 0), mk("B", 3, 4, 0, 0)}); frame();
        tap(DX, DY0);
        setList(p, {mk("B", 3, 4, 0, 0), mk("A", 1, 2, 0, 0)});        // ohne Zwischenbild umsortiert
        tap(DX, DY0);
        check(cmds.size() == 1, "Meine Designs: nach Sortieren ohne Zwischenbild kein Loeschbefehl");
        // Eigen-Farben je gespeichertem Design (nicht aus den aktuellen Einstellungen)
        p.prefs.accent = ACC_CUSTOM; p.prefs.accentCustom = 0xFF2040FF;    // aktuelle Einstellung: Blau
        p.prefs.famOn[0] = true; p.prefs.famColor[0] = 0xFF2040FF;
        setList(p, {mk("Rot", 0, 0, ACC_CUSTOM, 0xFFFF2020), mk("Gruen", 0, 0, ACC_CUSTOM, 0xFF20C040)});
        p.delArm = -1;
        frame();
        std::vector<uint8_t> img = readTarget(tex.get());
        auto px = [&](int x, int y) { const uint8_t* q = &img[((size_t)(719 - y) * 1280 + x) * 4]; return std::array<int, 3>{q[0], q[1], q[2]}; };
        auto r0 = px(100, 199), r1 = px(100, 275);                     // Akzentbalken der Tag-Farbfelder, Zeile 0 und 1
        check(r0 != r1, "Meine Designs: gespeichertes Rot und Gruen ergeben verschiedene Farbfelder");
        check(r0[0] > r0[1] + 60 && r1[1] > r1[0] + 60, "Meine Designs: Farbfeld rot bzw. gruen (" + std::to_string(r0[0]) + "/" + std::to_string(r0[1]) +
              ", " + std::to_string(r1[0]) + "/" + std::to_string(r1[1]) + ")");
    }
    {   // v2.16: Fahrt loeschen – zwei Schritte an die Fahrt-ID gebunden, laufende Fahrt ohne Knopf; Sprit ohne Profil-Eingabe
        std::vector<std::pair<int, std::string>> cmds;
        for (int fam = 0; fam < 3; fam++) {
            cmds.clear();
            Painter p(g, F);
            p.interactive = true;
            p.sink = [&cmds](int cmd, int arg, const std::string& s) { cmds.push_back({cmd, s}); };
            p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.family = fam; p.prefs.garage = p.prefs.garageSeen = MS_ALL;
            const std::string id = "20261228-161200-ab12";
            p.openTrip(id);
            auto feed = [&](const char* st) {
                p.host.tripDetail = {"D\t" + std::to_string(p.tripReq) + "\t" + id + "\tok", "H\t28.12.2026 / 16:12 \xE2\x80\x93 16:13",
                                     std::string("S\t") + st + "\t0\t", "FB\t\xE2\x80\x94\tPreis fehlt", "FM\tMotordaten \xC2\xB7 Tankabgleich sammelt",
                                     "F\tVerbrauch\tca. 0,21 L\t0"};
                p.host.tripDetailRev++;
            };
            feed("GPS-Spur");
            auto frame = [&]() { Canvas c(g, 1280, 720, tex.get()); return p.draw(c, 1280, 720, true, 0); };
            auto tap = [&](float x, float y) { p.down(x, y); p.release(p.pressed >= 0 && p.hitIndex(x, y) == p.pressed); };
            auto deletes = [&]() { int n = 0; for (auto& c : cmds) if (c.first == CMD_TRIP_DELETE) n++; return n; };
            const int form = kartenStil(fam); const float DX = form == FAM_APEX ? 1000.f : form == FAM_MAXIM ? 800.f : 1010.f, DY = 42;   // 2.22.3: die Form des gewaehlten Designs
            frame(); cmds.clear();
            std::string nm = FAM_NAME[fam];
            tap(DX, DY);
            check(deletes() == 0 && p.tripDelId == id && p.mode == Painter::TRIP, "Fahrt loeschen (" + nm + "): erster Tipp schaltet nur scharf");
            int64_t nx = frame();
            check(nx > 0 && nx <= Painter::DEL_ARM_MS + 1, "Fahrt loeschen (" + nm + "): Ablauf der 4-s-Frist geplant (" + std::to_string(nx) + " ms)");
            tap(DX, DY); tap(DX, DY);                                       // zweimal schnell, kein Bild dazwischen
            check(deletes() == 1 && cmds[0].second == id && p.mode == Painter::TRIPS,
                  "Fahrt loeschen (" + nm + "): zweiter Tipp -> genau ein Loeschbefehl mit ID, zurueck zur Liste (" + std::to_string(deletes()) + ")");
            bool relist = false; for (auto& c : cmds) if (c.first == CMD_TRIP_LIST) relist = true;
            check(relist, "Fahrt loeschen (" + nm + "): Liste neu angefordert");
            // Ablauf: nach 4 s verfaellt die Bestaetigung
            cmds.clear(); p.openTrip(id); feed("GPS-Spur"); frame();
            tap(DX, DY);
            p.tripDelT -= Painter::DEL_ARM_MS + 100;
            tap(DX, DY);
            check(deletes() == 0 && p.tripDelId == id, "Fahrt loeschen (" + nm + "): nach Ablauf nur erneut scharf");
            // laufende Fahrt: kein Knopf, kein Befehl
            cmds.clear(); p.openTrip(id); feed("L\xC3\xA4uft"); frame();
            tap(DX, DY); frame(); tap(DX, DY);
            check(deletes() == 0 && p.mode == Painter::TRIP && p.tripDelId.empty(), "Fahrt loeschen (" + nm + "): laufende Fahrt ohne Loeschen");
            // Sprit-Reiter: keine Profil-Eingabe mehr (kein CMD_PREFS), Verbrauchsquelle oeffnet die Details
            cmds.clear(); p.openTrip(id); feed("GPS-Spur"); p.tripTab = 4; frame();
            // v2.19 (9.2/9.4): Maxim-Text ab x 40 Displaypixel, Verbrauchsquelle oberhalb des Quellenfusses
            float lx = fam == FAM_MAXIM ? 50.f : 60.f, qx = lx + (fam == FAM_NITRO ? 60.f : 0.f) + 100, qy = (fam == FAM_NITRO ? 408.5f : fam == FAM_MAXIM ? 430.f : 400.f) + 20;
            for (float bx : {qx + 250 - 100 + 32, qx + 250 - 100 + 108}) { tap(bx, qy - 2); frame(); p.tripSheet = 0; }
            bool prefs = false; for (auto& c : cmds) if (c.first == CMD_PREFS) prefs = true;
            check(!prefs, "Sprit (" + nm + "): kein Verbrauchsprofil mehr einstellbar");
            tap(qx, qy);
            check(p.tripSheet == 1, "Sprit (" + nm + "): Verbrauchsquelle oeffnet die Details");
        }
    }
    {   // v2.18 Was ist neu: Einstieg aus den Einstellungen, Zeilen aus Java (setLines 8), Scrollen begrenzt, Zurueck -> Einstellungen
        std::vector<std::string> l = {"# 9.1.0 | 91", "@ 9.1.0 | 91 | 2026-12-29 | Neu", "- Erster Punkt mit ausreichend Text, damit er in der Karte umbricht und zwei Zeilen braucht, "
                                      "noch etwas mehr Text fuer den Umbruch.", "- Zweiter Punkt."};
        for (int i = 0; i < 30; i++) { l.push_back("@ 8." + std::to_string(30 - i) + " | " + std::to_string(90 - i) + " | 2026-12-01 | Alt"); l.push_back("- Ein alter Punkt."); }
        std::string inst, code;
        auto cards = Painter::verParse(l, inst, code);
        check(inst == "9.1.0" && code == "91" && cards.size() == 31 && cards[0].date == "29.12.2026" && cards[0].raw.size() == 2 && cards[0].title == "Neu",
              "Was ist neu: Zeilen gelesen (installiert, Datum TT.MM.JJJJ, Punkte)");
        for (int fam = 0; fam < 3; fam++) for (int th = 1; th <= 2; th++) {
            std::string nm = std::string(FAM_NAME[fam]) + (th == 2 ? " dunkel" : " hell");
            Painter p(g, F);
            p.interactive = true;
            p.prefs.theme = th; p.prefs.flow = FLOW_OFF; p.prefs.family = fam; p.prefs.garage = p.prefs.garageSeen = MS_ALL;
            p.host.version = "v9.1.0"; p.host.changelog = l; p.host.changelogRev++;
            p.mode = Painter::SETTINGS;
            auto frame = [&]() { Canvas c(g, 1280, 720, tex.get()); return p.draw(c, 1280, 720, true, 0); };
            auto tap = [&](float x, float y) { p.down(x, y); p.release(p.pressed >= 0 && p.hitIndex(x, y) == p.pressed); };
            frame();
            tap(1000, 48);
            check(p.mode == Painter::VERSIONS && p.verScroll == 0, "Was ist neu (" + nm + "): Kopfzeile der Einstellungen oeffnet die Seite");
            while (wallMs() % 1000 > 600) std::this_thread::sleep_for(std::chrono::milliseconds(5));   // nicht kurz vor dem Uhrtakt messen
            frame();
            int64_t n = frame();
            check(p.verCards.size() == 31 && p.verCards[0].items.size() == 2 && !p.verCards[0].items[0].empty() && p.verCards[0].h > 100,
                  "Was ist neu (" + nm + "): Karten aufgebaut (Umbruch mit echter Schrift: render_host)");
            check(n > FLOW_FRAME_MS, "Was ist neu (" + nm + "): ruhige Seite ohne Dauerbilder (" + std::to_string(n) + " ms)");
            check(p.verContentH > 604, "Was ist neu (" + nm + "): Liste laenger als die Ansicht (" + std::to_string((int)p.verContentH) + ")");
            p.down(800, 600); p.drag(800, 300); p.release(false); frame();
            check(p.verScroll > 250 && p.verScroll < 350, "Was ist neu (" + nm + "): Wischen blaettert (" + std::to_string((int)p.verScroll) + ")");
            p.down(800, 200); p.drag(800, -5000); p.release(false); frame();
            check(std::fabs(p.verScroll - (p.verContentH - 604)) < 0.5f, "Was ist neu (" + nm + "): Ende begrenzt");
            p.down(800, 200); p.drag(800, 9000); p.release(false); frame();
            check(p.verScroll == 0, "Was ist neu (" + nm + "): Anfang begrenzt");
            tap(60, 48);
            check(p.mode == Painter::SETTINGS, "Was ist neu (" + nm + "): Zurueck fuehrt in die Einstellungen");
            frame(); tap(1000, 48); frame();
            check(p.back() && p.mode == Painter::SETTINGS, "Was ist neu (" + nm + "): Zurueck-Taste fuehrt in die Einstellungen");
        }
    }
    {   // v2.11 (Gegencheck 12): gehaltene Taste in der Garage bei Flow "Aus" fordert keinen fruehesten Folgetakt an
        CarData d; d.speed = 0; d.lastCan = d.lastGroup2 = elapsed() - 50;
        car().testInject(d, nullptr, nullptr, 0);
        Painter p(g, F);
        p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.garage = p.prefs.garageSeen = MS_ALL;
        p.mode = Painter::GARAGE; p.interactive = true;
        for (int i = 0; i < 2; i++) { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); }
        p.down(60, 44);                                                 // Zurueck-Schaltflaeche gehalten
        bool held = p.pressed >= 0; int zero = 0;
        for (int i = 0; i < 6; i++) { Canvas c(g, 1280, 720, tex.get()); if (p.draw(c, 1280, 720, true, 0) == 0) zero++; }
        check(held && zero == 0, "Garage: gehaltener Finger ohne Effekt -> kein Dauerzeichnen (" + std::to_string(zero) + "x next=0)");
        p.release(false);
        car().reset();
    }
    {   // v2.11 (Gegencheck 12): Thermik unbekannt -> konservativ; identische MCU-Wiederholungen wecken nicht
        FlowCaps u = flowCaps(FLOW_VIVID, false, THERMAL_UNKNOWN, FLOW_VIVID);
        check(u.level == FLOW_SUBTLE && !u.particles && u.fade, "Thermik unbekannt: hoechstens Dezent, ohne Partikel");
        check(flowCaps(FLOW_SUBTLE, false, THERMAL_UNKNOWN, FLOW_VIVID).level == FLOW_SUBTLE && !flowCaps(FLOW_OFF, false, THERMAL_UNKNOWN, FLOW_VIVID).any(),
              "Thermik unbekannt: Dezent bleibt, Aus bleibt aus");
        check(flowCaps(FLOW_VIVID, false, 0, FLOW_VIVID).particles, "Thermik 0 (NONE): unveraendert Lebendig");
        FrameDedup dd;
        const uint8_t volt[] = {0x29, 0x8c}, volt2[] = {0x29, 0x8d};
        const uint8_t dim[] = {0x41, 0x2e, 0x14, 0x01, 0x80, 0x6a}, sw[] = {0x41, 0x2e, 0x20, 0x01, 0x80, 0x5e};
        check(!dd.repeat(volt, 2, 1000) && dd.repeat(volt, 2, 1100) && dd.repeat(volt, 2, 1900), "Dedup: identische Wiederholung erkannt");
        check(!dd.repeat(volt2, 2, 2000) && !dd.repeat(volt, 2, 2100), "Dedup: geaenderter Wert weckt");
        check(!dd.repeat(volt, 2, 3200), "Dedup: nach Pause > 1 s weckt auch ein identischer Frame (veraltet -> frisch)");
        check(!dd.repeat(dim, 6, 4000) && !dd.repeat(sw, 6, 4010) && dd.repeat(dim, 6, 4020) && dd.repeat(sw, 6, 4030), "Dedup: getrennt je CAN-Typ");
        check(!dd.repeat(volt, 2, 3000), "Dedup: Uhr rueckwaerts -> kein Wiederholungsschluss");
    }
    {
        // v2.10 Signaturen: jedes Design zeichnet eigene Startsequenz, Spitzenmarke, Impuls, Funken, Tipp und Uebergang;
        // Sequenz endet nach flowIntroMs (<= 1,2 s), kein Speicher je Bild, Zahl/Schild-Zone unberuehrt
        int distinct = 0; std::vector<std::vector<uint8_t>> shots;
        for (int st = 0; st < FLOW_SIG_COUNT; st++) {
            check(flowIntroMs(st) > 0 && flowIntroMs(st) <= 1200, std::string("Signatur ") + FLOW_SIG_NAME[st] + ": Dauer <= 1,2 s");
            Flow f; f.caps = flowCaps(FLOW_VIVID, false, 0, FLOW_VIVID); f.style = st; f.night = true;
            Rail rail(st == 0 ? ST_CLUBSPORT : st);
            FlowRail r; if (st != 0) r.rail = &rail;
            int64_t t = 500000; f.begin(t); f.intro();
            int a0 = -1; bool zone = true, ended = false; int frames = 0;
            for (int i = 0; i < 60; i++) {
                t += 33; f.begin(t);
                f.live(0.55f, 2.5f, 60.f + i, 160, true);
                f.press(100, 600, 300, 680, 150, 640, t - 40);
                Canvas c(g, 1280, 720, tex.get());
                c.begin(); c.clear(0xFF000000);
                bool any = f.drawBand(c, r); f.drawTip(c, r); any |= f.drawSweep(c, r); any |= f.drawImpulse(c, 640, 497, 70);
                any |= f.drawRipple(c);
                c.end();
                if (i == 9) { shots.push_back(readTarget(tex.get())); }
                if (i == 12) a0 = g.scratchAllocs.load();
                if (!f.introRunning() && !ended) { ended = true; frames = i; }
                std::vector<uint8_t> img = readTarget(tex.get());
                for (int y = 250; y < 480 && zone; y += 3) for (int x = 470; x < 1000; x += 3) {
                    const uint8_t* q = &img[((size_t)(719 - y) * 1280 + x) * 4];
                    if (q[0] | q[1] | q[2]) { zone = false; break; }
                }
            }
            check(ended && frames * 33 <= flowIntroMs(st) + 66, std::string("Signatur ") + FLOW_SIG_NAME[st] + ": Startsequenz endet (" + std::to_string(frames * 33) + " ms)");
            check(zone, std::string("Signatur ") + FLOW_SIG_NAME[st] + ": nichts in der Zone von Zahl und Schild");
            check(a0 < 0 || g.scratchAllocs.load() == a0, std::string("Signatur ") + FLOW_SIG_NAME[st] + ": kein Speicher je Bild");
        }
        for (size_t i = 0; i < shots.size(); i++) {
            bool uniq = true;
            for (size_t j = 0; j < shots.size(); j++) if (i != j && diffRegion(shots[i], shots[j], 0, 0, 1280, 720) < 2000) uniq = false;
            distinct += uniq;
        }
        check(distinct == FLOW_SIG_COUNT, "Signaturen unverwechselbar: " + std::to_string(distinct) + "/5 Bilder deutlich verschieden");
        // Seitenwechsel je Design: Ueberblendung laeuft 180 ms, danach Ruhe
        for (int st = 0; st < FLOW_SIG_COUNT; st++) {
            Flow f; f.caps = flowCaps(FLOW_SUBTLE, false, 0, FLOW_VIVID); f.style = st;
            int64_t t = 900000; f.begin(t); f.pageChanged(1, false);
            bool run = false, done = false;
            for (int i = 0; i < 10; i++) {
                t += 25; f.begin(t);
                Canvas c(g, 1280, 720, tex.get());
                c.begin(); c.clear(0xFF000000);
                bool r1 = f.drawPageFade(c, 0xFF101010);
                c.end();
                if (i == 0) run = r1;
                if (i >= 8) done = !r1;
            }
            check(run && done, std::string("Signatur ") + FLOW_SIG_NAME[st] + ": Seitenwechsel 180 ms");
        }
    }
}


// v2.11 (Gegencheck 05/08/13): CAN-Auswertung mit kontrollierter Empfangszeit (synthetische Telegramme, keine Fahrdaten)
static int carFrame(int64_t now, int type, std::vector<int> data) {
    std::vector<uint8_t> f = {0x41, 0x2e, (uint8_t)type, (uint8_t)data.size()};
    int s = type + (int)data.size();
    for (int x : data) { f.push_back((uint8_t)x); s += x & 0xff; }
    f.push_back((uint8_t)((s & 0xff) ^ 0xff));
    return car().onMcu(f.data(), (int)f.size(), now);
}
static int g2At(int64_t now, float kmh, int rawTemp = 85) {
    int sp = (int)std::lround(kmh * 100), rpm = kmh > 0 ? 2000 : 800, v = 1410;
    return carFrame(now, 0x41, {2, rpm >> 8, rpm & 0xff, sp >> 8, sp & 0xff, v >> 8, v & 0xff, (rawTemp >> 8) & 0xff, rawTemp & 0xff, 0x01, 0xe2, 0x40, 38});
}
#include "unit_drive.inc"
#include "unit_mini.inc"
#include "unit_cockpit221.inc"
#include "unit_cockpit222.inc"
#include "unit_formen.inc"
#include "unit_takt.inc"
#include "unit_karte2221.inc"
#include "unit_fahrt2221.inc"

static void carTests() {
    // ---- 05: Zusatzbytes 41/01 nur aus vollstaendigen Paketen
    car().reset();
    int64_t t = 1000000;
    g2At(t, 0);
    carFrame(t, 0x41, {1, 0x00, 0xC0, 0x00, 0x00, 0x00});
    CarData d = car().snapshot();
    check(d.body1Ok && d.body1Byte(2, t) == 0xC0, "05: 41/01 mit 6 Bytes -> Byte 2 = 0xC0");
    bool allUnknown = true;
    for (int i = 1; i <= 8; i++) {
        t += 3000; g2At(t, 0);
        carFrame(t, 0x41, {1, 0x00});
        d = car().snapshot();
        allUnknown &= !d.body1Ok && d.body1Byte(2, t) == -1 && d.g1(t);
    }
    check(allUnknown, "05: acht kurze Pakete in 24 s -> Gruppe frisch, Zusatzbytes unbekannt (nicht 192)");
    carFrame(t, 0x41, {1, 0x00, 0x80, 0x00, 0x00, 0x00});
    t += 12000; g2At(t, 0);              // > 10 s ohne 41/02: neue Sitzung
    d = car().snapshot();
    check(!d.body1Ok && d.body1Byte(2, t) == -1, "05: Sitzungswechsel setzt Zusatzbytes auf unbekannt");
    check(passengerWarn(1, 1) && !passengerWarn(1, -1) && !passengerWarn(1, 0) && !passengerWarn(0, 1) && !passengerWarn(-1, 1),
          "05: Beifahrerwarnung nur bei Gurt offen und Sitz nachweislich besetzt");
    // ---- 08: Stillstand aus Empfangszeiten echter Nullwerte
    car().reset();
    StandstillGate st;
    auto gate = [&](int64_t now) { CarData x = car().snapshot(); return st.update(x.standSince, x.lastGroup2, x.kombiOff, x.session, now, STAND_GAP_MS); };
    t = 2000000;
    bool early = false;
    for (int i = 0; i <= 29; i++) { t += 100; g2At(t, 0); early |= gate(t); }
    check(!early, "08: < 3 s echte Nullwerte -> gesperrt");
    t += 100; g2At(t, 0); t += 100; g2At(t, 0);
    check(gate(t), "08: 3 s lueckenlos 0 km/h (Empfangszeit) -> frei");
    check(!gate(t + 1600), "08: Probe bleibt aus (> 1,5 s) -> gesperrt");
    // Elektronik aus: Platzhalterfolge im 100-ms-Takt gibt nie frei (Gegencheck: vorher nach gut 3 s garage=1)
    bool phFree = false;
    for (int i = 0; i < 60; i++) { t += 100; g2At(t, 0, -500); phFree |= gate(t); }
    d = car().snapshot();
    check(!phFree && d.kombiOff && d.standSince == 0, "08: Elektronik aus (Platzhalter, 6 s) -> nie frei");
    t += 100; g2At(t, 0);
    check(!gate(t), "08: erste gueltige Nullprobe nach Elektronik aus -> noch gesperrt");
    for (int i = 0; i < 31; i++) { t += 100; g2At(t, 0); }
    check(gate(t), "08: danach 3 s gueltige Nullwerte -> frei");
    t += 100; g2At(t, 3.0f);
    check(!gate(t), "08: Bewegung setzt zurueck");
    t += 100; g2At(t, 0);
    check(!gate(t) && !gate(t + 1000), "08: nach Bewegung neue volle Wartezeit");
    // Luecke in der Probenfolge (2 s) startet neu, auch wenn davor und danach 0 km/h
    for (int i = 0; i < 20; i++) { t += 100; g2At(t, 0); }
    t += 2000; g2At(t, 0);
    check(!gate(t) && car().snapshot().standSince == t, "08: Luecke 2 s -> Folge beginnt neu");
    // Neue Sitzung nach > 3 s Pause: der erste Nullwert reicht nicht (Gegencheck: vorher sofort frei)
    for (int i = 0; i < 40; i++) { t += 100; g2At(t, 0); }
    check(gate(t), "08: Vorbedingung frei");
    st.reset();                                        // Cockpit verborgen
    t += 12000; g2At(t, 0);
    check(!gate(t), "08: verborgen + neue Sitzung -> erster Nullwert gibt nicht frei");
    // unplausibler Sprung (verworfen) unterbricht ebenfalls
    for (int i = 0; i < 40; i++) { t += 100; g2At(t, 0); }
    t += 100; g2At(t, 150.f);
    check(!gate(t) && car().snapshot().standSince == 0, "08: verworfener Ausreisser -> kein Stand");
    // ---- 13: Tuer-Gueltigkeit je Gruppe (Seitentueren/Klappe aus 41/01, Haube nur aus 0x24)
    car().reset();
    t = 3000000;
    carFrame(t, 0x24, {0x00, 0x20});                   // Haube offen
    t += 19000;
    carFrame(t, 0x41, {1, 0x01});                      // Fahrertuer offen, 19 s spaeter
    d = car().snapshot();
    DoorSignal ds = DoorSignal::read(d.doors, d.lastDoors, d.lastDoor24, t);
    check(ds.known == 31u && ds.open == 1u && ds.unresolved == 32u, "13: Haube 19 s alt -> unklar, Seitentueren frisch");
    car().reset();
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
        // 2.22.8: Der gestellte Rueckruf kommt nie (2-s-Etappe ab now): vor der Frist bleibt er stehen, danach wird ein neuer gestellt
        s.want(now); s.arm(now, true); n = posts.size(); const uint32_t alt = posts.back().second;
        s.want(now + 1); s.arm(now + 400 * MS, true); check(posts.size() == n, "verspaeteter Rueckruf: noch nicht verloren");
        s.arm(now + 600 * MS, true); check(posts.size() == n + 1 && !s.onCallback(alt) && s.onCallback(posts.back().second), "verlorener Rueckruf wird neu gestellt, der alte gilt nicht mehr");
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
    carTests();
    driveTests();
    flowTests();
    mapTests();
    mapServiceTests(tmp);
    tripLiveTests();
    tripLivePainterTests();
    streckeTests(tmp);
    driveRenderTests();
    driveGeometryTests();
    miniCamTests();
    miniPainterTests(tmp);
    lageTests();
    ortungTests();
    cockpit221Tests();
    ohneGpsTests();
    formenTests();
    taktTests();
    cockpit222Tests(tmp);
    karte2221Tests(tmp);
    fahrt2221Tests(tmp);
    gfxFastPathTests();
    printf("%s: %d Pruefungen, %d Fehler\n", fails ? "FEHLER" : "OK", checks, fails);
    return fails ? 1 : 0;
}
