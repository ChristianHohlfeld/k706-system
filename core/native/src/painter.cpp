#include "painter.h"
#include <chrono>
#include "welt3d.h"
#include "messung.h"
#include <cstdio>
#include <cstring>
#include <ctime>
#include "emblem.h"
#include "k706.h"
#include "live.h"
#include "torque.h"

namespace k706 {

static const float TILES[4][4] = {{40, 572, 328, 672}, {344, 572, 632, 672}, {648, 572, 936, 672}, {952, 572, 1240, 672}};
static const char* const TILE_LABEL[4] = {"Browser", "Grokbot", "YouTube", "Apps"};
static const float RPM_X = 262, RPM_Y = 372, HX0 = 56, HX1 = 420, HY0 = 492, HH = 96, SPX = 640, SGX = 884;
static const float LD_ICON = 446, LD_NM = 532, LD_KW = 626, LD_Y = 540, LB0 = 676, LB1 = 920, NEG_NM = 80.f;
static const float LBZ = LB0 + (LB1 - LB0) * 0.22f;
static const float TK_L = 1000, TK_T = 424, TK_R = 1228, TK_B = 500;
static const int64_t HIST_STEP_MS = 82;
static const float PX_PER_KMH = 7.f, RPM_STEP = 10.f, BAND_MAX = 180.f, BAND_LABEL_MAX = 160.f;
static const float MAXIM_PX_PER_RPM = (float)(178.0 * M_PI / 180.0 * 244.0 / 7000.0);   // ~0.1083 px je U/min

int64_t framePacerDelay(float pxPerMs, float stepsPerMs) {
    const float FRAME_MS = 1000.f / 60.f, STEP_PX = .5f; const int MAX_FRAMES = 4;
    float a = pxPerMs > 0 ? pxPerMs / STEP_PX : 0.f, b = stepsPerMs > 0 ? stepsPerMs : 0.f;
    float q = std::max(a, b);
    int frames;
    if (!(q > 0.f)) frames = MAX_FRAMES;
    else {
        float f = 1.f / (q * FRAME_MS);
        if (f < 2.f) return 0;
        frames = f >= MAX_FRAMES ? MAX_FRAMES : (int)f;
    }
    return jround(frames * FRAME_MS - FRAME_MS / 2.f);
}

int hyst(int shown, float v, float step, float band) {
    int n = jround(v / step) * jround(step);
    if (shown == Painter::NONE) return n;
    return std::fabs(v - (float)shown) > step * 0.5f + band ? n : shown;
}

static std::string fmt1(float v) { return fmtGerman1(v); }

Painter::Painter(Gfx& gg, Fonts& f) : g(gg), F(f) { t = PAL_NIGHT; buildBand(); }
Painter::~Painter() {}

void Painter::dropGl() {
    astraHud.reset(); welt3d::gl_verloren();
    staticLayer.reset(); accentLayer.reset(); layerValid = false;
    psStatic.reset(); psAccent.reset(); psKey = -1;
    for (auto& th : thumbs) th.reset();
    thumbFor = -1;
    appIcons.clear(); appIconsGen = ~0ull;
    ck.reset();
    tripLayer.reset(); tripLayerKey = 0;          // v2.19: Fahrtenbuch-Ebene nach Kontextverlust neu backen (kein alter GL-Name)
    mini.resetGl(); fensterBild.resetGl();        // 2.21: Ruhebild der Karte; 2.22.1: Kartenbilder samt Auftrag
}

void Painter::buildBand() {
    band.reset();
    for (int i = 0; i <= 224; i++) { float tt = i / 224.f; if (i == 0) band.moveTo(bx(tt), by(tt) - 9); else band.lineTo(bx(tt), by(tt) - 9); }
    for (int i = 224; i >= 0; i--) { float tt = i / 224.f; band.lineTo(bx(tt), by(tt) + 9); }
    band.close();
}

// ------------------------------------------------------------------ Hilfen
void Painter::text(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t col, Align a, float spacing) {
    c.drawText(s.c_str(), x, y, ts(f, size, a, spacing), col);
}
float Painter::measure(Canvas& c, const std::string& s, const Face& f, float size, float spacing) { return c.measureText(s.c_str(), ts(f, size, AL_LEFT, spacing)); }
std::string Painter::cut(Canvas& c, const std::string& s, float max, const Face& f, float size) { return c.cut(s.c_str(), max, ts(f, size, AL_LEFT)); }
void Painter::rrect(Canvas& c, float l, float tp, float r, float b, float rad, uint32_t col) { c.drawRoundRect(l, tp, r, b, rad, rad, Paint(col)); }
void Painter::srrect(Canvas& c, float l, float tp, float r, float b, float rad, uint32_t col, float w) {
    c.drawRoundRect(l, tp, r, b, rad, rad, Paint::strokeP(col, w, CAP_ROUND, JOIN_ROUND));
}
void Painter::ln(Canvas& c, float x0, float y0, float x1, float y1, uint32_t col, float w, Cap cap) { c.drawLine(x0, y0, x1, y1, Paint::strokeP(col, w, cap, JOIN_ROUND)); }
void Painter::circle(Canvas& c, float x, float y, float r, uint32_t col) { c.drawCircle(x, y, r, Paint(col)); }
void Painter::ring(Canvas& c, float x, float y, float r, uint32_t col, float w) { c.drawCircle(x, y, r, Paint::strokeP(col, w, CAP_ROUND)); }

void Painter::hit(float l, float tp, float r, float b, std::function<void()> a) {
    if (!interactive) return;
    hits.push_back({hox + l * hs, hoy + tp * hs, hox + r * hs, hoy + b * hs, std::move(a)});
}

int Painter::hitIndex(float x, float y) const {
    for (int i = (int)hits.size() - 1; i >= 0; i--) {
        const Hit& h = hits[i];
        if (x >= h.l && x < h.r && y >= h.t && y < h.b) return i;
    }
    return -1;
}

/** Spezifikation "i:key=1;b:key=0;s:key=x;-key" lokal anwenden (sofort sichtbar) und an Java schicken (persistent). */
void Painter::edit(const std::string& spec) {
    applyPrefs(spec);
    if (sink) sink(CMD_PREFS, 0, spec);
}

void Painter::applyPrefs(const std::string& spec) {
    size_t p = 0;
    while (p < spec.size()) {
        size_t e = spec.find(';', p); if (e == std::string::npos) e = spec.size();
        std::string it = spec.substr(p, e - p); p = e + 1;
        if (it.empty()) continue;
        bool rm = it[0] == '-';
        std::string key, val;
        if (rm) key = it.substr(1);
        else {
            size_t c = it.find(':'), q = it.find('=');
            if (c == std::string::npos || q == std::string::npos) continue;
            key = it.substr(c + 1, q - c - 1); val = it.substr(q + 1);
        }
        long long v = rm ? 0 : strtoll(val.c_str(), nullptr, 10);
        Prefs d;
        if (key == "theme") prefs.theme = rm ? d.theme : (int)v;
        else if (key == "accent") prefs.accent = rm ? d.accent : (int)v;
        else if (key == "surface") prefs.surface = rm ? d.surface : (int)v;
        else if (key == "accent_custom") prefs.accentCustom = rm ? d.accentCustom : (uint32_t)v;
        else if (key == "oem_logo") prefs.oemLogo = rm ? d.oemLogo : v != 0;
        else if (key == "over_color") prefs.overColor = rm ? d.overColor : (int)v;
        else if (key == "limit_sign") prefs.limitSign = rm ? d.limitSign : (int)v;
        else if (key == "over_style") prefs.overStyle = rm ? d.overStyle : (int)v;
        else if (key == "cockpit_day") prefs.cockpitDay = rm ? d.cockpitDay : (int)v;
        else if (key == "cockpit_night") prefs.cockpitNight = rm ? d.cockpitNight : (int)v;
        else if (key == "tankCap") prefs.tankCap = rm ? d.tankCap : (float)strtod(val.c_str(), nullptr);
        else if (key == "flow") prefs.flow = rm ? d.flow : clampv((int)v, 0, 2);
        else if (key == "flow_calm") prefs.flowCalm = rm ? d.flowCalm : (int)v;
        else if (key == "flow_cos_off") prefs.flowCosOff = rm ? d.flowCosOff : (int)v;
        else if (key == "garage") prefs.garage = rm ? d.garage : (int)v;
        else if (key == "garage_seen") prefs.garageSeen = rm ? d.garageSeen : (int)v;
        else if (key == "pbelt") prefs.pbelt = rm ? d.pbelt : (int)v;
        else if (key == "pseat") prefs.pseat = rm ? d.pseat : (int)v;
        else if (key == "dim_follow") prefs.dimFollow = rm ? d.dimFollow : v != 0;
        else if (key == "weather_fx") prefs.weatherFx = rm ? d.weatherFx : v != 0;      // v2.13
        else if (key == "family") prefs.family = rm ? d.family : famSanitize((int)v);    // v2.15
        else if (key.size() == 5 && key.compare(0, 4, "famc") == 0 && key[4] >= '0' && key[4] <= '2') {
            int i = key[4] - '0'; prefs.famColor[i] = rm ? d.famColor[i] : (uint32_t)v | 0xFF000000u;
        } else if (key.size() == 6 && key.compare(0, 5, "famon") == 0 && key[5] >= '0' && key[5] <= '2') {
            int i = key[5] - '0'; prefs.famOn[i] = rm ? d.famOn[i] : v != 0;
        }
    }
}

static int clampIdx(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ================================================================== Bild
int64_t Painter::draw(Canvas& c, int w, int h, bool animate, int sysTop) {
    timespec drawStart{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&drawStart);
    nowU = uptime(); nowE = elapsed();
    cd = car().snapshot();
    // v2.15: genau drei Familien; Helligkeit nur aus theme (0 Auto, 1 Hell, 2 Dunkel) bzw. der Offscreen-Vorschau
    fam = famSanitize(prefs.family);
    int theme = hasForced ? (forcedPal.night ? 2 : 1) : prefs.theme;
    fr3 = resolveFamily(fam, theme, host.sysNight, prefs.famOn[fam], prefs.famColor[fam]);
    P3 = fr3.p;
    t = famToPal(P3, fr3.night);
    style = ST_CUSTOM;
    bool headless = sysTop > 0;
    fxHeadless = headless;
    int gk = mode * 4 + (headless ? 2 : 0) + (t.night ? 1 : 0);
    if (gk != gestureKey) {
        if (gestureKey != NONE && (pressed >= 0 || dragSlider >= 0)) release(false);
        if (gestureKey != NONE) clearFade();
        gestureKey = gk;
    }
    if (mode != reportedMode) { reportedMode = mode; if (sink) sink(CMD_PAGE, mode, ""); }
    if (mode != DESIGNS && mode != MYDESIGNS && mode != THEME && thumb3Key != 0) { for (auto& th : thumbs3) th.reset(); thumb3Key = 0; }
    ly0 = headless && mode != HOME ? 80.f : 0.f;
    // 2.21 (v5 §4): Wechsel Minimap <-> Vollbildkarte 150 ms. Waehrenddessen wird HOME gezeichnet (die Welt bleibt bis zur
    // Deckung stehen, keine zweite Szene) und die Kartenflaeche darueber interpoliert; Kamera (Ausschnitt, Zoom) unveraendert.
    mapSwitching = animate && !headless && (mode == HOME || mode == MAP) && mini.switchT0 != 0 && nowU - mini.switchT0 < MAP_SWITCH_MS && nowU >= mini.switchT0;
    if (!mapSwitching) mini.switchT0 = 0;
    const bool homeDraw = mode == HOME || (mapSwitching && mode == MAP);
    float availH = (float)(h - sysTop), logH = 720 - ly0;
    k = std::min(w / 1280.f, availH / logH);
    ox = (w - 1280 * k) / 2; oy = sysTop + (availH - logH * k) / 2;
    // Offscreen-Teile vor dem eigentlichen Bild (eigene Ziele)
    bool thumbsPending = false;
    if (!homeDraw) welt3d::pause(true);
    if (mode != HOME && mode != MAP) astraHud.reset();   // in der Vollbildkarte bleiben Platte/Atlas geladen (Rueckweg ohne Dekodierpause)
    if (mode != HOME && famLayer) { famLayer.reset(); famKey = 0; }
    // v2.19: Fahrtenbuch-Hintergrund nur als Ebene, solange Liste/Fahrt sichtbar sind (Fenster ohne Systemleiste)
    tripLayerOk = animate && !headless && (mode == TRIPS || mode == TRIP);
    liveOwner = animate;                                        // K2: nur der Bildschirm-Painter (nicht /dash.png offscreen) meldet die Karte
    if (!tripLayerOk && tripLayer) { tripLayer.reset(); tripLayerKey = 0; }
    // 2.21 Karte: ausserhalb von HOME/Vollbild keine Kartenarbeit, kein Ruhebild; beim Wiederkommen frisch anfordern.
    // 2.22.1: Das fertige Bild der kleinen Karte bleibt (ohne Zeichenziel) und steht im ersten Bild nach der Rueckkehr wieder da.
    if (mode != HOME && mode != MAP) { mini.reqValid = false; mini.pinch.on = false; mini.panning = false; if (mini.tex || mini.bild.ziel || mini.gross.vorn) mini.sparen(); }
    else if (!mapSwitching) { KartenBild& ruht = mode == HOME ? mini.gross : mini.bild; if (ruht.ziel) ruht.sparen(); }   // die andere Ansicht behaelt nur ihr fertiges Bild
    if (mode != HOME && !mapSwitching && fensterBild.ziel) fensterBild.sparen();   // Draufsicht im 3D-Fenster gibt es nur in HOME; ihr fertiges Bild bleibt (B5)
    if (mode != MAP) mapSources = false;
    mapNext = INT64_MAX;
    if (mode == DESIGNS) thumbsPending = ensureThumbs();
    flowFrame(animate);if(homeDraw)fx.hidden();

    c.begin();
    c.clear(t.bg);
    paceMoving = false; pacePx = 0; paceSteps = 0;
    c.save();
    c.translate(ox, oy);
    c.scale(k, k);
    c.translate(0, -ly0);
    hits.clear();
    hs = 1; hox = 0; hoy = 0;                                  // v2.19: Seitenbehaelter setzt nur das Fahrtenbuch
    if (mode != TRIP && (tmap.geo || tmap.mesh)) { tmap.reset(); MapService::get().cancel(); TripLive::get().close(); }
    if (liveOwner && mode != TRIP) { TripLive::get().setShown(false); tmap.mapWas = false; }
    if (liveOwner && mode != TRIP && mode != TRIPS && tmap.cacheHeld) { MapService::get().trim(); tmap.cacheHeld = false; }   // K4
    int64_t next = homeDraw ? 60000 - wallMs() % 60000 + 5 : 1000 - wallMs() % 1000 + 5;
    bool anim = false, fxAnim = false;
    wxAnim = false;
    if (mode != HOME) wx.reset();
    if (homeDraw) {
        anim |= famHome(c, animate, headless);
        next = std::min(next, famNext);
        if (mapSwitching) {
            float u = (nowU - mini.switchT0) / (float)MAP_SWITCH_MS;
            float e = u * u * (3 - 2 * u);
            mapSwitch(c, mini.switchOpen ? e : 1 - e);
            hits.clear();                                  // waehrend des Wechsels keine Bedienung (150 ms)
            next = 0;                                      // jedes Displaybild bis zur Deckung
        }
    } else {
        fadeTile = -1;
        float shift = fx.pageShift();         // v2.7: Seitenwechsel (Touchflaechen gelten sofort, unverschoben)
        c.save();
        if (shift > 0) c.translate(0, shift);
        if (!headless && mode != DESIGNS && mode != MYDESIGNS && mode != THEME && mode != TRIPS && mode != TRIP && mode != SETTINGS && mode != VERSIONS && mode != MAP) header(c);
        if (mode == APPS || mode == PICK) appGrid(c);
        else if (mode == TRIPS) tripsPage(c);
        else if (mode == TRIP) tripPage(c);
        else if (mode == SETTINGS) settings(c);
        else if (mode == VERSIONS) versionsPage(c);
        else if (mode == MAP) mapPage(c);
        else if (mode == THEME) themeEditor(c);
        else if (mode == DESIGNS) designs(c, headless);
        else if (mode == MYDESIGNS) myDesigns(c, headless);
        else if (mode == GARAGE) fxAnim |= garage(c);
        else diag(c);
        c.restore();
        fxAnim |= fx.drawPageFade(c, t.bg);
        // v2.11 (Gegencheck 12): ein gehaltener Finger ist kein Ablauf – DOWN, Zustandswechsel und UP fordern ihr Bild
        // selbst an (Renderer::touch); vorher lief hier bei jedem gedrueckten Zustand ein Bild nach dem anderen (next = 0).
        if (mode == DIAG) next = std::min<int64_t>(next, 1000);
        // v2.11 (Gegencheck 10): "Sicher?" endet sichtbar nach 4 s, auch ohne weiteres Ereignis
        if (mode == DESIGNS && effectStart != 0) next = std::min<int64_t>(next, 33);   // v2.15 "Effekt testen" (7 s)
        if (mode == MYDESIGNS && delArm >= 0) next = std::min<int64_t>(next, std::max<int64_t>(1, delArmT + DEL_ARM_MS - nowU + 1));
        if (mode == TRIP && !tripDelId.empty()) next = std::min<int64_t>(next, std::max<int64_t>(1, tripDelT + DEL_ARM_MS - nowU + 1));   // v2.16
        if (mode == TRIP) next = std::min<int64_t>(next, std::max<int64_t>(1, tripNext));   // v2.19 Karte: Bewegung 20 Bilder/s, Statusfristen
        if (mode == MAP && mapNext != INT64_MAX) next = std::min<int64_t>(next, std::max<int64_t>(1, mapNext));   // 2.21: Pfeil 20 Bilder/s, Fristen
    }
    if (mode != HOME) fxAnim |= fx.drawRipple(c);
    // 2.21: Tuerstatus und Meldungsfeld zeichnet HOME selbst (astraHome, freie Weltflaeche in den Farben des Themes)
    if (mode != HOME) doorLive = false;  // Rueckkehr zu HOME: Zustand sofort, ohne Wiederholung
    // P3.2 has no garage notification overlay.
    c.restore();
    c.end();
    if(homeDraw){
        astraHud.draws=c.drawCalls;astraHud.triangles=c.triangles;
        timespec drawEnd{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&drawEnd);
        astraHud.cpuMs=(drawEnd.tv_sec-drawStart.tv_sec)*1000.+(drawEnd.tv_nsec-drawStart.tv_nsec)/1e6;
        // MESSUNG: draws, dreiecke, cpu_ms hier. Draws/triangles: main panel.
        // CPU: calling thread including nested world/map work; subtract their CPU before summing.
        messung::cockpit(astraHud.draws, astraHud.triangles, (float)astraHud.cpuMs);   // 3D-Fahrt (2.21): zieht Welt/Karte selbst ab
    }
    flowDrew = homeDraw?astraHud.moving:((fx.caps.any()&&fxAnim)||wxAnim);
    if (wxAnim && animate) next = std::min(next, wx.nextMs());   // v2.13: Niederschlag 30, Himmel 20 Bilder/s
    if (thumbsPending) return 0;
    if (anim && animate) return 0;
    if (fxAnim && animate) next = std::min(next, FLOW_FRAME_MS);   // kosmetisch hoechstens 30 Bilder/s
    if (paceMoving && animate) next = std::min(next, framePacerDelay(pacePx, paceSteps));
    return std::max<int64_t>(0, next);
}

void Painter::pace(float pxPerMs, float stepsPerMs) {
    paceMoving = true;
    if (pxPerMs > pacePx) pacePx = pxPerMs;
    if (stepsPerMs > paceSteps) paceSteps = stepsPerMs;
}
void Painter::paceLive(Track& tr, float pxPerUnit, float stepsPerUnit) {
    if (!tr.moving(nowE)) return;
    float r = tr.rate(nowE);
    pace(r * pxPerUnit, r * stepsPerUnit);
}

// ------------------------------------------------------------------ Kopfzeile
static std::string clockNow() {
    time_t s = (time_t)(wallMs() / 1000); struct tm tmv; localtime_r(&s, &tmv);
    char b[8]; snprintf(b, sizeof b, "%02d:%02d", tmv.tm_hour, tmv.tm_min); return b;
}

bool Painter::header(Canvas& c) {
    int64_t min = wallMs() / 60000;
    if (min != clockMin) { clockText = clockNow(); clockMin = min; }
    text(c, clockText, 40, 53, F.bold, 32, t.text, AL_LEFT);
    bool anim = false;
    if (mode == HOME) anim = slot(c);
    float v = cd.displayVolt(nowE);
    uint32_t vc = v > 0 && (v < 11.8f || v > 15.0f) ? t.hint : t.text;
    battery(c, 920, 42, vc);
    std::string vs = "— V";
    if (v > 0) { int key = jround(v * 10); if (key != voltKey) { voltKey = key; voltStr = fmt1(key / 10.f) + " V"; } vs = voltStr; }
    text(c, vs, 1021, 51, F.regular, 25, v > 0 ? vc : t.text2, AL_RIGHT);
    bool gnssOk = cd.fixFresh(5000, nowE);
    wifi(c, 1057, 42, host.wifi || host.paused ? t.text : t.track);
    lock(c, 1110, 42, host.vpn ? t.text : t.track);
    gnss(c, 1164, 42, gnssOk ? t.text : t.track);
    modeIcon(c, 1216, 42, t.text);
    hit(880, 0, 1280, 80, [this] { mode = mode == SETTINGS ? HOME : SETTINGS; });
    return anim;
}

int mappedBit(int code, int byteVal) {
    if (code == 0 || byteVal < 0) return -1;
    bool on = (byteVal & (code & 0xff)) != 0;
    return ((code & 0x100) != 0) != on ? 1 : 0;
}

float Painter::toastAlpha() const {
    if (host.toastStart == 0 || host.toastText.empty()) return -1;
    int64_t e = nowU - host.toastStart;
    const int64_t IN = 140, HOLD = 2200, OUT = 180;
    if (e < 0) return -1;
    if (e < IN) return e / (float)IN;
    if (e < IN + HOLD) return 1;
    if (e < IN + HOLD + OUT) return 1 - (e - IN - HOLD) / (float)OUT;
    return -1;
}

bool Painter::toastAllowed() const {
    if (cd.mcuReverse == 1) return false;
    if (cd.g3(nowE) && (cd.oilWarn || cd.battWarn)) return false;
    return !(cd.g2show(nowE) && cd.speed > 5);
}

/** 2.21: dieselben Meldungen und derselbe Vorrang wie slot() in 2.20 (kritisch vor Toast vor Hinweis); R und Handbremse stehen
 *  im Gangfeld bzw. als P-Leuchte. Neu als Hinweis: Bordspannung ausserhalb 11,8..15,0 V bei laufendem Motor (2.20 faerbte
 *  dafuer die Spannungszahl der Kopfzeile, die es in den neuen Cockpits nicht gibt). Der Text wird nur bei Wechsel neu gebaut. */
int Painter::homeNotice(std::string& out, float& alpha) {
    alpha = 1;
    const bool g3 = cd.g3(nowE), g1 = cd.g1(nowE);
    const bool oil = g3 && cd.oilWarn, batt = g3 && cd.battWarn;
    const bool drv = g1 && cd.belt;
    int pb = mappedBit(prefs.pbelt, cd.body1Byte(prefs.pbelt >> 16, nowE)), ps = mappedBit(prefs.pseat, cd.body1Byte(prefs.pseat >> 16, nowE));
    const bool pas = passengerWarn(pb, ps);
    float volt = cd.displayVolt(nowE);
    const bool vWarn = volt > 0 && (volt < 11.8f || volt > 15.0f) && cd.g2show(nowE) && cd.rpm >= 500;
    int vKey = vWarn ? jround(volt * 10) : 0;
    float a = toastAlpha();
    int kind = oil || batt ? 1 : a >= 0 ? 3 : drv || pas || vWarn ? 2 : 0;
    uint64_t key = (uint64_t)kind | (oil ? 8u : 0u) | (batt ? 16u : 0u) | (drv ? 32u : 0u) | (pas ? 64u : 0u) | ((uint64_t)vKey << 8)
                 | (kind == 3 ? (uint64_t)host.toastStart << 20 : 0);
    if (kind == 3) alpha = a;
    if (key == noticeKey) return kind;
    noticeKey = key; out.clear();
    if (kind == 1) { out = oil ? "Öldruck" : "Ladekontrolle"; if (oil && batt) out += "  · +1"; }
    else if (kind == 3) out = host.toastText;
    else if (kind == 2) {
        int n = (drv || pas ? 1 : 0) + (vWarn ? 1 : 0);
        if (drv && pas) out = "Gurt Fahrer + Beifahrer"; else if (drv) out = "Gurt Fahrer"; else if (pas) out = "Gurt Beifahrer";
        else out = "Bordspannung " + fmtGerman1(vKey / 10.f) + " V";
        if (n > 1) out += "  · +1";
    }
    return kind;
}

bool Painter::slot(Canvas& c, bool driveShown) {
    std::vector<std::string> crit, hint;
    if (cd.g3(nowE) && cd.oilWarn) crit.push_back("Öldruck");
    if (cd.g3(nowE) && cd.battWarn) crit.push_back("Ladekontrolle");
    // 2.20: wo Gang- und Bremsfeld gezeichnet werden (HOME der drei Familien), stehen R und Handbremse dort – kein Doppel
    if (cd.mcuReverse == 1 && !driveShown) hint.push_back("Rückwärtsgang");
    // v2.9: offene Tueren/Klappen zeigt das Symbol links vom VW-Zeichen (doorStatus), nicht mehr das Meldungsfeld
    if (cd.g1(nowE) && cd.handbrake && !driveShown) hint.push_back("Handbremse");
    // v2.8: Gurt je Sitz. Beifahrer nur mit Zuordnung (settings global k706_beifahrer).
    // v2.11 (Befund 05): nur bei nachgewiesen besetztem Sitz (ps == 1); unbekannte Belegung (-1) warnt nicht.
    bool drv = cd.g1(nowE) && cd.belt;
    int pb = mappedBit(prefs.pbelt, cd.body1Byte(prefs.pbelt >> 16, nowE)), ps = mappedBit(prefs.pseat, cd.body1Byte(prefs.pseat >> 16, nowE));
    bool pas = passengerWarn(pb, ps);
    if (drv && pas) hint.push_back("Gurt Fahrer + Beifahrer");
    else if (drv) hint.push_back("Gurt Fahrer");
    else if (pas) hint.push_back("Gurt Beifahrer");
    float a = toastAlpha();
    bool busy = !crit.empty() || a >= 0 || !hint.empty();
    bool fading = logo(c, busy ? 0.f : 1.f);
    if (!crit.empty()) { pill(c, crit, t.crit); return fading; }
    if (a >= 0) { toast(c, a); return true; }
    if (!hint.empty()) { pill(c, hint, t.hint); return fading; }
    bonus(c);
    return fading;
}

bool Painter::logo(Canvas& c, float target) {
    if (!prefs.oemLogo) { logoVis = -1; return false; }
    if (logoVis < 0) { logoVis = target; logoT = nowU; }
    float dt = (float)std::max<int64_t>(0, std::min<int64_t>(100, nowU - logoT)); logoT = nowU;
    float step = dt / 220.f;
    if (logoVis < target) logoVis = std::min(target, logoVis + step); else if (logoVis > target) logoVis = std::max(target, logoVis - step);
    if (logoVis > 0.001f) {
        uint32_t col = fam == FAM_MAXIM ? (t.night ? 0xFFFFFFFF : 0xFF54102D) : P3.ink;
        vw3(c, 640, fam == FAM_APEX ? 39.f : fam == FAM_MAXIM ? 36.f : 41.f, col, logoVis);
    }
    return logoVis != target;
}

void Painter::pill(Canvas& c, const std::vector<std::string>& s, uint32_t color) {
    rrect(c, 464, 14, 816, 70, 28, t.toast);
    std::string m = s[0] + (s.size() > 1 ? "  · +" + std::to_string(s.size() - 1) : "");
    text(c, cut(c, m, 320, F.bold, 22), 640, 50, F.bold, 22, color, AL_CENTER);
}

static uint32_t withAlpha(uint32_t c, int a) { return (c & 0x00FFFFFF) | ((uint32_t)clampv(a, 0, 255) << 24); }

void Painter::toast(Canvas& c, float a) {
    int al = jround(255 * a);
    rrect(c, 464, 14, 816, 70, 28, withAlpha(t.toast, al));
    uint32_t sc = withAlpha(t.text, al);
    ln(c, 493, 43, 501, 51, sc, 3.2f); ln(c, 501, 51, 516, 34, sc, 3.2f);
    text(c, cut(c, host.toastText, 280, F.regular, 22), 658, 50, F.regular, 22, sc, AL_CENTER);
}

void Painter::bonus(Canvas& c) {
    bool course = cd.fixFresh(2000, nowE) && cd.gpsBearing >= 0 && cd.gpsSpeed >= 10 && cd.gpsBearingAcc >= 0 && cd.gpsBearingAcc <= 20;
    if (mode == HOME) return;               // v2.15: Familien zeigen den Kurs selbst
    if (course) {
        static const char* const dirs[] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
        int b = jround(cd.gpsBearing) % 360;
        text(c, std::string(dirs[jround(b / 45.f) % 8]) + " " + std::to_string(b) + "°", prefs.oemLogo ? 770.f : 640.f, 50, F.regular, 24, t.text2, AL_CENTER);
    }
}

// ------------------------------------------------------------------ statische Ebene (Eigen)
void Painter::ensureLayers(int w, int h) {
    int lw = std::max(1, jround(1280 * k)), lh = std::max(1, jround(720 * k)), ah = std::max(1, jround(320 * k));
    if (layerValid && layerPal == t && layerW == lw && layerH == lh && layerGen == F.gen) return;
    if (!staticLayer || staticLayer->w != lw || staticLayer->h != lh) {
        staticLayer = g.makeTarget(lw, lh, std::min(4, g.maxSamples));
        accentLayer = g.makeTarget(lw, ah, std::min(4, g.maxSamples));
        // v2.6.2: unvollstaendiges FBO -> keine Ebene (nie ins Fenster zeichnen), direkt zeichnen; Fehler in g.fboError
        if (!staticLayer || !accentLayer) { staticLayer.reset(); accentLayer.reset(); layerValid = false; return; }
    }
    {
        Canvas s(g, lw, lh, staticLayer.get());
        s.begin(); s.clear(t.bg); s.scale(k, k); drawStatic(s); s.end();
    }
    {
        Canvas a(g, lw, ah, accentLayer.get());
        a.begin(); a.clear(0); a.scale(k, k);
        a.drawPath(band, Paint(t.accent));
        separators(a);
        a.end();
    }
    layerPal = t; layerW = lw; layerH = lh; layerGen = F.gen; layerValid = true;
}

void Painter::separators(Canvas& c) {
    for (int kk = 20; kk < BAND_MAX; kk += 20) { float tt = unit((float)kk); ln(c, bx(tt), by(tt) - 10, bx(tt), by(tt) + 10, t.bg, 3, CAP_BUTT); }
}

void Painter::drawStatic(Canvas& c) {
    text(c, "km/h", 40, 112, F.regular, 21, t.text2, AL_LEFT);
    c.drawPath(band, Paint(t.track));
    c.save();
    c.clipRect(bx(unit(BAND_LABEL_MAX)), 0, 1280, 320);
    c.drawPath(band, Paint(t.divider));
    c.restore();
    separators(c);
    for (int kk = 0; kk <= BAND_MAX; kk += 10) {
        float tt = unit((float)kk), x = bx(tt), y = by(tt);
        bool major = kk % 20 == 0 && kk <= BAND_LABEL_MAX;
        ln(c, x, y - 15, x, y - (major ? 30 : 22), t.tick, major ? 2.f : 1.6f, CAP_BUTT);
        if (major) text(c, std::to_string(kk), x, y - 41, F.regular, 25, t.text, AL_CENTER);
    }
    text(c, "U/min", RPM_X + 14, RPM_Y, F.regular, 26, t.text2, AL_LEFT);
    ln(c, HX0, HY0, HX1, HY0, t.tick, 1.5f, CAP_BUTT);
    for (int i = 0; i <= 6; i++) { float x = HX0 + (HX1 - HX0) * i / 6.f; ln(c, x, HY0, x, HY0 + 6, t.tick, 1.5f, CAP_BUTT); }
    text(c, "\xE2\x88\x92" "30 s", HX0, HY0 + 31, F.regular, 20, t.text2, AL_LEFT);
    text(c, "Jetzt", HX1, HY0 + 31, F.regular, 20, t.text2, AL_RIGHT);
    torqueIcon(c, LD_ICON, LD_Y - 9, t.text2);
    rrect(c, LB0, LD_Y - 14, LB1, LD_Y - 4, 5, t.track);
    c.drawRect(LBZ - 1.5f, LD_Y - 20, LBZ + 1.5f, LD_Y + 2, Paint(t.text2));
    text(c, "Schub", (LB0 + LBZ) / 2, LD_Y + 18, F.regular, 16, t.text2, AL_CENTER);
    text(c, "Zug", LB1, LD_Y + 18, F.regular, 16, t.text2, AL_RIGHT);
    ln(c, 955, 239, 955, 466, t.divider, 1.5f, CAP_BUTT);
    thermo(c, 1012, 254, t.text2);
    pump(c, 1012, 397, t.text2);
    text(c, "Außen", 1040, 262, F.regular, 23, t.text2, AL_LEFT);
    text(c, "Tank", 1040, 405, F.regular, 23, t.text2, AL_LEFT);
    for (int i = 0; i < 4; i++) tile(c, i, t.tile, t.text);
    text(c, host.version, 1240, 705, F.regular, 18, t.text2, AL_RIGHT);
}

void Painter::tile(Canvas& c, int i, uint32_t bgc, uint32_t ic) {
    const float* b = TILES[i];
    rrect(c, b[0], b[1], b[2], b[3], 16, bgc);
    float cx = (b[0] + b[2]) / 2;
    c.save();
    c.scale(36.f / 44.f, 36.f / 44.f, cx, 605);
    tileIcon(c, i, cx, 605, ic);
    c.restore();
    text(c, TILE_LABEL[i], cx, 653, F.regular, 23, t.text, AL_CENTER);
}

// ------------------------------------------------------------------ Tempowarnung (ein Zustand je Bild)
LimitState Painter::limitState() {
    if (previewLimit <= 0) return limitWarn().current(nowE);
    float sp = cd.displaySpeed(nowE);
    LimitState s;
    s.frame = LimitFrame(sp >= 0 ? jround(sp) : MISSING, previewLimit, true);
    s.sign = previewLimit; s.why = "Vorschau";
    return s;
}

// ------------------------------------------------------------------ Drehzahlband (Eigen)
bool Painter::rpmBand(Canvas& c, bool animate, const LimitState& ls) {
    bool valid = cd.g2show(nowE) && cd.rpm >= 0;
    float lv = animate ? live().rpm.at(nowE) : cd.rpm;
    if (std::isnan(lv)) lv = cd.rpm;
    rpmVis = valid ? lv : -1;
    if (valid && animate) paceLive(live().rpm, 0, 1.f / RPM_STEP);
    float sp = cd.displaySpeed(nowE);
    bool spValid = sp >= 0;
    if (spValid && !cd.displaySpeedGps(nowE) && animate) {
        float lsp = live().speed.at(nowE);
        if (!std::isnan(lsp)) { sp = lsp; paceLive(live().speed, PX_PER_KMH, 1.f); }
    }
    float tv = spValid ? unit(sp) : 0;
    fxU = spValid ? tv : -1.f;
    if (spValid) {
        c.save();
        c.clipRect(0, 0, bx(tv), 320);
        if (animate && layerValid && accentLayer) c.drawTexture(accentLayer.get(), 0, 0, 1280, 320, 1, false);
        else { c.drawPath(band, Paint(t.accent)); separators(c); }
        c.restore();
    }
    int L = ls.frame.limit;
    if (ls.frame.warning && L <= BAND_MAX) {
        float tl = unit((float)L), x = bx(tl), y = by(tl);
        uint32_t oc = prefs.overStyle == 1 ? OVER_COLORS[clampIdx(prefs.overColor, 0, 2)][t.night ? 0 : 1] : t.text2;   // v2.6.4
        ln(c, x, y - 12, x, y + 12, oc, 3, CAP_BUTT);
    }
    if (spValid) { float x = bx(tv), y = by(tv); rrect(c, x - 2.5f, y - 14, x + 2.5f, y + 14, 2, t.text); }
    rpmHyst = valid ? hyst(rpmHyst, rpmVis, 10.f, 6.f) : NONE;
    if (valid && rpmHyst != rpmKey) { rpmKey = rpmHyst; rpmStr = fmtGroup(rpmHyst); }
    text(c, valid ? rpmStr : "—", RPM_X, RPM_Y, F.regular, 80, valid ? t.text : t.text2, AL_RIGHT, -2.f);
    return false;
}

// ------------------------------------------------------------------ Tempo + Limit (Eigen)
bool Painter::speed(Canvas& c, bool animate, const LimitState& ls) {
    float sp = cd.displaySpeed(nowE);
    bool gps = cd.displaySpeedGps(nowE);
    if (sp >= 0 && !gps && animate) {
        float lv = live().speed.at(nowE);
        if (!std::isnan(lv)) { sp = lv; paceLive(live().speed, PX_PER_KMH, 1.f); }
    }
    spHyst = sp < 0 ? NONE : hyst(spHyst, sp, 1.f, 0.3f);
    int v = spHyst;
    const LimitFrame& fr = ls.frame;
    bool over = fr.warning;
    if (v != NONE && fr.speed != MISSING) {
        if (over) v = fr.speed;
        else if (fr.limit > 0 && fr.speed <= fr.limit && v > fr.limit) v = fr.limit;
    }
    int L = over ? fr.limit : ls.sign;
    bool showSign = L > 0 && (over || prefs.limitSign != 1) && !(cd.kombiOff && !over);   // v2.8: Elektronik aus -> kein Schild
    std::string s = v == NONE ? "—" : std::to_string(v);
    uint32_t warn = OVER_COLORS[clampIdx(prefs.overColor, 0, 2)][t.night ? 0 : 1];
    bool strong = prefs.overStyle == 1;
    uint32_t numColor = v == NONE ? t.text2 : over && strong ? warn : t.text;
    // v2.6.4 dezent (Standard): Mitte bleibt weiss; Warnfarbe nur als Ring ums Schild. Deutlich: wie bisher.
    if (over && strong && fr.limit <= BAND_MAX) {
        c.save();
        c.clipRect(bx(unit((float)fr.limit)), 0, bx(unit((float)fr.speed)) - 3, 320);
        Paint p(warn);
        c.drawPath(band, p);
        c.restore();
    }
    float tw = measure(c, s, F.bold, 198, -6.f);
    text(c, s, SPX - tw / 2, 424, F.bold, 198, numColor, AL_LEFT, -6.f);
    text(c, gps ? "km/h · GPS" : "km/h", SPX, 479, F.regular, 30, over && strong ? warn : t.text2, AL_CENTER);
    if (over && strong) c.drawRect(SPX - 31, 437.f, SPX + 31, 445.f, Paint(warn));
    if (showSign) sign(c, L, fr.excess, warn, strong, !over && ls.signHeld, ls.zone, fr.kept(L) ? OK_RING[t.night ? 0 : 1] : 0);
    return false;
}

void Painter::sign(Canvas& c, int L, int overBy, uint32_t warn, bool strong, bool held, bool zone, uint32_t ok) {
    if (overBy > 0) ring(c, SGX, 372, strong ? 54.f : 51.f, warn, strong ? 7.f : 3.f);
    else if (ok) ring(c, SGX, 372, 51.f, ok, 3.f);
    circle(c, SGX, 372, 44, SIGN_RING);
    circle(c, SGX, 372, 36, SIGN_IN);
    bool three = L >= 100;
    text(c, std::to_string(L), SGX, three ? 383.f : 386.f, F.bold, three ? 32.f : 40.f, SIGN_NUM, AL_CENTER);
    if (overBy > 0) text(c, "+" + std::to_string(overBy), SGX, strong ? 455.f : 450.f, F.bold, strong ? 26.f : 21.f, strong ? warn : t.text, AL_CENTER);
    else text(c, held ? "OSM ·" : "OSM", SGX, 445, F.regular, 18, t.text2, AL_CENTER);
    if (zone) text(c, "Zone", SGX, 469, F.regular, 18, t.text2, AL_CENTER);
}

// ------------------------------------------------------------------ 30-s-Verlauf
/**
 * Astra-Fix 2 (nativ): Proben inkrementell uebernehmen. Nur neue Proben (Zeit > letzte) werden aus dem
 * Ringpuffer kopiert, veraltete vorn verworfen – statt je Bild bis zu 31,5 s Historie neu zu kopieren.
 */
int Painter::histCopy() {
    int64_t from = nowE - 31500;
    uint64_t ver = car().rpmVersion();
    if (ver < hVer && hVer != ~0ull) hN = 0;                  // Puffer zurueckgesetzt
    if (ver != hVer) {
        int64_t after = hN > 0 ? hT[hN - 1] : from - 1;
        static int64_t nt[Samples::CAP]; static float nv[Samples::CAP];
        int m = car().rpmHistory(after, nt, nv, Samples::CAP, &hVer);
        if (hN + m > Samples::CAP) {
            int drop = hN + m - Samples::CAP;
            if (drop >= hN) hN = 0;                               // m <= CAP: neue Proben passen immer
            else { memmove(hT, hT + drop, (hN - drop) * sizeof(int64_t)); memmove(hV, hV + drop, (hN - drop) * sizeof(float)); hN -= drop; }
        }
        memcpy(hT + hN, nt, m * sizeof(int64_t)); memcpy(hV + hN, nv, m * sizeof(float)); hN += m;
    }
    int drop = 0;
    while (drop < hN && hT[drop] < from) drop++;
    if (drop > 0) { memmove(hT, hT + drop, (hN - drop) * sizeof(int64_t)); memmove(hV, hV + drop, (hN - drop) * sizeof(float)); hN -= drop; }
    int n = hN;
    int64_t lastT = n == 0 ? -1 : hT[n - 1];
    if (lastT != gapStatsFor && (nowE - gapStatsAt >= 1000 || gapStatsAt == 0 || n < 2)) {
        float st[3];
        bool ok = car().rpmStats(nowE, 30000, st);
        gapMaxCached = std::max(1500.f, ok ? st[1] * 1.5f : 1500.f);
        gapStatsFor = lastT; gapStatsAt = nowE;
    }
    return n;
}

static float hx(int64_t ageMs) { return HX1 - (HX1 - HX0) * ageMs / 30000.f; }
static float hy(float rpm) { return HY0 - HH * std::max(0.f, std::min(1.f, rpm / 7000.f)); }

bool Painter::history(Canvas& c) {
    int n = histCopy();
    if (n == 0) return false;
    int64_t q = nowE - nowE % HIST_STEP_MS;
    float gapMax = gapMaxCached;
    if (q != hcNow || n != hcN || hT[0] != hcFirst || hT[n - 1] != hcLast || gapMax != hcGap) {
        hcNow = q; hcN = n; hcFirst = hT[0]; hcLast = hT[n - 1]; hcGap = gapMax;
        hcSeg = 0;
        int i = 0;
        while (i < n) {
            int j = i;
            while (j + 1 < n && hT[j + 1] - hT[j] <= gapMax) j++;
            if (hcSeg == (int)hcLine.size()) { hcLine.emplace_back(); hcArea.emplace_back(); hcDot.push_back(0); hcDot.push_back(0); }
            int kk = hcSeg++;
            if (j > i) {
                Path& hist = hcLine[kk]; Path& area = hcArea[kk];
                hist.reset(); area.reset();
                for (int r = i; r <= j; r++) {
                    float x = hx(q - hT[r]), y = hy(hV[r]);
                    if (r == i) { hist.moveTo(x, y); area.moveTo(x, HY0); area.lineTo(x, y); }
                    else { hist.lineTo(x, y); area.lineTo(x, y); }
                }
                area.lineTo(hx(q - hT[j]), HY0); area.close();
                hcDot[2 * kk] = NAN;
            } else { hcDot[2 * kk] = hx(q - hT[i]); hcDot[2 * kk + 1] = hy(hV[i]); }
            i = j + 1;
        }
    }
    Shader hf = Shader::linear(0, HY0 - HH, 0, HY0, {t.histTop, t.histBot});
    c.save();
    c.clipRect(HX0, HY0 - HH - 12, HX1 + 1, HY0 + 1);
    Paint fp(0xFF000000); fp.shader = &hf;
    Paint sp = Paint::strokeP(t.accent, 3.5f, CAP_ROUND, JOIN_ROUND);
    for (int kk = 0; kk < hcSeg; kk++) {
        if (std::isnan(hcDot[2 * kk])) { c.drawPath(hcArea[kk], fp); c.drawPath(hcLine[kk], sp); }
        else circle(c, hcDot[2 * kk], hcDot[2 * kk + 1], 1.75f, t.accent);
    }
    c.restore();
    int64_t age = nowE - hT[n - 1];
    if (age <= SHOW_1HZ) {
        float x = hx(q - hT[n - 1]), y = hy(hV[n - 1]);
        circle(c, x, y, 8, t.bg); circle(c, x, y, 5.5f, t.accent);
    }
    return true;
}

// ------------------------------------------------------------------ Lastanzeige
bool Painter::load(Canvas& c, bool animate) {
    bool anim = loadStep(animate);
    bool ok = loadOk;
    std::string n = ok ? minusSign(std::to_string(nmHyst)) : "—";
    std::string kw = ok ? minusSign(std::to_string(kwHyst)) : "—";
    text(c, n, LD_NM, LD_Y, F.bold, 30, ok ? t.text : t.text2, AL_RIGHT);
    text(c, kw, LD_KW, LD_Y, F.bold, 30, ok ? t.text : t.text2, AL_RIGHT);
    text(c, "Nm", LD_NM + 5, LD_Y, F.regular, 20, t.text2, AL_LEFT);
    text(c, "kW", LD_KW + 5, LD_Y, F.regular, 20, t.text2, AL_LEFT);
    if (ok || std::fabs(tqVis) > 0.5f) {
        float xv = tqVis >= 0 ? LBZ + (LB1 - LBZ) * std::min(1.f, tqVis / maxTq) : LBZ - (LBZ - LB0) * std::min(1.f, -tqVis / NEG_NM);
        if (std::fabs(xv - LBZ) > 1) rrect(c, std::min(xv, LBZ), LD_Y - 14, std::max(xv, LBZ), LD_Y - 4, 5, tqVis >= 0 ? t.accent : t.hint);
        rrect(c, xv - 2.5f, LD_Y - 20, xv + 2.5f, LD_Y + 2, 2, t.text);
    }
    return anim;
}

bool Painter::loadStep(bool animate) {
    bool ok = torque().valid(nowE);
    TorqueOut to = torque().out();
    float tgt = ok ? to.nm : 0, tgtKw = ok ? to.kw : 0;
    if (std::isnan(tgt)) { tgt = 0; tgtKw = 0; }
    float dt = tqT == 0 || !animate ? 1.f : std::min(0.25f, (nowU - tqT) / 1000.f);
    tqT = nowU;
    float u = 1.f - (float)std::exp(-dt / 0.22f);
    tqVis += (tgt - tqVis) * u; kwVis += (tgtKw - kwVis) * u;
    float dNm = std::fabs(tgt - tqVis), dKw = std::fabs(tgtKw - kwVis);
    if (ok && to.nm > maxTq) maxTq = to.nm;
    if (animate && (dNm > 0.4f || dKw > 0.2f)) pace(dNm / 220.f * std::max(190.f / std::max(1.f, maxTq), 0.7f), std::max(dNm, dKw) / 220.f);
    nmHyst = ok ? hyst(nmHyst, tqVis, 1.f, 3.f) : NONE;
    kwHyst = ok ? hyst(kwHyst, kwVis, 1.f, 0.8f) : NONE;
    loadOk = ok;
    return false;
}

// ------------------------------------------------------------------ rechte Spalte
bool Painter::right(Canvas& c, bool animate) {
    bool g2 = cd.g2show(nowE);
    bool tOk = g2 && !std::isnan(cd.outTemp) && cd.outTemp > -60 && cd.outTemp < 80;
    if (tOk) { int key = jround(cd.outTemp * 10); if (key != tempKey) { tempKey = key; tempStr = minusSign(fmt1(key / 10.f)) + " °C"; } }
    text(c, tOk ? tempStr : "— °C", 1000, 325, F.regular, 57, tOk ? t.text : t.text2, AL_LEFT, -1.f);
    float fuel = g2 && cd.fuel >= 0 && cd.fuel < 120 ? cd.fuel : -1;
    if (fuel >= 0 && jround(fuel) != fuelKey) { fuelKey = jround(fuel); fuelStr = std::to_string(fuelKey) + " L"; }
    text(c, fuel >= 0 ? fuelStr : "— L", 1228, 405, F.regular, 23, fuel >= 0 ? t.text : t.text2, AL_RIGHT);
    float frac = tankStep(fuel, prefs.tankCap, animate);
    bool anim = tankMoving;
    if (frac >= 0) tank(c, frac, animate); else tank(c, -1, false);
    return anim;
}

float Painter::tankStep(float fuel, float cap, bool animate) {
    tankMoving = false;
    if (fuel >= 0 && cap > 0 && fuel <= cap + 3) {
        if (fuel != tankTo) { tankFrom = tankVis < 0 || !animate ? fuel : tankVis; tankTo = fuel; tankAnim = nowU; }
        float u = std::min(1.f, (nowU - tankAnim) / 450.f);
        float e = 1.f - (1.f - u) * (1.f - u);
        tankVis = tankFrom + (tankTo - tankFrom) * e;
        tankMoving = u < 1.f;
        return std::min(1.f, tankVis / cap);
    }
    tankVis = -1; tankTo = -1;
    return -1;
}

void Painter::slosh(bool animate) {
    float dt = slLastT == 0 || !animate ? 0 : std::min(0.07f, (nowU - slLastT) / 1000.f);
    slLastT = nowU;
    float aLong = 0;
    if (cd.g2show(nowE)) { float sl = live().speed.slopePerS(); if (!std::isnan(sl)) aLong = sl / 3.6f; }
    float aLat = cd.fixFresh(3000, nowE) && nowE - cd.latAt < 3000 ? cd.latAcc : 0;
    if (dt > 0) {
        float target = (float)std::atan(aLong / 9.81f * 2.5f);
        float w1 = (float)(2 * M_PI * 0.8), z1 = 0.16f;
        float acc1 = -w1 * w1 * (slTheta - target) - 2 * z1 * w1 * slThetaV;
        slThetaV += acc1 * dt; slTheta += slThetaV * dt;
        slTheta = std::max(-0.38f, std::min(0.38f, slTheta));
        float jerk = (aLong - slLastAcc) / dt, dLat = (aLat - slLastLat) / dt;
        slLastAcc = aLong; slLastLat = aLat;
        float w2 = (float)(2 * M_PI * 1.7), z2 = 0.07f;
        float force = std::max(-40.f, std::min(40.f, jerk * 0.6f + dLat * 0.9f));
        float acc2 = -w2 * w2 * slWave - 2 * z2 * w2 * slWaveV + force;
        slWaveV += acc2 * dt; slWave += slWaveV * dt;
        slWave = std::max(-9.f, std::min(9.f, slWave));
        slPhase += dt * w2;
        bool moving = std::fabs(slThetaV) > 0.002f || std::fabs(slTheta - target) > 0.002f || std::fabs(slWave) > 0.15f || std::fabs(slWaveV) > 0.3f;
        if (moving && animate) pace((std::fabs(slThetaV) + std::fabs(slTheta - target) * w1) * 0.111f + (std::fabs(slWaveV) + std::fabs(slWave) * w2) / 1000.f, 0);
    } else { slLastAcc = aLong; slLastLat = aLat; }
}

/** v2.14: Fluessigkeit mit schwappender Oberflaeche in einem beliebigen Behaelter (clip). Gemeinsam fuer Eigen und Maxim. */
void Painter::liquidFill(Canvas& c, float frac, float l, float tp, float rr, float b, const Path& clip, const Shader& liq, uint32_t surf, bool rectSurface) {
    float cx = (l + rr) / 2, wdt = rr - l;
    float level = b - (b - tp) * frac;
    float kk = (float)std::tan(slTheta);
    // Wellenhoehe relativ zur Behaelterhoehe (Eigen 70 px = wie bisher; flachere Behaelter schwappen entsprechend weniger)
    float wave = slWave * std::min(1.f, (b - tp) / 70.f);
    liquid.reset(); surface.reset();
    const int seg = 24;
    for (int i = 0; i <= seg; i++) {
        float x = l + wdt * i / seg;
        float y = level + kk * (x - cx) + wave * (float)std::cos(M_PI * 2 * (x - l) / wdt) * (float)std::cos(slPhase);
        y = std::max(tp, std::min(b, y));
        if (i == 0) { liquid.moveTo(x, y); surface.moveTo(x, y); } else { liquid.lineTo(x, y); surface.lineTo(x, y); }
    }
    liquid.lineTo(rr, b); liquid.lineTo(l, b); liquid.close();
    c.save();
    c.clipPath(clip);                          // statt Path.op(INTERSECT)
    Paint fp(0xFF000000); fp.shader = &liq;
    c.drawPath(liquid, fp);
    if (rectSurface) { c.restore(); c.save(); c.clipRect(l + 4, tp, rr - 4, b); }
    c.drawPath(surface, Paint::strokeP(surf, 2.5f, CAP_ROUND, JOIN_ROUND));
    c.restore();
}

void Painter::tank(Canvas& c, float frac, bool animate) {
    slosh(animate);
    float r = 14;
    rrect(c, TK_L, TK_T, TK_R, TK_B, r, t.tile);
    if (frac >= 0) {
        Shader liq = Shader::linear(0, TK_T, 0, TK_B, {t.accent2, (t.accent2 & 0x00FFFFFF) | 0x8C000000});
        float in = 3, l = TK_L + in, rr = TK_R - in, tp = TK_T + in, b = TK_B - in;
        if (tankClip.empty()) tankClip.addRoundRect(l, tp, rr, b, r - in, r - in);
        liquidFill(c, frac, l, tp, rr, b, tankClip, liq, t.accent, true);
    }
    srrect(c, TK_L + 1, TK_T + 1, TK_R - 1, TK_B - 1, r - 1, t.track, 2);
}

// ------------------------------------------------------------------ Kacheln
bool Painter::tiles(Canvas& c) {
    bool anim = false;
    for (int i = 0; i < 4; i++) {
        const float* b = TILES[i];
        if (pressed >= 0 && pressed == (int)hits.size()) tile(c, i, t.pressed, t.accent);
        else if (fadeTile == i) {
            float u = std::min(1.f, (nowU - fadeStart) / 120.f);
            tile(c, i, blendColor(t.pressed, t.tile, u), blendColor(t.accent, t.text, u));
            if (u >= 1.f) fadeTile = -1; else anim = true;
        }
        hit(b[0], b[1], b[2], b[3], [this, i] { openTile(i); });
    }
    return anim;
}

void Painter::loadApps() { if (sink) sink(CMD_LOAD_APPS, 0, ""); }

void Painter::openTile(int i) {
    if (i == 3) { mode = APPS; page = 0; loadApps(); return; }
    if (host.target[i].empty()) { pickSlot = i; mode = PICK; page = 0; loadApps(); return; }
    if (sink) sink(CMD_TILE, i, host.target[i]);
}

// ================================================================== Cockpit-Designs
void Painter::ensurePresetLayers(int w, int h) {
    int lw = std::max(1, jround(1280 * k)), lh = std::max(1, jround(720 * k)), ah = std::max(1, jround(320 * k));
    int key = ((F.gen * 10 + style * 2 + (t.night ? 1 : 0)) * 31 + (int)std::hash<std::string>()(host.version)) ^ (lw * 7919);   // v2.9: 5 Designs
    if (psKey == key && psStatic) return;
    if (!psStatic || psStatic->w != lw || psStatic->h != lh) {
        psStatic = g.makeTarget(lw, lh, std::min(4, g.maxSamples));
        psAccent = g.makeTarget(lw, ah, std::min(4, g.maxSamples));
        if (!psStatic || !psAccent) { psStatic.reset(); psAccent.reset(); psKey = -1; return; }   // v2.6.2, s. ensureLayers
    }
    {
        Canvas s(g, lw, lh, psStatic.get());
        s.begin(); s.clear(0xFF000000); s.scale(k, k); ck->drawStatic(s); s.end();
    }
    {
        Canvas a(g, lw, ah, psAccent.get());
        a.begin(); a.clear(0); a.scale(k, k); ck->drawAccent(a); a.end();
    }
    psKey = key;
}

bool Painter::presetHome(Canvas& c, bool animate, bool headless) {
    bool layered = false;
    if (animate && psStatic && psKey != -1) { c.drawTexture(psStatic.get(), 0, 0, 1280, 720, 1, false); layered = true; }
    else ck->drawStatic(c);
    wxAnim = weatherBack(c, animate);    // v2.13: Wetter hinter den Instrumenten
    bool anim = false;
    presetNext = INT64_MAX;
    if (!headless) anim |= presetHeader(c);
    LimitState ls = limitState();
    const LimitFrame& fr = ls.frame;
    bool over = fr.warning;
    int signLimit = over ? fr.limit : ls.sign;
    bool showSign = signVisible(over, prefs.limitSign == 1, signLimit) && !(cd.kombiOff && !over);   // v2.8: Elektronik aus
    bool strong = over && prefs.overStyle == 1;
    int oci = clampIdx(prefs.overColor, 0, 2);
    uint32_t warnArgb = OVER_COLORS[oci][t.night ? 0 : 1];
    if (ls.until > nowE) presetNext = std::min(presetNext, ls.until - nowE + 5);
    bool rpmValid = cd.g2show(nowE) && cd.rpm >= 0;
    float lv = animate ? live().rpm.at(nowE) : cd.rpm;
    if (std::isnan(lv)) lv = cd.rpm;
    rpmVis = rpmValid ? lv : -1;
    // v2.9 Maxim: der Drehzahlbogen bewegt sich raeumlich (Astra: hoechstens 178 Grad * 244 px / 7000 U/min)
    if (rpmValid && animate) paceLive(live().rpm, style == ST_MAXIM ? MAXIM_PX_PER_RPM : 0, 1.f / RPM_STEP);
    rpmHyst = rpmValid ? hyst(rpmHyst, rpmVis, 10.f, 6.f) : NONE;
    float sp = cd.displaySpeed(nowE);
    bool gps = cd.displaySpeedGps(nowE);
    bool spValid = sp >= 0;
    if (spValid && !gps && animate) {
        float lsp = live().speed.at(nowE);
        if (!std::isnan(lsp)) { sp = lsp; paceLive(live().speed, PX_PER_KMH, 1.f); }
    }
    spHyst = spValid ? hyst(spHyst, sp, 1.f, 0.3f) : NONE;
    int v = spHyst; float bandSp = sp;
    if (v != NONE && fr.speed != MISSING) {
        if (over) { v = fr.speed; bandSp = (float)fr.speed; }
        else if (fr.limit > 0 && fr.speed <= fr.limit) { if (v > fr.limit) v = fr.limit; if (bandSp > fr.limit) bandSp = (float)fr.limit; }
    }
    fxU = spValid ? Cockpit::u(bandSp) : -1.f;
    uint32_t mark = oci == 0 ? SIGN_RING : warnArgb;
    ck->band(c, layered ? psAccent.get() : nullptr, spValid, bandSp, over, fr.limit, fr.speed, strong, warnArgb, mark);
    ck->scaleLabels(c, spValid ? 20 * (int)(std::min(180.f, std::max(0.f, bandSp)) / 20.f) : -1);
    ck->tach(c, rpmValid, rpmVis);       // v2.9 Maxim (andere Designs: nichts)
    ck->speed(c, v == NONE ? MISSING : v, gps, strong, warnArgb, over);
    if (showSign) ck->sign(c, signLimit, over ? fr.excess : 0, strong, warnArgb, !over && ls.signHeld, ls.zone,
                           fr.kept(signLimit) ? OK_RING[t.night ? 0 : 1] : 0);
    ck->rpm(c, rpmValid, rpmHyst);
    int n = histCopy();
    if (n > 0) {
        int64_t step = jroundl(30000.0 / ck->histW());
        ck->history(c, nowE - nowE % step, hT, hV, n, gapMaxCached, nowE - hT[n - 1] <= SHOW_1HZ);
        presetNext = std::min(presetNext, step - nowE % step + 1);
    }
    anim |= loadStep(animate);
    ck->load(c, loadOk, nmHyst, kwHyst, tqVis, maxTq, loadOk || std::fabs(tqVis) > 0.5f, t.hint);
    bool g2 = cd.g2show(nowE);
    bool tOk = g2 && !std::isnan(cd.outTemp) && cd.outTemp > -60 && cd.outTemp < 80;
    ck->temp(c, tOk, tOk ? cd.outTemp : 0);
    float fuel = g2 && cd.fuel >= 0 && cd.fuel < 120 ? cd.fuel : -1;
    float frac = tankStep(fuel, prefs.tankCap, animate);
    anim |= tankMoving;
    if (const Cockpit::Vessel* v = ck->vessel()) {   // v2.14 Maxim: Fluessigkeit wie Eigen, Rand + Liter danach
        slosh(animate);
        if (frac >= 0) liquidFill(c, frac, v->l, v->t, v->r, v->b, v->clip, v->liq, v->surface, false);
    }
    ck->tank(c, fuel >= 0 ? jround(fuel) : -1, frac);
    anim |= presetTiles(c);
    return anim;
}

bool Painter::presetHeader(Canvas& c) {
    int64_t min = wallMs() / 60000;
    if (min != clockMin) { clockText = clockNow(); clockMin = min; }
    ck->clock(c, clockText);
    bool anim = slot(c);
    ck->status(c, cd.displayVolt(nowE), t.hint, host.wifi || host.paused, host.vpn, cd.fixFresh(5000, nowE));
    hit(880, 0, 1280, 80, [this] { mode = mode == SETTINGS ? HOME : SETTINGS; });
    return anim;
}

bool Painter::presetTiles(Canvas& c) {
    bool anim = false;
    for (int i = 0; i < 4; i++) {
        const float* b = TILES[i];
        if (pressed >= 0 && pressed == (int)hits.size()) ck->tileOverlay(c, i, 1.f);
        else if (fadeTile == i) {
            float u = std::min(1.f, (nowU - fadeStart) / 120.f);
            ck->tileOverlay(c, i, 1.f - u);
            if (u >= 1.f) fadeTile = -1; else anim = true;
        }
        hit(b[0], b[1], b[2], b[3], [this, i] { openTile(i); });
    }
    return anim;
}

// ================================================================== v2.7 Flow + Garage
void Painter::flowFrame(bool animate) {
    FlowGovernor& gv = flowGovernor();
    bool on = animate || previewFlow != 0;
    fx.caps = on ? flowCaps(prefs.flow, prefs.flowCalm != 0, previewFlow ? 0 : gv.thermal, previewFlow ? (int)FLOW_VIVID : gv.perfCap) : FlowCaps();
    fx.cosmetics = progressCosmetics((uint32_t)prefs.garage, (uint32_t)prefs.garageSeen, (uint32_t)prefs.flowCosOff);
    fx.accent = t.accent; fx.accent2 = t.accent2; fx.track = t.track; fx.night = t.night; fx.light = 0xFFFFFFFF;
    fx.style = style;                    // v2.10: Signatur des sichtbaren Designs
    fx.begin(nowU);
    standOk = standNow(cd, nowE);
    if (mode != fxMode) {
        if (fxMode != -1) fx.pageChanged(mode, mode == HOME);
        else if (mode == HOME && (animate || previewFlow == 3)) fx.intro();   // v2.10: Startsequenz beim Erscheinen
        fxMode = mode;
        if (mode == GARAGE) {
            // Praesentation neuer Freischaltungen genau beim Oeffnen der Garage, danach als gesehen vermerkt
            garageOpen = nowU;
            garageReveal = progressUnseen((uint32_t)prefs.garage, (uint32_t)prefs.garageSeen);
            if (garageReveal && interactive) edit("i:garage_seen=" + std::to_string(prefs.garage & MS_ALL));
        }
    }
    if (interactive) progressStep();
}

void Painter::progressStep() {
    ProgressInput in;
    for (int i = 0; i < 3; i++) if (!host.target[i].empty()) in.targetsSet++;
    in.designsApplied = fxDesignsApplied; fxDesignsApplied = false;
    in.customColor = prefs.accent == ACC_CUSTOM;
    in.diagOpen = mode == DIAG;
    uint32_t n = progressUpdate((uint32_t)prefs.garage, in);
    if (n != (uint32_t)prefs.garage) edit("i:garage=" + std::to_string((int)n));   // nur bei neuem Meilenstein
}

bool Painter::flowHome(Canvas& c, const FlowRail& r, const FlowBar& b, float u) {
    if (!fx.caps.any() && previewFlow == 0) {
        fx.live(-1, NAN, 0, maxTq, false);
        return false;
    }
    float acc = previewFlow == 3 ? previewAccel : flowAccel().value(nowE);
    fx.live(u, acc, tqVis, maxTq, loadOk);
    if (previewFlow == 1 || previewFlow == 2) fx.preview(u, previewFlow == 1 ? 1.9f : -2.2f, previewFlow == 1 ? 160.f : -140.f, b);
    bool a = fx.drawBand(c, r);
    fx.drawTip(c, r);                    // v2.10: Signaturmarke an der Bandspitze
    a |= fx.drawSweep(c, r);
    a |= fx.drawImpulse(c, 640, 497, 70);
    a |= fx.drawLoad(c, b);
    // Spiel-Ebene: v2.15 (Abschnitt 4a) nur noch Herzschlag im Drehzahltakt und Funken; keine Wert-Deltas, keine Kette
    fx.face = &F.bold; fx.bg = t.bg;
    bool g2 = cd.g2show(nowE);
    bool rpmOk = g2 && cd.rpm >= 0 && rpmVis >= 0;
    FlowAnchors an = flowAnchors(style);
    fx.game(rpmVis, rpmOk, u >= 0 ? u * 180.f : -1.f, acc);
    if (previewFlow == 1 || previewFlow == 2) fx.previewGame(an);
    a |= fx.drawGame(c, r, an);
    return a;
}

/** v2.9 Tuerstatus (Astra Rev. 2, Abschnitt 5): Endlage sofort; nur neu geoeffnete Seitentueren bauen einmalig einen
 *  Restwinkel ab (Dezent 4 Grad / 100 ms, Lebendig 8 Grad / 140 ms), nie bei Waerme, reduzierter Bewegung oder im Hintergrund. */
bool Painter::doorStatus(Canvas& c, bool animate, int64_t& next, const Pal* pal, float ox, float oy) {
    // v2.11 (Befund 13): neue Sitzung oder anderes Design/Tag-Nacht -> kein Verlauf, erstes Bild zeigt die Endlage
    if (cd.session != doorSession || fam != doorStyle || t.night != doorNight) {
        resetDoors(); doorSession = cd.session; doorStyle = fam; doorNight = t.night;
    }
    DoorSignal s = DoorSignal::read(cd.doors, cd.lastDoors, cd.lastDoor24, nowE);
    bool motion = animate && fx.caps.slide && flowGovernor().thermal < 2 && fx.caps.level > FLOW_OFF;
    unsigned added = doorLive ? s.addedSince(doorPrev) & 0x0Fu : 0u;
    doorPrev = s; doorLive = animate;
    float angle[4] = {0, 0, 0, 0};
    bool moving = false;
    for (int i = 0; i < 4; i++) {
        if (!(s.open & (1u << i))) { doorAmp[i] = 0; continue; }
        if ((added & (1u << i)) && motion) {
            bool vivid = fx.caps.level >= FLOW_VIVID;
            doorStart[i] = nowU; doorAmp[i] = vivid ? 8.f : 4.f; doorDur[i] = vivid ? 140.f : 100.f;
        }
        if (doorAmp[i] <= 0) continue;
        if (!motion) { doorAmp[i] = 0; continue; }   // Sperre / unterbrochene Sitzung: Endlage
        float u = std::min(1.f, std::max(0.f, (nowU - doorStart[i]) / doorDur[i]));
        float r = 1.f - u;
        angle[i] = doorAmp[i] * r * r * r;
        if (u >= 1.f) doorAmp[i] = 0; else moving = true;
    }
    doorGlyph.draw(c, pal ? *pal : t, s.open, s.stale(), moving ? angle : nullptr, ox, oy);
    if (s.nextMs > 0) next = std::min<int64_t>(next, s.nextMs + 1);
    return moving;
}

bool Painter::weatherBack(Canvas& c, bool animate) {
    bool preview = previewWeather >= 0 || !std::isnan(previewTemp);
    float dens = 0;
    if (prefs.weatherFx && (animate || preview)) {
        FlowGovernor& gv = flowGovernor();
        int th = preview ? 0 : gv.thermal;
        if (prefs.flowCalm || th >= 3) dens = 0;                                  // Bewegung reduzieren / SEVERE: aus
        else dens = (th == 2 || th < 0 || (!preview && gv.perfCap < FLOW_VIVID)) ? 0.5f : 1.f;
    }
    WeatherInfo w = host.wx;
    if (previewWeather >= 0) {
        w = WeatherInfo(); w.valid = true; w.code = previewWeather; w.day = !t.night; w.cloud = 80; w.wind = 18; w.windDir = 250;
        w.rain = previewWeather >= 61 ? 4 : 0; w.snow = previewWeather >= 71 && previewWeather <= 86 ? 1.5f : 0;
    }
    bool g2 = cd.g2show(nowE);
    float temp = !std::isnan(previewTemp) ? previewTemp : g2 && !cd.kombiOff && !std::isnan(cd.outTemp) && cd.outTemp > -60 && cd.outTemp < 80 ? cd.outTemp : NAN;
    float kmh = cd.displaySpeed(nowE);
    float heading = cd.fixFresh(3000, nowE) && cd.gpsSpeed >= 10 && cd.gpsBearing >= 0 ? cd.gpsBearing : -1.f;
    if (preview) wx.reset();
    wx.step(preview ? nowU : nowU, w, dens, kmh, heading, temp, t.night);
    if (preview) wx.prewarm(1.6f, nowU);
    return wx.draw(c, fam);                              // v2.19 (9.5): Partikelstil je Familie
}

void Painter::standEdit(const std::string& spec) {
    standOk = standNow(car().snapshot(), elapsed());     // v2.11 (Befund 08): beim Loslassen erneut pruefen
    if (standOk) edit(spec);
}

void Painter::frameCost(float ms) { flowGovernor().frame(ms, flowDrew, fx.caps.level, uptime()); }

// ================================================================== Touch
void Painter::down(float x, float y) {
    tapX = x; tapY = y;
    // 2.21: Tipp-Regel der Karte (Weg < 9 RP, bis 320 ms, kein zweiter Finger)
    touchDownAt = uptime(); touchDownX = touchUpX = x; touchDownY = touchUpY = y; multiTouch = false;
    mapPan(0, x, y);
    // v2.15 Fahrtenbuch: Scrollen ab 12 px (Liste, Ereignisse, Messwerte), Cursor im Verlauf
    dragKind = 0; dragY0 = y;
    // v2.19: Fahrtenbuch im verkleinerten Seitenbehaelter (Systemleiste) – Beruehrung in Seitenkoordinaten
    if (mode == TRIPS || mode == TRIP) { x = (x - hox) / hs; y = (y - hoy) / hs; dragY0 = y; }
    if (mode == TRIPS) dragS0 = tripScroll;
    else if (mode == VERSIONS) dragS0 = verScroll;
    else if (mode == TRIP && tripSheet) dragS0 = tripSheetScroll;
    else if (mode == TRIP && tripTab == 2) dragS0 = tripEvScroll;
    else if (mode == TRIP && tripTab == 3) dragS0 = tripMwScroll;
    if (mode == TRIP && tripTab == 1 && !trip.P.empty() && x >= 72 && x <= 82 + tripB() - 52 + 10 && y >= 191 && y <= 444) {
        dragKind = 2;
        const TripSeries& s = trip.P[clampv(tripSeries, 0, (int)trip.P.size() - 1)];
        tripCursorMs = (int64_t)(std::max(0.f, std::min(1.f, (x - 82) / (tripB() - 52))) * s.dur);
        tripAskWindow(tripCursorMs);
    }
    if (mode == TRIP && tripTab == 3 && !trip.P.empty() && x >= 630 && x <= 90 + tripB() && y >= 130 && y <= 190) {
        dragKind = 3;
        tripCursorMs = (int64_t)(std::max(0.f, std::min(1.f, (x - 640) / (80 + tripB() - 640))) * trip.P[0].dur);
    }
    if (mode == TRIPS || mode == TRIP) { x = hox + x * hs; y = hoy + y * hs; }
    pressed = hitIndex(x, y);
    if (pressed >= 0) { const Hit& h = hits[pressed]; fx.press(h.l, h.t, h.r, h.b, x, y, uptime()); }
    dragSlider = mode == THEME ? sliderAt(x, y) : -1;
    dragNight = t.night;
    if (dragSlider >= 0) { setSlider(dragSlider, x); pressed = -1; }
    fadeTile = -1;
}

bool Painter::drag(float x, float y) {
    touchUpX = x; touchUpY = y;
    if (mode == MAP && mapPan(1, x, y)) return true;               // 2.21: ein Finger verschiebt nur im Vollbild
    if (mode == TRIPS || mode == TRIP) { x = (x - hox) / hs; y = (y - hoy) / hs; }
    if (mode == TRIP && tripSheet && (dragKind == 1 || std::fabs(y - dragY0) > 12)) {   // v2.19 Quellenblatt scrollt, schliesst nie
        dragKind = 1; pressed = -1;
        tripSheetScroll = std::max(0.f, std::min(tripSheetMax, dragS0 - (y - dragY0)));
        return true;
    }
    if (dragKind == 2 && mode == TRIP && !trip.P.empty()) {
        const TripSeries& s = trip.P[clampv(tripSeries, 0, (int)trip.P.size() - 1)];
        tripCursorMs = (int64_t)(std::max(0.f, std::min(1.f, (x - 82) / (tripB() - 52))) * s.dur);
        tripAskWindow(tripCursorMs);
        pressed = -1;
        return true;
    }
    if (dragKind == 3 && mode == TRIP && !trip.P.empty()) {
        tripCursorMs = (int64_t)(std::max(0.f, std::min(1.f, (x - 640) / (80 + tripB() - 640))) * trip.P[0].dur);
        pressed = -1;
        return true;
    }
    if ((mode == TRIPS || mode == VERSIONS || (mode == TRIP && (tripTab == 2 || tripTab == 3))) && (dragKind == 1 || std::fabs(y - dragY0) > 12)) {
        dragKind = 1; pressed = -1;                               // Tap nur nach Loslassen auf derselben ID
        float v = dragS0 - (y - dragY0);
        if (mode == VERSIONS) verScroll = v;
        else if (mode == TRIPS) tripScroll = v; else if (tripTab == 2) tripEvScroll = v; else tripMwScroll = v;
        return true;
    }
    if (dragSlider < 0 || mode != THEME) return false;
    tapX = x; setSlider(dragSlider, x);
    return true;
}

void Painter::release(bool fire) {
    dragSlider = -1;
    mini.panning = false; mini.panArmed = false;
    if (dragKind == 1 && mode == TRIPS) {                          // auf ganze Zeilen einrasten
        float rowH = tripRowH();
        tripScroll = std::max(0.f, std::round(tripScroll / rowH) * rowH);
    }
    dragKind = 0;
    int i = pressed;
    pressed = -1;
    if (i < 0 || i >= (int)hits.size()) return;
    if (mode == HOME) {
        for (int q = 0; q < 4; q++) {
            float l, tp, r, b; tileRect3(fam, q, l, tp, r, b);
            if (l == hits[i].l && tp == hits[i].t) { fadeTile = q; fadeStart = uptime(); }
        }
    }
    if (fire) { auto a = hits[i].a; if (a) a(); }
}

bool Painter::back() {
    if (mode == HOME) return false;
    if (mode == MAP && mapSources) { mapSources = false; return true; }
    if (mode == MAP) { closeMap(); return true; }               // 2.21: Rueckweg mit demselben 150-ms-Wechsel
    if (mode == TRIP) {                                            // Zurueck schliesst Blatt/Vergroesserung, dann die Liste
        if (tripSheet) tripSheet = 0;
        else if (tripBig) tripBig = false;
        else { mode = TRIPS; if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), ""); }
        return true;
    }
    mode = mode == MYDESIGNS || mode == THEME ? DESIGNS : mode == DIAG || mode == PICK || mode == DESIGNS || mode == GARAGE || mode == TRIPS || mode == VERSIONS ? SETTINGS : HOME;
    return true;
}

}  // namespace k706
