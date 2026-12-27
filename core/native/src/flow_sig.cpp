// v2.10 Signaturen: eigene Bewegungssprache je Cockpit-Design, angelehnt an Racing-Game-UIs statt Hersteller-Radios.
//  Eigen "Neon"        Neon-Komet mit Scanstrahl, Leuchtkopf, Streifen-Funken, Blende
//  Amethyst "Prisma"   zwei Lichtpulse treffen sich (Bloom + Stern), Kristall-Marke und -Funken, Iris-Uebergang
//  Clubsport "Startampel"  fuenf Startlichter, "Lights out" mit Startschuss-Lichtlauf, Chevrons, LED-Leiste, Schraegwischer
//  Porzellan "Glanz"   Lackglanz ueber dem Band, Ring-Marke, Perlen, Kapsel-Impuls, Vorhang
//  Maxim "HUD"         Hochlauf in sieben Feldern, Zielklammern, Datenbits, Chevron-Impuls, Jalousie
// Gleiche Grenzen wie Flow: nur kurze Sequenzen (<= 1,2 s, <= 30 Bilder/s), keine Reservierung je Bild (ein Pfad wird
// wiederverwendet), nie in Zahl oder Schild, nie Warn-/Okfarben.
#include <algorithm>
#include <cmath>
#include "flow.h"
#include "k706.h"

namespace k706 {

const char* const FLOW_SIG_NAME[FLOW_SIG_COUNT] = {"Neon", "Prisma", "Startampel", "Glanz", "HUD"};
const char* const FLOW_SIG_DESC[FLOW_SIG_COUNT] = {
    "Neon-Komet mit Scanstrahl, Leuchtkopf, Lichtstreifen",
    "Lichtpulse mit Bloom, Kristall-Marke und -Funken, Iris",
    "Startlichter + Lights out, Chevrons, LED-Leiste, Wischer",
    "Lackglanz, Ring-Marke, Perlen, Kapsel, Vorhang",
    "HUD-Hochlauf, Zielklammern, Datenbits, Jalousie"};

static float easeOut(float u) { u = clampv(u, 0.f, 1.f); float v = 1.f - u; return 1.f - v * v * v; }
static float easeInOut(float u) { u = clampv(u, 0.f, 1.f); return u * u * (3.f - 2.f * u); }
static float win(float e, float a, float b) { return clampv((e - a) / (b - a), 0.f, 1.f); }

static void glow(Canvas& c, float x, float y, float rad, uint32_t col, float a) {
    if (a <= 0.004f || rad < 1) return;
    Shader s = Shader::radial(x, y, rad, flowAlpha(col, a), flowAlpha(col, 0.f));
    Paint q(0xFF000000); q.shader = &s;
    c.drawRect(x - rad, y - rad, x + rad, y + rad, q);
}

void Flow::diamond(Canvas& c, float x, float y, float rx, float ry, uint32_t col) {
    sig.reset();
    sig.moveTo(x, y - ry); sig.lineTo(x + rx, y); sig.lineTo(x, y + ry); sig.lineTo(x - rx, y); sig.close();
    c.drawPath(sig, Paint(col), true);
}

void Flow::chevron(Canvas& c, float x, float y, float h, float dir, uint32_t col, float w) {
    sig.reset();
    sig.moveTo(x - dir * h * 0.7f, y - h); sig.lineTo(x, y); sig.lineTo(x - dir * h * 0.7f, y + h);
    c.drawPath(sig, Paint::strokeP(col, w, CAP_ROUND, JOIN_MITER));
}

void Flow::brackets(Canvas& c, float l, float t, float r, float b, float arm, uint32_t col, float w) {
    Paint p = Paint::strokeP(col, w, CAP_SQUARE, JOIN_MITER);
    const float xs[2] = {l, r}, ys[2] = {t, b};
    for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) {
        float x = xs[i], y = ys[j], dx = i ? -arm : arm, dy = j ? -arm : arm;
        sig.reset(); sig.moveTo(x + dx, y); sig.lineTo(x, y); sig.lineTo(x, y + dy);
        c.drawPath(sig, p);
    }
}

