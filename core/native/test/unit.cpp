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
#include "../src/flow.h"
#include "../src/progress.h"
#include "../src/live.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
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
        check(std::string(STYLE_NAMES[ST_MAXIM]) == "Maxim" && Painter::THUMB_PASSES >= 9, "v2.9: Name und Offscreen-Budget fuer 8 Miniaturen");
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
        StandstillGate st;
        check(!st.update(true, 0, 1000) && !st.update(true, 0, 3999), "Stillstand: < 3 s gesperrt");
        check(st.update(true, 0, 4000), "Stillstand: CAN 0 km/h seit 3 s frei");
        check(!st.update(true, 3, 4100) && !st.update(true, 0, 6000), "Bewegung setzt zurueck");
        check(!st.update(false, 0, 9000) && !st.update(false, 0, 20000), "ohne frische CAN-Daten nie frei");
        check(!st.update(true, NAN, 30000) && !st.update(true, -1, 40000), "ungueltige Geschwindigkeit nie frei");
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
                p.prefs.garage = p.prefs.garageSeen = MS_ALL;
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
        check(differs == cases, "Flow sichtbar (Spur, Impuls, Lichtkante, Funken) in " + std::to_string(differs) + "/" + std::to_string(cases) + " Faellen");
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
            if (lv > 0) check(n0 <= FLOW_FRAME_MS && p.fx.introRunning(), "Stufe " + std::to_string(lv) + ": Startsequenz beim Erscheinen");
            else check(!p.fx.introRunning(), "Aus: keine Startsequenz");
            std::this_thread::sleep_for(std::chrono::milliseconds(flowIntroMs(0) + 60));
            for (int i = 0; i < 3; i++) { Canvas c(g, 1280, 720, tex.get()); n1 = p.draw(c, 1280, 720, true, 0); }
            check(n1 > FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": HOME ohne Aenderung -> naechstes Bild nach " + std::to_string(n1) + " ms");
            p.mode = Painter::SETTINGS;
            int64_t n2; { Canvas c(g, 1280, 720, tex.get()); n2 = p.draw(c, 1280, 720, true, 0); }
            if (lv == 0) check(n2 > FLOW_FRAME_MS, "Aus: Seitenwechsel ohne Animation");
            else check(n2 > 0 && n2 <= FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": Seitenwechsel mit hoechstens 30 Bildern/s (" + std::to_string(n2) + " ms)");
            std::this_thread::sleep_for(std::chrono::milliseconds(FLOW_PAGE_MS + 40));
            int64_t n3; { Canvas c(g, 1280, 720, tex.get()); n3 = p.draw(c, 1280, 720, true, 0); }
            check(n3 > FLOW_FRAME_MS, "Stufe " + std::to_string(lv) + ": nach 180 ms wieder Ruhe (" + std::to_string(n3) + " ms)");
        }
        car().reset();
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
    flowTests();
    printf("%s: %d Pruefungen, %d Fehler\n", fails ? "FEHLER" : "OK", checks, fails);
    return fails ? 1 : 0;
}
