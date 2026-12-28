// Unterseiten des Painters (Apps/Ziel waehlen, Einstellungen, Theme-Editor, Cockpit-Designs, Diagnose) und Eigen-Symbole.
#include <cstdio>
#include "emblem.h"
#include "k706.h"
#include "painter.h"
#include "torque.h"

namespace k706 {

static const char* const TILE_LABEL[4] = {"Browser", "Grokbot", "YouTube", "Apps"};
static const char* const THEME_NAMES[3] = {"Auto", "Hell", "Dunkel"};
static const float SL_X0 = 800, SL_X1 = 1212, SL_Y0 = 428, SL_DY = 62;
static int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t withAlphaF(uint32_t c, float a) { return (c & 0x00FFFFFF) | ((uint32_t)clampI((int)(a * 255 + 0.5f), 0, 255) << 24); }
static size_t u8len(const char* s) { size_t n = 0; for (; *s; s++) if ((*s & 0xC0) != 0x80) n++; return n; }

// ------------------------------------------------------------------ App-Raster (5 x 3)
void Painter::appGrid(Canvas& c) {
    subHeader(c, mode == PICK ? std::string("Ziel für ") + TILE_LABEL[clampI(pickSlot, 0, 3)] : "Apps", [this] { mode = mode == PICK ? SETTINGS : HOME; });
    auto l = host.apps;
    if (!l) { text(c, "Apps werden geladen …", 640, 360, F.regular, 24, t.text2, AL_CENTER); return; }
    if (host.appsGen != appIconsGen) { appIcons.assign(l->size(), nullptr); appIconsGen = host.appsGen; }
    int per = 15, pages = std::max(1, ((int)l->size() + per - 1) / per);
    page = std::min(page, pages - 1);
    for (int i = 0; i < per; i++) {
        int idx = page * per + i;
        if (idx >= (int)l->size()) break;
        const AppEntry& ri = (*l)[idx];
        float x = 40 + (i % 5) * 244.f, y = 108 + (i / 5) * 176.f;
        bool pr = pressed == (int)hits.size();
        rrect(c, x, y, x + 224, y + 160, 21, pr ? t.pressed : t.tile);
        if (ri.iconArgb && ri.iconW > 0 && ri.iconH > 0) {
            if (!appIcons[idx]) appIcons[idx] = g.makeTexture(ri.iconW, ri.iconH, ri.iconArgb->data(), false, true);
            c.drawTexture(appIcons[idx].get(), x + 84, y + 30, x + 140, y + 86, 1, true);
        } else if (ri.pkg == "k706.mag") {
            rrect(c, x + 84, y + 30, x + 140, y + 86, 14, 0xFF121212);
            text(c, "M", x + 112, y + 69, F.bold, 30, t.accent, AL_CENTER);
        }
        text(c, cut(c, ri.label.empty() ? ri.pkg : ri.label, 200, F.regular, 22), x + 112, y + 128, F.regular, 22, t.text, AL_CENTER);
        std::string pkg = ri.pkg, key = ri.key;
        hit(x, y, x + 224, y + 160, [this, pkg, key] {
            if (mode == PICK) {
                if (sink) sink(CMD_PICK_SET, pickSlot, pkg);
                host.target[clampI(pickSlot, 0, 2)] = pkg;
                mode = SETTINGS;
            } else {
                mode = HOME;
                if (sink) sink(CMD_LAUNCH, 0, key);
            }
        });
    }
    if (pages > 1) {
        navBtn(c, 520, true, page > 0, [this] { page = std::max(0, page - 1); });
        text(c, std::to_string(page + 1) + " / " + std::to_string(pages), 640, 681, F.regular, 24, t.text2, AL_CENTER);
        int last = pages - 1;
        navBtn(c, 680, false, page < last, [this, last] { page = std::min(last, page + 1); });
    }
}

void Painter::navBtn(Canvas& c, float x, bool left, bool on, std::function<void()> a) {
    rrect(c, x, 636, x + 80, 712, 21, pressed == (int)hits.size() ? t.pressed : t.tile);
    float cx = x + 40, d = left ? 1.f : -1.f;
    uint32_t col = on ? t.text : t.track;
    ln(c, cx + 6 * d, 662, cx - 6 * d, 674, col, 3.5f);
    ln(c, cx - 6 * d, 674, cx + 6 * d, 686, col, 3.5f);
    hit(x, 636, x + 80, 712, on ? a : [] {});
}

void Painter::subHeader(Canvas& c, const std::string& title, std::function<void()> back) {
    c.drawRect(24, 0, 860, 80, Paint(t.bg));
    if (pressed == (int)hits.size()) rrect(c, 24, 8, 96, 80, 21, t.pressed);
    ln(c, 66, 30, 54, 44, t.text, 3.5f); ln(c, 54, 44, 66, 58, t.text, 3.5f);
    hit(24, 8, 96, 80, back);
    text(c, title, 112, 54, F.bold, 28, t.text, AL_LEFT);
}

// ------------------------------------------------------------------ Einstellungen
void Painter::settings(Canvas& c) {
    subHeader(c, "Einstellungen", [this] { mode = HOME; });
    int acc = clampI(prefs.accent, 0, NACCENTS - 1), surf = clampI(prefs.surface, 0, NSURF - 1);
    group(c, 40, 108, 632, 356, "Anzeige");
    static const char* const opts[3] = {"Auto", "Dunkel", "Hell"}; static const int val[3] = {0, 2, 1};
    for (int i = 0; i < 3; i++) {
        float x = 64 + i * 184.f; int v = val[i]; bool on = prefs.theme == v;
        rrect(c, x, 160, x + 168, 224, 18, on ? t.accent : t.bg);
        text(c, opts[i], x + 84, 202, F.regular, 28, on ? t.bg : t.text, AL_CENTER);
        hit(x, 160, x + 168, 224, [this, v] { edit("i:theme=" + std::to_string(v)); });
    }
    rrect(c, 64, 248, 608, 328, 18, t.bg);
    rrect(c, 84, 266, 128, 310, 12, t.accent);
    rrect(c, 140, 266, 184, 310, 12, t.tile);
    text(c, "Theme-Editor", 204, 284, F.regular, 26, t.text, AL_LEFT);
    std::string sub = style != ST_CUSTOM ? styleName(style) + " · " + (t.night ? "Nacht" : "Tag")
                                         : std::string(ACCENT_NAMES[acc]) + " · " + SURFACE_NAMES[t.night ? 0 : 1][surf];
    text(c, sub, 204, 312, F.regular, 20, t.text2, AL_LEFT);
    text(c, "›", 584, 302, F.regular, 36, t.accent, AL_RIGHT);
    hit(64, 248, 608, 328, [this] { mode = THEME; });
    group(c, 40, 372, 632, 620, "Startziele");
    for (int i = 0; i < 3; i++) {
        float y = 422 + i * 66.f;
        rrect(c, 64, y, 608, y + 60, 16, t.bg);
        text(c, TILE_LABEL[i], 88, y + 39, F.regular, 24, t.text2, AL_LEFT);
        const std::string& p = host.target[i];
        std::string lab = p.empty() ? "nicht zugeordnet" : host.targetLabel[i].empty() ? p : host.targetLabel[i];
        text(c, cut(c, lab, 300, F.regular, 26), 584, y + 40, F.regular, 26, p.empty() ? t.hint : t.text, AL_RIGHT);
        hit(64, y, 608, y + 60, [this, i] { pickSlot = i; mode = PICK; page = 0; loadApps(); });
    }
    group(c, 648, 108, 1240, 360, "Fahrzeugdaten");
    float y = 196;
    char tank[48]; snprintf(tank, sizeof tank, "Kapazität %.0f L", (double)prefs.tankCap);
    line(c, 672, y, "Drehmoment", host.setTorque);
    line(c, 672, y + 48, "Modell", host.setModel);
    line(c, 672, y + 96, "Tank", tank);
    // v2.8: Displayhelligkeit folgt dem Dimmer der Kombi-Beleuchtung (CAN 0x14); aus = Android-Helligkeit unberuehrt
    {
        float by = y + 144, cy = by - 8, x1 = 1216, x0 = 1148;
        bool v = prefs.dimFollow;
        if (pressed == (int)hits.size()) rrect(c, 660, by - 34, 1232, by + 14, 14, t.pressed);
        text(c, "Helligkeit", 672, by, F.regular, 22, t.text2, AL_LEFT);
        text(c, cut(c, v ? (host.setDim.empty() ? "Kombi-Dimmer" : host.setDim) : "Android (nicht gekoppelt)", 316, F.regular, 26), 816, by,
             F.regular, 26, v ? t.text : t.text2, AL_LEFT);
        rrect(c, x0, cy - 16, x1, cy + 16, 16, v ? t.accent : t.track);
        circle(c, v ? x1 - 16 : x0 + 16, cy, 12, v ? t.bg : t.text2);
        hit(660, by - 34, 1232, by + 14, [this, v] { edit(std::string("b:dim_follow=") + (v ? "0" : "1")); });
    }
    group(c, 648, 376, 1240, 620, "Datenquellen");
    line(c, 672, 456, "Karte", "© OpenStreetMap contributors");
    line(c, 672, 496, "Stand", host.setStand);
    // v2.13: Wettereffekte an/aus (Open-Meteo an der gerundeten GPS-Position, Frost aus der CAN-Aussentemperatur)
    {
        float by = 546, cy = by - 8, x1 = 1216, x0 = 1148;
        bool v = prefs.weatherFx;
        if (pressed == (int)hits.size()) rrect(c, 660, by - 34, 1232, by + 14, 14, t.pressed);
        text(c, "Wetter", 672, by, F.regular, 22, t.text2, AL_LEFT);
        std::string st = !v ? "Effekte aus" : prefs.flowCalm ? "aus (Bewegung reduziert)" : host.setWeather.empty() ? "Effekte an" : host.setWeather;
        text(c, cut(c, st, 316, F.regular, 26), 816, by, F.regular, 26, v ? t.text : t.text2, AL_LEFT);
        rrect(c, x0, cy - 16, x1, cy + 16, 16, v ? t.accent : t.track);
        circle(c, v ? x1 - 16 : x0 + 16, cy, 12, v ? t.bg : t.text2);
        hit(660, by - 34, 1232, by + 14, [this, v] { edit(std::string("b:weather_fx=") + (v ? "0" : "1")); });
    }
    text(c, "OSM: ODbL 1.0 · Wetter: Open-Meteo.com (CC BY 4.0)", 672, 586, F.regular, 18, t.text2, AL_LEFT);
    text(c, "Tempolimit = Kartenschätzung, Verkehrszeichen gelten.", 672, 610, F.regular, 18, t.text2, AL_LEFT);
    button(c, 856, 636, 1236, 712, "Diagnose", 26, [this] { mode = DIAG; });
    button(c, 40, 636, 440, 712, "Android-Einstellungen", 24, [this] { mode = HOME; if (sink) sink(CMD_ANDROID_SETTINGS, 0, ""); });
    // v2.7: Meine Garage (Flow-Stufe, Abzeichen); Markierung bei ungesehenen Freischaltungen
    button(c, 456, 636, 840, 712, "Meine Garage · " + std::to_string(progressCount((uint32_t)prefs.garage)) + "/" + std::to_string(MS_COUNT), 26,
           [this] { mode = GARAGE; });
    if (progressUnseen((uint32_t)prefs.garage, (uint32_t)prefs.garageSeen)) unseenDot(c, 826, 650);
}

// ------------------------------------------------------------------ Farbwaehler
int Painter::sliderAt(float x, float y) const {
    if (x < SL_X0 - 24 || x > SL_X1 + 24) return -1;
    for (int i = 0; i < 3; i++) { float sy = SL_Y0 + i * SL_DY; if (y >= sy - 6 && y < sy + 46) return i; }
    return -1;
}

void Painter::setSlider(int i, float x) {
    float f = std::max(0.f, std::min(1.f, (x - SL_X0) / (SL_X1 - SL_X0)));
    float hsv[3]; colorToHSV(prefs.accentCustom, hsv);
    if (i == 0) hsv[0] = f * 359.9f; else hsv[i] = f;
    int32_t col = (int32_t)hsvToColor(hsv);
    edit("i:accent_custom=" + std::to_string(col) + ";i:accent=" + std::to_string(ACC_CUSTOM) + (dragNight ? ";i:cockpit_night=0" : ";i:cockpit_day=0"));
}

// ------------------------------------------------------------------ Theme-Editor
void Painter::themeEditor(Canvas& c) {
    subHeader(c, "Theme-Editor", [this] { mode = SETTINGS; });
    int acc = clampI(prefs.accent, 0, NACCENTS - 1), surf = clampI(prefs.surface, 0, NSURF - 1);
    int ni = t.night ? 0 : 1;
    bool preset = style != ST_CUSTOM;
    std::string slotKey = t.night ? "cockpit_night" : "cockpit_day";
    group(c, 40, 108, 632, 252, "Modus");
    text(c, styleName(style), 605, 148, F.medium, 21, preset ? t.accent : t.text2, AL_RIGHT);
    static const char* const opts[3] = {"Auto", "Dunkel", "Hell"}; static const int val[3] = {0, 2, 1};
    for (int i = 0; i < 3; i++) {
        float x = 64 + i * 184.f; int v = val[i]; bool on = prefs.theme == v;
        rrect(c, x, 164, x + 168, 228, 18, on ? t.accent : t.bg);
        text(c, opts[i], x + 84, 206, F.regular, 28, on ? t.bg : t.text, AL_CENTER);
        hit(x, 164, x + 168, 228, [this, v] { edit("i:theme=" + std::to_string(v)); });
    }
    group(c, 40, 268, 632, 620, preset ? "Fläche · Auswahl aktiviert Eigen" : std::string("Fläche (") + (t.night ? "Dunkel" : "Hell") + ")");
    for (int i = 0; i < NSURF; i++) {
        float y = 322 + i * 55.f;
        const uint32_t* f = SURFACES[ni][i];
        bool on = i == surf && !preset;
        rrect(c, 64, y, 608, y + 48, 14, f[0]);
        rrect(c, 80, y + 8, 220, y + 40, 9, f[1]);
        rrect(c, 96, y + 21, 184, y + 29, 4, t.accent);
        text(c, SURFACE_NAMES[ni][i], 248, y + 33, F.regular, 24, t.night ? 0xFFF6F8F9 : 0xFF142025, AL_LEFT);
        if (on) {
            srrect(c, 62, y - 2, 610, y + 50, 16, t.accent, 4);
            text(c, "✓", 584, y + 35, F.regular, 24, t.accent, AL_RIGHT);
        }
        hit(64, y, 608, y + 48, [this, i, slotKey] { edit("i:surface=" + std::to_string(i) + ";i:" + slotKey + "=0"); });
    }
    text(c, "Über Limit", 64, 576, F.regular, 20, t.text2, AL_LEFT);
    int oc = clampI(prefs.overColor, 0, 2);
    for (int i = 0; i < 3; i++) {
        float x = 176 + i * 58.f;
        circle(c, x + 22, 570, 18, OVER_COLORS[i][t.night ? 0 : 1]);
        if (i == oc) ring(c, x + 22, 570, 24, t.text, 3);
        hit(x - 4, 544, x + 48, 598, [this, i] { edit("i:over_color=" + std::to_string(i)); });
    }
    bool onlyOver = prefs.limitSign == 1, strong = prefs.overStyle == 1;
    rrect(c, 356, 548, 476, 594, 14, t.bg);
    text(c, onlyOver ? "Nur drüber" : "Schild ein", 416, 578, F.regular, 20, t.text, AL_CENTER);
    hit(356, 548, 476, 594, [this] { edit(std::string("i:limit_sign=") + (prefs.limitSign == 1 ? "0" : "1")); });
    rrect(c, 488, 548, 608, 594, 14, t.bg);
    text(c, strong ? "Deutlich" : "Dezent", 548, 578, F.regular, 20, t.text, AL_CENTER);
    hit(488, 548, 608, 594, [this] { edit(std::string("i:over_style=") + (prefs.overStyle == 1 ? "0" : "1")); });
    uint32_t custom = prefs.accentCustom;
    group(c, 648, 108, 1240, 620, preset ? "Akzentfarbe · Auswahl aktiviert Eigen" : "Akzentfarbe · Band, Kurve, Tank, Regler");
    for (int i = 0; i < NACCENTS; i++) {
        int col = i % 4, row = i / 4;
        float x = 672 + col * 140.f, y = 164 + row * 108.f;
        bool on = i == acc && !preset;
        rrect(c, x, y, x + 128, y + 98, 16, t.bg);
        rrect(c, x + 14, y + 14, x + 114, y + 52, 12, accentColor(i, t.night, custom));
        float sz = u8len(ACCENT_NAMES[i]) > 10 ? 16.f : 18.f;
        text(c, cut(c, ACCENT_NAMES[i], 122, F.regular, sz), x + 64, y + 82, F.regular, sz, on ? t.text : t.text2, AL_CENTER);
        if (on) srrect(c, x - 2, y - 2, x + 130, y + 100, 18, t.text, 4);
        hit(x, y, x + 128, y + 98, [this, i, slotKey] { edit("i:accent=" + std::to_string(i) + ";i:" + slotKey + "=0"); });
    }
    float hsv[3]; colorToHSV(custom, hsv);
    text(c, "Eigene Farbe", 672, 410, F.regular, 20, t.text2, AL_LEFT);
    rrect(c, 1112, 388, 1216, 418, 10, custom | 0xFF000000);
    char hex[16]; snprintf(hex, sizeof hex, "#%06X", (unsigned)(custom & 0xFFFFFF));
    text(c, hex, 1100, 410, F.regular, 18, t.text2, AL_RIGHT);
    static const char* const sl[3] = {"Farbton", "Sättigung", "Helligkeit"};
    for (int i = 0; i < 3; i++) {
        float y = SL_Y0 + i * SL_DY;
        text(c, sl[i], 672, y + 27, F.regular, 20, t.text2, AL_LEFT);
        int n = i == 0 ? 7 : 2;
        Shader s; s.kind = Shader::LINEAR; s.x0 = SL_X0; s.y0 = 0; s.x1 = SL_X1; s.y1 = 0; s.n = n;
        for (int j = 0; j < n; j++) {
            float f = j / (float)(n - 1);
            float h3[3];
            if (i == 0) { h3[0] = f * 360.f; h3[1] = 1; h3[2] = 1; }
            else if (i == 1) { h3[0] = hsv[0]; h3[1] = f; h3[2] = std::max(hsv[2], 0.35f); }
            else { h3[0] = hsv[0]; h3[1] = hsv[1]; h3[2] = f; }
            s.colors[j] = hsvToColor(h3); s.pos[j] = f;
        }
        Paint fp(0xFF000000); fp.shader = &s;
        c.drawRoundRect(SL_X0, y + 6, SL_X1, y + 34, 14, 14, fp);
        float v = i == 0 ? hsv[0] / 360.f : hsv[i];
        float kx = SL_X0 + (SL_X1 - SL_X0) * v;
        circle(c, kx, y + 20, 17, 0xFFFFFFFF);
        ring(c, kx, y + 20, 17, 0xFF142025, 3);
    }
    button(c, 40, 636, 232, 712, "Standard", 24, [this] {
        edit("i:accent=0;i:surface=0;i:theme=0;-accent_custom;-oem_logo;-over_color;-over_tol;-over_style;-limit_sign;-cockpit_day;-cockpit_night");
    });
    button(c, 248, 636, 440, 712, "Designs", 24, [this] { openDesigns(); });
    bool lg = prefs.oemLogo;
    rrect(c, 456, 636, 840, 712, 21, pressed == (int)hits.size() ? t.pressed : t.tile);
    drawEmblem(c, 494, 674, 40, t.night ? 0xF6F8F9 : 0x142025, lg ? (t.night ? 0.80f : 0.70f) : 0.25f);
    text(c, "Herstellerlogo", 528, 683, F.regular, 26, t.text, AL_LEFT);
    rrect(c, 740, 656, 812, 692, 18, lg ? t.accent : t.track);
    circle(c, lg ? 794.f : 758.f, 674, 13, lg ? t.bg : t.text2);
    hit(456, 636, 840, 712, [this] { edit(std::string("b:oem_logo=") + (prefs.oemLogo ? "0" : "1")); });
    button(c, 856, 636, 1236, 712, "Fertig", 26, [this] { mode = SETTINGS; });
}

// ------------------------------------------------------------------ Cockpit-Designs
void Painter::openDesigns() {
    draftDay = styleSanitize(prefs.cockpitDay);
    draftNight = styleSanitize(prefs.cockpitNight);
    mode = DESIGNS;
}

/** Miniaturen 208 x 117 (Faktor 0.1625, Astra Rev. 02) als FBO-Texturen; eine je Bild, damit kein Bild lange dauert.
 *  Schluessel: Materialgeneration (Schriften, Strecke), Logo, Version, Zielgroesse. @return true = weitere ausstehend. */
bool Painter::ensureThumbs() {
    int tw = std::max(1, jround(208 * k)), th = std::max(1, jround(117 * k));
    size_t key = (((size_t)F.gen * 2 + (prefs.oemLogo ? 1 : 0)) * 1000003u + (size_t)tw) * 31u + std::hash<std::string>()(host.version) + 1;
    if (thumbFor != key) { for (auto& tt : thumbs) tt.reset(); thumbFor = key; }
    for (int st = 1; st < ST_COUNT; st++) for (int n = 0; n < 2; n++) {
        int idx = st * 2 + n;
        if (thumbs[idx]) continue;
        TexRef tex = g.makeTarget(tw, th, std::min(4, g.maxSamples));
        if (!tex) return false;                  // v2.6.2: unvollstaendiges FBO (g.fboError) -> ohne Miniatur
        Canvas cv(g, tw, th, tex.get());
        cv.begin(); cv.clear(0); cv.scale(0.1625f * k, 0.1625f * k);
        Cockpit(g, F, st, n == 1, PAL_PRESET[st][n], host.version).preview(cv, prefs.oemLogo);
        cv.end();
        thumbs[idx] = tex;
        for (int q = idx + 1; q < 10; q++) if (!thumbs[q]) return true;
        return false;
    }
    return false;
}

std::string Painter::styleName(int i) const {
    i = clampI(i, 0, ST_COUNT - 1);
    return host.styleNames[i].empty() ? STYLE_NAMES[i] : host.styleNames[i];
}

void Painter::designs(Canvas& c, bool headless) {
    if (!headless) {
        if (pressed == (int)hits.size()) rrect(c, 24, 8, 96, 80, 21, t.pressed);
        ln(c, 66, 30, 54, 44, t.text, 3.5f); ln(c, 54, 44, 66, 58, t.text, 3.5f);
        hit(24, 8, 96, 80, [this] { mode = THEME; });
        text(c, "Cockpit-Designs", 112, 54, F.bold, 28, t.text, AL_LEFT);
        text(c, std::string(THEME_NAMES[clampI(prefs.theme, 0, 2)]) + " · Vorschau", 1236, 52, F.regular, 22, t.text2, AL_RIGHT);
    }
    designRow(c, 136, false);
    designRow(c, 410, true);
    rrect(c, 40, 636, 440, 712, 21, pressed == (int)hits.size() ? t.pressed : t.tile);
    text(c, "Abbrechen", 240, 684, F.regular, 26, t.text, AL_CENTER);
    hit(40, 636, 440, 712, [this] { mode = THEME; });
    // v2.9: eigene Designs speichern, umbenennen, loeschen (Auswahl bleibt bis "Uebernehmen" ein Entwurf)
    rrect(c, 456, 636, 840, 712, 21, pressed == (int)hits.size() ? t.pressed : t.tile);
    text(c, "Meine Designs · " + std::to_string(host.myDesigns.size()), 648, 684, F.regular, 26, t.text, AL_CENTER);
    hit(456, 636, 840, 712, [this] { delArm = -1; mode = MYDESIGNS; });
    rrect(c, 856, 636, 1240, 712, 21, pressed == (int)hits.size() ? blendColor(t.accent, t.bg, 0.25f) : t.accent);
    text(c, "Übernehmen", 1048, 684, F.bold, 26, t.bg, AL_CENTER);
    hit(856, 636, 1240, 712, [this] {
        edit("i:cockpit_day=" + std::to_string(draftDay) + ";i:cockpit_night=" + std::to_string(draftNight));
        fxDesignsApplied = true;            // v2.7 Meilenstein "Tag & Nacht"
        mode = THEME;
    });
}

/** v2.9 (Astra Rev. 02): fuenf Karten 228 x 196 je Reihe, x = 40 + 243 i, Miniatur 208 x 117 bei (x+10, y+12). */
void Painter::designRow(Canvas& c, float y, bool night) {
    text(c, night ? "Nacht" : "Tag", 40, y - 15, F.bold, 24, t.text, AL_LEFT);
    text(c, night ? "Dunkel" : "Hell", 1240, y - 15, F.regular, 20, t.text2, AL_RIGHT);
    int sel = night ? draftNight : draftDay;
    for (int i = 0; i < ST_COUNT; i++) {
        float x = 40 + 243.f * i;
        rrect(c, x, y, x + 228, y + 196, 18, pressed == (int)hits.size() ? t.pressed : t.tile);
        float px = x + 10, py = y + 12;
        const Texture* th = i == 0 ? nullptr : thumbs[i * 2 + (night ? 1 : 0)].get();
        if (th) {
            Path clip; clip.addRoundRect(px, py, px + 208, py + 117, 10, 10);
            c.save(); c.clipPath(clip); c.drawTexture(th, px, py, px + 208, py + 117, 1, false); c.restore();
        } else {
            Pal e = i == 0 ? derivePal(night ? PAL_NIGHT : PAL_DAY, prefs.accent, prefs.surface, prefs.accentCustom) : PAL_PRESET[i][night ? 1 : 0];
            c.save(); c.translate(px, py); c.scale(208.f / 256.f, 208.f / 256.f); miniature(c, 0, 0, e); c.restore();
        }
        text(c, cut(c, styleName(i), 170, F.bold, 22), x + 14, y + 170, F.bold, 22, i == sel ? t.accent : t.text, AL_LEFT);
        if (i == sel) {
            srrect(c, x + 2, y + 2, x + 226, y + 194, 16, t.accent, 4);
            ln(c, x + 188, y + 161, x + 194, y + 167, t.accent, 3);
            ln(c, x + 194, y + 167, x + 206, y + 154, t.accent, 3);
        }
        hit(x, y, x + 228, y + 196, [this, night, i] { if (night) draftNight = i; else draftDay = i; });
    }
}

void Painter::miniature(Canvas& c, float px, float py, const Pal& e) {
    rrect(c, px, py, px + 256, py + 144, 10, e.bg);
    rrect(c, px + 12, py + 112, px + 244, py + 134, 6, e.tile);
    ln(c, px + 20, py + 30, px + 236, py + 30, e.track, 8);
    ln(c, px + 20, py + 30, px + 20 + 216 * 0.6f, py + 30, e.accent, 8);
    text(c, "108", px + 128, py + 94, F.bold, 50, e.text, AL_CENTER);
}

// ------------------------------------------------------------------ v2.9 Meine Designs (nur nativ, wie die Garage)
void Painter::swatch(Canvas& c, float x, float y, int st, bool night, int accent, int surface, uint32_t custom) {
    Pal e = st == ST_CUSTOM ? derivePal(night ? PAL_NIGHT : PAL_DAY, accent, surface, custom) : PAL_PRESET[st][night ? 1 : 0];
    rrect(c, x, y, x + 44, y + 44, 12, e.bg);
    srrect(c, x, y, x + 44, y + 44, 12, t.night ? 0x40FFFFFF : 0x30000000, 1.5f);
    rrect(c, x + 7, y + 27, x + 37, y + 35, 4, e.accent);
    rrect(c, x + 7, y + 9, x + 25, y + 19, 4, e.tile);
}

void Painter::myDesigns(Canvas& c, bool headless) {
    const std::vector<MyDesign>& L = host.myDesigns;
    int n = (int)L.size();
    // v2.11 (Gegencheck 10): Bestaetigung verfaellt nach 4 s, bei geaenderter Liste (Loeschen, Sortieren, Umbenennen) sofort
    if (delArm >= 0 && (nowU - delArmT > DEL_ARM_MS || delArm >= n || delArmRev != host.myDesignsRev)) delArm = -1;
    if (!headless) {
        if (pressed == (int)hits.size()) rrect(c, 24, 8, 96, 80, 21, t.pressed);
        ln(c, 66, 30, 54, 44, t.text, 3.5f); ln(c, 54, 44, 66, 58, t.text, 3.5f);
        hit(24, 8, 96, 80, [this] { mode = DESIGNS; });
        text(c, "Meine Designs", 112, 54, F.bold, 28, t.text, AL_LEFT);
        text(c, std::to_string(n) + " von " + std::to_string(MY_DESIGNS_MAX) + " gespeichert", 1236, 52, F.regular, 22, t.text2, AL_RIGHT);
    }
    group(c, 40, 108, 832, 620, "Eigene Designs · Tag/Nacht-Paar mit Farben");
    if (n == 0) {
        text(c, "Noch nichts gespeichert.", 64, 200, F.bold, 24, t.text, AL_LEFT);
        text(c, "„Aktuelles speichern“ legt das aktive Tag/Nacht-Paar", 64, 240, F.regular, 21, t.text2, AL_LEFT);
        text(c, "samt Akzent, Fläche und eigener Farbe unter einem Namen ab.", 64, 270, F.regular, 21, t.text2, AL_LEFT);
    }
    for (int i = 0; i < n && i < MY_DESIGNS_MAX; i++) {
        const MyDesign& d = L[i];
        float y = 156 + i * 76.f;
        bool active = d.day == styleSanitize(prefs.cockpitDay) && d.night == styleSanitize(prefs.cockpitNight) &&
                      ((d.day != ST_CUSTOM && d.night != ST_CUSTOM) ||
                       (d.accent == prefs.accent && d.surface == prefs.surface && (d.accent != ACC_CUSTOM || d.custom == prefs.accentCustom)));
        rrect(c, 64, y, 808, y + 68, 16, t.bg);
        if (active) srrect(c, 64, y, 808, y + 68, 16, t.accent, 2.5f);
        swatch(c, 78, y + 12, d.day, false, d.accent, d.surface, d.custom);      // v2.11: Farben des gespeicherten Designs
        swatch(c, 128, y + 12, d.night, true, d.accent, d.surface, d.custom);
        text(c, cut(c, d.name, 300, F.bold, 24), 188, y + 31, F.bold, 24, t.text, AL_LEFT);
        text(c, cut(c, "Tag " + styleName(d.day) + " · Nacht " + styleName(d.night), 320, F.regular, 18), 188, y + 56, F.regular, 18, t.text2, AL_LEFT);
        // Anwenden
        rrect(c, 520, y + 12, 630, y + 56, 14, pressed == (int)hits.size() ? t.pressed : active ? t.tile : t.accent);
        text(c, active ? "Aktiv" : "Anwenden", 575, y + 41, F.bold, 20, active ? t.accent : t.bg, AL_CENTER);
        hit(520, y + 4, 630, y + 64, [this, d] {
            edit("i:cockpit_day=" + std::to_string(d.day) + ";i:cockpit_night=" + std::to_string(d.night) + ";i:accent=" + std::to_string(d.accent) +
                 ";i:surface=" + std::to_string(d.surface) + ";i:accent_custom=" + std::to_string((int32_t)d.custom));
            draftDay = d.day; draftNight = d.night;
            fxDesignsApplied = true;
            delArm = -1;
        });
        // Umbenennen (Java-Dialog mit Tastatur)
        rrect(c, 642, y + 12, 712, y + 56, 14, pressed == (int)hits.size() ? t.pressed : t.tile);
        text(c, "Name", 677, y + 41, F.regular, 20, t.text, AL_CENTER);
        std::string rev = host.myDesignsRev;
        hit(642, y + 4, 712, y + 64, [this, i, rev] { delArm = -1; if (sink) sink(CMD_DESIGN, DESIGN_RENAME * 1000 + i, rev); });
        // Loeschen in zwei Schritten (4 s)
        bool armed = delArm == i;
        rrect(c, 724, y + 12, 800, y + 56, 14, pressed == (int)hits.size() ? t.pressed : armed ? t.crit : t.tile);
        text(c, armed ? "Sicher?" : "Löschen", 762, y + 41, F.regular, armed ? 19.f : 18.f, armed ? t.bg : t.text, AL_CENTER);
        hit(724, y + 4, 800, y + 64, [this, i, rev] { deleteTap(i, rev); });
    }
    group(c, 848, 108, 1240, 620, "Vorlagen umbenennen");
    for (int i = 0; i < ST_COUNT; i++) {
        float y = 156 + i * 76.f;
        bool renamed = !host.styleNames[i].empty();
        rrect(c, 872, y, 1216, y + 68, 16, pressed == (int)hits.size() ? t.pressed : t.bg);
        swatch(c, 884, y + 12, i, t.night, prefs.accent, prefs.surface, prefs.accentCustom);
        text(c, cut(c, styleName(i), 220, F.bold, 24), 942, y + 31, F.bold, 24, t.text, AL_LEFT);
        text(c, renamed ? std::string("Original: ") + STYLE_NAMES[i] : "Tippen zum Umbenennen", 942, y + 56, F.regular, 18, t.text2, AL_LEFT);
        text(c, "›", 1200, y + 44, F.regular, 32, t.accent, AL_RIGHT);
        hit(872, y, 1216, y + 68, [this, i] { delArm = -1; if (sink) sink(CMD_DESIGN, DESIGN_RENAME_PRESET * 1000 + i, ""); });
    }
    bool full = n >= MY_DESIGNS_MAX;
    rrect(c, 40, 636, 632, 712, 21, full ? t.tile : pressed == (int)hits.size() ? blendColor(t.accent, t.bg, 0.25f) : t.accent);
    text(c, full ? "Speicher voll · erst eines löschen" : "Aktuelles speichern", 336, 684, F.bold, 26, full ? t.text2 : t.bg, AL_CENTER);
    hit(40, 636, 632, 712, [this, full] { delArm = -1; if (!full && sink) sink(CMD_DESIGN, DESIGN_SAVE * 1000, ""); });
    button(c, 648, 636, 1240, 712, "Zurück zur Auswahl", 26, [this] { delArm = -1; mode = DESIGNS; });
}

/**
 * v2.11 (Gegencheck 10): Loeschen in zwei Schritten. Der Zustand wird beim Loslassen geprueft und sofort verbraucht –
 * nicht aus dem beim Zeichnen gemerkten "armed". Zwei Bestaetigungen vor dem naechsten Bild erzeugen so hoechstens
 * einen Loeschbefehl; der Befehl traegt die Listenrevision, Java loescht nur bei unveraenderter Liste.
 */
void Painter::deleteTap(int row, const std::string& rev) {
    int64_t now = uptime();
    if (delArm == row && delArmRev == rev && rev == host.myDesignsRev && now - delArmT <= DEL_ARM_MS) {
        delArm = -1; delArmRev.clear();
        if (sink) sink(CMD_DESIGN, DESIGN_DELETE * 1000 + row, rev);
    } else { delArm = row; delArmT = now; delArmRev = rev; }
}

void Painter::group(Canvas& c, float l, float tp, float r, float b, const std::string& title) {
    rrect(c, l, tp, r, b, 21, t.tile);
    text(c, title, l + 24, tp + 40, F.regular, 24, t.text2, AL_LEFT);
}

void Painter::line(Canvas& c, float x, float y, const std::string& kk, const std::string& v) {
    text(c, kk, x, y, F.regular, 22, t.text2, AL_LEFT);
    text(c, cut(c, v, 400, F.regular, 26), x + 144, y, F.regular, 26, t.text, AL_LEFT);
}

void Painter::button(Canvas& c, float l, float tp, float r, float b, const std::string& label, float size, std::function<void()> a) {
    rrect(c, l, tp, r, b, 21, pressed == (int)hits.size() ? t.pressed : t.tile);
    text(c, label, (l + r) / 2, (tp + b) / 2 + 9, F.regular, size, t.text, AL_CENTER);
    hit(l, tp, r, b, std::move(a));
}

// ------------------------------------------------------------------ v2.7 Meine Garage
void Painter::unseenDot(Canvas& c, float x, float y) {
    circle(c, x, y, 8, t.bg);
    circle(c, x, y, 5.5f, t.accent);
}

void Painter::segmented(Canvas& c, float l, float tp, float r, float b, const char* const* labels, int n, int sel, bool on,
                        std::function<void(int)> a) {
    float gap = 16, w = (r - l - gap * (n - 1)) / n;
    for (int i = 0; i < n; i++) {
        float x = l + i * (w + gap);
        bool s = i == sel;
        bool pr = on && pressed == (int)hits.size();
        rrect(c, x, tp, x + w, b, 18, s ? (on ? t.accent : t.track) : pr ? t.pressed : t.bg);
        text(c, labels[i], x + w / 2, (tp + b) / 2 + 10, F.regular, 26, s ? t.bg : on ? t.text : t.text2, AL_CENTER);
        if (on) hit(x, tp, x + w, b, [a, i] { a(i); });
    }
}

void Painter::toggle(Canvas& c, float l, float tp, float r, float b, const std::string& label, bool v, bool on, std::function<void()> a) {
    rrect(c, l, tp, r, b, 18, on && pressed == (int)hits.size() ? t.pressed : t.bg);
    text(c, label, l + 24, (tp + b) / 2 + 9, F.regular, 24, on ? t.text : t.text2, AL_LEFT);
    float cy = (tp + b) / 2, x1 = r - 20, x0 = x1 - 72;
    rrect(c, x0, cy - 18, x1, cy + 18, 18, v ? (on ? t.accent : t.text2) : t.track);
    circle(c, v ? x1 - 18 : x0 + 18, cy, 13, v ? t.bg : t.text2);
    if (on) hit(l, tp, r, b, std::move(a));
}

void Painter::badge(Canvas& c, float cx, float cy, float r, int i, bool have, float reveal) {
    float s = reveal > 0 && reveal < 1 ? 1.f + 0.14f * (float)std::sin(M_PI * reveal) : 1.f;
    if (reveal > 0 && reveal < 1) {
        float rr = r * (1.f + 0.9f * reveal);
        ring(c, cx, cy, rr, withAlphaF(t.accent, 0.6f * (1 - reveal)), 3);
    }
    c.save();
    c.scale(s, s, cx, cy);
    if (have) { circle(c, cx, cy, r, t.accent); ring(c, cx, cy, r - 5, withAlphaF(t.bg, 0.45f), 2); }
    else { circle(c, cx, cy, r, t.bg); ring(c, cx, cy, r - 1, t.track, 2); }
    uint32_t gc = have ? t.bg : t.text2;
    switch (i) {
        case 0: for (int k = 0; k < 3; k++) rrect(c, cx - 17 + k * 12, cy - 5, cx - 8 + k * 12, cy + 7, 2, gc); break;
        case 1: modeIcon(c, cx, cy, gc); break;
        case 2: for (int k = 0; k < 3; k++) { float a = (float)(M_PI / 2 + k * 2 * M_PI / 3); circle(c, cx + 9 * (float)std::cos(a), cy - 9 * (float)std::sin(a), 6, gc); } break;
        case 3: torqueIcon(c, cx, cy, gc); break;
        case 4:   // v2.8 Logbuch: Zielflagge (Karo)
            for (int k = 0; k < 9; k++) if (k % 2 == 0) { float x = cx - 12 + (k % 3) * 8.f, y = cy - 12 + (k / 3) * 8.f; c.drawRect(x, y, x + 8, y + 8, Paint(gc)); }
            ring(c, cx, cy, r * 0.62f, gc, 1.5f);
            break;
        default:  // v2.8 Nachtschicht: Mondsichel
            circle(c, cx, cy, r * 0.36f, gc);
            circle(c, cx + r * 0.16f, cy - r * 0.12f, r * 0.31f, have ? t.accent : t.bg);
    }
    c.restore();
    if (!have) lock(c, cx + r * 0.7f, cy + r * 0.6f, t.text2);
}

bool Painter::garage(Canvas& c) {
    subHeader(c, "Meine Garage", [this] { mode = SETTINGS; });
    uint32_t have = (uint32_t)prefs.garage;
    int n = progressCount(have);
    // Fortschritt links neben dem Titel (rechts liegen Uhr-/Statussymbole der Kopfzeile)
    text(c, std::to_string(n) + " von " + std::to_string(MS_COUNT) + " eingerichtet" + (n == MS_COUNT ? " · komplett" : ""), 340, 44, F.regular, 21,
         n == MS_COUNT ? t.accent : t.text2, AL_LEFT);
    rrect(c, 340, 56, 600, 63, 3.5f, t.track);
    if (n > 0) rrect(c, 340, 56, 340 + 260.f * n / MS_COUNT, 63, 3.5f, t.accent);
    bool on = standOk;
    // ---- Flow
    group(c, 40, 108, 632, 452, "Flow · Bewegung im Cockpit");
    static const char* const LV[3] = {"Aus", "Dezent", "Lebendig"};
    static const char* const LVD[3] = {"Cockpit wie bisher, keine zusätzliche Bewegung", "Start, Herzschlag, Echo, Wert-Deltas, Flow-Kette",
                                       "Zusätzlich Partikel an Band, Last und Deltas"};
    int lv = clampI(prefs.flow, 0, 2);
    // v2.11 (Befund 08): beim Loslassen erneut pruefen (standEdit), nicht nur beim Zeichnen
    segmented(c, 64, 160, 608, 224, LV, 3, lv, on, [this](int i) { standEdit("i:flow=" + std::to_string(i)); });
    text(c, LVD[lv], 64, 260, F.regular, 20, t.text2, AL_LEFT);
    toggle(c, 64, 284, 608, 348, "Bewegung reduzieren", prefs.flowCalm != 0, on,
           [this] { standEdit(std::string("i:flow_calm=") + (prefs.flowCalm ? "0" : "1")); });
    FlowCaps cp = flowCaps(prefs.flow, prefs.flowCalm != 0, flowGovernor().thermal, flowGovernor().perfCap);
    std::string eff = std::string("Wirksam: ") + LV[cp.level];
    if (flowGovernor().thermal >= 2) eff += " · Wärme: Effekte gedrosselt";
    else if (flowGovernor().thermal < 0) eff += " · Wärme unbekannt: höchstens Dezent";   // v2.11
    else if (cp.level < lv) eff += " · Bildzeit: Effekte gedrosselt";
    else eff += " · höchstens 30 Effektbilder/s";
    text(c, eff, 64, 392, F.regular, 20, t.text2, AL_LEFT);
    int sg = clampI(style, 0, FLOW_SIG_COUNT - 1);   // v2.10: Signatur des aktuellen Designs
    text(c, std::string("Signatur ") + STYLE_NAMES[sg] + ": „" + FLOW_SIG_NAME[sg] + "“ · Tempo-Farben unverändert", 64, 424, F.regular, 20,
         t.accent, AL_LEFT);
    group(c, 40, 468, 632, 620, "Fortschritt");
    text(c, "Zählt nur Einrichten und Entdecken, je einmal.", 64, 544, F.regular, 20, t.text, AL_LEFT);
    text(c, "Keine Punkte für Tempo, Drehmoment oder Strecke.", 64, 576, F.regular, 20, t.text2, AL_LEFT);
    // ---- Abzeichen
    group(c, 648, 108, 1240, 620, "Abzeichen · Freischaltungen");
    bool anim = false;
    float ru = garageOpen ? (nowU - garageOpen - 120) / 900.f : 1.f;
    bool animated = fx.caps.ripple;            // Bewegung reduzieren / Aus: ohne Aufploppen
    // v2.8: sechs Abzeichen (76 px je Zeile), Titel + "wie · Belohnung"
    for (int i = 0; i < MS_COUNT; i++) {
        const MilestoneInfo& m = MILESTONES[i];
        float y = 150 + i * 76.f, cy = y + 32;
        bool h = (have & m.bit) != 0;
        float rv = animated && (garageReveal & m.bit) ? clampv(ru, 0.f, 1.f) : 1.f;
        if (rv < 1) anim = true;
        badge(c, 704, cy, 26, i, h, rv);
        text(c, m.title, 748, y + 26, F.bold, 22, h ? t.text : t.text2, AL_LEFT);
        text(c, cut(c, m.how, 360, F.regular, 18), 748, y + 50, F.regular, 18, t.text2, AL_LEFT);
        text(c, cut(c, m.reward, 360, F.regular, 18), 748, y + 70, F.regular, 18, h ? t.accent : t.text2, AL_LEFT);
        if (h) {
            bool act = (prefs.flowCosOff & m.bit) == 0;
            float x0 = 1124, x1 = 1216;
            bool pr = on && pressed == (int)hits.size();
            rrect(c, x0, cy - 18, x1, cy + 18, 18, act ? (on ? t.accent : t.text2) : pr ? t.pressed : t.track);
            text(c, act ? "An" : "Aus", (x0 + x1) / 2, cy + 8, F.regular, 22, act ? t.bg : t.text, AL_CENTER);
            int bit = m.bit;
            if (on) hit(x0 - 16, cy - 36, x1 + 16, cy + 36, [this, bit] { standEdit("i:flow_cos_off=" + std::to_string(prefs.flowCosOff ^ bit)); });
        }
    }
    if (on) text(c, "Gilt sofort · Designs und Funktionen bleiben alle frei verfügbar.", 40, 684, F.regular, 20, t.text2, AL_LEFT);
    else {
        lock(c, 56, 674, t.hint);
        text(c, "Auswahl im Stand: CAN meldet 0 km/h seit 3 s.", 80, 684, F.regular, 22, t.hint, AL_LEFT);
    }
    button(c, 856, 636, 1236, 712, "Fertig", 26, [this] { mode = SETTINGS; });
    return anim;
}

// ------------------------------------------------------------------ Diagnose (Zeilen baut die Java-Huelle)
void Painter::diag(Canvas& c) {
    subHeader(c, "Diagnose", [this] { mode = SETTINGS; });
    float y = 120;
    for (const std::string& s : host.diag) {
        text(c, cut(c, s, 1200, F.regular, 20), 40, y, F.regular, 20, t.text, AL_LEFT);
        y += 38;
        if (y > 720) break;
    }
    if (host.diag.empty()) text(c, "Diagnose wird geladen …", 40, y, F.regular, 20, t.text2, AL_LEFT);
}

// ------------------------------------------------------------------ Symbole (Eigen)
void Painter::tileIcon(Canvas& c, int i, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 3, CAP_ROUND, JOIN_ROUND);
    Paint fp(col);
    switch (i) {
        case 0:
            c.drawCircle(cx, cy, 17, sp);
            c.drawOval(cx - 7.5f, cy - 17, cx + 7.5f, cy + 17, sp);
            c.drawLine(cx - 17, cy, cx + 17, cy, sp);
            break;
        case 1: {
            c.drawCircle(cx, cy, 16.5f, sp);
            Path p; p.moveTo(cx - 11.7f, cy + 11.7f); p.lineTo(cx - 18, cy + 18); p.lineTo(cx - 7, cy + 15.5f);
            c.drawPath(p, sp);
            for (int k2 = -1; k2 <= 1; k2++) c.drawCircle(cx + k2 * 7, cy, 2.2f, fp);
            break;
        }
        case 2: {
            c.drawRoundRect(cx - 19, cy - 13, cx + 19, cy + 13, 8, 8, sp);
            Path p; p.moveTo(cx - 5, cy - 7); p.lineTo(cx + 8, cy); p.lineTo(cx - 5, cy + 7); p.close();
            c.drawPath(p, fp);
            break;
        }
        default:
            for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) {
                float x = cx - 15 + a * 19, y = cy - 15 + b * 19;
                c.drawRoundRect(x, y, x + 11, y + 11, 2, 2, sp);
            }
    }
}