// ================================================================== Startsequenzen (e = 0..1)
void Flow::introNeon(Canvas& c, const FlowRail& r, float e) {
    float s = -0.05f + 1.1f * easeOut(e);
    float fade = std::min(1.f, (1.f - e) * 5.f);
    uint32_t head = night ? light : accent;
    gradStroke(c, r, s - 0.34f, s, flowAlpha(accent, 0.f), flowAlpha(accent, 0.9f * fade), r.width * 1.7f);
    gradStroke(c, r, s - 0.14f, s, flowAlpha(head, 0.f), flowAlpha(head, fade), r.width * 0.6f);
    if (s >= 0 && s <= 1) {
        float x = r.x(s), y = r.y(s);
        glow(c, x, y, 62, accent, 0.75f * fade);
        glow(c, x, y, 26, head, 0.6f * fade);
        Shader v = Shader::linear(0, y - 74, 0, y + 46, {flowAlpha(accent, 0.f), flowAlpha(head, 0.85f * fade), flowAlpha(accent, 0.f)});
        Paint vp = Paint::strokeP(0xFF000000, 2.5f, CAP_BUTT); vp.shader = &v;
        c.drawLine(x, y - 74, x, y + 46, vp);
        c.drawCircle(x, y, r.width * 0.42f, Paint(flowAlpha(head, fade)));
    }
    float ig = win(e, 0.68f, 1.f);                // Zuendung: das ganze Band glimmt einmal auf
    if (ig > 0) {
        float a = 0.38f * (float)std::sin(ig * M_PI);
        gradStroke(c, r, 0, 1, flowAlpha(accent, a * 0.35f), flowAlpha(accent, a), r.width);
    }
}

void Flow::introPrisma(Canvas& c, const FlowRail& r, float e) {
    const float m = 0.5f;
    float ph = easeInOut(win(e, 0.f, 0.6f));
    float a1 = m * ph, a2 = 1.f - (1.f - m) * ph;
    float fade = 1.f - win(e, 0.78f, 1.f);
    if (e < 0.62f) {
        gradStroke(c, r, a1 - 0.18f, a1, flowAlpha(accent, 0.f), flowAlpha(accent, 0.9f), r.width * 1.3f);
        gradStroke(c, r, a2, a2 + 0.18f, flowAlpha(accent2, 0.9f), flowAlpha(accent2, 0.f), r.width * 1.3f);
        c.drawCircle(r.x(a1), r.y(a1), r.width * 0.55f, Paint(flowAlpha(light, 0.95f)));
        c.drawCircle(r.x(a2), r.y(a2), r.width * 0.55f, Paint(flowAlpha(light, 0.95f)));
    }
    for (int i = 0; i < 12; i++) {                 // Kristalle funkeln auf dem durchlaufenen Band
        float u = (i + 0.5f) / 12.f;
        if (u > a1 && u < a2) continue;
        float tw = 0.5f + 0.5f * (float)std::sin(e * 19.f + i * 2.3f);
        float a = tw * 0.85f * fade;
        if (a < 0.02f) continue;
        float h = 4.f + (i % 3) * 1.5f;
        diamond(c, r.x(u), r.y(u) - r.width - 8.f - (i % 3) * 5.f, h * 0.55f, h, flowAlpha(i % 2 ? accent2 : (night ? light : accent), a));
    }
    float b = win(e, 0.56f, 1.f);                 // Bloom + Stern am Treffpunkt
    if (b > 0) {
        float x = r.x(m), y = r.y(m), q = easeOut(b), a = 1.f - b;
        glow(c, x, y, 24.f + 34.f * q, accent2, 0.6f * a);
        c.drawCircle(x, y, 10.f + 46.f * q, Paint::strokeP(flowAlpha(accent, 0.7f * a), 2.f));
        uint32_t sc = night ? light : accent;
        c.drawLine(x - 20 - 110 * q, y, x + 20 + 110 * q, y, Paint::strokeP(flowAlpha(sc, 0.9f * a), 2.f, CAP_ROUND));
        c.drawLine(x, y - 10 - 26 * q, x, y + 10 + 26 * q, Paint::strokeP(flowAlpha(sc, 0.9f * a), 2.f, CAP_ROUND));
        diamond(c, x, y, 5.f, 9.f, flowAlpha(light, a));
        gradStroke(c, r, 0, 1, flowAlpha(accent, 0.3f * a), flowAlpha(accent2, 0.3f * a), r.width);
    }
}

