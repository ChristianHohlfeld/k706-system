// v2.15 (Astra Rev. 3, Abschnitt 1 und 5): Einstellungen mit vier Fussschaltflaechen, Designseite (eine Familie, eine
// Helligkeit, Entwurf bis "Übernehmen"), Farben (HSV-Override je Familie, Warnung, Logo) und Meine Designs (Familie + Farbe).
#include <cstdio>
#include "emblem.h"
#include "k706.h"
#include "painter.h"
#include "progress.h"

namespace k706 {

static int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static const float SL_X0 = 800, SL_X1 = 1212, SL_Y0 = 428, SL_DY = 62;
static const char* const TILE_NAMES[3] = {"Browser", "Grokbot", "YouTube"};

void Painter::cardButton(Canvas& c, float l, float tp, float r, float b, const std::string& label, bool primary, bool enabled, std::function<void()> a) {
    bool pr = pressed == (int)hits.size() && enabled;
    const uint32_t col = feld(c, l, tp, r, b, primary ? AKTIV : TASTE, pr);
    tastenText(c, label, (l + r) / 2, tp, b, 25, enabled || primary ? col : t.text2, r - l - 36);
    if (enabled) hit(l, tp, r, b, std::move(a));
}

// ------------------------------------------------------------------ Einstellungen
void Painter::settings(Canvas& c) {
    subHeader(c, "Einstellungen", [this] { mode = HOME; });
    {   // v2.18: "Was ist neu" mit installierter Version, rechts in der Kopfzeile
        const float l = 872, tp = 18, r = 1240, b = 78;
        feld(c, l, tp, r, b, TASTE, pressed == (int)hits.size());
        if (form() == FAM_APEX) text(c, "Was ist neu", l + 24, 57, F.regular, 24, t.text, AL_LEFT);
        else text(c, "Was ist neu", l + 32, 57, kantig(), form() == FAM_NITRO ? 28.f : 22.f, t.text, AL_LEFT);
        text(c, cut(c, host.version, 150, F.regular, 22), r - 46, 57, F.regular, 22, t.text2, AL_RIGHT);
        ln(c, r - 32, 38, r - 22, 48, t.accent, 3); ln(c, r - 22, 48, r - 32, 58, t.accent, 3);   // Pfeil als Linien (ohne Glyphe)
        hit(l, tp, r, b, [this] { mode = VERSIONS; verScroll = 0; dragKind = 0; });
    }
    button(c, 520, 18, 852, 78, "Schriftlizenzen", 24, [this] { if(sink) sink(CMD_ANDROID_SETTINGS,221,""); });
    group(c, 40, 108, 632, 356, "Anzeige");
    static const char* const opts[3] = {"Auto", "Dunkel", "Hell"}; static const int val[3] = {0, 2, 1};
    for (int i = 0; i < 3; i++) {
        float x = 64 + i * 184.f; int v = val[i]; bool on = prefs.theme == v;
        const uint32_t col = feld(c, x, 160, x + 168, 224, on ? AKTIV : form() == FAM_APEX ? TASTE : ZEILE, pressed == (int)hits.size());
        tastenText(c, opts[i], x + 84, 160, 224, 27, col);
        hit(x, 160, x + 168, 224, [this, v] { edit("i:theme=" + std::to_string(v)); });
    }
    feld(c, 64, 248, 608, 328, ZEILE, pressed == (int)hits.size());
    farbFeld(c, 88, 266, 132, 310, P3.a);
    farbFeld(c, 142, 266, 186, 310, form() == FAM_NITRO ? P3.tip : P3.b);
    text(c, "Design", 204, 284, F.regular, 26, t.text, AL_LEFT);
    text(c, std::string(FAM_NAME[fam]) + " \xC2\xB7 " + (t.night ? "Dunkel" : "Hell") + (prefs.theme == 0 ? " (automatisch)" : ""), 204, 312, F.regular, 20, t.text2, AL_LEFT);
    text(c, "\xE2\x80\xBA", 580, 302, F.regular, 36, t.accent, AL_RIGHT);
    hit(64, 248, 608, 328, [this] { openDesigns(); });
    group(c, 40, 372, 632, 620, "Startziele");
    for (int i = 0; i < 3; i++) {
        float y = 422 + i * 66.f;
        feld(c, 64, y, 608, y + 60, ZEILE, pressed == (int)hits.size());
        text(c, TILE_NAMES[i], 88, y + 39, F.regular, 24, t.text2, AL_LEFT);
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
    {
        float by = y + 144, cy = by - 8, x1 = 1216, x0 = 1148;
        bool v = prefs.dimFollow;
        if (pressed == (int)hits.size()) rrect(c, 660, by - 34, 1232, by + 14, form() == FAM_APEX ? 4.f : 10.f, t.pressed);
        text(c, "Helligkeit", 672, by, F.regular, 22, t.text2, AL_LEFT);
        text(c, cut(c, v ? (host.setDim.empty() ? "Kombi-Dimmer" : host.setDim) : "Android (nicht gekoppelt)", 316, F.regular, 26), 816, by,
             F.regular, 26, v ? t.text : t.text2, AL_LEFT);
        schalter(c, x0, x1, cy, 16, v);
        hit(660, by - 34, 1232, by + 14, [this, v] { edit(std::string("b:dim_follow=") + (v ? "0" : "1")); });
    }
    group(c, 648, 376, 1240, 620, "Datenquellen");
    // 3D-Fahrt (2.21): native Android sheet, also contains privacy switch and measurement.
    button(c, 1000, 384, 1224, 432, "3D & Messung", 20, [this] { if (sink) sink(31, 0, ""); });
    line(c, 672, 456, "Karte", "\xC2\xA9 OpenStreetMap contributors");
    line(c, 672, 496, "Stand", host.setStand);
    {
        float by = 546, cy = by - 8, x1 = 1216, x0 = 1148;
        bool v = prefs.weatherFx;
        if (pressed == (int)hits.size()) rrect(c, 660, by - 34, 1232, by + 14, form() == FAM_APEX ? 4.f : 10.f, t.pressed);
        text(c, "Wetter", 672, by, F.regular, 22, t.text2, AL_LEFT);
        std::string st = !v ? "Effekte aus" : prefs.flowCalm ? "aus (Bewegung reduziert)" : host.setWeather.empty() ? "Effekte an" : host.setWeather;
        text(c, cut(c, st, 316, F.regular, 26), 816, by, F.regular, 26, v ? t.text : t.text2, AL_LEFT);
        schalter(c, x0, x1, cy, 16, v);
        hit(660, by - 34, 1232, by + 14, [this, v] { edit(std::string("b:weather_fx=") + (v ? "0" : "1")); });
    }
    {   // ganz lesbar, auch mit breiterer Systemschrift
        const std::string q = "OSM: ODbL 1.0 \xC2\xB7 Wetter: Open-Meteo (CC BY 4.0) \xC2\xB7 Sprit: Tankerk\xC3\xB6nig (CC BY 4.0)"; const Face& FI = F.face[F_INTER];
        float z = 15; while (z > 12 && measure(c, q, FI, z) > 536) z -= 0.25f;
        text(c, q, 672, 584, FI, z, t.text2, AL_LEFT);
    }
    text(c, "Tempolimit = Kartensch\xC3\xA4tzung, Verkehrszeichen gelten.", 672, 608, F.regular, 18, t.text2, AL_LEFT);
    // v2.15 (Abschnitt 5): vier gleichwertige Schaltflaechen (40 + 304i, 636, 288, 76)
    const float W = 288, Y0 = 636, Y1 = 712;
    button(c, 40, Y0, 40 + W, Y1, "Android", 26, [this] { mode = HOME; if (sink) sink(CMD_ANDROID_SETTINGS, 0, ""); });
    button(c, 344, Y0, 344 + W, Y1, "Meine Garage \xC2\xB7 " + std::to_string(progressCount((uint32_t)prefs.garage)) + "/" + std::to_string(MS_COUNT), 24,
           [this] { mode = GARAGE; });
    if (progressUnseen((uint32_t)prefs.garage, (uint32_t)prefs.garageSeen)) unseenDot(c, 344 + W - 16, 650);
    button(c, 648, Y0, 648 + W, Y1, "Fahrtenbuch", 26, [this] { openTrips(); });
    if (host.tripRecording) {
        circle(c, 648 + W - 70, 654, 6, P3.danger);
        text(c, "L\xC3\xA4uft", 648 + W - 58, 660, F.regular, 18, t.text2, AL_LEFT);
    }
    button(c, 952, Y0, 952 + W, Y1, "Diagnose", 26, [this] { mode = DIAG; });
}

// ------------------------------------------------------------------ Designseite
void Painter::openDesigns() {
    draftFam = fam;
    draftTheme = clampI(prefs.theme, 0, 2);
    effectStart = 0;
    mode = DESIGNS;
}

/** Drei Miniaturen 352 x 198 (Faktor 0,275) in der Entwurfshelligkeit; eine je Bild. @return true = weitere ausstehend. */
bool Painter::ensureThumbs() {
    bool night = draftTheme == 0 ? host.sysNight : draftTheme == 2;
    int tw = std::max(1, jround(352 * k)), th = std::max(1, jround(198 * k));
    uint64_t key = ((uint64_t)F.gen << 40) ^ ((uint64_t)tw << 20) ^ (night ? 1u : 0u) ^ ((uint64_t)std::hash<std::string>()(host.version) << 2);
    for (int f = 0; f < 3; f++) key = key * 1000003u + famRev(f, night, prefs.famOn[f], prefs.famColor[f]);
    if (prefs.oemLogo) key ^= 0x5bd1e995u;
    if (thumb3Key != key) { for (auto& tt : thumbs3) tt.reset(); thumb3Key = key; }
    for (int f = 0; f < 3; f++) {
        if (thumbs3[f]) continue;
        TexRef tex = g.makeTarget(tw, th, std::min(4, g.maxSamples));
        if (!tex) return false;
        // Familie/Palette voruebergehend tauschen (Render-Thread, vor dem eigentlichen Bild)
        int sf = fam; FamResolved sr = fr3; FamPal sp = P3; Pal st = t; float sk = k;
        fam = f; fr3 = resolveFamily(f, night ? 2 : 1, night, prefs.famOn[f], prefs.famColor[f]); P3 = fr3.p; t = famToPal(P3, fr3.night);
        {
            Canvas cv(g, tw, th, tex.get());
            cv.begin(); cv.clear(P3.bg); cv.scale(0.275f * sk, 0.275f * sk);
            demoRender = true; demoEffect = false;
            famHome(cv, false, false);
            demoRender = false;
            cv.end();
        }
        fam = sf; fr3 = sr; P3 = sp; t = st;
        thumbs3[f] = tex;
        for (int q = f + 1; q < 3; q++) if (!thumbs3[q]) return true;
        return false;
    }
    return false;
}

void Painter::designs(Canvas& c, bool headless) {
    if (!headless) {
        subHeader(c, "Design", [this] { mode = SETTINGS; });          // Zurueck verwirft den Entwurf
        text(c, "Vorschau", 1236, 56, F.face[F_INTER_B], 20, t.text2, AL_RIGHT);
    }
    bool sysN = host.sysNight;
    bool effNight = draftTheme == 0 ? sysN : draftTheme == 2;
    // Hell | Dunkel (40,112,584,68), Automatisch (644,112,596,68)
    for (int i = 0; i < 2; i++) {
        float l = 40 + i * 298.f, r = l + 286;
        bool sel = (i == 1) == effNight;
        bool manual = draftTheme != 0;
        bool pr = pressed == (int)hits.size();
        const uint32_t col = feld(c, l, 112, r, 180, sel && manual ? AKTIV : TASTE, pr);
        if (sel && !manual) feldRand(c, l, 112, r, 180, t.accent, 3.5f);
        tastenText(c, i ? "Dunkel" : "Hell", (l + r) / 2, 112, 180, 26, col);
        int v = i ? 2 : 1;
        hit(l, 112, r, 180, [this, v] { draftTheme = v; });
    }
    {
        bool on = draftTheme == 0;
        bool pr = pressed == (int)hits.size();
        feld(c, 644, 112, 1240, 180, TASTE, pr);
        text(c, "Automatisch", 676, 156, kopfSchrift(), form() == FAM_NITRO ? 31.f : 25.f, t.text, AL_LEFT);
        text(c, on ? (sysN ? "System: Dunkel" : "System: Hell") : "Aus", 1120, 155, F.regular, 20, t.text2, AL_RIGHT);
        schalter(c, 1132, 1208, 146, 16, on);
        hit(644, 112, 1240, 180, [this, on, sysN] { draftTheme = on ? (sysN ? 2 : 1) : 0; });
    }
    // drei Karten (40 + 408i, 204, 384, 324)
    bool effect = effectStart != 0 && nowU - effectStart < 7000;
    if (!effect) effectStart = 0;
    for (int i = 0; i < 3; i++) {
        float x = 40 + 408.f * i, y = 204;
        bool sel = i == draftFam, pr = pressed == (int)hits.size();
        feld(c, x, y, x + 384, y + 324, FLAECHE, pr);
        if (sel) feldRand(c, x, y, x + 384, y + 324, form() == FAM_NITRO ? P3.tip : t.accent, 4);
        float px = x + 16, py = y + 16;
        Path clip; clip.addRoundRect(px, py, px + 352, py + 198, 8, 8);
        c.save(); c.clipPath(clip);
        if (thumbs3[i]) c.drawTexture(thumbs3[i].get(), px, py, px + 352, py + 198, 1, false);
        else c.drawRect(px, py, px + 352, py + 198, Paint(FAM_BASE[i][effNight ? 0 : 1].bg));
        if (effect && sel) {
            // "Effekt testen": 7 s Studio-Fahrt (74 -> 100 -> 84 km/h), nur auf ausdruecklichen Tap, Lebendig
            float u = (nowU - effectStart) / 1000.f;
            auto sm = [](float x) { x = std::max(0.f, std::min(1.f, x)); return x * x * (3 - 2 * x); };
            float v = 74 + 26 * sm((u - 0.35f) / 3.3f) - 16 * sm((u - 4.4f) / 2.15f);
            float s1 = std::max(0.f, std::min(1.f, (u - 0.35f) / 3.3f)), q1 = std::max(0.f, std::min(1.f, (u - 4.4f) / 2.15f));
            float a = 2.8f * (4 * s1 * (1 - s1) - 4 * q1 * (1 - q1));
            MotionIn mi; mi.now = nowU; mi.valid = true; mi.kmh = v; mi.accel = a; mi.level = FLOW_VIVID;
            demoMotion.step(mi, i);
            int sf = fam; FamResolved sr = fr3; FamPal sp = P3; Pal st = t;
            fam = i; fr3 = resolveFamily(i, effNight ? 2 : 1, effNight, prefs.famOn[i], prefs.famColor[i]); P3 = fr3.p; t = famToPal(P3, fr3.night);
            c.save(); c.translate(px, py); c.scale(0.275f, 0.275f);
            if (i == FAM_APEX) demoMotion.drawApex(c, P3, t.night);
            else if (i == FAM_MAXIM) demoMotion.drawMaxim(c, P3, t.night);
            else demoMotion.drawNitro(c, P3, t.night);
            c.restore();
            fam = sf; fr3 = sr; P3 = sp; t = st;
        }
        c.restore();
        text(c, FAM_NAME[i], x + 20, y + 262, kopfSchrift(), form() == FAM_NITRO ? 40.f : 33.f, t.text, AL_LEFT);
        text(c, FAM_SIGNATURE[i], x + 20, y + 298, F.regular, 22, t.text2, AL_LEFT);
        if (sel) {
            circle(c, x + 334, y + 262, 22, t.accent);
            ln(c, x + 323, y + 263, x + 331, y + 271, t.bg, 3.5f);
            ln(c, x + 331, y + 271, x + 346, y + 254, t.bg, 3.5f);
        }
        hit(x, y, x + 384, y + 324, [this, i] { draftFam = i; });
    }
    if (effect) famNext = std::min<int64_t>(famNext, demoMotion.frameMs());
    cardButton(c, 40, 544, 424, 612, "Farben", false, true, [this] { mode = THEME; });
    cardButton(c, 448, 544, 832, 612, "Meine Designs \xC2\xB7 " + std::to_string(host.myDesigns.size()), false, true, [this] { delArm = -1; mode = MYDESIGNS; });
    cardButton(c, 856, 544, 1240, 612, effect ? "Effekt l\xC3\xA4uft \xE2\x80\xA6" : "Effekt testen", false, true, [this] {
        effectStart = nowU; demoMotion.reset();
    });
    bool dirty = draftFam != fam || draftTheme != clampI(prefs.theme, 0, 2);
    cardButton(c, 40, 632, 424, 704, "Verwerfen", false, dirty, [this] { draftFam = fam; draftTheme = clampI(prefs.theme, 0, 2); });
    cardButton(c, 856, 632, 1240, 704, "\xC3\x9C" "bernehmen", true, true, [this] {
        // ein Paket: Familie + Helligkeit (keine Warn-/Logo-/Wetter-/Flow-Schluessel)
        edit("i:family=" + std::to_string(draftFam) + ";i:theme=" + std::to_string(draftTheme));
        fxDesignsApplied = true;
        mode = SETTINGS;
    });
}

// ------------------------------------------------------------------ Farben (HSV je Familie, Warnung, Logo)
int Painter::sliderAt(float x, float y) const {
    if (x < SL_X0 - 24 || x > SL_X1 + 24) return -1;
    for (int i = 0; i < 3; i++) { float sy = SL_Y0 + i * SL_DY; if (y >= sy - 6 && y < sy + 46) return i; }
    return -1;
}

void Painter::setSlider(int i, float x) {
    float f = std::max(0.f, std::min(1.f, (x - SL_X0) / (SL_X1 - SL_X0)));
    int df = clampI(draftFam, 0, 2);
    uint32_t cur = prefs.famOn[df] ? prefs.famColor[df] : FAM_BASE[df][t.night ? 0 : 1].a;
    float hsv[3]; colorToHSV(cur, hsv);
    if (i == 0) hsv[0] = f * 359.9f; else hsv[i] = f;
    int32_t col = (int32_t)hsvToColor(hsv);
    edit("i:famc" + std::to_string(df) + "=" + std::to_string(col) + ";b:famon" + std::to_string(df) + "=1");
}

void Painter::themeEditor(Canvas& c) {
    int df = clampI(draftFam, 0, 2);
    subHeader(c, std::string("Farben \xC2\xB7 ") + FAM_NAME[df], [this] { mode = DESIGNS; });
    FamPal fp = famPal(df, t.night, prefs.famOn[df], prefs.famColor[df]);
    group(c, 40, 108, 632, 620, "Vorschau der Familie");
    // Farbrollen der gewaehlten Familie in der aktuellen Helligkeit
    struct R { const char* n; uint32_t c; } roles[] = {{"Akzent a", fp.a}, {"Kurve b", fp.b}, {"Spitze", fp.tip}, {"Nachlauf", fp.trail},
                                                      {"Fl\xC3\xA4" "che", fp.panel}, {"Grund", fp.bg}};
    for (int i = 0; i < 6; i++) {
        float x = 64 + (i % 3) * 184.f, y = 164 + (i / 3) * 116.f;
        feld(c, x, y, x + 168, y + 100, ZEILE);
        farbFeld(c, x + 18, y + 14, x + 152, y + 54, roles[i].c);
        text(c, roles[i].n, x + 84, y + 84, F.regular, 18, t.text2, AL_CENTER);
    }
    text(c, prefs.famOn[df] ? "Eigener Akzent aktiv" : "Originalfarben", 64, 434, F.face[F_INTER_B], 22, t.text, AL_LEFT);
    text(c, "Kontrast: Schrift \xE2\x89\xA5 4,5:1, Hinweise \xE2\x89\xA5 3:1 (sonst ink).", 64, 466, F.regular, 18, t.text2, AL_LEFT);
    // Warnung (bleibt bei jeder Designaktion erhalten)
    text(c, "\xC3\x9C" "ber Limit", 64, 532, F.regular, 20, t.text2, AL_LEFT);
    int oc = clampI(prefs.overColor, 0, 2);
    for (int i = 0; i < 3; i++) {
        float x = 176 + i * 58.f;
        circle(c, x + 22, 526, 18, OVER_COLORS[i][t.night ? 0 : 1]);
        if (i == oc) ring(c, x + 22, 526, 24, t.text, 3);
        hit(x - 4, 500, x + 48, 554, [this, i] { edit("i:over_color=" + std::to_string(i)); });
    }
    bool onlyOver = prefs.limitSign == 1, strong = prefs.overStyle == 1;
    feld(c, 356, 504, 476, 550, TASTE, pressed == (int)hits.size());
    tastenText(c, onlyOver ? "Nur dr\xC3\xBC" "ber" : "Schild ein", 416, 504, 550, 20, t.text, 98);
    hit(356, 496, 476, 560, [this] { edit(std::string("i:limit_sign=") + (prefs.limitSign == 1 ? "0" : "1")); });
    feld(c, 488, 504, 608, 550, TASTE, pressed == (int)hits.size());
    tastenText(c, strong ? "Deutlich" : "Dezent", 548, 504, 550, 20, t.text, 98);
    hit(488, 496, 608, 560, [this] { edit(std::string("i:over_style=") + (prefs.overStyle == 1 ? "0" : "1")); });
    text(c, "Warnfarben und Stil gelten f\xC3\xBCr alle Familien.", 64, 596, F.regular, 18, t.text2, AL_LEFT);
    // Akzent (HSV)
    uint32_t custom = prefs.famOn[df] ? prefs.famColor[df] : FAM_BASE[df][t.night ? 0 : 1].a;
    group(c, 648, 108, 1240, 620, "Akzent \xC2\xB7 ersetzt a, b zu 25 % gemischt");
    feld(c, 672, 164, 1216, 360, ZEILE);
    {
        rrect(c, 700, 188, 896, 336, form() == FAM_APEX ? 4.f : 8.f, fp.bg);
        rrect(c, 716, 212, 876, 232, 10, fp.rail);
        rrect(c, 716, 212, 816, 232, 10, fp.a);
        circle(c, 816, 222, 9, fp.tip);
        text(c, "98", 796, 310, F.face[F_INTER_B], 60, fp.ink, AL_CENTER);
        text(c, FAM_NAME[df], 924, 222, F.face[F_INTER_B], 30, t.text, AL_LEFT);
        text(c, FAM_SIGNATURE[df], 924, 256, F.regular, 20, t.text2, AL_LEFT);
        char hex[16]; snprintf(hex, sizeof hex, "#%06X", (unsigned)(custom & 0xFFFFFF));
        text(c, hex, 924, 296, F.regular, 20, t.text2, AL_LEFT);
        rrect(c, 1080, 276, 1192, 304, 10, custom | 0xFF000000);
    }
    float hsv[3]; colorToHSV(custom, hsv);
    text(c, "Eigener Akzent", 672, 410, F.regular, 20, t.text2, AL_LEFT);
    static const char* const sl[3] = {"Farbton", "S\xC3\xA4ttigung", "Helligkeit"};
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
        Paint pp(0xFF000000); pp.shader = &s;
        c.drawRoundRect(SL_X0, y + 6, SL_X1, y + 34, 14, 14, pp);
        float v = i == 0 ? hsv[0] / 360.f : hsv[i];
        float kx = SL_X0 + (SL_X1 - SL_X0) * v;
        circle(c, kx, y + 20, 17, 0xFFFFFFFF);
        ring(c, kx, y + 20, 17, 0xFF142025, 3);
    }
    // Originalfarben loescht nur den Override dieser Familie
    cardButton(c, 40, 636, 424, 712, "Originalfarben", false, prefs.famOn[df], [this, df] { edit("b:famon" + std::to_string(df) + "=0"); });
    bool lg = prefs.oemLogo;
    feld(c, 448, 636, 832, 712, TASTE, pressed == (int)hits.size());
    drawEmblem(c, 486, 674, 40, t.night ? 0xF6F8F9 : 0x142025, lg ? (t.night ? 0.80f : 0.70f) : 0.25f);
    text(c, "Herstellerlogo", 520, 683, form() == FAM_APEX ? F.regular : kopfSchrift(), form() == FAM_NITRO ? 30.f : 24.f, t.text, AL_LEFT);
    schalter(c, 732, 804, 674, 18, lg);
    hit(448, 636, 832, 712, [this] { edit(std::string("b:oem_logo=") + (prefs.oemLogo ? "0" : "1")); });
    cardButton(c, 856, 636, 1240, 712, "Fertig", true, true, [this] { mode = DESIGNS; });
}

// ------------------------------------------------------------------ Meine Designs (Familie + Farboverride, bis zu sechs)
void Painter::farbFeld(Canvas& c, float l, float tp, float r, float b, uint32_t col) {
    if (form() == FAM_APEX) { rrect(c, l, tp, r, b, 3, col); srrect(c, l, tp, r, b, 3, t.divider, 1); return; }
    const float s = (b - tp) * 0.22f; Path p; p.moveTo(l + s, tp); p.lineTo(r, tp); p.lineTo(r - s, b); p.lineTo(l, b); p.close();
    c.drawPath(p, Paint(col)); c.drawPath(p, Paint::strokeP(t.divider, 1.2f, CAP_BUTT, JOIN_MITER));
}

void Painter::famSwatch(Canvas& c, float x, float y, int f, bool night, bool colorOn, uint32_t color) {
    FamPal p = famPal(famSanitize(f), night, colorOn, color);
    rrect(c, x, y, x + 44, y + 44, 12, p.bg);
    srrect(c, x, y, x + 44, y + 44, 12, t.night ? 0x40FFFFFF : 0x30000000, 1.5f);
    rrect(c, x + 7, y + 27, x + 37, y + 35, 4, p.a);
    rrect(c, x + 7, y + 9, x + 25, y + 19, 4, kartenStil(f) == FAM_NITRO ? p.tip : p.panel);
}

void Painter::myDesigns(Canvas& c, bool headless) {
    const std::vector<MyDesign>& L = host.myDesigns;
    int n = (int)L.size();
    if (delArm >= 0 && (nowU - delArmT > DEL_ARM_MS || delArm >= n || delArmRev != host.myDesignsRev)) delArm = -1;
    if (!headless) {
        subHeader(c, "Meine Designs", [this] { mode = DESIGNS; });
        text(c, std::to_string(n) + " von " + std::to_string(MY_DESIGNS_MAX) + " gespeichert", 1236, 56, F.regular, 22, t.text2, AL_RIGHT);
    }
    group(c, 40, 108, 1240, 620, "Eigene Varianten \xC2\xB7 Familie und Farbe (die Helligkeit bleibt deine Wahl)");
    if (n == 0) {
        text(c, "Noch nichts gespeichert.", 64, 200, F.bold, 24, t.text, AL_LEFT);
        text(c, "\xE2\x80\x9E" "Aktuelles speichern\xE2\x80\x9C legt Familie und eigenen Akzent unter einem Namen ab.", 64, 240, F.regular, 21, t.text2, AL_LEFT);
    }
    for (int i = 0; i < n && i < MY_DESIGNS_MAX; i++) {
        const MyDesign& d = L[i];
        float y = 156 + i * 76.f;
        int df = famSanitize(d.family);
        bool active = df == fam && d.colorOn == prefs.famOn[df] && (!d.colorOn || (d.color | 0xFF000000u) == (prefs.famColor[df] | 0xFF000000u));
        feld(c, 64, y, 1216, y + 68, ZEILE);
        if (active) feldRand(c, 64, y, 1216, y + 68, form() == FAM_NITRO ? P3.tip : t.accent, 2.5f);
        famSwatch(c, 78, y + 12, df, t.night, d.colorOn, d.color);
        text(c, cut(c, d.name, 520, F.bold, 24), 140, y + 31, F.bold, 24, t.text, AL_LEFT);
        text(c, std::string(FAM_NAME[df]) + (d.colorOn ? " \xC2\xB7 eigener Akzent" : " \xC2\xB7 Originalfarben"), 140, y + 56, F.regular, 18, t.text2, AL_LEFT);
        { const uint32_t col = feld(c, 830, y + 12, 980, y + 56, active ? TASTE : AKTIV, pressed == (int)hits.size()); tastenText(c, active ? "Aktiv" : "Anwenden", 905, y + 12, y + 56, 20, active ? t.accent : col, 126); }
        hit(830, y + 4, 980, y + 64, [this, d, df] {
            std::string s = "i:family=" + std::to_string(df) + ";b:famon" + std::to_string(df) + "=" + (d.colorOn ? "1" : "0");
            if (d.colorOn) s += ";i:famc" + std::to_string(df) + "=" + std::to_string((int32_t)d.color);
            edit(s);                                      // theme bleibt unberuehrt
            draftFam = df;
            fxDesignsApplied = true;
            delArm = -1;
        });
        feld(c, 992, y + 12, 1092, y + 56, TASTE, pressed == (int)hits.size());
        tastenText(c, "Name", 1042, y + 12, y + 56, 20, t.text, 78);
        std::string rev = host.myDesignsRev;
        hit(992, y + 4, 1092, y + 64, [this, i, rev] { delArm = -1; if (sink) sink(CMD_DESIGN, DESIGN_RENAME * 1000 + i, rev); });
        bool armed = delArm == i;
        feld(c, 1104, y + 12, 1204, y + 56, TASTE, pressed == (int)hits.size());
        if (armed) rrect(c, 1116, y + 16, 1192, y + 52, 4, t.crit);
        tastenText(c, armed ? "Sicher?" : "L\xC3\xB6schen", 1154, y + 12, y + 56, 19, armed ? t.bg : t.text, 78);
        hit(1104, y + 4, 1204, y + 64, [this, i, rev] { deleteTap(i, rev); });
    }
    bool full = n >= MY_DESIGNS_MAX;
    cardButton(c, 40, 636, 632, 712, full ? "Speicher voll \xC2\xB7 erst eines l\xC3\xB6schen" : "Aktuelles speichern", !full, !full,
               [this] { delArm = -1; if (sink) sink(CMD_DESIGN, DESIGN_SAVE * 1000, ""); });
    cardButton(c, 648, 636, 1240, 712, "Zur\xC3\xBC" "ck zur Auswahl", false, true, [this] { delArm = -1; mode = DESIGNS; });
}

// ------------------------------------------------------------------ v2.18 Was ist neu (Aenderungsprotokoll)
std::vector<Painter::VerCard> Painter::verParse(const std::vector<std::string>& l, std::string& installed, std::string& code) {
    std::vector<VerCard> out;
    auto fields = [](const std::string& s) {
        std::vector<std::string> f; size_t a = 0;
        for (;;) { size_t b = s.find(" | ", a); f.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 3; }
        return f;
    };
    installed.clear(); code.clear();
    for (const std::string& s : l) {
        if (s.size() > 2 && s[0] == '#' && s[1] == ' ') {
            auto f = fields(s.substr(2));
            installed = f[0]; code = f.size() > 1 ? f[1] : "";
        } else if (s.size() > 2 && s[0] == '@' && s[1] == ' ') {
            auto f = fields(s.substr(2));
            if (f.size() != 4) continue;
            VerCard v; v.name = f[0]; v.code = f[1]; v.title = f[3];
            const std::string& d = f[2];                                      // JJJJ-MM-TT -> TT.MM.JJJJ
            v.date = d.size() == 10 && d[4] == '-' && d[7] == '-' ? d.substr(8, 2) + "." + d.substr(5, 2) + "." + d.substr(0, 4) : d;
            out.push_back(std::move(v));
        } else if (s.size() > 2 && s[0] == '-' && s[1] == ' ' && !out.empty()) {
            out.back().raw.push_back(s.substr(2));
        }
    }
    return out;
}

std::vector<std::string> Painter::wrap(Canvas& c, const std::string& s, float maxW, const Face& f, float size) {
    std::vector<std::string> lines; std::string cur;
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find(' ', a); if (b == std::string::npos) b = s.size();
        std::string w = s.substr(a, b - a);
        if (!w.empty()) {
            std::string cand = cur.empty() ? w : cur + " " + w;
            if (!cur.empty() && measure(c, cand, f, size) > maxW) { lines.push_back(cur); cur = w; }
            else cur = cand;
            if (measure(c, cur, f, size) > maxW) { lines.push_back(cut(c, cur, maxW, f, size)); cur.clear(); }
        }
        a = b + 1;
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

void Painter::versionsPage(Canvas& c) {
    // Raster: links Installiert (40..392), rechts scrollbare Liste (412..1240) mit einer Karte je Version, neueste oben
    static const float LX0 = 412, LX1 = 1240, LY0 = 108, LY1 = 712, PAD = 28, GAP = 14, LH = 31, SZ = 23;
    const Face& FB = F.face[F_INTER_B];
    uint64_t key = host.changelogRev * 1000003ull + (uint64_t)F.gen;
    if (key != verKey) {                                               // Umbruch nur bei neuen Zeilen/Schriften, nicht je Bild
        verKey = key;
        verCards = verParse(host.changelog, verInstalled, verInstalledCode);
        verContentH = 0;
        for (VerCard& v : verCards) {
            v.items.clear();
            float h = 44 + 38 - LH;
            for (const std::string& r : v.raw) { v.items.push_back(wrap(c, r, LX1 - LX0 - 2 * PAD - 28, F.regular, SZ)); h += v.items.back().size() * LH + 8; }
            v.h = h + 24;
            verContentH += v.h + GAP;
        }
        if (verContentH > 0) verContentH -= GAP;
    }
    subHeader(c, "Was ist neu", [this] { mode = SETTINGS; });
    std::string inst = !verInstalled.empty() ? verInstalled : host.version.size() > 1 && host.version[0] == 'v' ? host.version.substr(1) : host.version;
    const VerCard* cur = nullptr;
    for (const VerCard& v : verCards) if (v.name == inst) { cur = &v; break; }
    // links: installierte Version
    group(c, 40, LY0, 392, LY1, "Installiert");
    text(c, cut(c, inst, 304, FB, 60), 64, 214, FB, 60, t.text, AL_LEFT);
    std::string sub = verInstalledCode.empty() ? "" : "Build " + verInstalledCode;
    if (cur) sub += (sub.empty() ? "" : " \xC2\xB7 ") + cur->date;
    text(c, sub, 64, 254, F.regular, 22, t.text2, AL_LEFT);
    ln(c, 64, 286, 368, 286, t.divider, 1.5f, CAP_BUTT);
    {
        float y = 330;
        for (const std::string& s : wrap(c, "Updates kommen automatisch. Hier steht in einfachen Worten, was sich mit jeder Version ge\xC3\xA4ndert hat \xE2\x80\x93 die neueste oben.",
                                         304, F.regular, 22)) { text(c, s, 64, y, F.regular, 22, t.text, AL_LEFT); y += 31; }
    }
    if (!verCards.empty()) {
        text(c, std::to_string(verCards.size()) + " Versionen seit " + verCards.back().name, 64, 646, F.regular, 20, t.text2, AL_LEFT);
        text(c, "Liste wischen zum Bl\xC3\xA4ttern", 64, 680, F.regular, 20, t.text2, AL_LEFT);
    }
    // rechts: Liste
    const float viewH = LY1 - LY0, maxS = std::max(0.f, verContentH - viewH);
    verScroll = std::max(0.f, std::min(maxS, verScroll));
    if (verCards.empty()) {
        text(c, host.changelog.empty() ? "Wird geladen \xE2\x80\xA6" : "Keine Eintr\xC3\xA4ge", (LX0 + LX1) / 2, 410, F.regular, 26, t.text2, AL_CENTER);
        return;
    }
    c.save();
    c.clipRect(LX0, LY0, LX1 + 16, LY1);
    float y = LY0 - verScroll;
    for (const VerCard& v : verCards) {
        float tp = y, b = y + v.h;
        y = b + GAP;
        if (b < LY0 || tp > LY1) continue;                                 // nur sichtbare Karten zeichnen
        bool mine = cur == &v;
        feld(c, LX0, tp, LX1, b, FLAECHE);
        if (mine) feldRand(c, LX0, tp, LX1, b, form() == FAM_NITRO ? P3.tip : t.accent, 3);
        float x = LX0 + PAD;
        text(c, v.name, x, tp + 44, FB, 28, mine ? t.accent : t.text, AL_LEFT);
        float xr = LX1 - PAD;
        text(c, v.date, xr, tp + 42, F.regular, 20, t.text2, AL_RIGHT);
        xr -= measure(c, v.date, F.regular, 20) + 14;
        if (mine) {
            float w = measure(c, "installiert", FB, 17) + 24;
            rrect(c, xr - w, tp + 22, xr, tp + 50, 14, t.accent);
            text(c, "installiert", xr - w / 2, tp + 42, FB, 17, t.bg, AL_CENTER);
            xr -= w + 14;
        }
        float tx = x + measure(c, v.name, FB, 28) + 16;
        text(c, cut(c, v.title, xr - tx, F.regular, 24), tx, tp + 43, F.regular, 24, t.text2, AL_LEFT);
        float by = tp + 44 + 38;
        for (const auto& item : v.items) {
            circle(c, x + 8, by - 8, 4, t.accent);
            for (const std::string& s : item) { text(c, s, x + 28, by, F.regular, SZ, t.text, AL_LEFT); by += LH; }
            by += 8;
        }
    }
    c.restore();
    if (maxS > 0) {                                                        // Bildlaufleiste
        float th = std::max(48.f, viewH * viewH / verContentH), ty = LY0 + (viewH - th) * (verScroll / maxS);
        rrect(c, 1248, LY0, 1254, LY1, 3, t.track);
        rrect(c, 1248, ty, 1254, ty + th, 3, t.accent);
    }
}

}  // namespace k706
