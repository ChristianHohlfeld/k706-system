// Unterseiten des Painters (Apps/Ziel waehlen, Einstellungen, Theme-Editor, Cockpit-Designs, Diagnose) und Eigen-Symbole.
#include <cstdio>
#include "emblem.h"
#include "k706.h"
#include "painter.h"
#include "torque.h"

namespace k706 {

static const char* const TILE_LABEL[4] = {"Browser", "Grokbot", "YouTube", "Apps"};
static int clampI(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t withAlphaF(uint32_t c, float a) { return (c & 0x00FFFFFF) | ((uint32_t)clampI((int)(a * 255 + 0.5f), 0, 255) << 24); }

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
        feld(c, x, y, x + 224, y + 160, FLAECHE, pressed == (int)hits.size());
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
    feld(c, x, 636, x + 80, 712, TASTE, pressed == (int)hits.size());
    float cx = x + 40, d = left ? 1.f : -1.f;
    uint32_t col = on ? t.text : t.track;
    ln(c, cx + 6 * d, 662, cx - 6 * d, 674, col, 3.5f);
    ln(c, cx - 6 * d, 674, cx + 6 * d, 686, col, 3.5f);
    hit(x, 636, x + 80, 712, on ? a : [] {});
}

void Painter::subHeader(Canvas& c, const std::string& title, std::function<void()> back) {
    // v2.15 (Astra Rev. 3): Zurueck-Flaeche (26,12,72,72), Titel ab (112,63), Linie y96 von x40 bis 1240
    tripBg(c);                                                         // 2.22.4: derselbe Grund wie im Fahrtenbuch
    if (pressed == (int)hits.size()) rrect(c, 26, 12, 98, 84, form() == FAM_APEX ? 4.f : 12.f, t.pressed);
    ln(c, 72, 48, 46, 48, t.text, 3.2f); ln(c, 58, 35, 46, 48, t.text, 3.2f); ln(c, 46, 48, 58, 61, t.text, 3.2f);
    hit(20, 8, 104, 88, back);
    const float z = form() == FAM_NITRO ? 44.f : form() == FAM_MAXIM ? 36.f : 34.f;
    text(c, title, 112, 63, kopfSchrift(), z, t.text, AL_LEFT);
    if (form() == FAM_MAXIM) ln(c, 112, 78, 112 + measure(c, title, kopfSchrift(), z), 78, rot(), 4, CAP_BUTT);
    else if (form() == FAM_NITRO) { const float w = measure(c, title, kopfSchrift(), z); if (w > 8) ln(c, 108, 78, 104 + w, 78, P3.a, 3, CAP_BUTT); }
    else ln(c, 40, 96, 1240, 96, t.divider, 1.4f, CAP_BUTT);
}

std::string Painter::styleName(int i) const {
    i = clampI(i, 0, ST_COUNT - 1);
    return host.styleNames[i].empty() ? STYLE_NAMES[i] : host.styleNames[i];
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
    feld(c, l, tp, r, b, FLAECHE);
    if (title.empty()) return;
    if (form() == FAM_APEX) { ln(c, l + 24, tp + 19, l + 24, tp + 37, t.accent, 3, CAP_BUTT); text(c, title, l + 36, tp + 36, F.regular, 23, t.text2, AL_LEFT); }
    else text(c, title, l + 30, tp + 36, kopfSchrift(), form() == FAM_NITRO ? 29.f : 22.f, t.text2, AL_LEFT);
}

void Painter::line(Canvas& c, float x, float y, const std::string& kk, const std::string& v) {
    float z = 22; while (z > 16 && measure(c, kk, F.regular, z) > 134) z -= 0.5f;
    text(c, kk, x, y, F.regular, z, t.text2, AL_LEFT);
    text(c, cut(c, v, 400, F.regular, 26), x + 144, y, F.regular, 26, t.text, AL_LEFT);
}

void Painter::button(Canvas& c, float l, float tp, float r, float b, const std::string& label, float size, std::function<void()> a) {
    const uint32_t col = feld(c, l, tp, r, b, TASTE, pressed == (int)hits.size());
    tastenText(c, label, (l + r) / 2, tp, b, size, col, r - l - 32);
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
        const uint32_t col = feld(c, x, tp, x + w, b, s && on ? AKTIV : form() == FAM_APEX ? TASTE : ZEILE, pr);
        tastenText(c, labels[i], x + w / 2, tp, b, 26, on ? col : t.text2, w - 24);
        if (on) hit(x, tp, x + w, b, [a, i] { a(i); });
    }
}