void Flow::introLights(Canvas& c, const FlowRail& r, float e) {
    float t = e * (float)flowIntroMs(2);
    const float OUT = 860.f;
    uint32_t hot = night ? light : accent;
    if (t < OUT) {
        float house = win(t, 0.f, 120.f);
        float hh = r.width * 0.5f + 9.f;
        for (int k = 0; k < 5; k++) {
            float u = 0.14f + 0.18f * k, x = r.x(u), y = r.y(u);
            bool lit = t >= 120.f + k * 130.f;
            sig.reset();                            // Startlicht: kursives Feld (Rennspiel-Kursiv)
            sig.moveTo(x - 24 + 7, y - hh); sig.lineTo(x + 24 + 7, y - hh); sig.lineTo(x + 24 - 7, y + hh); sig.lineTo(x - 24 - 7, y + hh); sig.close();
            if (lit) {
                float on = win(t, 120.f + k * 130.f, 170.f + k * 130.f);
                glow(c, x, y, 64.f, accent, 0.5f * on);
                c.drawPath(sig, Paint(flowAlpha(accent, 0.25f + 0.7f * on)), true);
                c.drawPath(sig, Paint::strokeP(flowAlpha(hot, 0.9f * on), 2.f, CAP_BUTT, JOIN_MITER));
            } else {
                c.drawPath(sig, Paint(flowAlpha(track, 0.9f * house)), true);
                c.drawPath(sig, Paint::strokeP(flowAlpha(accent, 0.45f * house), 1.5f, CAP_BUTT, JOIN_MITER));
            }
        }
        return;
    }
    // Lights out: Startschuss – Lichtlauf mit langem Schweif und Chevrons
    float le = win(t, OUT, OUT + 300.f);
    float s = -0.05f + 1.15f * easeOut(le);
    float fade = 1.f - win(t, OUT + 220.f, flowIntroMs(2));
    gradStroke(c, r, s - 0.4f, s, flowAlpha(accent, 0.f), flowAlpha(accent, 0.95f * fade), r.width * 1.15f);
    gradStroke(c, r, s - 0.1f, s, flowAlpha(hot, 0.f), flowAlpha(hot, fade), r.width * 0.5f);
    for (int j = 0; j < 3; j++) {
        float u = s - 0.03f - 0.035f * j;
        if (u < 0 || u > 1) continue;
        chevron(c, r.x(u), r.y(u), r.width * 0.5f + 4.f, 1.f, flowAlpha(hot, fade * (0.9f - 0.25f * j)), 3.f);
    }
    if (s >= 0 && s <= 1) glow(c, r.x(s), r.y(s), 40.f, accent, 0.6f * fade);
}