void Painter::battery(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.2f, CAP_ROUND, JOIN_ROUND); Paint fp(col);
    c.drawRoundRect(cx - 13, cy - 8, cx + 13, cy + 10, 2, 2, sp);
    c.drawRect(cx - 9, cy - 12, cx - 5, cy - 8, fp);
    c.drawRect(cx + 5, cy - 12, cx + 9, cy - 8, fp);
    c.drawLine(cx - 9.5f, cy + 1, cx - 4.5f, cy + 1, sp);
    c.drawLine(cx + 4.5f, cy + 1, cx + 9.5f, cy + 1, sp);
    c.drawLine(cx + 7, cy - 1.5f, cx + 7, cy + 3.5f, sp);
}

void Painter::wifi(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.6f, CAP_ROUND, JOIN_ROUND);
    float y = cy + 10;
    for (int i = 1; i <= 3; i++) { float rr = i * 7.f; c.drawArc(cx - rr, y - rr, cx + rr, y + rr, 225, 90, false, sp); }
    c.drawCircle(cx, y - 1, 2.4f, Paint(col));
}

void Painter::lock(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.2f, CAP_ROUND, JOIN_ROUND);
    c.drawArc(cx - 5.5f, cy - 12, cx + 5.5f, cy - 1, 180, 180, false, sp);
    c.drawLine(cx - 5.5f, cy - 6.5f, cx - 5.5f, cy - 2, sp);
    c.drawLine(cx + 5.5f, cy - 6.5f, cx + 5.5f, cy - 2, sp);
    c.drawRoundRect(cx - 8.5f, cy - 2, cx + 8.5f, cy + 11, 2, 2, sp);
    c.drawCircle(cx, cy + 4.5f, 1.6f, Paint(col));
}

