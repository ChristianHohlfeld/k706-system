// v2.9 Cockpit-Design "Maxim" (Astra, Racing HUD, Designrevision 02; K706-Maxim.md, Maxim-Tokens.json, Maxim-Referenz.cjs).
// Reiner Zeichner wie die uebrigen Designs: Messwerte, Warnzustaende und Freigaben kommen fertig vom Painter.
// Statisch (psStatic): Strecke + Toenung, passive Spur und Skala, inaktive Drehzahlsegmente, Beschriftungen, Gitter, Dock, Signatur.
// Akzent (psAccent, 1280 x 320): aktive Tempospur. Dynamisch: Zeiger, Zahlen, aktive Segmente, Verlauf, Fuellungen, Last.
#include "cockpit.h"
#include "k706.h"
#include <cmath>

namespace k706 {

static const MaximTok MX_NIGHT = {
    0xFFFFFCF8, 0xFFE4D6DF, 0xFFFF5373, 0xFF57323F, 0xFFBC99A9, 0xFF653146, 0xFFFFFDFC, 0xFFEDFF68, 0xFF1C1115, 0xFF57303D,
    0xFFFF708A, 0xFFFFF6F4, 0x994D3742, 0x40EEE5EE, 0x29FCE2EB, 0x18FCE2EB, 0xFFFF5178,
    {0xFFC41847, 0xFFFF2856, 0xFFFF8988, 0xFFFF4569}, {0xFFDE1645, 0xFFFF2B56, 0xFFFFB59D}, {0xFFFF355F, 0xFFFF9290},
    {0xD94D1821, 0xF520101A}, {0xF00D080F, 0xBD1C0710, 0x94160710, 0x83110810, 0xF5110711},
    {0xF2100911, 0xC7180A13, 0x0014080F}, {0xE8130B14, 0xBF170C17, 0x00160A14}, {0, 0}};
static const MaximTok MX_DAY = {
    0xFF220E18, 0xFF503240, 0xFFAA0032, 0xFFC9B6BF, 0xFF7E5F6F, 0xFFC09DA9, 0xFF4D1821, 0xFFDBFF43, 0xFF260814, 0xFFD3BFC7,
    0xFFFFD5DC, 0xFFFFFAF8, 0x99A26678, 0x4046192F, 0x2549182C, 0x1849182C, 0xFFF0607A,
    {0xFF4D1821, 0xFFAC002F, 0xFFBE154A, 0xFF780021}, {0xFF681029, 0xFFBD0137, 0xFFDF2050}, {0xFF810024, 0xFFBC003A},
    {0xFF65172A, 0xFF3C0A19}, {0xFDFDFBFA, 0xEEF7F2F1, 0xD6FBF9F5, 0xCCFCF9F6, 0xEDEEE4E9},
    {0xFFFFFCFA, 0xCCFFFCFA, 0x00FCF8F5}, {0xFAFAF8F8, 0xE0F7F3F4, 0x00FCF9F6}, {0xABFFFFFF, 0x00FFFFFF}};

static const char* const LABEL[4] = {"Browser", "Grokbot", "YouTube", "Apps"};
static const int ICON[4] = {I_WEB, I_GROK, I_VIDEO, I_APPS};
static const float LX = 539, LW = 208, LZ = LX + LW * .22f;   // wie cockpit.cpp: Null bei 584.76

static Shader lin(float x0, float y0, float x1, float y1, const uint32_t* c, const float* pos, int n) {
    Shader s; s.kind = Shader::LINEAR; s.x0 = x0; s.y0 = y0; s.x1 = x1; s.y1 = y1; s.n = n;
    for (int i = 0; i < n; i++) { s.colors[i] = c[i]; s.pos[i] = pos[i]; }
    return s;
}
static Shader rad(float r, const uint32_t* c, const float* pos, int n) {
    Shader s; s.kind = Shader::RADIAL; s.x0 = 0; s.y0 = 0; s.r = r; s.n = n;
    for (int i = 0; i < n; i++) { s.colors[i] = c[i]; s.pos[i] = pos[i]; }
    return s;
}
/** Drehzahlachse: a(u) = 152 + 178u Grad, Halbachsen 228+d / 184+d um (640,380). */
static void at(float u, float d, float& x, float& y) {
    double a = (152.0 + 178.0 * u) * M_PI / 180.0;
    x = (float)(640.0 + (228.0 + d) * std::cos(a));
    y = (float)(380.0 + (184.0 + d) * std::sin(a));
}
static float xm(float kmh) { return 56.f + 1168.f * kmh / 180.f; }

void Cockpit::maximPoly(Path& p, float lo, float hi, float inside, float outside) const {
    int steps = std::max(1, (int)std::ceil((hi - lo) * 240.f));
    float x, y;
    for (int k = 0; k <= steps; k++) { at(lo + (hi - lo) * k / steps, outside, x, y); if (k) p.lineTo(x, y); else p.moveTo(x, y); }
    for (int k = steps; k >= 0; k--) { at(lo + (hi - lo) * k / steps, inside, x, y); p.lineTo(x, y); }
    p.close();
}

void Cockpit::maximInit() {
    mx = night ? &MX_NIGHT : &MX_DAY;
    cText = mx->text; cSub = mx->text2; cLine = mx->divider; cAcc = mx->accent; cDot = mx->needleRim; cTrack = mx->track;
    cNeedle = mx->needle; cNeedleRim = mx->needleRim;
    mxRail.moveTo(59, 129); mxRail.lineTo(1227, 129); mxRail.lineTo(1221, 139); mxRail.lineTo(53, 139); mxRail.close();
    static const float P4[4] = {0, .36f, .62f, 1}, P3[3] = {0, .7f, 1}, P2[2] = {0, 1};
    bandShader = lin(56, 0, 1224, 0, mx->rail, P4, 4);
    maximPoly(mxInner, 0, 1, -17, -15);
    for (int i = 0; i < 70; i++) {
        maximPoly(mxSeg[i], (i + .10f) / 70.f, (i + .90f) / 70.f, -8, 8);
        mxSegs.addPath(mxSeg[i], 0, 0);
        mxGroup[i / 10].addPath(mxSeg[i], 0, 0);
    }
    mxTachSh = lin(0, 469, 0, 197, mx->tach, P3, 3);
    for (int k = 0; k <= 7; k++) {
        at(k / 7.f, 12, mxTip[k][0], mxTip[k][1]); at(k / 7.f, 19, mxTip[k][2], mxTip[k][3]);
        at(k / 7.f, 34, mxDigit[k][0], mxDigit[k][1]); mxDigit[k][1] += 7;
    }
    uint32_t hv[2] = {pal.histTop, pal.histBot};
    histFill = lin(0, 383, 0, 474, hv, P2, 2);
    histStroke = lin(56, 0, 356, 0, mx->line, P2, 2); hasHistStroke = true;
    // v2.14 (Chris): Tank als schraeger Fluessigkeitsbehaelter (Maxim-Schraege wie Spur und Streifen) statt Segmentbalken
    {
        Vessel& v = mxVessel;
        v.l = 981; v.r = 1229; v.t = 428; v.b = 484;
        const float sk = 14;   // Schraege oben nach rechts versetzt
        v.clip.moveTo(v.l + sk, v.t); v.clip.lineTo(v.r, v.t); v.clip.lineTo(v.r - sk, v.b); v.clip.lineTo(v.l, v.b); v.clip.close();
        uint32_t lq[2] = {mx->line[0], (mx->line[0] & 0x00FFFFFF) | 0x8C000000};
        v.liq = lin(0, v.t, 0, v.b, lq, P2, 2);
        v.surface = mx->line[1];
        // Viertelmarken an der rechten Schraegkante (wie Fuellstandsmarken eines Kanisters)
        for (int i = 1; i <= 3; i++) {
            float y = v.b - (v.b - v.t) * i / 4.f, x = v.r - sk * (y - v.t) / (v.b - v.t);
            float w = i == 2 ? 16.f : 9.f;
            mxTicks.moveTo(x - w - 3, y - 1); mxTicks.lineTo(x - 3, y - 1); mxTicks.lineTo(x - 3, y + 1); mxTicks.lineTo(x - w - 3, y + 1); mxTicks.close();
        }
    }
    loadShader = lin(0, 0, 1, 0, mx->line, P2, 2);
    mxTab.moveTo(-3, -14); mxTab.lineTo(3, -14); mxTab.lineTo(3, 5); mxTab.lineTo(10, 15); mxTab.lineTo(-10, 15); mxTab.lineTo(-3, 5); mxTab.close();
    for (int i = 0; i < 4; i++) {
        float x = 40 + 304 * i;
        Path& p = tilePath[i];
        p.moveTo(x + 17, 586); p.lineTo(x + 288, 586); p.lineTo(x + 271, 658); p.lineTo(x, 658); p.close();
        mxDockSh[i] = lin(x, 0, x + 288, 0, mx->dock, P2, 2);
    }
    // Astra: einzige zusaetzliche Bildressource; nur im gueltigen GL-Kontext (Cockpit entsteht im Render-Thread)
    if (F.circuit && F.circuitW > 0 && F.circuitH > 0) mxCircuit = g.makeTexture(F.circuitW, F.circuitH, F.circuit->data(), false, true);
}

// ------------------------------------------------------------------ statisch
void Cockpit::maximGround(Canvas& c) {
    if (mxCircuit) c.drawTexture(mxCircuit.get(), 0, 0, 1280, 720, 1, true);
    else rect(c, 0, 0, 1280, 720, 0, pal.bg, nullptr);   // Ersatzflaeche bei fehlender Ressource
    static const float P5[5] = {0, .21f, .49f, .79f, 1}, P3[3] = {0, .64f, 1}, PS[3] = {0, .60f, 1}, P2[2] = {0, 1};
    Shader g0 = lin(0, 0, 0, 720, mx->ground, P5, 5);
    rect(c, 0, 0, 1280, 720, 0, 0, &g0);
    {
        c.save(); c.translate(640, 362);
        Shader m = rad(311, mx->mid, P3, 3);
        Paint q(0xFF000000); q.shader = &m;
        c.drawRect(-640, -362, 640, 358, q);
        c.restore();
    }
    for (int side = 0; side < 2; side++) {
        c.save(); c.translate(side ? 1148.f : 132.f, 350); c.scale(1, 240.f / 375.f);
        Shader s = rad(375, mx->side, PS, 3);
        Paint q(0xFF000000); q.shader = &s;
        c.drawRect(-375, -375, 375, 375, q);
        c.restore();
    }
    if (!night) {   // Leseflaeche unter dem Schild, immer an derselben Stelle
        c.save(); c.translate(884, 427);
        Shader r = rad(156, mx->reserve, P2, 2);
        Paint q(0xFF000000); q.shader = &r;
        c.drawRect(-164, -160, 164, 160, q);
        c.restore();
    }
}

void Cockpit::maximStripes(Canvas& c, float x, float y, float h) {
    static const int A[3] = {0x59, 0xB0, 0xFF};
    for (int j = 0; j < 3; j++) {
        float xj = x + 8 * j;
        Path p; p.moveTo(xj + 6, y); p.lineTo(xj + 11, y); p.lineTo(xj + 5, y + h); p.lineTo(xj, y + h); p.close();
        Paint q(cAcc); q.alpha(A[j]); c.drawPath(p, q);
    }
}

void Cockpit::maximStatic(Canvas& c) {
    const Face& bi = F.face[F_BARLOW_BI]; const Face& bc = F.face[F_BARLOW_B];
    maximGround(c);
    // Tempospur passiv
    fill(c, mxRail, mx->track, nullptr);
    for (int m = 0; m <= 180; m += 5) {
        bool M = m % 20 == 0;
        float y = M ? 113.f : m % 10 == 0 ? 117.f : 120.f;
        line(c, xm(m), 124, xm(m) + (124 - y) * .34f, y, M ? 2.45f : 1.55f, M ? cSub : mx->tick);
    }
    for (int m = 0; m <= 180; m += 20) text(c, numStr(m), xm(m) + 2, 106, 26, cSub, bi, AL_CENTER, .4f, 1.f);
    // Drehzahl links
    maximStripes(c, 53, 231, 15);
    text(c, "DREHZAHL", 92, 247, 20, cSub, F.face[F_INTER_B], AL_LEFT, 1.4f, 1.f);
    const float x = 56, y = 383, W = 300, h = 91;
    for (int i = 0; i <= 3; i++) line(c, x, y + i * h / 3, x + W, y + i * h / 3, 1, i == 3 ? mx->tick : mx->gridH);
    for (int i = 0; i <= 6; i++) line(c, x + 50 * i, y, x + 50 * i, y + h, 1, mx->gridV);
    text(c, "\xE2\x88\x92" "30 s", x, 503, 18, cSub, F.face[F_INTER_B], AL_LEFT, 0, 1.f);
    text(c, "Jetzt", x + W, 503, 18, cSub, F.face[F_INTER_B], AL_RIGHT, 0, 1.f);
    // Umwelt rechts
    icon(c, I_TEMP, 998, 239, 28, cAcc, 1.85f);
    text(c, "AUSSEN", 1024, 247, 20, cSub, F.face[F_INTER_B], AL_LEFT, 1.4f, 1.f);
    icon(c, I_TANK, 998, 399, 28, cAcc, 1.85f);
    text(c, "TANK", 1024, 407, 20, cSub, F.face[F_INTER_B], AL_LEFT, 1.4f, 1.f);
    text(c, "L", 1225, 411, 28, cSub, bc, AL_RIGHT, 0, 1.f);
    fill(c, mxVessel.clip, mx->inner, nullptr);   // Behaelterboden; Fluessigkeit + Rand dynamisch (Painter, maximTank)
    fill(c, mxTicks, mx->tick, nullptr);
    // Drehzahlbogen passiv
    fill(c, mxInner, mx->inner, nullptr);
    fill(c, mxSegs, mx->inactive, nullptr);
    for (int k = 0; k <= 7; k++) {
        line(c, mxTip[k][0], mxTip[k][1], mxTip[k][2], mxTip[k][3], 2, cSub);
        text(c, numStr(k), mxDigit[k][0], mxDigit[k][1], 22, cSub, bc, AL_CENTER, .25f, 1.f);
    }
    text(c, "\xC3\x97" "1000", 883, 277, 19, cSub, bc, AL_LEFT, .25f, 1.f);
    loadStatic(c);
    // Schnellstart
    for (int i = 0; i < 4; i++) {
        float tx = 40 + 304 * i;
        fill(c, tilePath[i], 0, &mxDockSh[i]);
        stroke(c, tilePath[i], mx->edge, nullptr, 1.2f, CAP_BUTT);
        line(c, tx + 18, 587, tx + 73, 587, 2.2f, mx->dockLine);
        tileFace(c, i);
    }
    // Signatur
    maximStripes(c, 40, 688, 13);
    text(c, "MAXIM", 76, 702, 22, cText, bi, AL_LEFT, 3.3f, 1.f);
    mxVerW = measure(c, versionText, 17, F.face[F_INTER], .15f);
    float end = std::min(1154.f, 1240.f - mxVerW - 16.f);
    if (end > 170) line(c, 158, 695, end, 695, 1, cLine);
    text(c, versionText, 1240, 702, 17, cSub, F.face[F_INTER], AL_RIGHT, .15f, 1.f);
}

void Cockpit::maximTile(Canvas& c, int i) {
    const Face& bi = F.face[F_BARLOW_BI];
    if (mxLabelW[i] <= 0) mxLabelW[i] = measure(c, LABEL[i], 29, bi, .4f);
    float x = 40 + 304 * i, ix = x + 144 - (mxLabelW[i] + 16) / 2;
    icon(c, ICON[i], ix, 622, 33, mx->tileIcon, 1.85f);
    text(c, LABEL[i], ix + 32.5f, 632, 29, mx->tileInk, bi, AL_LEFT, .4f, 1.f);
}

// ------------------------------------------------------------------ dynamisch
void Cockpit::maximBand(Canvas& c, const Texture* accent, bool valid, float kmh, bool over, int limit, int measured, bool strong, uint32_t warn,
                        uint32_t ringC) {
    float uu = valid ? u(kmh) : 0;
    float X = rail.atX(uu);
    if (valid && uu > 0) {
        c.save(); c.clipRect(0, 0, X, 172);
        if (accent) c.drawTexture(accent, 0, 0, 1280, 320); else drawAccent(c);
        c.restore();
    }
    if (valid) {   // Hauptstriche bis zum aktuellen Wert in text (ueber dem passiven text2)
        for (int m = 0; m <= 180 && m <= kmh; m += 20) line(c, xm(m), 124, xm(m) + 11 * .34f, 113, 2.45f, cText);
    }
    if (over && limit > 0 && limit <= 180) {
        float xl = rail.atX(u((float)limit));
        if (strong) {
            float xv = rail.atX(u((float)std::min(measured, 180)));
            if (xv > xl) rect(c, xl, 129, xv - xl, 10, 0, warn, nullptr);
        }
        line(c, xl, 121, xl, 147, 3, strong ? ringC : cSub);
    }
    if (!valid) return;
    c.save(); c.translate(X, 134);
    Paint rim = Paint::strokeP(mx->needleRim, 3.8f, CAP_ROUND, JOIN_ROUND);
    c.drawPath(mxTab, rim);
    fill(c, mxTab, mx->needle, nullptr);
    c.restore();
}

void Cockpit::maximScale(Canvas& c, int reached) {
    if (reached < 0) return;
    const Face& bi = F.face[F_BARLOW_BI];
    for (int m = 0; m <= reached && m <= 180; m += 20)
        text(c, numStr(m), xm(m) + 2, 106, 26, m == reached ? (night ? mx->needle : cAcc) : cText, bi, AL_CENTER, .4f, 1.f);
}

void Cockpit::tach(Canvas& c, bool valid, float r) {
    if (style != ST_MAXIM || !valid || r < 0 || std::isnan(r)) return;
    float f = std::max(0.f, std::min(1.f, r / 7000.f));
    Paint q(0xFF000000); q.shader = &mxTachSh;
    // volle Zehnergruppen in einem Aufruf, Rest einzeln, die angeschnittene Endzelle als wiederverwendeter Pfad
    int full = 0;
    while (full < 70 && (full + .90f) / 70.f <= f) full++;
    int g = 0;
    for (; (g + 1) * 10 <= full; g++) c.drawPath(mxGroup[g], q);
    for (int i = g * 10; i < full; i++) c.drawPath(mxSeg[i], q);
    if (full < 70) {
        float a = (full + .10f) / 70.f, b = (full + .90f) / 70.f;
        if (f > a) { mxPart.reset(); maximPoly(mxPart, a, std::min(b, f), -8, 8); c.drawPath(mxPart, q); }
    }
    const Face& bc = F.face[F_BARLOW_B];
    for (int k = 0; k <= 7 && k / 7.f <= f; k++) {
        line(c, mxTip[k][0], mxTip[k][1], mxTip[k][2], mxTip[k][3], 2, cText);
        text(c, numStr(k), mxDigit[k][0], mxDigit[k][1], 22, cText, bc, AL_CENTER, .25f, 1.f);
    }
    float x0, y0, x1, y1;
    at(f, -17, x0, y0); at(f, 15, x1, y1); line(c, x0, y0, x1, y1, 9, mx->needleRim);
    at(f, -16, x0, y0); at(f, 14, x1, y1); line(c, x0, y0, x1, y1, 5, mx->needle);
}

void Cockpit::maximRpm(Canvas& c, const std::string& s, uint32_t color) {
    const Face& bi = F.face[F_BARLOW_BI];
    if (s != mxRpmS) { mxRpmS = s; mxRpmW = measure(c, s, 98, bi, -1); }
    float k = mxRpmW > 213 ? 213 / mxRpmW : 1.f;
    text(c, s, 49, 342, 98, color, bi, AL_LEFT, -1, k);
    text(c, "U/min", std::max(255.f, 49 + mxRpmW * k + 11), 340, 25, cSub, F.face[F_BARLOW_B], AL_LEFT, .25f, 1.f);
}

void Cockpit::maximTemp(Canvas& c, bool ok, const std::string& s) {
    const Face& bi = F.face[F_BARLOW_BI];
    if (s != mxTempS) { mxTempS = s; mxTempW = measure(c, s, 98, bi, -1); mxDegW = measure(c, "\xC2\xB0" "C", 36, bi, 0); }
    float k = mxTempW > 194 ? 194 / mxTempW : 1.f;
    float ux = std::max(1103.f, 982 + mxTempW * k + 12);
    if (ux + mxDegW > 1238 && mxTempW > 0) { k = std::max(.5f, std::min(k, (1238 - mxDegW - 12 - 982) / mxTempW)); ux = std::max(1103.f, 982 + mxTempW * k + 12); }
    text(c, s, 982, 342, 98, ok ? cText : cSub, bi, AL_LEFT, -1, k);
    text(c, "\xC2\xB0" "C", ux, 339, 36, cSub, bi, AL_LEFT, 0, 1.f);
}

void Cockpit::maximTank(Canvas& c, int litres, float frac) {
    const Face& bi = F.face[F_BARLOW_BI];
    std::string s = litres >= 0 ? numStr(litres) : "\xE2\x80\x94";
    if (s != mxTankS) { mxTankS = s; mxTankW = measure(c, s, 58, bi, -.6f); }
    float k = mxTankW > 100 ? 100 / mxTankW : 1.f;   // dreistellige Literwerte nur horizontal einpassen
    text(c, s, 1197, 413, 58, litres >= 0 ? cText : cSub, bi, AL_RIGHT, -.6f, k);
    // Fluessigkeit hat der Painter schon gezeichnet (vessel()); hier nur der Rand darueber
    stroke(c, mxVessel.clip, frac >= 0 ? mx->track : mx->inactive, nullptr, 2.f, CAP_BUTT);
}

void Cockpit::maximLoad(Canvas& c, bool ok, const std::string& n, const std::string& k, float tq, float maxTq, bool bar, uint32_t schub) {
    const Face& bi = F.face[F_BARLOW_BI];
    uint32_t tc = ok ? cText : cSub;
    if (n != mxNmS) { mxNmS = n; mxNmW = measure(c, n, 39, bi, -.4f); }
    if (k != mxKwS) { mxKwS = k; mxKwW = measure(c, k, 39, bi, -.4f); }
    text(c, n, 478, 537, 39, tc, bi, AL_RIGHT, -.4f, mxNmW > 78 ? 78 / mxNmW : 1.f);
    text(c, k, 804, 537, 39, tc, bi, AL_RIGHT, -.4f, mxKwW > 50 ? 50 / mxKwW : 1.f);
    float end = LZ;
    if (bar && maxTq > 0) end = tq >= 0 ? LZ + (LX + LW - LZ) * std::min(1.f, tq / maxTq) : LZ - (LZ - LX) * std::min(1.f, -tq / 80.f);
    if (end > LZ) {
        Shader ls = loadShader; ls.local = Mat::translate(LZ, 0) * Mat::scale(end - LZ, 1);
        rect(c, LZ, 521.5f, end - LZ, 9, 0, 0, &ls);
    } else if (end < LZ) rect(c, end, 521.5f, LZ - end, 9, 0, schub, nullptr);
    line(c, LZ, 516, LZ, 536, 2.4f, cText);
    if (std::fabs(end - LZ) > .5f) line(c, end, 518.5f, end, 533.5f, 3.6f, cText);
}

}  // namespace k706