void Flow::introGloss(Canvas& c, const FlowRail& r, float e) {
    float sx = -260.f + 1800.f * easeInOut(e);
    float fade = std::min(1.f, (1.f - e) * 6.f) * std::min(1.f, e * 8.f);
    c.save();
    c.clipRect(0, 64, 1280, 236);                 // nur Bandzone: Zahl und Schild bleiben unberuehrt
    sig.reset();
    sig.moveTo(sx - 70 + 50, 64); sig.lineTo(sx + 70 + 50, 64); sig.lineTo(sx + 70 - 50, 236); sig.lineTo(sx - 70 - 50, 236); sig.close();
    uint32_t core = night ? flowAlpha(light, 0.6f * fade) : flowAlpha(light, 0.95f * fade);
    Shader s = Shader::linear(sx - 120, 0, sx + 120, 0,
                              {flowAlpha(accent, 0.f), flowAlpha(accent, (night ? 0.14f : 0.2f) * fade), core,
                               flowAlpha(accent, (night ? 0.14f : 0.2f) * fade), flowAlpha(accent, 0.f)});
    Paint q(0xFF000000); q.shader = &s;
    c.drawPath(sig, q, true);
    c.restore();
    float u = (sx - r.x(0)) / std::max(1.f, r.x(1) - r.x(0));    // Glanzkante auf dem Band
    if (u > -0.06f && u < 1.06f) {
        gradStroke(c, r, u - 0.08f, u, flowAlpha(light, 0.f), flowAlpha(light, fade), r.width * 0.55f);
        gradStroke(c, r, u, u + 0.08f, flowAlpha(light, fade), flowAlpha(light, 0.f), r.width * 0.55f);
        if (u >= 0 && u <= 1) glow(c, r.x(u), r.y(u), 30.f, night ? light : accent, 0.5f * fade);
    }
    float pe = win(e, 0.55f, 1.f);                // danach ein Perlmutt-Schimmer ueber das Band
    if (pe > 0) {
        float a = 0.32f * (float)std::sin(pe * M_PI);
        gradStroke(c, r, 0, 1, flowAlpha(accent2, a), flowAlpha(accent, a), r.width * 0.9f);
    }
}

void Flow::introHud(Canvas& c, const FlowRail& r, float e) {
    float t = e * (float)flowIntroMs(4);
    float fade = 1.f - win(t, 800.f, 1000.f);
    uint32_t hc = night ? light : accent;
    float yc = r.y(0.5f);
    int lead = -1;
    for (int k = 0; k < 7; k++) {
        float tk = 60.f + k * 75.f;
        if (t < tk) break;
        lead = k;
        float dt = t - tk;
        float a = (dt < 160.f ? 1.f - 0.55f * dt / 160.f : 0.45f) * fade;
        float x0 = r.x(k / 7.f) + 3, x1 = r.x((k + 1) / 7.f) - 3;
        sig.reset();
        sig.moveTo(x0 + 6, yc - 14); sig.lineTo(x1 + 6, yc - 14); sig.lineTo(x1 - 6, yc + 14); sig.lineTo(x0 - 6, yc + 14); sig.close();
        if (dt < 200.f) glow(c, (x0 + x1) / 2, yc, 70.f, accent, 0.55f * (1.f - dt / 200.f) * fade);
        c.drawPath(sig, Paint(flowAlpha(accent, 0.8f * a)), true);
        c.drawPath(sig, Paint::strokeP(flowAlpha(hc, a), 2.f, CAP_BUTT, JOIN_MITER));
    }
    if (lead >= 0 && t < 600.f) {                 // Scan-Klammer am fuehrenden Feld
        float x0 = r.x(lead / 7.f), x1 = r.x((lead + 1) / 7.f);
        brackets(c, x0 - 4, yc - 22, x1 + 4, yc + 22, 10, flowAlpha(hc, 0.95f), 2.4f);
    }
    float lk = win(t, 560.f, 760.f);              // Zielerfassung: Klammern schnappen um die ganze Schiene
    if (lk > 0) {
        float off = 34.f * (1.f - easeOut(lk));
        brackets(c, r.x(0) - 16 - off, yc - 26 - off * 0.4f, r.x(1) + 16 + off, yc + 26 + off * 0.4f, 24, flowAlpha(accent, fade), 3.f);
    }
    float sl = win(t, 560.f, 1000.f);             // Scanlinie durch die Bandzone
    if (sl > 0 && sl < 1) {
        float y = 84.f + 150.f * easeInOut(sl);
        Shader s = Shader::linear(40, 0, 1240, 0, {flowAlpha(accent, 0.f), flowAlpha(accent, 0.6f * fade), flowAlpha(hc, 0.9f * fade),
                                                   flowAlpha(accent, 0.6f * fade), flowAlpha(accent, 0.f)});
        Paint p = Paint::strokeP(0xFF000000, 2.f, CAP_BUTT); p.shader = &s;
        c.drawLine(40, y, 1240, y, p);
    }
}

