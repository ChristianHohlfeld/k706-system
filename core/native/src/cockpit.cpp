#include "cockpit.h"
#include "emblem.h"
#include "k706.h"
#include <cstdio>
#include <cmath>

namespace k706 {

std::string minusSign(std::string s) {
    std::string o;
    for (char ch : s) { if (ch == '-') o += "\xE2\x88\x92"; else o += ch; }
    return o;
}
std::string numStr(int v) { return minusSign(std::to_string(v)); }
std::string fmtGerman1(float v) {
    char b[48]; snprintf(b, sizeof b, "%.1f", (double)v);
    for (char* p = b; *p; p++) if (*p == '.') *p = ',';
    return b;
}
std::string fmtGroup(int v) {
    bool neg = v < 0; long long a = neg ? -(long long)v : v;
    std::string d = std::to_string(a), o;
    int n = (int)d.size();
    for (int i = 0; i < n; i++) { o += d[i]; if ((n - 1 - i) % 3 == 0 && i != n - 1) o += '.'; }
    return neg ? "-" + o : o;
}

static Shader vertical(float y, float h, std::initializer_list<uint32_t> c) { return Shader::linear(0, y, 0, y + h, c); }
static Shader horizontal(float x, float w, std::initializer_list<uint32_t> c) { return Shader::linear(x, 0, x + w, 0, c); }
static uint32_t dimC(uint32_t argb) { return (uint32_t)jround(((argb >> 24) & 0xFF) * 0.4f) << 24 | (argb & 0x00FFFFFF); }
static Path svg(const char* d) { Path p; parseSvg(d, p); return p; }

static const char* const TILE_LABEL[4] = {"Browser", "Grokbot", "YouTube", "Apps"};
static const int TILE_ICON[4] = {I_WEB, I_GROK, I_VIDEO, I_APPS};
static const char* const DIRS[8] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
static const float SAMPLES[] = {1720, 1760, 1830, 1920, 2020, 2250, 2560, 2750, 2890, 3020, 3200, 3440, 3630, 3710, 3490, 2550, 2410, 2450,
        2560, 2700, 2820, 2890, 2970, 3030, 3080, 3180, 3280, 3480, 3660, 3850, 3890, 3680, 2650, 2480, 2590, 2690, 2840, 2960, 3030, 3080, 3120,
        3200, 3260, 3310, 3360, 3420};
static const float LX = 539, LW = 208, LZ = LX + LW * .22f, LCY = 526;

Cockpit::Cockpit(Gfx& gg, Fonts& f, int st, bool n, const Pal& p, const std::string& ver)
    : style(st), night(n), fontGen(f.gen), pal(p), g(gg), F(f), versionText(ver), rail(st) {
    switch (style) {
        case ST_AMETHYST:
            cText = col(0xFFFCF8FC); cSub = col(0xFFCBC3D9); cLine = col(0xFF565067); cAcc = col(0xFFFFD6A8); cDot = col(0xFF251A34); cTrack = col(0xFF4B425E);
            break;
        case ST_CLUBSPORT:
            cText = col(0xFFF7F9FA); cSub = col(0xFFB4BCC6); cLine = col(0xFF38404A); cAcc = col(0xFFFFD128); cDot = col(0xFF101215); cTrack = col(0xFF333A41);
            break;
        default:
            cText = col(0xFF122D30); cSub = col(0xFF4A6263); cLine = col(0xFFAEBDB8); cAcc = col(0xFF007D71); cDot = col(0xFFFBFCF8); cTrack = col(0xFFBCCFC9);
    }
    cNeedle = col(0xFFFFF0D4); cNeedleRim = col(0xFF2B1939);
    cPorcelainOuter = col(0xFFFFFFFF); cPorcelainMid = col(0xFF006B60); cPorcelainCore = col(0xFFECFBF8);
    for (int i = 0; i < I_COUNT; i++) if (ICON_SRC[i]) { hasIcon[i] = parseSvg(ICON_SRC[i], icons[i]); }
    parseSvg(VIDEO_PLAY, videoPlay);
    buildGeometry();
}

const Face& Cockpit::base(bool bold) const {
    switch (style) {
        case ST_MAXIM: return F.face[bold ? F_INTER_B : F_INTER];
        case ST_AMETHYST: return F.face[bold ? F_MANROPE_B : F_MANROPE];
        case ST_CLUBSPORT: return F.face[bold ? F_INTER_B : F_INTER];
        default: return F.face[bold ? F_DM_B : F_DM];
    }
}

void Cockpit::buildGeometry() {
    if (style == ST_MAXIM) { maximInit(); return; }
    if (style == ST_CLUBSPORT) {
        float b[8];
        for (int i = 0; i < 90; i++) {
            blade(i, b);
            blades.moveTo(b[0], b[1]); blades.lineTo(b[2], b[3]); blades.lineTo(b[4], b[5]); blades.lineTo(b[6], b[7]); blades.close();
        }
        pointerPath.moveTo(-7, 18); pointerPath.lineTo(4, -18); pointerPath.lineTo(9, -18); pointerPath.lineTo(-2, 18); pointerPath.close();
        pointerPath.moveTo(0, 23); pointerPath.lineTo(-7, 32); pointerPath.lineTo(7, 32); pointerPath.close();
        blockPath.moveTo(0, 533); blockPath.rLineTo(4, -14); blockPath.rLineTo(5, 0); blockPath.rLineTo(-4, 14); blockPath.close();
        tankBlock.moveTo(0, 431); tankBlock.rLineTo(9, 0); tankBlock.rLineTo(-6, 33); tankBlock.rLineTo(-9, 0); tankBlock.close();
        for (int i = 0; i < 20; i++) tankBlocks.addPath(tankBlock, 993 + 12.1f * i, 0);
        tankTrack = cTrack; tankTrackDim = dimC(cTrack);
        bandShader = horizontal(52, 707, {col(0xFFDDA820), col(0xFFFFD326), col(0xFFFFE555)});
        for (int i = 0; i < 4; i++) {
            float x = 40 + 304 * i;
            Path& p = tilePath[i];
            p.moveTo(x, 586); p.lineTo(x + 14, 572); p.lineTo(x + 288, 572); p.lineTo(x + 288, 658); p.lineTo(x + 274, 672); p.lineTo(x, 672); p.close();
        }
        histFill = vertical(390, 88, {col(0x60FFCD21), col(0x02FFCD21)});
        uint32_t pat[64] = {0};
        uint32_t pc = col(0x0AFFFFFF);
        for (int j = 0; j < 8; j++) { pat[j * 8 + (7 - j)] = pc; pat[j * 8 + ((11 - j) % 8)] = pc; }
        pattern = g.makeTexture(8, 8, pat, true, false);
    } else if (style == ST_AMETHYST) {
        bandShader = horizontal(44, 740, {col(0xFF9786EE), col(0xFFC89BE9), col(0xFFF4BBB1), col(0xFFFFDCAB)});
        for (int i = 0; i < 4; i++) { float x = 40 + 304 * i; tilePath[i].addRoundRect(x, 572, x + 288, 672, 24, 24); }
        histFill = vertical(375, 88, {col(0x55CA93F3), col(0x00C391E9)});
        histStroke = horizontal(56, 304, {col(0xFF9881D8), col(0xFFC999E4), col(0xFFFFD6A8)}); hasHistStroke = true;
        loadShader = Shader::linear(0, 0, 1, 0, {col(0xFFA99DE9), col(0xFFFED6AB)});
        tankShader = Shader::linear(0, 0, 1, 0, {col(0xFFA482E2), col(0xFFE7A8C6), col(0xFFFFD6A8)});
        tankTrack = col(0xFF48405F); tankTrackDim = dimC(tankTrack);
        parseSvg(AMETHYST_NEEDLE, needle);
        needle.transform(Mat::rotateDeg((float)(-0.08 * 180.0 / M_PI)));
    } else {
        bandShader = horizontal(48, 725, {col(0xFF094A49), col(0xFF006D61), col(0xFF05947C)});
        porcelainBar.addRoundRect(40, 572, 1240, 672, 35, 35);
        capsule.addRoundRect(1205, 388, 1225, 499, 10, 10);
        histFill = vertical(380, 94, {col(0x60189D85), col(0x02189D85)});
        tankFillShader = vertical(388, 112, {col(0xFF29AA88), col(0xFF007A6F)});
        tankTrack = col(0xFFC6D8D1); tankTrackDim = dimC(tankTrack);
        tankRim = col(0xAAFFFFFF); tankRimDim = dimC(tankRim);
    }
}

// -------------------------------------------------------------- Grundbefehle
void Cockpit::fill(Canvas& c, const Path& p, uint32_t color, const Shader* sh) {
    Paint q(sh ? 0xFF000000 : color); q.shader = sh; c.drawPath(p, q);
}
void Cockpit::stroke(Canvas& c, const Path& p, uint32_t color, const Shader* sh, float w, Cap cap) {
    Paint q = Paint::strokeP(sh ? 0xFF000000 : color, w, cap, JOIN_ROUND); q.shader = sh; c.drawPath(p, q);
}
void Cockpit::line(Canvas& c, float x1, float y1, float x2, float y2, float w, uint32_t color, const Shader* sh, Cap cap) {
    Paint q = Paint::strokeP(sh ? 0xFF000000 : color, w, cap, JOIN_ROUND); q.shader = sh; c.drawLine(x1, y1, x2, y2, q);
}
void Cockpit::rect(Canvas& c, float x, float y, float w, float h, float r, uint32_t color, const Shader* sh) {
    Paint q(sh ? 0xFF000000 : color); q.shader = sh;
    if (r > 0) c.drawRoundRect(x, y, x + w, y + h, r, r, q); else c.drawRect(x, y, x + w, y + h, q);
}
void Cockpit::rectStroke(Canvas& c, float x, float y, float w, float h, float r, uint32_t color, const Shader* sh, float lw) {
    Paint q = Paint::strokeP(sh ? 0xFF000000 : color, lw, CAP_ROUND, JOIN_ROUND); q.shader = sh;
    c.drawRoundRect(x, y, x + w, y + h, r, r, q);
}
void Cockpit::dot(Canvas& c, float x, float y, float r, uint32_t color) { c.drawCircle(x, y, r, Paint(color)); }
void Cockpit::ring(Canvas& c, float x, float y, float r, uint32_t color, float lw) { c.drawCircle(x, y, r, Paint::strokeP(color, lw, CAP_ROUND)); }

void Cockpit::haze(Canvas& c, float x, float y, float rx, float ry, uint32_t color) {
    c.save(); c.translate(x, y); c.scale(1, ry / rx);
    Shader s = Shader::radial(0, 0, rx, color, color & 0x00FFFFFF);
    Paint q(0xFF000000); q.shader = &s;
    c.drawRect(-rx, -rx, rx, rx, q);
    c.restore();
}

void Cockpit::text(Canvas& c, const std::string& s, float x, float y, float size, uint32_t color, const Face& f, int align, float spacing, float scale) {
    TextStyle ts; ts.face = &f; ts.size = size; ts.spacing = spacing; ts.align = (Align)align;
    if (scale != 1.f) { c.save(); c.translate(x, y); c.scale(scale, 1); c.drawText(s.c_str(), 0, 0, ts, color); c.restore(); }
    else c.drawText(s.c_str(), x, y, ts, color);
}
float Cockpit::measure(Canvas& c, const std::string& s, float size, const Face& f, float spacing) {
    TextStyle ts; ts.face = &f; ts.size = size; ts.spacing = spacing;
    return c.measureText(s.c_str(), ts);
}

void Cockpit::icon(Canvas& c, int id, float x, float y, float d, uint32_t color, float w) {
    c.save(); c.translate(x - d / 2, y - d / 2); c.scale(d / 24.f, d / 24.f);
    if (hasIcon[id]) stroke(c, icons[id], color, nullptr, w, CAP_ROUND);
    Paint fp(color);
    switch (id) {
        case I_APPS: {
            Paint sp = Paint::strokeP(color, w, CAP_ROUND, JOIN_ROUND);
            for (int i = 0; i < 4; i++) { float ax = 3.35f + 10.5f * (i % 2), ay = 3.35f + 10.5f * (i / 2); c.drawRoundRect(ax, ay, ax + 6.8f, ay + 6.8f, 1.35f, 1.35f, sp); }
            break;
        }
        case I_GROK: for (int i = 0; i < 3; i++) c.drawCircle(8 + 4 * i, 11.7f, 1.05f, fp); break;
        case I_VIDEO: c.drawPath(videoPlay, fp); break;
        case I_WIFI: c.drawCircle(12, 19, 1.6f, fp); break;
        case I_TEMP: c.drawCircle(12, 17.4f, 1.92f, fp); break;
        case I_GPS: c.drawCircle(12, 12, 3, fp); break;
        case I_RPM: case I_LOAD: c.drawCircle(12, 14, 1.75f, fp); break;
        case I_MODE: c.drawArc(3, 3, 21, 21, 90, 180, false, fp); break;
        default: break;
    }
    c.restore();
}

void Cockpit::bandStroke(Canvas& c, float from, float to, float dy, uint32_t color, const Shader* sh, float w, Cap cap) {
    Path tmp;
    for (int i = 0; i <= 200; i++) {
        float uu = from + (to - from) * i / 200.f;
        float x = styleX(style, uu), y = styleY(style, uu) + dy;
        if (i == 0) tmp.moveTo(x, y); else tmp.lineTo(x, y);
    }
    stroke(c, tmp, color, sh, w, cap);
}

// ============================================================== statischer Layer
void Cockpit::drawStatic(Canvas& c) {
    switch (style) {
        case ST_AMETHYST: amethystStatic(c); break;
        case ST_CLUBSPORT: clubsportStatic(c); break;
        case ST_MAXIM: maximStatic(c); return;          // eigene Signaturzeile mit Version
        default: porzellanStatic(c);
    }
    text(c, versionText, 1240, 705, 17, cSub, false, AL_RIGHT, .15f);
}

void Cockpit::drawAccent(Canvas& c) {
    switch (style) {
        case ST_AMETHYST:
            bandStroke(c, 0, 1, 0, 0, &bandShader, 9, CAP_ROUND);
            bandStroke(c, 0, 1, -3.4f, col(0x55FFFFFF), nullptr, 1.25f, CAP_ROUND);
            for (int i = 0; i <= 90; i++) if (i % 5 != 0) amethystTick(c, i, col(0xFFBFA9D7));
            break;
        case ST_CLUBSPORT: fill(c, blades, 0, &bandShader); break;
        case ST_MAXIM: fill(c, mxRail, 0, &bandShader); break;
        default: bandStroke(c, 0, 1, 0, 0, &bandShader, 16, CAP_ROUND);
    }
}

void Cockpit::amethystTick(Canvas& c, int i, uint32_t color) {
    float t = i / 90.f, x = styleX(style, t), y = styleY(style, t);
    bool bigT = i % 10 == 0, mid = i % 5 == 0;
    float h = bigT ? 17.f : mid ? 11.f : 5.f;
    float off = (float)(48 * M_PI * std::sin(t * 2 * M_PI) / 1172);
    line(c, x + off * 10, y - 10, x + off * (10 + h), y - 10 - h, bigT ? 2.3f : mid ? 1.8f : 1.2f, color);
}

void Cockpit::amethystStatic(Canvas& c) {
    Shader bg = vertical(0, 720, {col(0xFF0C0B19), col(0xFF151227), col(0xFF111024), col(0xFF0C0B18)});
    rect(c, 0, 0, 1280, 720, 0, 0, &bg);
    haze(c, 640, 170, 690, 305, col(0xA6423461));
    haze(c, 60, 403, 430, 330, col(0x9C382459));
    haze(c, 1260, 352, 460, 370, col(0xA830244A));
    side(c, false); side(c, true);
    haze(c, 88, 522, 208, 76, col(0x319565EE)); haze(c, 1237, 522, 210, 72, col(0x30C46ACA));
    Shader foot = vertical(560, 160, {col(0x00100D1C), col(0xCC0D0B19), col(0xFF0D0B19)});
    rect(c, 0, 560, 1280, 160, 0, 0, &foot);
    bandStroke(c, 0, 1, 3, col(0xAB050611), nullptr, 16, CAP_ROUND);
    bandStroke(c, 0, 1, .5f, col(0x839382A6), nullptr, 12, CAP_ROUND);
    bandStroke(c, 0, 1, 0, col(0xFF403A58), nullptr, 9, CAP_ROUND);
    for (int i = 0; i <= 90; i++) amethystTick(c, i, i % 10 == 0 ? cText : i % 5 == 0 ? col(0xFFDDC6E1) : col(0xFF746987));
    Shader rim = vertical(228, 260, {col(0x00BC95DF), col(0x7DB1A5DD), col(0x81FBC3A5), col(0x00E69BCC)});
    stroke(c, svg(AMETHYST_RIM_L), 0, &rim, 1.3f, CAP_ROUND);
    stroke(c, svg(AMETHYST_RIM_R), 0, &rim, 1.3f, CAP_ROUND);
    icon(c, I_RPM, 72, 253, 30, cAcc, 1.63f);
    text(c, "Drehzahl", 102, 262, 24, cSub, false, AL_LEFT, .3f);
    for (int i = 0; i < 3; i++) line(c, 56, 386 + i * 35, 355, 386 + i * 35, 1, col(0x27CDBDE5));
    text(c, "\xE2\x88\x92" "30 s", 53, 491, 18, cSub, false, AL_LEFT, 0);
    text(c, "Jetzt", 360, 491, 18, cSub, false, AL_RIGHT, 0);
    icon(c, I_TEMP, 1015, 250, 31, cAcc, 1.65f);
    text(c, "Au\xC3\x9F" "en", 1045, 259, 24, cSub, false, AL_LEFT, 0);
    Shader sep = horizontal(1000, 244, {col(0x52EBCEFB), col(0x2DEBCEFB)});
    line(c, 1003, 358, 1239, 358, 1.2f, 0, &sep, CAP_BUTT);
    icon(c, I_TANK, 1016, 405, 30, cAcc, 1.65f);
    text(c, "Tank", 1045, 413, 24, cSub, false, AL_LEFT, 0);
    text(c, "L", 1213, 419, 25, cSub, false, AL_LEFT, 0);
    for (int i = 0; i < 5; i++) line(c, 1007 + 55 * i, 466, 1007 + 55 * i, i % 2 == 1 ? 471 : 474, 1.6f, cSub);
    loadStatic(c);
    for (int i = 0; i < 4; i++) {
        float x = 40 + 304 * i;
        Shader gsh = vertical(572, 100, {col(0xE6393252), col(0xE625203B), col(0xFA1C192F)});
        c.drawShadowRRect(x, 572, x + 288, 672, 24, 4.5f, 0, 5, col(0x6B050412));
        rect(c, x, 572, 288, 100, 24, 0, &gsh);
        Shader rs = vertical(572, 100, {col(0x85B0A0DE), col(0x2B7B6D96), col(0x578B81AA)});
        rectStroke(c, x, 572, 288, 100, 24, 0, &rs, 1.4f);
        Shader hl = horizontal(x + 44, 200, {col(0x00FFDEBA), col(0xB0FFDEBA), col(0x00FFDEBA)});
        line(c, x + 44, 573, x + 244, 573, 1.5f, 0, &hl, CAP_BUTT);
        tileFace(c, i);
    }
}

void Cockpit::ribbon(Path& p, float t) {
    float fil[14]; filament(t, fil);
    p.moveTo(fil[0], fil[1]);
    p.cubicTo(fil[2], fil[3], fil[4], fil[5], fil[6], fil[7]);
    p.cubicTo(fil[8], fil[9], fil[10], fil[11], fil[12], fil[13]);
}

void Cockpit::side(Canvas& c, bool flip) {
    c.save();
    if (flip) { c.translate(1280, 0); c.scale(-1, 1); }
    Path shade; ribbon(shade, .33f);
    shade.lineTo(800, 720); shade.lineTo(-60, 720); shade.close();
    Shader sh1 = vertical(380, 312, {col(0x105B457C), col(0x28AC83EB), col(0x00090817)});
    fill(c, shade, 0, &sh1);
    Shader gs = horizontal(-20, 550, {col(0xFFFFC29D), col(0xFFCA91D9), col(0xFFC992FD), col(0x006356C5)});
    for (int i = 0; i < 34; i++) {
        float t = i / 33.f;
        Path q; ribbon(q, t);
        Paint sp = Paint::strokeP(0xFF000000, i == 0 ? 2.f : 1.f, CAP_ROUND, JOIN_ROUND);
        sp.alpha(filamentAlpha(t)); sp.shader = &gs;
        c.drawPath(q, sp);
    }
    Shader wv = horizontal(0, 463, {col(0x80CBC0FF), col(0x909E75E3), col(0x7DD491C5), col(0x00E4B47F)});
    stroke(c, svg(AMETHYST_WAVE), 0, &wv, 1.3f, CAP_ROUND);
    c.restore();
}

void Cockpit::clubsportStatic(Canvas& c) {
    Shader bg = vertical(0, 720, {col(0xFF101216), col(0xFF080A0C), col(0xFF0C0D10)});
    rect(c, 0, 0, 1280, 720, 0, 0, &bg);
    c.save();
    Path mask = svg(CLUB_MASK);
    fill(c, mask, col(0xFF101317), nullptr);
    c.clipPath(mask);
    Shader pat; pat.kind = Shader::PATTERN; pat.tex = pattern;
    rect(c, 0, 0, 1280, 720, 0, 0, &pat);
    Shader gr = vertical(74, 485, {col(0xFF101216), col(0x1C101317), col(0x690D0F11), col(0xFF0B0D10)});
    rect(c, 0, 0, 1280, 570, 0, 0, &gr);
    c.restore();
    Shader top = vertical(72, 145, {col(0xFF101216), col(0x000B0D10)});
    rect(c, 0, 72, 1280, 145, 0, 0, &top);
    fill(c, blades, col(0xFF373C42), nullptr);
    for (int i = 0; i <= 18; i++) {
        float t = i / 18.f, X = styleX(style, t), Y = styleY(style, t);
        bool bigT = i % 2 == 0;
        line(c, X, Y - 18, X + 2.2f, Y - (bigT ? 29 : 24), bigT ? 2.3f : 1.55f, bigT ? cText : col(0xFF848B92));
    }
    uint32_t frame = col(0xFF464C55);
    stroke(c, svg(CLUB_FRAME_L), frame, nullptr, 1.25f, CAP_ROUND);
    stroke(c, svg(CLUB_FRAME_R), frame, nullptr, 1.25f, CAP_ROUND);
    line(c, 55, 233, 192, 233, 3, cAcc, nullptr, CAP_ROUND);
    line(c, 1104, 193, 1235, 193, 3, cAcc, nullptr, CAP_ROUND);
    for (int j = 0; j < 3; j++) blip(c, 62 + j * 10, 261, 17, j == 0 ? col(0xFF8D772B) : j == 1 ? col(0xFFCFA91F) : cAcc);
    text(c, "DREHZAHL", 104, 278, 20, cSub, true, AL_LEFT, 1.6f);
    for (int j = 0; j < 4; j++) line(c, 56, 389 + 30 * j, 358, 389 + 30 * j, 1.3f, col(0x14FFFFFF));
    for (int i = 0; i < 7; i++) line(c, 56 + i * 50, 389, 56 + i * 50, 480, 1.2f, col(0x0EFFFFFF));
    for (int j = 0; j < 7; j++) line(c, 56 + j * 50, 479, 56 + j * 50, 485, 1.4f, cSub);
    text(c, "\xE2\x88\x92" "30 s", 54, 509, 18, cSub, false, AL_LEFT, 0);
    text(c, "Jetzt", 357, 509, 18, cSub, false, AL_RIGHT, 0);
    icon(c, I_TEMP, 1029, 244, 30, cAcc, 1.95f);
    text(c, "AUSSEN", 1056, 251, 20, cSub, true, AL_LEFT, 1.5f);
    line(c, 1002, 352, 1239, 352, 1.2f, cLine);
    icon(c, I_TANK, 1012, 391, 29, cAcc, 1.9f);
    text(c, "TANK", 1042, 398, 20, cSub, true, AL_LEFT, 1.4f);
    text(c, "L", 1214, 404, 24, cSub, false, AL_LEFT, 0);
    text(c, "0", 985, 492, 18, cSub, false, AL_LEFT, 0);
    text(c, "\xC2\xBD", 1107, 492, 19, cSub, false, AL_CENTER, 0);
    text(c, "1", 1231, 492, 18, cSub, false, AL_RIGHT, 0);
    loadStatic(c);
    for (int i = 0; i < 4; i++) {
        float x = 40 + 304 * i;
        Shader tg = vertical(572, 100, {col(0xFF252A30), col(0xFF1B1F25), col(0xFF171B1F)});
        fill(c, tilePath[i], 0, &tg);
        stroke(c, tilePath[i], col(0xFF394049), nullptr, 1.25f, CAP_ROUND);
        line(c, x + 15, 573, x + 287, 573, 1, col(0x26FFFFFF));
        Path tmp; tmp.moveTo(x + 2, 599); tmp.lineTo(x + 2, 588); tmp.lineTo(x + 16, 574); tmp.lineTo(x + 30, 574);
        stroke(c, tmp, cAcc, nullptr, 2, CAP_ROUND);
        line(c, x + 100, 601, x + 100, 643, 1.2f, col(0xFF535B61));
        tileFace(c, i);
    }
}

void Cockpit::blip(Canvas& c, float x, float y, float h, uint32_t color) {
    Path tmp; tmp.moveTo(x, y); tmp.rLineTo(-h * .33f, h); tmp.rLineTo(6, 0); tmp.rLineTo(h * .33f, -h); tmp.close();
    fill(c, tmp, color, nullptr);
}

void Cockpit::porzellanStatic(Canvas& c) {
    Shader bg = vertical(0, 720, {col(0xFFF7F6F1), col(0xFFF1F1E9), col(0xFFE8E8E0)});
    rect(c, 0, 0, 1280, 720, 0, 0, &bg);
    haze(c, 634, 320, 568, 394, col(0xE0FFFFFF));
    haze(c, 1190, 488, 416, 271, col(0x8ED6E4DC));
    haze(c, 104, 458, 360, 260, col(0x6ED6E4DC));
    bandStroke(c, 0, 1, 2, col(0xFFFFFFFF), nullptr, 19, CAP_ROUND);
    bandStroke(c, 0, 1, -1, col(0xFFC3CDC7), nullptr, 18, CAP_ROUND);
    bandStroke(c, 0, 1, 0, col(0xFFD3DFDA), nullptr, 15, CAP_ROUND);
    for (int i = 0; i <= 36; i++) {
        float t = i / 36.f, xx = styleX(style, t), yy = styleY(style, t);
        bool major = i % 4 == 0, mid = i % 2 == 0;
        line(c, xx, yy - 14, xx, yy - (major ? 25 : mid ? 21 : 17), major ? 2.3f : mid ? 1.9f : 1.55f, major ? cText : col(0xFF667F7B), nullptr, CAP_ROUND);
        if (major) text(c, numStr(i * 5), xx, yy - 34, 23, cText, true, AL_CENTER, -.65f);
    }
    Shader rule = vertical(224, 287, {col(0x0094A8A2), col(0x9F94A8A2), col(0x9094A8A2), col(0x0094A8A2)});
    line(c, 408, 224, 408, 511, 1.3f, 0, &rule, CAP_BUTT);
    line(c, 952, 224, 952, 511, 1.3f, 0, &rule, CAP_BUTT);
    icon(c, I_RPM, 72, 267, 32, cAcc, 1.85f);
    text(c, "Drehzahl", 101, 276, 24, cSub, true, AL_LEFT, -.7f);
    for (int i = 0; i < 4; i++) line(c, 56, 386 + i * 29, 364, 386 + i * 29, 1.3f, col(0x709EB4AC));
    for (int i = 0; i <= 6; i++) line(c, 56 + i * (304 / 6.f), 474, 56 + i * (304 / 6.f), 480, 1.5f, cSub);
    text(c, "\xE2\x88\x92" "30 s", 53, 508, 19, cSub, false, AL_LEFT, 0);
    text(c, "Jetzt", 364, 508, 19, cSub, false, AL_RIGHT, 0);
    icon(c, I_TEMP, 1005, 259, 30, cAcc, 1.85f);
    text(c, "Au\xC3\x9F" "en", 1030, 268, 24, cSub, true, AL_LEFT, -.6f);
    line(c, 992, 365, 1229, 365, 1.4f, col(0xFFB4C3BC));
    icon(c, I_TANK, 1005, 405, 30, cAcc, 1.85f);
    text(c, "Tank", 1031, 414, 24, cSub, true, AL_LEFT, -.6f);
    for (int i = 0; i <= 4; i++) line(c, 1205 - 9, 392 + i * 25.5f, 1205 - (i % 2 == 0 ? 22 : 16), 392 + i * 25.5f, 2, col(0xFF58736F), nullptr, CAP_ROUND);
    text(c, "1", 1173, 398, 16, cSub, true, AL_RIGHT, 0);
    text(c, "0", 1173, 499, 16, cSub, true, AL_RIGHT, 0);
    loadStatic(c);
    c.drawShadowRRect(40, 572, 1240, 672, 35, 8.5f, 0, 6, col(0x24163E33));
    rect(c, 40, 572, 1200, 100, 35, col(0xFFFFFFFF), nullptr);
    Shader bar = vertical(572, 100, {col(0xFFFFFFFF), col(0xFFF8F9F6)});
    rect(c, 40, 572, 1200, 100, 35, 0, &bar);
    rectStroke(c, 40, 572, 1200, 100, 35, col(0xFFFFFFFF), nullptr, 1.3f);
    for (int i = 0; i < 4; i++) {
        float x = 40 + 304 * i;
        if (i > 0) line(c, x - 8, 595, x - 8, 649, 1.5f, col(0xFFD1DCD6));
        dot(c, x + 66, 622, 28, col(0xFFE1F1EB));
        tileFace(c, i);
    }
}

void Cockpit::tileFace(Canvas& c, int i) {
    float x = 40 + 304 * i;
    switch (style) {
        case ST_MAXIM: maximTile(c, i); break;
        case ST_AMETHYST:
            icon(c, TILE_ICON[i], x + 144, 603, 36, cAcc, 1.65f);
            text(c, TILE_LABEL[i], x + 144, 650, 23, cText, false, AL_CENTER, -.1f);
            break;
        case ST_CLUBSPORT:
            icon(c, TILE_ICON[i], x + 60, 622, 38, cAcc, 1.8f);
            text(c, TILE_LABEL[i], x + 122, 631, 25, cText, true, AL_LEFT, -.5f);
            break;
        default:
            icon(c, TILE_ICON[i], x + 66, 622, 34, col(0xFF006C61), 1.7f);
            text(c, TILE_LABEL[i], x + 112, 631, 26, cText, true, AL_LEFT, -.5f);
    }
}

// -------------------------------------------------------------- Lastzeile
void Cockpit::loadStatic(Canvas& c) {
    if (style == ST_MAXIM) {
        text(c, "Nm", 485, 537, 23, cSub, F.face[F_BARLOW_B], AL_LEFT, 0, 1.f);
        text(c, "kW", 811, 537, 23, cSub, F.face[F_BARLOW_B], AL_LEFT, 0, 1.f);
        rect(c, LX, 521.5f, LW, 9, 0, cTrack, nullptr);
        text(c, "Schub", 536, 557, 17, cSub, F.face[F_INTER], AL_LEFT, 0, 1.f);
        text(c, "Zug", 750, 557, 17, cSub, F.face[F_INTER], AL_RIGHT, 0, 1.f);
        return;
    }
    text(c, "Nm", 485, 536, 21, cSub, false, AL_LEFT, 0);
    text(c, "kW", 811, 536, 21, cSub, false, AL_LEFT, 0);
    if (style == ST_CLUBSPORT) {
        for (int i = 0; i < 27; i++) { c.save(); c.translate(LX + i * 7.8f, 0); fill(c, blockPath, cTrack, nullptr); c.restore(); }
    } else {
        line(c, LX, LCY, LX + LW, LCY, style == ST_PORZELLAN ? 9.f : 6.f, cTrack, nullptr, CAP_ROUND);
    }
    text(c, "Schub", LX - 3, LCY + 29, 17, cSub, false, AL_LEFT, 0);
    text(c, "Zug", LX + LW + 3, LCY + 29, 17, cSub, false, AL_RIGHT, 0);
}

void Cockpit::load(Canvas& c, bool ok, int nm, int kw, float tq, float maxTq, bool bar, uint32_t schub) {
    if (ok && nm != nmShown) { nmShown = nm; nmText = numStr(nm); }
    if (ok && kw != kwShown) { kwShown = kw; kwText = numStr(kw); }
    std::string n = ok ? nmText : "—", k = ok ? kwText : "—";
    if (style == ST_MAXIM) { maximLoad(c, ok, n, k, tq, maxTq, bar, schub); return; }
    uint32_t tc = ok ? cText : cSub;
    const Face& b = base(true);
    text(c, n, 478, 536, 32, tc, b, AL_RIGHT, -.8f, 1.f);
    float kwW = measure(c, k, 32, b, -.8f);
    text(c, k, 804, 536, 32, tc, b, AL_RIGHT, -.8f, kwW > 50 ? 50.f / kwW : 1.f);
    float end = LZ;
    if (bar) end = tq >= 0 ? LZ + (LX + LW - LZ) * std::min(1.f, tq / maxTq) : LZ - (LZ - LX) * std::min(1.f, -tq / 80.f);
    bool push = tq < 0;
    if (style == ST_CLUBSPORT) {
        if (bar) {
            float lo = std::min(LZ, end), hi = std::max(LZ, end);
            for (int i = 0; i < 27; i++) {
                float x = LX + i * 7.8f;
                if (x >= lo && x <= hi) { c.save(); c.translate(x, 0); fill(c, blockPath, push ? schub : cAcc, nullptr); c.restore(); }
            }
        }
        line(c, LZ + 2, 515, LZ + 2, 537, 2.6f, cText);
    } else {
        float h = style == ST_PORZELLAN ? 9.f : 6.f;
        uint32_t ac = push ? schub : cAcc;
        if (bar && std::fabs(end - LZ) > .5f) {
            const Shader* sh = nullptr;
            Shader ls = loadShader;
            if (!push && style == ST_AMETHYST) { ls.local = Mat::translate(LZ, 0) * Mat::scale(end - LZ, 1); sh = &ls; }
            line(c, std::min(LZ, end), LCY, std::max(LZ, end), LCY, h, ac, sh, CAP_ROUND);
        }
        line(c, LZ, LCY - 10, LZ, LCY + 10, 2.6f, cText, nullptr, CAP_ROUND);
        if (bar) dot(c, end, LCY, h * .72f, ac);
    }
}

FlowBar Cockpit::flowBar() const {
    return FlowBar{LX, LZ, LX + LW, LCY, style == ST_PORZELLAN || style == ST_MAXIM ? 9.f : style == ST_CLUBSPORT ? 10.f : 6.f};
}

// ============================================================== dynamische Teile
static float slantX(float m, float n, float y) { return m - (7.f / 24.f) * (y - n); }

void Cockpit::slantedClip(float m, float n) {
    clipPoly.reset();
    clipPoly.moveTo(-20, 0); clipPoly.lineTo(slantX(m, n, 0), 0); clipPoly.lineTo(slantX(m, n, 320), 320); clipPoly.lineTo(-20, 320); clipPoly.close();
}

void Cockpit::band(Canvas& c, const Texture* accent, bool valid, float kmh, bool over, int limit, int measured, bool strong, uint32_t warn, uint32_t ringC) {
    if (style == ST_MAXIM) { maximBand(c, accent, valid, kmh, over, limit, measured, strong, warn, ringC); return; }
    float uu = valid ? u(kmh) : 0;
    float X = rail.atX(uu), Y = rail.atY(uu);
    if (valid && uu > 0) {
        c.save();
        if (style == ST_CLUBSPORT) { slantedClip(X, Y); c.clipPath(clipPoly); }
        else c.clipRect(0, 0, X, 320);
        if (accent) c.drawTexture(accent, 0, 0, 1280, 320); else drawAccent(c);
        c.restore();
        if (style == ST_AMETHYST) { Paint q(0xFF000000); q.shader = &bandShader; c.drawCircle(X, Y, 4.5f, q); }
    }
    if (over && limit > 0 && limit <= 180) {
        float uL = u((float)limit), uV = u((float)measured);
        int alpha = warningBandAlpha(style, strong);
        if (strong && uV > uL) {   // v2.6.4: Bandabschnitt in Warnfarbe nur noch "Deutlich"
            if (style == ST_CLUBSPORT) {
                c.save();
                clipPoly.reset();
                float xl0 = slantX(rail.atX(uL), rail.atY(uL), 0), xl1 = slantX(rail.atX(uL), rail.atY(uL), 320);
                float xv0 = slantX(rail.atX(uV), rail.atY(uV), 0), xv1 = slantX(rail.atX(uV), rail.atY(uV), 320);
                clipPoly.moveTo(xl0, 0); clipPoly.lineTo(xv0, 0); clipPoly.lineTo(xv1, 320); clipPoly.lineTo(xl1, 320); clipPoly.close();
                c.clipPath(clipPoly);
                Paint q(warn); q.alpha(alpha);
                c.drawPath(blades, q);
                c.restore();
            } else {
                Path warnPath;
                for (int i = 0; i <= 200; i++) {
                    float q = uL + (uV - uL) * i / 200.f;
                    if (i == 0) warnPath.moveTo(rail.atX(q), rail.atY(q)); else warnPath.lineTo(rail.atX(q), rail.atY(q));
                }
                Paint sp = Paint::strokeP(warn, style == ST_AMETHYST ? 9.f : 16.f, CAP_BUTT, JOIN_ROUND);
                sp.alpha(alpha);
                c.drawPath(warnPath, sp);
            }
        }
        float half = style == ST_AMETHYST ? 9.5f : style == ST_CLUBSPORT ? 16.f : 13.f;
        float lx = rail.atX(uL), ly = rail.atY(uL);
        line(c, lx, ly - half, lx, ly + half, 3, strong ? ringC : cSub);
    }
    if (!valid) return;
    if (style == ST_CLUBSPORT) {
        c.save(); c.translate(X, Y); fill(c, pointerPath, cText, nullptr); c.restore();
    } else if (style == ST_AMETHYST) {
        haze(c, X, Y, 35, 29, col(0x6AFFB98E));        // weiches Licht (vorher Sprite)
        c.save(); c.translate(X, Y);
        fill(c, needle, cNeedle, nullptr); stroke(c, needle, cNeedleRim, nullptr, 1.65f, CAP_ROUND);
        c.restore();
    } else {
        c.drawShadowRRect(X - 15, Y - 15, X + 15, Y + 15, 15, 3.5f, 0, 3, col(0x5007382F));   // Schatten (vorher Sprite)
        dot(c, X, Y, 15, cPorcelainOuter); dot(c, X, Y, 10, cPorcelainMid); dot(c, X, Y, 3.8f, cPorcelainCore);
    }
}

void Cockpit::scaleLabels(Canvas& c, int reached) {
    if (style == ST_MAXIM) maximScale(c, reached);
    else if (style == ST_AMETHYST) {
        for (int i = 0; i <= 90; i += 10) {
            float t = i / 90.f, x = styleX(style, t), y = styleY(style, t);
            float off = (float)(48 * M_PI * std::sin(t * 2 * M_PI) / 1172);
            text(c, numStr(i * 2), x + off * 41, y - 37, 23, i * 2 == reached ? cText : col(0xFFE4DAEF), false, AL_CENTER, -.4f);
        }
    } else if (style == ST_CLUBSPORT) {
        for (int i = 0; i <= 18; i += 2) {
            float t = i / 18.f, X = styleX(style, t), Y = styleY(style, t);
            text(c, numStr(i * 10), X + 3, Y - 38, 25, i * 10 <= reached ? cText : cSub, barlow(), AL_CENTER, -.35f, 1.f);
        }
    }
}

void Cockpit::speed(Canvas& c, int v, bool gps, bool strongOver, uint32_t warn, bool over) {
    std::string s = v == MISSING ? "—" : numStr(v);
    const Face* f;
    switch (style) {
        case ST_AMETHYST: f = &F.face[F_JOST]; break;
        case ST_CLUBSPORT: case ST_MAXIM: f = &F.face[F_BARLOW_BI]; break;
        default: f = &F.face[F_DM_B];
    }
    float size = speedTextSize(style), track = speedTrackingPx(style), base_ = speedBaseline(style);
    TextStyle ts; ts.face = f; ts.size = size; ts.spacing = track;
    if (s != spMeasured) {
        float l, t, r, b; c.textBounds(s.c_str(), ts, l, t, r, b);
        spInkL = l; spInkR = r; spInkW = r - l; spMeasured = s;
    }
    uint32_t colr = v == MISSING ? cSub : strongOver ? warn : mx ? mx->digit : cText;
    c.save();
    c.translate(640, base_);
    c.scale(fitSpeedX(style, spInkW), 1);
    c.drawText(s.c_str(), -(spInkL + spInkR) / 2.f, 0, ts, colr);
    c.restore();
    const char* unit = gps ? "km/h · GPS" : "km/h";
    uint32_t uc = strongOver ? warn : cSub;
    if (style == ST_MAXIM) text(c, unit, 640, 477, 30, uc, F.face[F_BARLOW_BI], AL_CENTER, .5f, 1.f);
    else if (style == ST_CLUBSPORT) text(c, unit, 640, 477, 29, uc, true, AL_CENTER, -.6f);
    else text(c, unit, 640, style == ST_PORZELLAN ? 476.f : 477.f, 29, uc, false, AL_CENTER, -.35f);
    if (over && strongOver) c.drawRect(609, 437.f, 671, 445.f, Paint(warn));   // v2.6.4: nur "Deutlich"
}

void Cockpit::sign(Canvas& c, int L, int excess, bool strong, uint32_t warn, bool held, bool zone, uint32_t ok) {
    bool over = excess > 0;
    if (over) ring(c, 884, 372, strong ? 54.f : 51.f, warn, strong ? 7.f : 3.f);
    else if (ok) ring(c, 884, 372, 51.f, ok, 3.f);   // v2.6.4: Limit eingehalten
    dot(c, 884, 372, 44, SIGN_RING);
    dot(c, 884, 372, 36, SIGN_IN);
    bool three = L >= 100;
    text(c, numStr(L), 884, three ? 383.f : 386.f, three ? 32.f : 40.f, SIGN_NUM, F.face[F_ROBOTO_B], AL_CENTER, 0, 1.f);
    if (over) {
        if (excess != deltaShown) { deltaShown = excess; deltaText = "+" + std::to_string(excess); }
        text(c, deltaText, 884, strong ? 455.f : 450.f, strong ? 26.f : 21.f, strong ? warn : cText, F.face[F_ROBOTO_B], AL_CENTER, 0, 1.f);
    } else text(c, held ? "OSM ·" : "OSM", 884, 445, 18, cSub, F.face[F_ROBOTO], AL_CENTER, 0, 1.f);
    if (zone) text(c, "Zone", 884, over && strong ? 479.f : 469.f, 18, cSub, F.face[F_ROBOTO], AL_CENTER, 0, 1.f);
}

void Cockpit::rpm(Canvas& c, bool valid, int r) {
    if (valid && r != rpmShown) { rpmShown = r; rpmText = minusSign(fmtGroup(r)); }
    std::string s = valid ? rpmText : "—";
    uint32_t cl = valid ? cText : cSub;
    switch (style) {
        case ST_MAXIM: maximRpm(c, s, cl); break;
        case ST_AMETHYST: numberUnit(c, s, 50, 349, 76, cl, base(false), -1.6f, "U/min", 253, 347, 24, 0, 394); break;
        case ST_CLUBSPORT: numberUnit(c, s, 50, 359, 93, cl, barlow(), -.7f, "U/min", 250, 358, 24, 0, 380); break;
        default: numberUnit(c, s, 49, 360, 82, cl, base(true), -3.4f, "U/min", 279, 357, 24, -.25f, 396);
    }
}

void Cockpit::numberUnit(Canvas& c, const std::string& s, float x, float y, float size, uint32_t color, const Face& f, float track,
                         const char* unit, float ux, float uy, float usize, float utrack, float limit) {
    float w = measure(c, s, size, f, track);
    float uw = measure(c, unit, usize, base(false), utrack);
    float scale = 1.f;
    float unitX = std::max(ux, x + w + 8);
    if (unitX + uw > limit && w > 0) {
        scale = std::max(.5f, (limit - uw - 8 - x) / w);
        unitX = std::max(ux, x + w * scale + 8);
    }
    text(c, s, x, y, size, color, f, AL_LEFT, track, scale);
    text(c, unit, unitX, uy, usize, cSub, base(false), AL_LEFT, utrack, 1.f);
}

void Cockpit::temp(Canvas& c, bool ok, float t) {
    int key = jround(t * 10);
    if (ok && key != tempShown) { tempShown = key; tempText = minusSign(fmtGerman1(key / 10.f)); }
    std::string s = ok ? tempText : "—";
    uint32_t cl = ok ? cText : cSub;
    switch (style) {
        case ST_MAXIM: maximTemp(c, ok, s); break;
        case ST_AMETHYST: numberUnit(c, s, 997, 332, 65, cl, base(false), -1, "°C", 1102, 331, 30, 0, 1238); break;
        case ST_CLUBSPORT: numberUnit(c, s, 1008, 324, 76, cl, barlow(), -1, "°C", 1101, 321, 32, 0, 1238); break;
        default: numberUnit(c, s, 990, 335, 67, cl, base(true), -2.6f, "°C", 1100, 334, 30, 0, 1230);
    }
}

void Cockpit::tank(Canvas& c, int litres, float frac) {
    if (style == ST_MAXIM) { maximTank(c, litres, frac); return; }
    std::string s = litres >= 0 ? numStr(litres) : "—";
    uint32_t cl = litres >= 0 ? cText : cSub;
    switch (style) {
        case ST_AMETHYST: {
            text(c, s, 1205, 420, 48, cl, base(false), AL_RIGHT, -1, 1.f);
            line(c, 1007, 454, 1227, 454, 11, frac >= 0 ? tankTrack : tankTrackDim, nullptr, CAP_ROUND);
            if (frac > 0) {
                float fpx = std::max(1007.f, std::min(1227.f, 1006 + 220 * frac));
                Shader ts = tankShader; ts.local = Mat::translate(1007, 0) * Mat::scale(std::max(1.f, fpx - 1007), 1);
                line(c, 1007, 454, fpx, 454, 11, 0, &ts, CAP_ROUND);
                dot(c, fpx, 454, 7, col(0xFFFFE0BA));
                ring(c, fpx, 454, 7, col(0xFF20162F), 1);
            }
            break;
        }
        case ST_CLUBSPORT: {
            text(c, s, 1207, 405, 50, cl, barlow(), AL_RIGHT, 0, 1.f);
            fill(c, tankBlocks, frac >= 0 ? tankTrack : tankTrackDim, nullptr);
            if (frac > 0) {
                int n = jround(20 * frac);
                for (int i = 0; i < n && i < 20; i++) { c.save(); c.translate(993 + 12.1f * i, 0); fill(c, tankBlock, cAcc, nullptr); c.restore(); }
            }
            break;
        }
        default: {
            numberUnit(c, s, 990, 488, 67, cl, base(true), -2.6f, "L", 1081, 487, 30, 0, 1150);
            bool on = frac >= 0;
            rect(c, 1205, 388, 20, 111, 10, on ? tankTrack : tankTrackDim, nullptr);
            rectStroke(c, 1205, 388, 20, 111, 10, on ? tankRim : tankRimDim, nullptr, 1.5f);
            if (frac > 0) {
                float h = 111 * frac, top = 388 + 111 * (1 - frac), r = std::min(10.f, h / 2);
                c.save(); c.clipPath(capsule);
                Paint q(0xFF000000); q.shader = &tankFillShader;
                c.drawRoundRect(1205, top, 1225, top + h, r, r, q);
                c.restore();
            }
        }
    }
}

// -------------------------------------------------------------- 30-s-Verlauf
void Cockpit::history(Canvas& c, int64_t nowE, const int64_t* hT, const float* hV, int n, float gapMax, bool fresh) {
    n = std::min(n, 512);
    if (n <= 0) return;
    if (!hcValid || nowE != hcNow || n != hcN || hT[0] != hcFirst || hT[n - 1] != hcLast || gapMax != hcGap) {
        float x0 = histX(), w = histW(), y0 = histY(), h = histH();
        for (int q = 0; q < n; q++) {
            px[q] = x0 + w * (1.f - (float)(nowE - hT[q]) / 30000.f);
            py[q] = y0 + h * (1.f - std::max(0.f, std::min(1.f, hV[q] / 7000.f)));
            brk[q] = q + 1 < n && hT[q + 1] - hT[q] > gapMax;
        }
        buildHistory(n, true);
        hcValid = true; hcNow = nowE; hcN = n; hcFirst = hT[0]; hcLast = hT[n - 1]; hcGap = gapMax;
    }
    paintHistory(c, n, fresh);
}

void Cockpit::historyReference(Canvas& c) {
    int n = (int)(sizeof SAMPLES / sizeof SAMPLES[0]);
    float x0 = histX(), w = histW(), y0 = histY(), h = histH();
    for (int q = 0; q < n; q++) { px[q] = x0 + w * q / (n - 1.f); py[q] = y0 + h * (1 - (SAMPLES[q] - 1400) / 2700.f); brk[q] = false; }
    hcValid = false;
    buildHistory(n, false);
    paintHistory(c, n, true);
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

void Cockpit::buildHistory(int n, bool limitCtl) {
    float y0 = histY(), h = histH();
    bool linear = style == ST_CLUBSPORT;
    hcSeg = 0;
    int i = 0;
    while (i < n) {
        int j = i;
        while (j + 1 < n && !brk[j]) j++;
        if (hcSeg == (int)hcCurve.size()) { hcCurve.emplace_back(); hcArea.emplace_back(); hcDot.push_back(-1); }
        int k = hcSeg++;
        if (j > i) {
            Path& curve = hcCurve[k]; Path& area = hcArea[k];
            curve.reset(); area.reset();
            curve.moveTo(px[i], py[i]); area.moveTo(px[i], y0 + h); area.lineTo(px[i], py[i]);
            for (int q = i + 1; q <= j; q++) {
                if (linear) { curve.lineTo(px[q], py[q]); area.lineTo(px[q], py[q]); continue; }
                int a = std::max(i, q - 2), b = std::min(j, q + 1), l = q - 1;
                float lo = limitCtl ? std::min(py[l], py[q]) : -1e9f, hi = limitCtl ? std::max(py[l], py[q]) : 1e9f;
                float xl = limitCtl ? px[l] : -1e9f, xr = limitCtl ? px[q] : 1e9f;
                float c1x = clampf(px[l] + (px[q] - px[a]) / 6.f, xl, xr), c1y = clampf(py[l] + (py[q] - py[a]) / 6.f, lo, hi);
                float c2x = clampf(px[q] - (px[b] - px[l]) / 6.f, xl, xr), c2y = clampf(py[q] - (py[b] - py[l]) / 6.f, lo, hi);
                curve.cubicTo(c1x, c1y, c2x, c2y, px[q], py[q]);
                area.cubicTo(c1x, c1y, c2x, c2y, px[q], py[q]);
            }
            area.lineTo(px[j], y0 + h); area.close();
            hcDot[k] = -1;
        } else hcDot[k] = i;
        i = j + 1;
    }
}

void Cockpit::paintHistory(Canvas& c, int n, bool fresh) {
    float x0 = histX(), w = histW(), y0 = histY(), h = histH();
    bool linear = style == ST_CLUBSPORT;
    float lw = style == ST_PORZELLAN ? 4.5f : style == ST_MAXIM ? 3.7f : 3.8f;
    c.save();
    c.clipRect(x0 - lw / 2, y0 - 12, x0 + w + 1, y0 + h + 1);
    for (int k = 0; k < hcSeg; k++) {
        if (hcDot[k] < 0) {
            fill(c, hcArea[k], 0, &histFill);
            stroke(c, hcCurve[k], cAcc, hasHistStroke ? &histStroke : nullptr, lw, CAP_ROUND);
        } else dot(c, px[hcDot[k]], py[hcDot[k]], 1.75f, cAcc);
    }
    c.restore();
    if (!fresh) return;
    float ex = px[n - 1], ey = py[n - 1];
    if (mx) { dot(c, ex, ey, 7.2f, mx->needleRim); dot(c, ex, ey, 5, mx->needle); }
    else if (linear) rect(c, ex - 4.5f, ey - 4.5f, 9, 9, 1, cAcc, nullptr);
    else { dot(c, ex, ey, 5.5f, cAcc); ring(c, ex, ey, 5.5f, cDot, 2.4f); }
}

// -------------------------------------------------------------- Kopfzeile
void Cockpit::clock(Canvas& c, const std::string& s) {
    if (style == ST_MAXIM) text(c, s, 40, 53, 33, cText, F.face[F_BARLOW_BI], AL_LEFT, -.7f, 1.f);
    else text(c, s, 40, 53, 31, cText, true, AL_LEFT, -.7f);
}

void Cockpit::status(Canvas& c, float volt, uint32_t hint, bool wifi, bool vpn, bool gnss) {
    bool ok = volt > 0;
    bool odd = ok && (volt < 11.8f || volt > 15.0f);
    int key = jround(volt * 10);
    if (ok && key != voltShown) { voltShown = key; voltText = fmtGerman1(key / 10.f) + " V"; }
    icon(c, I_BATTERY, 920, 42, 29, odd ? hint : cSub, 1.45f);
    text(c, ok ? voltText : "— V", 1021, 51, 24, ok ? (odd ? hint : cText) : cSub, style == ST_MAXIM ? F.face[F_DM] : base(false), AL_RIGHT, -.35f, 1.f);
    icon(c, I_WIFI, 1057, 42, 30, wifi ? cText : cTrack, 1.78f);
    icon(c, I_LOCK, 1110, 42, 26, vpn ? cSub : cTrack, 1.78f);
    icon(c, I_GPS, 1164, 42, 25, gnss ? cSub : cTrack, 1.78f);
    icon(c, I_MODE, 1216, 42, 30, cText, 1.78f);
}

void Cockpit::course(Canvas& c, float bearing) {
    int b = jround(bearing) % 360;
    if (b != courseShown) { courseShown = b; courseText = std::string(DIRS[jround(b / 45.f) % 8]) + "  " + std::to_string(b) + "°"; }
    line(c, 151, 31, 151, 53, 1.3f, cLine);
    c.save(); c.translate(180, 42); c.rotate((float)((0.53 + (bearing - 96) * M_PI / 180.0) * 180.0 / M_PI));
    icon(c, I_NAV, 0, 0, 21, cSub, 1.85f);
    c.restore();
    text(c, courseText, 199, 50, 21, cSub, style == ST_MAXIM, AL_LEFT, 0);
}

void Cockpit::tileOverlay(Canvas& c, int i, float a) {
    if (a <= 0) return;
    Paint fp(pal.accent);
    fp.alpha(jround((pal.accent >> 24) * .16f * std::min(1.f, a)));
    float x = 40 + 304 * i;
    if (style == ST_PORZELLAN) {
        c.save(); c.clipPath(porcelainBar); c.clipRect(x, 572, x + 288, 672);
        c.drawRect(x, 572, x + 288, 672, fp);
        c.restore();
    } else c.drawPath(tilePath[i], fp);
    tileFace(c, i);
}

void Cockpit::preview(Canvas& c, bool logo) {
    drawStatic(c);
    band(c, nullptr, true, 108, false, -1, 108, false, 0, 0);
    scaleLabels(c, 100);
    clock(c, "17:42");
    course(c, 96);
    if (logo) drawEmblemHeader(c, night, 1.f);
    status(c, 14.2f, pal.hint, true, true, true);
    tach(c, true, 3420);                 // Maxim: Bogen vor der grossen Zahl, Vorschau explizit 3420
    speed(c, 108, false, false, 0, false);
    rpm(c, true, 3420);
    historyReference(c);
    load(c, true, 106, 38, .73f * 160.f, 160.f, true, pal.hint);
    temp(c, true, 8.5f);
    tank(c, 38, 38.f / 55.f);
}

}  // namespace k706
