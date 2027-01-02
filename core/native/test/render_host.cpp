// Host-Rendertest: zeichnet den nativen Startbildschirm offscreen (Mesa, EGL surfaceless) in PPM-Dateien.
// Aufruf: render_host <fontdir> <outdir>   (fontdir: f0..f10.ttf eingebettete Schriften + Roboto-*.ttf)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cstdio>
#include <unistd.h>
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
    // v2.9 Maxim: Strecke als rohe ARGB-Datei (960 x 540, uint32 little endian), fehlt sie -> Ersatzflaeche
    if (const char* cp = getenv("K706_CIRCUIT")) {
        std::vector<uint8_t> raw = readFile(cp);
        if (raw.size() == (size_t)960 * 540 * 4) {
            auto px = std::make_shared<std::vector<uint32_t>>((size_t)960 * 540);
            memcpy(px->data(), raw.data(), raw.size());
            F.setCircuit(px, 960, 540);
            printf("Maxim-Strecke geladen\n");
        }
    }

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
    struct Scene { const char* name; int style; bool night; int mode; int limit; int pf = 0, flow = 1, car = 0, over = 0; };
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
        // v2.9 Maxim (Astra Rev. 02): ohne Schild, Limit 120 eingehalten, Limit 100 Dezent/Deutlich; Editor und Meine Designs
        {"v29-maxim-nacht", 4, true, Painter::HOME, 0, 0, 0}, {"v29-maxim-tag", 4, false, Painter::HOME, 0, 0, 0},
        {"v29-maxim-nacht-eingehalten", 4, true, Painter::HOME, 120, 0, 0}, {"v29-maxim-tag-eingehalten", 4, false, Painter::HOME, 120, 0, 0},
        {"v29-maxim-nacht-dezent", 4, true, Painter::HOME, 100, 0, 0}, {"v29-maxim-tag-dezent", 4, false, Painter::HOME, 100, 0, 0},
        {"v29-maxim-nacht-deutlich", 4, true, Painter::HOME, 100, 0, 0, 0, 1}, {"v29-maxim-tag-deutlich", 4, false, Painter::HOME, 100, 0, 0, 0, 1},
        {"v29-maxim-flow-nacht", 4, true, Painter::HOME, 0, 1, 2},
        {"v29-maxim-elektronik-aus", 4, true, Painter::HOME, 100, 0, 0, 1},
        {"v29-designs-nacht", 4, true, Painter::DESIGNS, 0}, {"v29-designs-tag", 3, false, Painter::DESIGNS, 0},
        {"v29-meine-designs-nacht", 4, true, Painter::MYDESIGNS, 0}, {"v29-meine-designs-tag", 0, false, Painter::MYDESIGNS, 0},
        {"v29-theme-maxim", 4, true, Painter::THEME, 0},
        // v2.9 Tuerstatus (Astra Rev. 2): Symbol in Zelle (368,10), Endlage (kein Live-Frame)
        {"v29-tuer-fahrer-beifahrer-nacht", 0, true, Painter::HOME, 0, 0, 1, 5}, {"v29-tuer-fahrer-beifahrer-tag", 0, false, Painter::HOME, 0, 0, 1, 5},
        {"v29-tuer-alle-offen-nacht", 2, true, Painter::HOME, 0, 0, 1, 6}, {"v29-tuer-alle-offen-tag", 3, false, Painter::HOME, 0, 0, 1, 6},
        {"v29-tuer-veraltet", 0, true, Painter::HOME, 0, 0, 1, 7}, {"v29-tuer-haube-unbekannt", 1, true, Painter::HOME, 0, 0, 1, 8},
        {"v29-tuer-maxim-nacht", 4, true, Painter::HOME, 0, 0, 1, 5}, {"v29-tuer-maxim-tag", 4, false, Painter::HOME, 0, 0, 1, 6},
    };
    CarData off = d;                     // Elektronik aus: 41/02 mit Platzhaltern (Foto 18:42), Licht aus, Dimmer 0
    off.speed = 0; off.rpm = 0; off.volt = 12.95f; off.outTemp = NAN; off.fuel = -1; off.kombiOff = true;
    off.dimmer = 0; off.body24 = 0; off.lastDim = off.last24 = now - 50;
    CarData belt = d;                    // stehend, Fahrer nicht angeschnallt; Beifahrer-Zuordnung "gurt=2:80,sitz=2:40"
    belt.speed = 0; belt.rpm = 820; belt.belt = true; belt.body1Extra = (int)0xC000a040u; belt.body1Ok = true;
    CarData belt2 = belt; belt2.belt = false;
    CarData door2 = d; door2.speed = 0; door2.rpm = 820; door2.doors = 0x03; door2.lastDoors = door2.lastDoor24 = now - 50;
    CarData doorAll = door2; doorAll.doors = 0x3f;
    CarData doorOld = door2; doorOld.doors = 0x11; doorOld.lastDoors = doorOld.lastDoor24 = now - 12000;   // > 10 s: unklar
    CarData doorHood = door2; doorHood.doors = 0x29; doorHood.lastDoor24 = 0;   // Haube nie von 0x24 gesehen -> nicht zeigen
    p.host.setDim = "Kombi-Dimmer · 46 %";
    p.host.setWeather = "Leichter Regen · 3,4 °C · vor 4 min";
    const char* only = getenv("ONLY");
    // v2.10 Signaturen: Bildfolge je Design in Echtzeit (33 ms): Startsequenz, Beschleunigen, Seitenwechsel, Tipp, Rueckkehr
    if (const char* sv = getenv("SIGVIDEO")) {
        struct V { const char* name; int style; bool night; };
        const V vs[] = {{"eigen-nacht", 0, true}, {"eigen-tag", 0, false}, {"amethyst-nacht", 1, true}, {"amethyst-tag", 1, false},
                        {"clubsport-nacht", 2, true}, {"clubsport-tag", 2, false}, {"porzellan-tag", 3, false}, {"porzellan-nacht", 3, true},
                        {"maxim-nacht", 4, true}, {"maxim-tag", 4, false}};
        for (const V& v : vs) {
            if (only && !strstr(v.name, only)) continue;
            p.prefs = Prefs(); p.prefs.cockpitDay = p.prefs.cockpitNight = v.style; p.prefs.theme = v.night ? 2 : 1;
            p.prefs.flow = FLOW_VIVID; p.previewFlow = 3; p.previewAccel = 0; p.previewLimit = 120; p.mode = Painter::HOME;
            p.prefs.garage = MS_TARGETS | MS_COLOR | MS_DIAG; p.prefs.garageSeen = p.prefs.garage;
            CarData dv = d; dv.speed = 72;
            car().testInject(dv, nullptr, nullptr, 0);
            p.hidden();
            int64_t t0 = uptime(); int fr = 0;
            auto shot = [&](void) {
                int64_t due = t0 + fr * 33;
                while (uptime() < due) usleep(1000);
                dv.lastCan = dv.lastGroup1 = dv.lastGroup2 = dv.lastGroup3 = dv.lastDoors = elapsed() - 50; dv.fixTime = elapsed() - 300;
                car().testInject(dv, nullptr, nullptr, 0);
                Canvas c(g, 1280, 720, target.get());
                p.draw(c, 1280, 720, false, 0);
                glFinish();
                char nm[256]; snprintf(nm, sizeof nm, "%s/%s-%03d.ppm", sv, v.name, fr);
                writePpm(nm, target.get());
                fr++;
            };
            for (int i = 0; i < 40; i++) shot();                                     // Startsequenz (bis 1,2 s)
            for (int i = 0; i < 45; i++) {                                           // Beschleunigen 72 -> 128 km/h
                dv.speed = 72 + i * 1.25f; dv.rpm = 2200 + i * 45;
                p.previewAccel = 2.8f; shot();
            }
            for (int i = 0; i < 20; i++) {                                           // Verzoegern
                dv.speed = 128 - i * 1.6f;
                p.previewAccel = -3.2f; shot();
            }
            p.previewAccel = 0;
            for (int i = 0; i < 6; i++) shot();
            p.mode = Painter::SETTINGS;                                              // Seitenwechsel + Tipp
            for (int i = 0; i < 9; i++) shot();
            p.down(320, 220); for (int i = 0; i < 11; i++) shot(); p.release(false);
            p.mode = Painter::HOME;                                                  // Rueckkehr: Startsequenz erneut
            for (int i = 0; i < 40; i++) shot();
            printf("SIGVIDEO %s: %d Bilder\n", v.name, fr);
        }
        return 0;
    }
    // v2.15 Leistungsmessung: HOME im Fahrbetrieb (animate, 30-Hz-Fluss), CPU-Zeit des Painters und mit glFinish
    if (const char* bn = getenv("BENCH")) {
        int frames = atoi(bn) > 0 ? atoi(bn) : 300;
        const char* fn[3] = {"apex", "maxim", "nitro"};
        for (int f = 0; f < 3; f++) for (int n = 0; n < 2; n++) for (int sc = 0; sc < 2; sc++) {
            Painter q(g, F);
            q.prefs = Prefs(); q.prefs.family = f; q.prefs.theme = n ? 2 : 1; q.prefs.flow = FLOW_VIVID; q.mode = Painter::HOME;
            q.prefs.garage = q.prefs.garageSeen = MS_ALL;
            double cpu = 0, tot = 0, mx = 0; long calls = 0; int nexts = 0, skips = 0; int64_t nsum = 0;
            for (int i = 0; i < frames + 20; i++) {
                CarData dd = d; dd.speed = sc ? 0.f : 80.f + 20.f * std::sin(i * 0.02f); dd.rpm = sc ? 820.f + (i % 7) : 2500.f + 600.f * std::sin(i * 0.03f);
                dd.outTemp = 6.5f; dd.fuel = 41; dd.volt = 14.2f;
                dd.lastCan = dd.lastGroup1 = dd.lastGroup2 = dd.lastGroup3 = elapsed() - 20;
                car().testInject(dd, nullptr, nullptr, 0);
                int64_t t0 = nanoTime();
                Canvas c(g, 1280, 720, target.get());
                c.skippable = getenv("NOSKIP") == nullptr;
                int64_t nx = q.draw(c, 1280, 720, true, 0);
                int64_t t1 = nanoTime();
                glFinish();
                int64_t t2 = nanoTime();
                if (!c.skipped) { g.shownHash = c.frameHash; g.shownValid = c.frameHash != 0; }
                if (i >= 20) { cpu += (t1 - t0) / 1e6; tot += (t2 - t0) / 1e6; mx = std::max(mx, (t1 - t0) / 1e6); calls += c.drawCalls; nsum += nx; nexts++; skips += c.skipped; }
                usleep(sc ? 67000 : 33000);   // Stand: Takt der Datenmeldungen (4 Displaytakte), Fahrt: 30-Hz-Fluss
            }
            printf("BENCH %-6s %-6s %-6s cpu %.2f ms (max %.2f)  +gpu %.2f ms  calls %.1f  next %.1f ms  gleich %d/%d\n", fn[f], n ? "dunkel" : "hell", sc ? "stand" : "fahrt",
                   cpu / frames, mx, tot / frames, calls / (double)frames, nsum / (double)nexts, skips, frames);
        }
        return 0;
    }
    // v2.18 Was ist neu: Einstellungen (Einstieg) und Protokollseite oben/gescrollt, drei Familien x Hell/Dunkel.
    // VLOG = Datei mit den Zeilen, die die App schickt (python3 -I ops/changelog-check.py --lines)
    if (getenv("V218") && getenv("VLOG")) {
        std::vector<std::string> vl; { FILE* fp = fopen(getenv("VLOG"), "r"); char buf[1024];
            while (fp && fgets(buf, sizeof buf, fp)) { std::string s = buf; while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); vl.push_back(s); }
            if (fp) fclose(fp); }
        const char* fn[3] = {"apex", "maxim", "nitro"};
        for (int f = 0; f < 3; f++) for (int n = 0; n < 2; n++) for (int pg = 0; pg < 3; pg++) {
            static const char* pn[3] = {"einstellungen", "versionen", "versionen-unten"};
            std::string name = std::string("v218-") + fn[f] + (n ? "-dunkel-" : "-hell-") + pn[pg];
            if (only && !strstr(name.c_str(), only)) continue;
            p.prefs = Prefs(); p.prefs.family = f; p.prefs.theme = n ? 2 : 1; p.prefs.flow = FLOW_SUBTLE;
            p.host.version = vl.empty() || vl[0].size() < 3 ? "v?" : "v" + vl[0].substr(2, vl[0].find(" | ") - 2);
            p.host.changelog = vl; p.host.changelogRev++;
            p.mode = pg == 0 ? Painter::SETTINGS : Painter::VERSIONS;
            p.verScroll = pg == 2 ? 1e9f : 0;
            for (int i = 0; i < 2; i++) { Canvas c0(g, 1280, 720, target.get()); p.draw(c0, 1280, 720, false, 0); }
            Canvas c(g, 1280, 720, target.get());
            p.draw(c, 1280, 720, false, 0);
            glFinish();
            printf("%-34s calls=%d err=0x%x\n", name.c_str(), c.drawCalls, glGetError());
            writePpm(out + "/" + name + ".ppm", target.get());
        }
        p.mode = Painter::HOME;
        if (getenv("V218ONLY")) return 0;
    }
    // v2.15 (Astra Rev. 3): drei Familien x Hell/Dunkel, Warnung, Fahrfluss
    if (getenv("V215")) {
        const char* fn[3] = {"apex", "maxim", "nitro"};
        for (int f = 0; f < 3; f++) for (int n = 0; n < 2; n++) for (int v = 0; v < 3; v++) {
            std::string name = std::string("v215-") + fn[f] + (n ? "-dunkel" : "-hell") + (v == 0 ? "" : v == 1 ? "-flow" : "-warnung");
            if (only && !strstr(name.c_str(), only)) continue;
            p.prefs = Prefs(); p.prefs.family = f; p.prefs.theme = n ? 2 : 1; p.prefs.flow = FLOW_VIVID; p.prefs.overStyle = v == 2 ? 1 : 0;
            p.previewLimit = v == 2 ? 80 : 0; p.previewFlow = v == 1 ? 1 : 0; p.mode = Painter::HOME;
            p.prefs.garage = p.prefs.garageSeen = MS_TARGETS | MS_COLOR | MS_DIAG;
            CarData dd = d; dd.speed = 98; dd.rpm = 3090; dd.outTemp = 6.5f; dd.fuel = 41;
            dd.lastCan = dd.lastGroup1 = dd.lastGroup2 = dd.lastGroup3 = elapsed() - 50;
            car().testInject(dd, nullptr, nullptr, 0);
            for (int i = 0; i < (v == 1 ? 12 : 1); i++) { Canvas c0(g, 1280, 720, target.get()); p.draw(c0, 1280, 720, false, 0); usleep(30000); }
            int64_t t0 = nanoTime();
            Canvas c(g, 1280, 720, target.get());
            p.draw(c, 1280, 720, false, 0);
            glFinish();
            printf("%-28s %.1f ms calls=%d err=0x%x\n", name.c_str(), (nanoTime() - t0) / 1e6, c.drawCalls, glGetError());
            writePpm(out + "/" + name + ".ppm", target.get());
        }
        // Seiten: Einstellungen, Design, Farben, Meine Designs, Fahrtenbuch (synthetische Testfahrten, keine echten Positionen)
        std::string route = "1200,8000 2000,7600 2600,6800 2400,5600 3000,4800 3600,5200 3400,3600 2800,2600 3600,2000 4600,2800 5000,4200 4400,5600 5200,7000 6200,7400 6600,6000 6400,4600 7200,3200 8200,2400";
        for (int f = 0; f < 3; f++) for (int n = 0; n < 2; n++) for (int pg = 0; pg < 14; pg++) {
            static const char* pn[14] = {"einstellungen", "design", "farben", "meine", "fahrten", "eintrag", "verlauf", "ereignisse", "messwerte", "sprit", "garage", "apps", "diagnose", "neu"};
            std::string name = std::string("v215p-") + fn[f] + (n ? "-dunkel-" : "-hell-") + pn[pg];
            if (only && !strstr(name.c_str(), only)) continue;
            p.prefs = Prefs(); p.prefs.family = f; p.prefs.theme = n ? 2 : 1; p.prefs.flow = FLOW_SUBTLE;
            p.host.myDesigns.clear();
            MyDesign a; a.name = "Abendrunde"; a.family = 1; p.host.myDesigns.push_back(a);
            MyDesign b2; b2.name = "Blau"; b2.family = 2; b2.colorOn = true; b2.color = 0xFF3D8BFF; p.host.myDesigns.push_back(b2);
            p.host.tripRecording = true;
            p.host.tripList = {"L\t0\t3\tok",
                "T\tA1\t28.12.2026\t16:12 \xE2\x80\x93 16:49\tGPS-Spur\t32 km\t37 min\t56,8 km/h\t4,62\xE2\x80\x93" "4,76 \xE2\x82\xAC\tca. 2,50 L \xC2\xB7 vorl\xC3\xA4" "ufig\tgps\t\t" + route,
                "T\tA2\t27.12.2026\t12:06 \xE2\x80\x93 12:18\tOhne GPS\t4,2 km\t12 min\t26,5 km/h\t0,51 \xE2\x82\xAC\t0,29 L\tnogps\tOhne GPS\t",
                "T\tA3\t26.12.2026\t09:32 \xE2\x80\x93 10:24\t1 L\xC3\xBC" "cke\t46 km\t52 min\t58,8 km/h\t\xE2\x80\x94\t\xE2\x80\x94\tgap\t1 L\xC3\xBC" "cke\t" + route};
            p.host.tripListRev++;
            p.mode = pg == 0 ? Painter::SETTINGS : pg == 1 ? Painter::DESIGNS : pg == 2 ? Painter::THEME : pg == 3 ? Painter::MYDESIGNS : Painter::TRIPS;
            if (pg == 1 || pg == 2) p.openDesigns(), p.mode = pg == 1 ? Painter::DESIGNS : Painter::THEME;
            if (pg >= 10) {   // 2.22.4: auch die uebrigen Seiten in allen sechs Varianten
                p.mode = pg == 10 ? Painter::GARAGE : pg == 11 ? Painter::APPS : pg == 12 ? Painter::DIAG : Painter::VERSIONS;
                p.prefs.garage = p.prefs.garageSeen = MS_TARGETS | MS_COLOR | MS_DIAG;
                p.host.changelog = {"# 2.22.4 | 68", "@ 2.22.4 | 68 | 2027-01-02 | Eigene Formen", "- Ein erster Punkt mit etwas mehr Text, damit die Zeile auch einmal umbricht und zwei Zeilen belegt.", "- Ein zweiter Punkt.",
                    "@ 2.22.3 | 67 | 2027-01-02 | Alle Seiten im gewaehlten Design", "- Ein Punkt.", "- Noch ein Punkt.", "- Und ein dritter."}; p.host.changelogRev++;
            } else if (pg >= 5) {
                p.openTrip("A1");
                std::string buckets;
                for (int i = 0; i < 512; i++) { float v = 40 + 45 * std::sin(i / 40.f) + 15 * std::sin(i / 7.f); if (v < 0) v = 0; if (i) buckets += ","; if (i > 300 && i < 310) continue; char q[32]; snprintf(q, sizeof q, "%.0f:%.0f", v - 3, v + 3); buckets += q; }
                p.host.tripDetail = {"D\t" + std::to_string(p.tripReq) + "\tA1\tok", "H\t28.12.2026 / 16:12 \xE2\x80\x93 16:49", "S\tGPS-Spur\t0\t",
                    "O\tDatum\t28.12.2026", "O\tDauer\t37 min", "O\tFahrzeit\t34 min", "O\t\xC3\x98 in Bewegung\t56,8 km/h", "O\tSpitze\t103 km/h", "O\tKosten\tca. 3,84 \xE2\x82\xAC",
                    "K\t32 km\tintegriert", "R\t" + route, "RF\t16:12:04 \xC2\xB7 50,00000, 8,00000\t16:49:10",
                    "P\tkmh\tTempo\tkm/h\tMaximum 103 km/h\t2220000\t0.0\t120.0\t" + buckets,
                    "P\trpm\tDrehzahl\tU/min\tMaximum 4.100 U/min\t2220000\t0.0\t5000.0\t" + buckets,
                    "E\t0:00\t16:12:04\tMotor an\tCAN\tinfo", "E\t0:02\t16:12:30\tFahrt beginnt\tCAN\tinfo", "E\t5:10\t16:17:14\tT\xC3\xBCr offen (Fahrer)\tCAN\tcaution",
                    "E\t12:40\t16:24:44\tTempolimit 80\tKarte\tinfo", "E\t36:50\t16:48:54\tMotor aus\tCAN\tinfo",
                    "FB\t4,62\xE2\x80\x93" "4,76 \xE2\x82\xAC\tVorl\xC3\xA4ufig \xC2\xB7 E5 4,76 \xE2\x82\xAC \xC2\xB7 E10 4,62 \xE2\x82\xAC", "F\tVerbrauch\tca. 2,50 L\t0",
                    "F\tE5 \xC2\xB7 vorl\xC3\xA4ufig\t4,76 \xE2\x82\xAC \xC2\xB7 1,905 \xE2\x82\xAC/L\t1", "F\tE10 \xC2\xB7 vorl\xC3\xA4ufig\t4,62 \xE2\x82\xAC \xC2\xB7 1,846 \xE2\x82\xAC/L\t1",
                    "F\tDurchschnitt\t7,8 L/100 km\t0", "F\tStatus\tVorl\xC3\xA4ufig\t0",
                    "FS\tStand 28.12.2026 \xC2\xB7 \xC3\x98 Deutschland (Tankorakel-Tageswert) \xC2\xB7 vorl\xC3\xA4ufig",
                    "FS\tPreise: Tankerk\xC3\xB6nig / MTS-K bzw. Tankorakel (Rohdaten Tankerk\xC3\xB6nig / MTS-K), CC BY 4.0 \xC2\xB7 eigene Mittelwert- und Kostenberechnung",
                    "FM\tMotordaten \xC2\xB7 Tankabgleich \xC3\x97" "1,04", "FQ\tQuelle\tMotordaten", "FP\tE5\t1,905 \xE2\x82\xAC/L \xC2\xB7 vorl\xC3\xA4ufig \xC2\xB7 \xC3\x98 Deutschland (Tankorakel-Tageswert)", "FP\tE10\t1,846 \xE2\x82\xAC/L \xC2\xB7 vorl\xC3\xA4ufig \xC2\xB7 \xC3\x98 Deutschland (Tankorakel-Tageswert)",
                    "FP\tStand\t28.12.2026 \xC2\xB7 Abruf 28.12.2026 16:12 MEZ", "FP\tKosten E5 / E10\t4,76 \xE2\x82\xAC / 4,62 \xE2\x82\xAC \xC2\xB7 Sorte unbekannt", "FP\tStartort\tFix bis Fahrtstart \xC2\xB7 auf 0,01\xC2\xB0 gerundet",
                    "FP\tRegional\tOffen \xC2\xB7 nur mit Schl\xC3\xBCssel und Freischaltung", "FP\tTankerk\xC3\xB6nig-Schl\xC3\xBCssel\tNicht hinterlegt \xC2\xB7 Tippen: von USB importieren",
                    "FP\tQuellen\tTankerk\xC3\xB6nig / MTS-K \xC2\xB7 Tankorakel \xC2\xB7 CC BY 4.0", "Q\tDatei\tA1.csv.gz \xC2\xB7 412 KB", "Q\tGPS-Aufzeichnung\tAn"};
                p.host.tripDetailRev++;
                p.tripTab = pg - 5;
                p.tripSheet = getenv("SHEET") && pg == 9 ? atoi(getenv("SHEET")) : 0;
                if (pg == 6 || pg == 8) {
                    p.tripCursorMs = 1100000;
                    p.host.tripWindow = {"W\t" + std::to_string(p.tripWinReq + 1) + "\tA1\t1100000\t18:20\t16:30:24", "V\tTempo\t78 km/h", "V\tDrehzahl\t2.480 U/min",
                        "V\tAu\xC3\x9F" "entemp.\t6,5 \xC2\xB0" "C", "V\tTank\t40 L", "V\tSpannung\t14,2 V", "V\tT\xC3\xBCren\tZu"};
                    p.tripWinReq++; p.host.tripWindowRev++;
                }
            }
            for (int i = 0; i < (pg == 1 ? 5 : 1); i++) { Canvas c0(g, 1280, 720, target.get()); p.draw(c0, 1280, 720, false, 0); }
            Canvas c(g, 1280, 720, target.get());
            p.draw(c, 1280, 720, false, 0);
            glFinish();
            printf("%-34s calls=%d err=0x%x\n", name.c_str(), c.drawCalls, glGetError());
            writePpm(out + "/" + name + ".ppm", target.get());
        }
        p.mode = Painter::HOME; p.host.myDesigns.clear();
        p.previewFlow = 0; p.previewLimit = 0;
        car().testInject(d, nullptr, nullptr, 0);
        if (getenv("V215ONLY")) return 0;
    }
    for (const Scene& s : sc) {
        if (only && !strstr(s.name, only)) continue;
        p.prefs = Prefs();
        p.prefs.cockpitDay = p.prefs.cockpitNight = s.style;
        p.prefs.theme = s.night ? 2 : 1;
        p.previewLimit = s.limit;
        p.previewFlow = s.pf; p.prefs.flow = s.flow; p.prefs.overStyle = s.over;
        p.host.myDesigns.clear();
        for (auto& nm : p.host.styleNames) nm.clear();
        if (s.mode == Painter::MYDESIGNS || strstr(s.name, "v29-designs")) {
            MyDesign a; a.name = "Maxims Abend"; a.day = 3; a.night = 4; p.host.myDesigns.push_back(a);
            MyDesign b; b.name = "Burgunder pur"; b.day = 0; b.night = 0; b.accent = 6; b.surface = 3; p.host.myDesigns.push_back(b);
            MyDesign e; e.name = "Rennstrecke"; e.day = 4; e.night = 4; p.host.myDesigns.push_back(e);
            p.host.styleNames[2] = "Clubsport GTI";
            if (s.style == 4) { p.prefs.cockpitDay = 3; p.prefs.cockpitNight = 4; }
        }
        p.prefs.garage = MS_TARGETS | MS_COLOR | MS_DIAG; p.prefs.garageSeen = MS_TARGETS | MS_COLOR;
        if (s.car == 4) { p.prefs.garage = MS_TARGETS | MS_COLOR | MS_DIAG | MS_LOGBOOK | MS_NIGHT; p.prefs.garageSeen = MS_TARGETS | MS_COLOR | MS_DIAG; }
        if (s.car == 2 || s.car == 3) { p.prefs.pbelt = 2 << 16 | 0x80; p.prefs.pseat = 2 << 16 | 0x40; }
        car().testInject(s.car == 1 ? off : s.car == 2 ? belt : s.car == 3 ? belt2 : s.car == 5 ? door2 : s.car == 6 ? doorAll
                         : s.car == 7 ? doorOld : s.car == 8 ? doorHood : d, nullptr, nullptr, 0);
        p.mode = s.mode;
        if (s.mode == Painter::DESIGNS) { p.openDesigns(); for (int i = 0; i < Painter::THUMB_PASSES; i++) { Canvas c(g, 1280, 720, target.get()); p.draw(c, 1280, 720, false, 0); } }
        int64_t t0 = nanoTime();
        Canvas c(g, 1280, 720, target.get());
        int64_t next = p.draw(c, 1280, 720, false, 0);
        glFinish();
        int64_t t1 = nanoTime();
        writePpm(out + "/" + s.name + ".ppm", target.get());
        if (s.mode == Painter::MYDESIGNS) {   // zweiter Zustand: Loeschen scharf geschaltet (zweistufig)
            p.interactive = true;
            { Canvas c1(g, 1280, 720, target.get()); p.draw(c1, 1280, 720, false, 0); }
            p.down(762, 156 + 76 + 30); p.release(true);
            Canvas c2(g, 1280, 720, target.get()); p.draw(c2, 1280, 720, false, 0);
            p.interactive = false;
            writePpm(out + "/" + s.name + "-loeschen.ppm", target.get());
        }
        printf("%-20s next=%lld  %.1f ms  calls=%d  err=0x%x\n", s.name, (long long)next, (t1 - t0) / 1e6, c.drawCalls, glGetError());
    }
    // v2.13 Wetter (Open-Meteo-Code, eingefroren nach 1,6 s) + Spiel-Ebene; Tempo 108 km/h (Fahrtwind), 30 km/h (stehend fast)
    {
        struct W { const char* name; int style; bool night; int code; float temp; float kmh; };
        const W ws[] = {{"v213-regen-clubsport-nacht", 2, true, 63, 8.5f, 108}, {"v213-regen-eigen-tag", 0, false, 65, 8.5f, 30},
                        {"v213-schnee-eigen-nacht", 0, true, 73, -2.f, 30}, {"v213-schnee-maxim-nacht-fahrt", 4, true, 75, -3.f, 108},
                        {"v213-gewitter-hagel-amethyst-nacht", 1, true, 99, 12.f, 60}, {"v213-graupel-porzellan-tag", 3, false, 77, 1.f, 50},
                        {"v213-nebel-porzellan-tag", 3, false, 45, 6.f, 50}, {"v213-sonne-clubsport-tag", 2, false, 0, 18.f, 80},
                        {"v213-sterne-maxim-nacht", 4, true, 0, 10.f, 80}, {"v213-frost-amethyst-tag", 1, false, 3, -6.f, 60}};
        for (const W& w : ws) {
            if (only && !strstr(w.name, only)) continue;
            p.prefs = Prefs(); p.prefs.cockpitDay = p.prefs.cockpitNight = w.style; p.prefs.theme = w.night ? 2 : 1; p.prefs.flow = FLOW_VIVID;
            p.prefs.garage = p.prefs.garageSeen = MS_TARGETS | MS_COLOR | MS_DIAG;
            p.previewLimit = 0; p.previewFlow = 1; p.previewWeather = w.code; p.previewTemp = w.temp; p.mode = Painter::HOME;
            CarData dw = d; dw.speed = w.kmh; dw.outTemp = w.temp; dw.lastCan = dw.lastGroup1 = dw.lastGroup2 = dw.lastGroup3 = elapsed() - 50;
            car().testInject(dw, nullptr, nullptr, 0);
            Canvas c(g, 1280, 720, target.get());
            int64_t t0 = nanoTime();
            p.draw(c, 1280, 720, false, 0);
            glFinish();
            printf("%-36s %.1f ms calls=%d Teilchen=%d\n", w.name, (nanoTime() - t0) / 1e6, c.drawCalls, p.wx.active());
            writePpm(out + "/" + w.name + ".ppm", target.get());
        }
        p.previewWeather = -1; p.previewTemp = NAN; p.previewFlow = 0;
        car().testInject(d, nullptr, nullptr, 0);
    }
    // v2.9 Tuerstatus: Astras Raster (Tests/grid.cpp) fuer den Maskenvergleich, 64 Bitmasken x {frisch, unklar}
    if (getenv("DOORGRID")) {
        const char* nm[4] = {"eigen", "amethyst", "clubsport", "porzellan"};
        DoorGlyph glyph;
        for (int st = 0; st < 4; st++) for (int n = 0; n < 2; n++) for (int ang = 0; ang < 2; ang++) {
            Pal t = st == 0 ? derivePal(n ? PAL_NIGHT : PAL_DAY, Prefs().accent, Prefs().surface, Prefs().accentCustom) : PAL_PRESET[st][n];
            Canvas c(g, 1280, 720, target.get());
            c.begin(); c.clear(t.bg);
            for (unsigned j = 0; j < 2; j++) for (unsigned i = 0; i < 64; i++) {
                c.save(); c.translate((i % 8) * 80.f - 360 + 640 * j, 80.f * (i / 8) + 36);
                const float a8[4] = {8.f, 8.f, 8.f, 8.f};
                glyph.draw(c, t, i, j > 0, ang ? a8 : nullptr);
                c.restore();
            }
            c.end();
            glFinish();
            writePpm(out + "/doorgrid-" + (ang ? "angles-" : "masks-") + nm[st] + "-" + (n ? "nacht" : "tag") + ".ppm", target.get());
        }
    }
    // v2.9: Cockpit::preview (feste Beispieldaten wie Astras Standbilder) fuer den Referenzvergleich
    for (int n = 0; n < 2; n++) {
        if (only && !strstr("v29-maxim-referenz", only)) break;
        Cockpit ck(g, F, ST_MAXIM, n == 1, PAL_PRESET[ST_MAXIM][n], "v2.6.4");
        Canvas c(g, 1280, 720, target.get());
        c.begin(); c.clear(0xFF000000); ck.preview(c, true); c.end();
        writePpm(out + std::string("/v29-maxim-referenz-") + (n ? "nacht" : "tag") + ".ppm", target.get());
    }
    return 0;
}