// ================================================================== Bandspitze (statisch)
void Flow::drawTip(Canvas& c, const FlowRail& r) {
    if (!caps.impulse || uCur < 0) return;
    float x = r.x(uCur), y = r.y(uCur);
    uint32_t hc = night ? light : accent;
    switch (style) {
        case 1:
            glow(c, x, y, 24, night ? accent2 : accent, night ? 0.5f : 0.32f);
            diamond(c, x, y, 6.5f, 11.f, hc);
            diamond(c, x, y, 2.5f, 4.5f, flowAlpha(night ? accent2 : light, 0.95f));
            break;
        case 2:
            glow(c, x, y, 26, accent, night ? 0.45f : 0.3f);
            chevron(c, x + 12, y, 9, 1, hc, 3.4f);
            chevron(c, x + 22, y, 7, 1, flowAlpha(hc, 0.55f), 2.8f);
            break;
        case 3:
            glow(c, x, y, 22, accent, night ? 0.35f : 0.22f);
            c.drawCircle(x, y, r.width * 0.75f + 3, Paint::strokeP(flowAlpha(accent, 0.9f), 2.2f));
            c.drawCircle(x, y, 3.4f, Paint(hc));
            break;
        case 4:
            brackets(c, x - 13, y - 15, x + 13, y + 15, 6, hc, 2.2f);
            c.drawRect(x - 1, y - 9, x + 1, y + 9, Paint(flowAlpha(hc, 0.8f)));
            break;
        default:
            glow(c, x, y, 26, accent, night ? 0.6f : 0.4f);
            c.drawCircle(x, y, r.width * 0.3f, Paint(flowAlpha(hc, 0.95f)));
            break;
    }
}

// ================================================================== Partikel, Impuls, Tipp, Seitenwechsel
void Flow::particle(Canvas& c, const FlowRail& r, const FlowParticle& p, uint32_t pc, float a) {
    float dir = p.v < 0 ? 1.f : -1.f;
    float dy = p.off * r.width * 0.32f;
    float x = r.x(p.u), y = r.y(p.u) + dy;
    switch (style) {
        case 1: {                                   // Kristall-Funken steigen auf
            float age = 1.f - p.life / p.max;
            diamond(c, x, y - r.width * 0.6f - age * 24.f, 2.6f, 4.6f, flowAlpha(p.off > 0 ? accent2 : pc, a));
            break;
        }
        case 2:                                     // Chevrons
            chevron(c, x, r.y(p.u), r.width * 0.32f + 2.f, dir, flowAlpha(pc, a), 2.6f);
            break;
        case 3: {                                   // Perlen
            float rr = 1.6f + 2.4f * (p.life / p.max);
            c.drawCircle(x, y, rr, Paint(flowAlpha(pc, a)));
            break;
        }
        case 4: {                                   // Datenbits auf drei Spuren
            float lane = p.off > 0.33f ? -1.f : p.off < -0.33f ? 1.f : 0.f;
            float yy = r.y(p.u) + lane * (r.width * 0.5f + 6.f), s = 2.6f;
            c.drawRect(x - s, yy - s, x + s, yy + s, Paint(flowAlpha(pc, a)));
            float u1 = clampv(p.u + dir * p.len * 0.6f, 0.f, 1.f);
            c.drawLine(x + dir * 5.f, yy, r.x(u1), yy, Paint::strokeP(flowAlpha(pc, a * 0.5f), 1.4f));
            break;
        }
        default: {                                  // Neon-Streifen
            float u1 = clampv(p.u + dir * p.len, 0.f, 1.f);
            c.drawLine(x, y, r.x(u1), r.y(u1) + dy, Paint::strokeP(flowAlpha(pc, a), 2.6f, CAP_ROUND));
            break;
        }
    }
}