void Painter::toggle(Canvas& c, float l, float tp, float r, float b, const std::string& label, bool v, bool on, std::function<void()> a) {
    feld(c, l, tp, r, b, ZEILE, on && pressed == (int)hits.size());
    text(c, label, l + 24, (tp + b) / 2 + 9, F.regular, 24, on ? t.text : t.text2, AL_LEFT);
    float cy = (tp + b) / 2, x1 = r - 20, x0 = x1 - 72;
    schalter(c, x0, x1, cy, 18, v, on);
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
    // v2.19 (9.1): Titel ab x 89 (Display), Fortschritt ab max(348, Titelende + 24) bis hoechstens 694, 17 px, Grundlinie 33,
    // Balken 208 × 6 bei y 44 – Displaypixel × 1,25. Nie unter dem Titel, rechts bleibt Platz fuer Uhr und Status.
    {
        const float D = 1.25f;
        float titleEnd = 112 + measure(c, "Meine Garage", kopfSchrift(), form() == FAM_NITRO ? 44.f : 36.f);
        float px = std::max(348 * D, titleEnd + 24 * D), maxX = 694 * D;
        std::string pg = std::to_string(n) + " von " + std::to_string(MS_COUNT) + " eingerichtet";
        float z = 17 * D;
        while (z > 13 * D && px + measure(c, pg, F.regular, z) > maxX) z -= 0.5f;
        text(c, pg, px, 33 * D, F.regular, z, n == MS_COUNT ? t.accent : t.text2, AL_LEFT);
        float bw = std::min(208 * D, maxX - px);
        rrect(c, px, 44 * D, px + bw, 50 * D, 3 * D, t.track);
        if (n > 0) rrect(c, px, 44 * D, px + bw * n / MS_COUNT, 50 * D, 3 * D, t.accent);
    }
    // ---- Bewegung im Cockpit (direkte Einstellung, keine Stand-Sperre; thermische Begrenzung bleibt)
    group(c, 40, 108, 632, 452, "Bewegung im Cockpit");
    static const char* const LV[3] = {"Aus", "Dezent", "Lebendig"};
    static const char* const FT[3][3] = {
        {"Fahrspuren aus", "Dezente Fahrspuren", "Kr\xC3\xA4" "ftigere Fahrspuren"},
        {"Ruhige Streckenr\xC3\xA4nder", "Dezente Bewegung am Streckenrand", "Kr\xC3\xA4" "ftigere Bewegung am Streckenrand"},
        {"Keine Blitzspuren", "Dezente Blitzspuren", "Kr\xC3\xA4" "ftigere Blitzspuren"}};
    const int fi = clampI(fam, 0, 2);
    int lv = clampI(prefs.flow, 0, 2);
    segmented(c, 64, 160, 608, 224, LV, 3, lv, true, [this](int i) { edit("i:flow=" + std::to_string(i)); });
    text(c, FT[fi][lv], 64, 260, F.regular, 20, t.text2, AL_LEFT);
    toggle(c, 64, 284, 608, 348, "Bewegung reduzieren", prefs.flowCalm != 0, true,
           [this] { edit(std::string("i:flow_calm=") + (prefs.flowCalm ? "0" : "1")); });
    FlowCaps cp = flowCaps(prefs.flow, prefs.flowCalm != 0, flowGovernor().thermal, flowGovernor().perfCap);
    std::string eff = std::string("Wirksam: ") + FT[fi][cp.level];
    if (prefs.flowCalm && lv > 0) eff += " \xC2\xB7 Bewegung reduziert";
    else if (flowGovernor().thermal >= 2) eff += " \xC2\xB7 W\xC3\xA4rme: gedrosselt";
    else if (flowGovernor().thermal < 0 && lv > 1) eff += " \xC2\xB7 W\xC3\xA4rme unbekannt: h\xC3\xB6" "chstens dezent";
    else if (cp.level < lv) eff += " \xC2\xB7 Bildzeit: gedrosselt";
    text(c, cut(c, eff, 548, F.regular, 20), 64, 392, F.regular, 20, cp.level < lv ? t.hint : t.text2, AL_LEFT);
    group(c, 40, 468, 632, 620, "Fortschritt");
    text(c, "Z\xC3\xA4hlt nur Einrichten und Entdecken, je einmal.", 64, 544, F.regular, 20, t.text, AL_LEFT);
    text(c, "Keine Punkte f\xC3\xBCr Tempo, Drehmoment oder Strecke.", 64, 576, F.regular, 20, t.text2, AL_LEFT);
    // ---- Abzeichen: je Zeile Name, echte Bedingung, Haken oder Schloss (keine versprochenen Effekte)
    group(c, 648, 108, 1240, 620, "Abzeichen");
    bool anim = false;
    float ru = garageOpen ? (nowU - garageOpen - 120) / 900.f : 1.f;
    bool animated = fx.caps.ripple;            // Bewegung reduzieren / Aus: ohne Aufploppen
    for (int i = 0; i < MS_COUNT; i++) {
        const MilestoneInfo& m = MILESTONES[i];
        float y = 150 + i * 76.f, cy = y + 32;
        bool h = (have & m.bit) != 0;
        float rv = animated && (garageReveal & m.bit) ? clampv(ru, 0.f, 1.f) : 1.f;
        if (rv < 1) anim = true;
        badge(c, 704, cy, 26, i, h, rv);
        // Tippring: der einzige im aktiven Renderer wirksame Schalter (Flow::drawRipple), nur wenn Tipp-Rueckmeldung laeuft
        bool ringSwitch = h && m.bit == MS_TARGETS && fx.caps.ripple;
        float textW = ringSwitch ? 250.f : 400.f;
        text(c, m.title, 748, y + 28, F.bold, 22, h ? t.text : t.text2, AL_LEFT);
        text(c, cut(c, m.how, textW, F.regular, 18), 748, y + 54, F.regular, 18, t.text2, AL_LEFT);
        if (ringSwitch) {
            bool act = (prefs.flowCosOff & m.bit) == 0;
            float x0 = 1124, x1 = 1216;
            bool pr = pressed == (int)hits.size();
            text(c, "Tippring", x0 - 14, cy + 7, F.regular, 19, t.text2, AL_RIGHT);
            const uint32_t col = feld(c, x0, cy - 18, x1, cy + 18, act ? AKTIV : TASTE, pr);
            text(c, act ? "An" : "Aus", (x0 + x1) / 2, cy + 8, F.regular, 22, col, AL_CENTER);
            int bit = m.bit;
            hit(x0 - 120, cy - 36, x1 + 16, cy + 36, [this, bit] { edit("i:flow_cos_off=" + std::to_string(prefs.flowCosOff ^ bit)); });
        } else if (h) {
            Paint ck = Paint::strokeP(t.accent, 3.2f, CAP_ROUND, JOIN_ROUND);
            Path q; q.moveTo(1180, cy + 1); q.lineTo(1190, cy + 11); q.lineTo(1210, cy - 10);
            c.drawPath(q, ck);
        } else lock(c, 1196, cy - 2, t.text2);
    }
    text(c, "Gilt sofort \xC2\xB7 Designs und Funktionen bleiben alle frei verf\xC3\xBCgbar.", 40, 684, F.regular, 20, t.text2, AL_LEFT);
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
