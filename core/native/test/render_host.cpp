// Host-Rendertest: zeichnet den nativen Startbildschirm offscreen (Mesa, EGL surfaceless) in PPM-Dateien.
// Aufruf: render_host <fontdir> <outdir>   (fontdir: f0..f10.ttf eingebettete Schriften + Roboto-*.ttf)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "../src/car.h"
#include "../src/gfx.h"
#include "../src/k706.h"
#include "../src/limit.h"
#include "../src/live.h"
#include "../src/painter.h"
#include "../src/progress.h"
#include "../src/torque.h"

using namespace k706;

static std::vector<uint8_t> readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static bool writePpm(const std::string& path, const Texture* t) {
    std::vector<uint8_t> px((size_t)t->w * t->h * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", t->w, t->h);
    for (int y = t->h - 1; y >= 0; y--)
        for (int x = 0; x < t->w; x++) { const uint8_t* p = &px[((size_t)y * t->w + x) * 4]; fwrite(p, 1, 3, f); }
    fclose(f);
    return true;
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "render_host <fontdir> <outdir>\n"); return 2; }
    std::string fd = argv[1], out = argv[2];
    EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, nullptr, nullptr)) { fprintf(stderr, "EGL init\n"); return 1; }
    eglBindAPI(EGL_OPENGL_ES_API);
    EGLint ca[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(dpy, ca, &cfg, 1, &n) || n < 1) { EGLint none[] = {EGL_NONE}; eglChooseConfig(dpy, none, &cfg, 1, &n); }
    EGLint cx[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, n ? cfg : nullptr, EGL_NO_CONTEXT, cx);
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { fprintf(stderr, "EGL ctx\n"); return 1; }
    printf("GL %s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));

    Gfx g;
    if (!g.init()) { fprintf(stderr, "Gfx init\n"); return 1; }
    Fonts F;
    F.loadSystem(fd.c_str());
    for (int i = 0; i < F_COUNT; i++) F.setEmbedded(i, readFile(fd + "/f" + std::to_string(i) + ".ttf"));

    // Referenzszene: 108 km/h, 3.420 U/min, 8,5 °C, 38 L, 14,2 V, Verlauf 30 s
    int64_t now = elapsed();
    CarData d;
    d.speed = 108; d.rpm = 3420; d.volt = 14.2f; d.outTemp = 8.5f; d.fuel = 38;
    d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = now - 50;
    d.fixTime = now - 300; d.gpsSpeed = 107; d.gpsAcc = 4; d.gpsBearing = 96; d.gpsBearingAcc = 5; d.doors = 0; d.lastDoors = now - 50;
    std::vector<int64_t> ht; std::vector<float> hv;
    for (int i = 0; i < 300; i++) { ht.push_back(now - 30000 + i * 100); hv.push_back(2200 + 1400 * std::sin(i / 23.f) + 300 * std::sin(i / 5.f)); }
    car().testInject(d, ht.data(), hv.data(), (int)ht.size());
    // Drehmoment (berechnet aus CAN-Verlauf): leichte Beschleunigung 100 -> 108 km/h
    for (int i = 0; i < 40; i++) { int64_t tt = now - 4000 + i * 100; torque().onCan(tt, 3200 + 5.5f * i, 100 + 0.2f * i, 8.5f, 38, tt); }
    printf("Drehmoment: %s %.0f Nm (%s)\n", torque().valid(now) ? "gueltig" : "ungueltig", torque().out().nm, torque().out().why.c_str());

    Painter p(g, F);
    p.host.version = "v2.6.0"; p.host.wifi = true; p.host.vpn = true;
    p.host.target[0] = "org.chromium.chrome"; p.host.targetLabel[0] = "Chrome";
    p.host.setTorque = "142 Nm · 38 kW"; p.host.setModel = "1390 kg · cw 0,32 · A 2,22 m²"; p.host.setStand = "2026-12-01 · DE";
    for (int i = 0; i < 18; i++) p.host.diag.push_back("Diagnosezeile " + std::to_string(i) + ": CAN live · Alter 40 ms · 10,00 Hz");
    TexRef target = g.makeTarget(1280, 720, std::min(4, g.maxSamples));
    struct Scene { const char* name; int style; bool night; int mode; int limit; int pf = 0, flow = 1, car = 0; };
    Scene sc[] = {
        {"eigen-nacht", 0, true, Painter::HOME, 0}, {"eigen-tag", 0, false, Painter::HOME, 0}, {"eigen-nacht-limit", 0, true, Painter::HOME, 100},
        {"amethyst-nacht", 1, true, Painter::HOME, 0}, {"amethyst-tag", 1, false, Painter::HOME, 0},
        {"clubsport-nacht", 2, true, Painter::HOME, 0}, {"clubsport-tag", 2, false, Painter::HOME, 100},
        {"porzellan-tag", 3, false, Painter::HOME, 0}, {"porzellan-nacht", 3, true, Painter::HOME, 100},
        {"einstellungen", 0, true, Painter::SETTINGS, 0}, {"theme", 0, true, Painter::THEME, 0}, {"designs", 0, true, Painter::DESIGNS, 0},
        {"diagnose", 0, false, Painter::DIAG, 0}, {"apps", 0, true, Painter::APPS, 0},
        // v2.7 Flow: eingefrorene Fahrsituation (1 = Beschleunigen, 2 = Verzoegern), Stufe Dezent/Lebendig, Garage
        {"flow-eigen-nacht-lebendig", 0, true, Painter::HOME, 0, 1, 2}, {"flow-eigen-tag-dezent", 0, false, Painter::HOME, 120, 1, 1},
        {"flow-eigen-nacht-bremsen", 0, true, Painter::HOME, 100, 2, 2},
        {"flow-amethyst-nacht-lebendig", 1, true, Painter::HOME, 100, 1, 2}, {"flow-amethyst-tag-dezent", 1, false, Painter::HOME, 0, 2, 1},
        {"flow-clubsport-nacht-lebendig", 2, true, Painter::HOME, 120, 1, 2}, {"flow-clubsport-tag-lebendig", 2, false, Painter::HOME, 100, 2, 2},
        {"flow-porzellan-tag-lebendig", 3, false, Painter::HOME, 120, 1, 2}, {"flow-porzellan-nacht-dezent", 3, true, Painter::HOME, 100, 2, 1},
        {"garage-nacht", 0, true, Painter::GARAGE, 0, 0, 2}, {"garage-tag", 0, false, Painter::GARAGE, 0, 0, 1},
        {"einstellungen-garage", 0, true, Painter::SETTINGS, 0, 0, 1},
        // v2.8: Elektronik aus (Platzhalter -> "—", kein Schild), Gurt Fahrer + Beifahrer, Garage mit 6 Abzeichen
        {"v28-elektronik-aus-eigen-tag", 0, false, Painter::HOME, 100, 0, 1, 1}, {"v28-elektronik-aus-eigen-nacht", 0, true, Painter::HOME, 100, 0, 1, 1},
        {"v28-elektronik-aus-clubsport", 2, true, Painter::HOME, 100, 0, 1, 1}, {"v28-elektronik-aus-porzellan", 3, false, Painter::HOME, 100, 0, 1, 1},
        {"v28-gurt-beide-nacht", 0, true, Painter::HOME, 0, 0, 1, 2}, {"v28-gurt-beifahrer-amethyst", 1, true, Painter::HOME, 0, 0, 1, 3},
        {"v28-garage-nacht", 0, true, Painter::GARAGE, 0, 0, 2, 4}, {"v28-garage-tag", 2, false, Painter::GARAGE, 0, 0, 1, 4},
        {"v28-einstellungen-dimmer", 0, true, Painter::SETTINGS, 0, 0, 1},
    };
    CarData off = d;                     // Elektronik aus: 41/02 mit Platzhaltern (Foto 18:42), Licht aus, Dimmer 0
    off.speed = 0; off.rpm = 0; off.volt = 12.95f; off.outTemp = NAN; off.fuel = -1; off.kombiOff = true;
    off.dimmer = 0; off.body24 = 0; off.lastDim = off.last24 = now - 50;
    CarData belt = d;                    // stehend, Fahrer nicht angeschnallt; Beifahrer-Zuordnung "gurt=2:80,sitz=2:40"
    belt.speed = 0; belt.rpm = 820; belt.belt = true; belt.body1Extra = (int)0xC000a040u; belt.body1Ok = true;
    CarData belt2 = belt; belt2.belt = false;
    p.host.setDim = "Kombi-Dimmer · 46 %";
    const char* only = getenv("ONLY");
    for (const Scene& s : sc) {
        if (only && !strstr(s.name, only)) continue;
        p.prefs = Prefs();
        p.prefs.cockpitDay = p.prefs.cockpitNight = s.style;
        p.prefs.theme = s.night ? 2 : 1;
        p.previewLimit = s.limit;
        p.previewFlow = s.pf; p.prefs.flow = s.flow;
        p.prefs.garage = MS_TARGETS | MS_COLOR | MS_DIAG; p.prefs.garageSeen = MS_TARGETS | MS_COLOR;
        if (s.car == 4) { p.prefs.garage = MS_TARGETS | MS_COLOR | MS_DIAG | MS_LOGBOOK | MS_NIGHT; p.prefs.garageSeen = MS_TARGETS | MS_COLOR | MS_DIAG; }
        if (s.car == 2 || s.car == 3) { p.prefs.pbelt = 2 << 16 | 0x80; p.prefs.pseat = 2 << 16 | 0x40; }
        car().testInject(s.car == 1 ? off : s.car == 2 ? belt : s.car == 3 ? belt2 : d, nullptr, nullptr, 0);
        p.mode = s.mode;
        if (s.mode == Painter::DESIGNS) { p.openDesigns(); for (int i = 0; i < 8; i++) { Canvas c(g, 1280, 720, target.get()); p.draw(c, 1280, 720, false, 0); } }
        int64_t t0 = nanoTime();
        Canvas c(g, 1280, 720, target.get());
        int64_t next = p.draw(c, 1280, 720, false, 0);
        glFinish();
        int64_t t1 = nanoTime();
        writePpm(out + "/" + s.name + ".ppm", target.get());
        printf("%-20s next=%lld  %.1f ms  calls=%d  err=0x%x\n", s.name, (long long)next, (t1 - t0) / 1e6, c.drawCalls, glGetError());
    }
    return 0;
}