void Flow::impulseShape(Canvas& c, float cx, float y, float half, float x) {
    uint32_t hc = night ? light : accent;
    float iv = impVis;
    switch (style) {
        case 1:                                     // Faden + Kristall
            c.drawLine(cx - half, y, cx + half, y, Paint::strokeP(track, 2, CAP_ROUND));
            if (std::fabs(x - cx) > 0.8f) c.drawLine(cx, y, x, y, Paint::strokeP(flowAlpha(iv >= 0 ? accent : accent2, 1.f), 3, CAP_ROUND));
            c.drawRect(cx - 1, y - 5, cx + 1, y + 5, Paint(flowAlpha(hc, 0.55f)));
            diamond(c, x, y, 5.5f, 9.f, hc);
            break;
        case 2: {                                   // LED-Leiste (11 Segmente), leuchtet von der Mitte in Fahrtrichtung
            const int N = 11;
            float sw = 2.f * half / N;
            for (int i = 0; i < N; i++) {
                float xi = cx - half + (i + 0.5f) * sw, rel = (xi - cx) / half;
                bool lit = i == N / 2 || (rel * iv > 0 && std::fabs(rel) <= std::fabs(iv) + 0.5f / N);
                uint32_t col = i == N / 2 ? flowAlpha(hc, 0.6f) : lit ? flowAlpha(accent, 0.55f + 0.45f * std::fabs(rel)) : track;
                c.drawRoundRect(xi - sw * 0.36f, y - 5, xi + sw * 0.36f, y + 5, 2, 2, Paint(col));
            }
            break;
        }
        case 3: {                                   // Kapsel
            c.drawRoundRect(cx - half, y - 4, cx + half, y + 4, 4, 4, Paint(track));
            float lo = std::min(cx, x), hi = std::max(cx, x);
            if (hi - lo > 1) c.drawRoundRect(lo - 4, y - 4, hi + 4, y + 4, 4, 4, Paint(flowAlpha(accent, iv >= 0 ? 0.95f : 0.7f)));
            c.drawCircle(x, y, 6.5f, Paint(hc));
            c.drawCircle(x, y, 6.5f, Paint::strokeP(flowAlpha(accent, 0.9f), 2.f));
            break;
        }
        case 4: {                                   // Chevrons, Anzahl nach Betrag
            c.drawLine(cx - half, y, cx + half, y, Paint::strokeP(track, 2, CAP_BUTT));
            c.drawRect(cx - 1.5f, y - 7, cx + 1.5f, y + 7, Paint(flowAlpha(hc, 0.7f)));
            float dir = iv >= 0 ? 1.f : -1.f;
            int n = std::min(4, (int)std::ceil(std::fabs(iv) * 4.f - 0.08f));
            for (int j = 0; j < n; j++) chevron(c, cx + dir * (12.f + j * 15.f), y, 6.5f, dir, flowAlpha(j == n - 1 ? hc : accent, 1.f - j * 0.15f), 3.f);
            break;
        }
        default:                                    // Neon-Balken mit Leuchtpunkt
            c.drawLine(cx - half, y, cx + half, y, Paint::strokeP(track, 3, CAP_ROUND));
            if (std::fabs(x - cx) > 0.8f) c.drawLine(cx, y, x, y, Paint::strokeP(flowAlpha(accent, iv >= 0 ? 1.f : 0.72f), 5, CAP_ROUND));
            c.drawRect(cx - 1, y - 6, cx + 1, y + 6, Paint(flowAlpha(hc, 0.55f)));
            glow(c, x, y, 12.f, accent, 0.45f);
            c.drawCircle(x, y, 4.2f, Paint(hc));
            break;
    }
}