void Painter::gnss(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.2f, CAP_ROUND, JOIN_ROUND);
    c.drawCircle(cx, cy, 8, sp);
    c.drawCircle(cx, cy, 3, Paint(col));
    c.drawLine(cx, cy - 13, cx, cy - 8, sp); c.drawLine(cx, cy + 8, cx, cy + 13, sp);
    c.drawLine(cx - 13, cy, cx - 8, cy, sp); c.drawLine(cx + 8, cy, cx + 13, cy, sp);
}

void Painter::modeIcon(Canvas& c, float cx, float cy, uint32_t col) {
    c.drawCircle(cx, cy, 12.5f, Paint::strokeP(col, 2.4f, CAP_ROUND, JOIN_ROUND));
    c.drawArc(cx - 12.5f, cy - 12.5f, cx + 12.5f, cy + 12.5f, 270, 180, true, Paint(col));
}

void Painter::thermo(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.2f, CAP_ROUND, JOIN_ROUND);
    c.drawRoundRect(cx - 4, cy - 15, cx + 4, cy + 4, 4, 4, sp);
    c.drawCircle(cx, cy + 8, 6, sp);
    c.drawCircle(cx, cy + 8, 2.5f, Paint(col));
    c.drawLine(cx, cy + 5, cx, cy - 4, sp);
    c.drawLine(cx + 8, cy - 12, cx + 12, cy - 12, sp);
    c.drawLine(cx + 8, cy - 7, cx + 12, cy - 7, sp);
}

void Painter::pump(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.2f, CAP_ROUND, JOIN_ROUND);
    c.drawRoundRect(cx - 11, cy - 13, cx + 3, cy + 14, 2, 2, sp);
    c.drawLine(cx - 8, cy - 4, cx, cy - 4, sp);
    Path p;
    p.moveTo(cx + 3, cy - 2); p.lineTo(cx + 8, cy - 2); p.lineTo(cx + 8, cy + 9);
    p.lineTo(cx + 11, cy + 9); p.lineTo(cx + 11, cy - 7); p.lineTo(cx + 7, cy - 12);
    c.drawPath(p, sp);
}

void Painter::torqueIcon(Canvas& c, float cx, float cy, uint32_t col) {
    Paint sp = Paint::strokeP(col, 2.4f, CAP_ROUND, JOIN_ROUND);
    c.drawArc(cx - 12, cy - 12, cx + 12, cy + 12, 140, 260, false, sp);
    c.drawLine(cx, cy, cx + 7, cy - 8, sp);
    c.drawCircle(cx, cy, 2.6f, Paint(col));
}

}  // namespace k706