void Flow::rippleShape(Canvas& c, float u, float rad) {
    float fa = 1.f - u;
    switch (style) {
        case 1:                                     // Doppelring + Kristall
            c.drawCircle(ripX, ripY, std::max(1.f, rad), Paint::strokeP(flowAlpha(accent, 0.6f * fa), 2.f));
            c.drawCircle(ripX, ripY, std::max(1.f, rad * 0.62f), Paint::strokeP(flowAlpha(accent2, 0.45f * fa), 1.5f));
            diamond(c, ripX, ripY, 6.f * fa + 1, 10.f * fa + 1, flowAlpha(night ? light : accent, 0.8f * fa));
            break;
        case 2: {                                   // Schraeger Lichtbalken quer durch die Taste
            float bx = ripL - 60.f + (ripR - ripL + 120.f) * easeOut(u);
            c.drawRect(ripL, ripT, ripR, ripB, Paint(flowAlpha(accent, 0.1f * fa)));
            sig.reset();
            sig.moveTo(bx - 14 + 22, ripT); sig.lineTo(bx + 14 + 22, ripT); sig.lineTo(bx + 14 - 22, ripB); sig.lineTo(bx - 14 - 22, ripB); sig.close();
            c.drawPath(sig, Paint(flowAlpha(night ? light : accent, 0.35f * fa)), true);
            break;
        }
        case 3: {                                   // weicher Tropfen
            Shader s = Shader::radial(ripX, ripY, std::max(1.f, rad), flowAlpha(accent, 0.28f * fa), flowAlpha(accent, 0.f));
            Paint q(0xFF000000); q.shader = &s;
            c.drawRect(ripL, ripT, ripR, ripB, q);
            c.drawCircle(ripX, ripY, std::max(1.f, rad * 0.9f), Paint::strokeP(flowAlpha(accent, 0.35f * fa), 1.5f));
            break;
        }
        case 4: {                                   // Zielklammern schnappen an die Kanten
            float in = 4.f + 18.f * (1.f - easeOut(std::min(1.f, u * 2.2f)));
            c.drawRect(ripL, ripT, ripR, ripB, Paint(flowAlpha(accent, 0.14f * fa)));
            brackets(c, ripL + in, ripT + in, ripR - in, ripB - in, 14, flowAlpha(night ? light : accent, fa), 3.f);
            break;
        }
        default:
            c.drawCircle(ripX, ripY, std::max(1.f, rad), Paint(flowAlpha(accent, 0.2f * fa)));
            break;
    }
}

void Flow::pageShape(Canvas& c, uint32_t bg, float ease) {
    float rest = 1.f - ease;
    switch (style) {
        case 1: {                                   // Iris von der Mitte
            float R = 60.f + 940.f * ease;
            Shader s = Shader::radial(640, 400, R, flowAlpha(bg, 0.f), flowAlpha(bg, std::min(1.f, rest * 1.25f)));
            Paint q(0xFF000000); q.shader = &s;
            c.drawRect(0, -100, 1280, 820, q);
            break;
        }
        case 2: {                                   // Schraegwischer mit Lichtkante
            float wx = -160.f + 1600.f * ease;
            sig.reset();
            sig.moveTo(wx + 120, -100); sig.lineTo(1400, -100); sig.lineTo(1400, 820); sig.lineTo(wx - 120, 820); sig.close();
            c.drawPath(sig, Paint(flowAlpha(bg, 0.95f)), true);
            c.drawLine(wx + 120, -100, wx - 120, 820, Paint::strokeP(flowAlpha(accent, 0.9f * rest), 6.f, CAP_BUTT));
            break;
        }
        case 3: {                                   // Vorhang nach unten
            float yv = -140.f + 960.f * easeOut(ease);
            Shader s = Shader::linear(0, yv, 0, yv + 140, {flowAlpha(bg, 0.f), flowAlpha(bg, 0.9f)});
            Paint q(0xFF000000); q.shader = &s;
            c.drawRect(0, std::max(-100.f, yv), 1280, 820, q);
            break;
        }
        case 4: {                                   // Jalousie mit Scankanten
            for (int k = 0; k < 10; k++) {
                float le = clampv((ease - k * 0.035f) / 0.685f, 0.f, 1.f);
                float h = 72.f * (1.f - easeOut(le)), y0 = k * 72.f;
                if (h < 0.5f) continue;
                c.drawRect(0, y0, 1280, y0 + h, Paint(flowAlpha(bg, 0.94f)));
                c.drawRect(0, y0 + h - 1, 1280, y0 + h + 1, Paint(flowAlpha(accent, 0.8f * (1.f - le))));
            }
            break;
        }
        default: {
            float a = rest * 0.85f;
            if (a > 0.004f) c.drawRect(0, -100, 1280, 820, Paint(flowAlpha(bg, a)));
            break;
        }
    }
}

}  // namespace k706
