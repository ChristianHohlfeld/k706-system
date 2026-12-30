// 2.20 Gang und Bremse auf HOME (Astra K706-Bremse-Gang.md Rev. 2, Geometrie 1:1 aus K706-Fahrprobe.html gearZone/brakeZone).
// Je Familie zwei Felder: Gang links bei den Instrumenten, Bremse rechts (Maxim: Bremse zwischen Kompass und Drehzahl).
// Koordinaten wie bei Astra in 1024er-Ausgabepixeln relativ zum Feldursprung; ein Faktor 1,25 bringt sie ins logische
// 1280er-Raster. Der Renderer liest nur den fertig klassifizierten DriveView (drive.h) und decodiert keine CAN-Bits.
// Ruhebild je Feld in einer kleinen Zieltextur (Schluessel: sichtbarer Zustand, Familie, Modus, Pixelraster); waehrend der
// kurzen Impulse (230–340 ms) wird das Feld direkt mit Effekt gezeichnet, danach wieder genau das Ruhebild.
#include "painter.h"
#include <cstdio>
#include <cstring>
#include "drive.h"

namespace k706 {

namespace {
float sat(float x) { return std::max(0.f, std::min(1.f, x)); }
uint32_t A(uint32_t c, float a) { return (c & 0x00FFFFFFu) | ((uint32_t)clampv(jround(255 * a * ((c >> 24) / 255.f)), 0, 255) << 24); }
Path svgp(const char* d) { Path p; parseSvg(d, p); return p; }

// Gemeinsame Zeichen (Astra §3), einmal geparst
struct Glyphs {
    Path approx = svgp("M-11 -3Q-6 -8 0 -4T11 -5M-11 5Q-6 0 0 4T11 3");
    Path coast = svgp("M0 -12V12M13 -12V12M-8 0H0M13 0H22");
    Path dash = svgp("M-15 0H15");
    Path rArrow = svgp("M-17 0H-34L-26 -8M-34 0L-26 8");
    Path pedal = svgp("M-14 -4Q0 -7 14 -4Q17 -4 17 -1L15 12Q15 15 12 15H-12Q-15 15 -15 12L-17 -1Q-17 -4 -14 -4Z");
    Path grooves = svgp("M-10 1l-1 8M-5 1l-1 8M0 1l-1 8M5 1l-1 8M10 1l-1 8");
    Path pedalDown = svgp("M0 -20V-11M-5 -16L0 -11L5 -16");
    Path pedalStem = svgp("M0 -5L4 -16H11");
    Path leverBase = svgp("M-16 11Q-16 4 -11 4H3L7 9H16V13H-16ZM-9 5L-2 -2M14 -14L18 -17");
    Path leverGrip = svgp("M-6 -3L10 -16Q12 -17 14 -14L16 -11L-2 2Z");
    Path decel = svgp("M-13 -12L0 -3L13 -12M-13 0L0 9L13 0");
    Path star = svgp("M0 -1L.23 -.22L.8 0L.2 .2L0 1L-.21 .2L-.85 0L-.22 -.2Z");
    // Apex
    Path apexGear = svgp("M0 0H288L253 72H0Z");
    Path apexGearEdge = svgp("M2 71H253L286 1H2");
    Path apexBrake = svgp("M0 0H292V72H35Z");
    Path apexBrakeEdge = svgp("M1 1H290V71H35Z");
    // Maxim
    Path maximGear = svgp("M24 0H239L215 54H0Z");
    Path maximGearFrame = svgp("M23 0H243L218 54H211L234 3H23Z");
    Path maximFin1 = svgp("M0 54L24 0H29L5 54Z");
    Path maximFin2 = svgp("M-9 54L15 0H20L-4 54Z");
    Path maximBrake = svgp("M25 0H244L219 56H0Z");
    Path maximShine = svgp("M33 4H234L230 8H78Z");
    // Nitro
    Path nitroGear = svgp("M0 57L13 4H84L97 -3L103 4H234L220 32L232 30L210 66H34L29 72L26 66H7Z");
    Path nitroGearHi = svgp("M11 23L15 7H83L94 1L92 9L222 7L196 12L19 13Z");
    Path nitroBrake = svgp("M1 58L11 33L-3 35L19 3H165L174 -3L177 3H238L226 53L216 66H18Z");
    Path nitroBrakeHi = svgp("M9 29L21 6H163L173 1L170 8L230 6L224 12H25Z");
};
const Glyphs& G() { static Glyphs* g = new Glyphs(); return *g; }

void strokeP(Canvas& c, const Path& p, uint32_t col, float w) { c.drawPath(p, Paint::strokeP(col, w, CAP_ROUND, JOIN_ROUND)); }
void fillP(Canvas& c, const Path& p, uint32_t col) { c.drawPath(p, Paint(col)); }
/** Verlauf wie SVG objectBoundingBox (vertikal oder horizontal ueber das Hüllrechteck der Form). */
void fillGrad(Canvas& c, const Path& p, float l, float tp, float r, float b, bool vertical, std::initializer_list<uint32_t> cs) {
    Shader s = vertical ? Shader::linear(0, tp, 0, b, cs) : Shader::linear(l, 0, r, 0, cs);
    Paint q(0xFF000000); q.shader = &s; c.drawPath(p, q);
}
void seg(Canvas& c, float x0, float y0, float x1, float y1, uint32_t col, float w, float a = 1) {
    c.drawLine(x0, y0, x1, y1, Paint::strokeP(A(col, a), w, CAP_BUTT, JOIN_ROUND));
}
/** Gestrichelte Linie 6/4 (SVG stroke-dasharray, stumpfe Enden). */
void dashed(Canvas& c, float x0, float y0, float x1, float y1, uint32_t col, float w) {
    float L = std::hypot(x1 - x0, y1 - y0), ux = (x1 - x0) / L, uy = (y1 - y0) / L;
    Path p;
    for (float s = 0; s < L; s += 10) { float e = std::min(L, s + 6); p.moveTo(x0 + ux * s, y0 + uy * s); p.lineTo(x0 + ux * e, y0 + uy * e); }
    c.drawPath(p, Paint::strokeP(col, w, CAP_BUTT, JOIN_ROUND));
}
struct Lens { Canvas& c; int n; Lens(Canvas& cc, float x, float y, float sx, float sy) : c(cc) { n = c.save(); c.translate(x, y); c.scale(sx, sy); } ~Lens() { c.restoreToCount(n); } };

void approx(Canvas& c, float x, float y, float w, uint32_t col) { Lens l(c, x, y, w / 25, w / 25); strokeP(c, G().approx, col, 3.3f); }
void pedal(Canvas& c, float x, float y, float sc, uint32_t col, float dt) {
    Lens l(c, x, y, sc, sc);
    bool down = dt >= 3;
    if (down) strokeP(c, G().pedalDown, col, 3); else strokeP(c, G().pedalStem, col, 3.3f);
    strokeP(c, G().pedal, col, dt);
    strokeP(c, G().grooves, col, down ? 2.45f : 1.75f);
}
void lever(Canvas& c, float x, float y, float sc, uint32_t col) {
    Lens l(c, x, y, sc, sc);
    strokeP(c, G().leverBase, col, 2.4f);
    fillP(c, G().leverGrip, col);
}
void decel(Canvas& c, float x, float y, float sc, uint32_t col) { Lens l(c, x, y, sc, sc); strokeP(c, G().decel, col, 4); }
void star(Canvas& c, float x, float y, float r, uint32_t col, float rot) {
    if (r <= 0.01f) return;
    int n = c.save(); c.translate(x, y); c.rotate(rot); c.scale(r, r); fillP(c, G().star, col); c.restoreToCount(n);
}
void noHand(Canvas& c, float x, float y, uint32_t f) {
    seg(c, x, y - 20, x, y + 20, f, 1.3f, 0.46f);
    lever(c, x + 22, y - 4, 0.8f, f);
    c.drawLine(x + 11, y + 14, x + 33, y + 14, Paint::strokeP(f, 2.6f, CAP_ROUND, JOIN_ROUND));
}

const uint32_t W = 0xFFFFFFFF, INK_DEC = 0xFF231932;

/** Farben je Familie/Modus (swTheme der Fahrprobe). */
struct SW { uint32_t gc, gb, bd, fg, mut, red, rc; };
SW swTheme(int fam, bool light) {
    if (fam == FAM_APEX) return {light ? 0xFF096132u : 0xFFA0FF47u, 0, light ? 0xFF9FB3ADu : 0xFF435559u, light ? 0xFF10191Du : 0xFFF7FCFDu,
                                 light ? 0xFF465960u : 0xFFB4C3C9u, light ? 0xFFB11129u : 0xFFFF5660u, light ? 0xFF005197u : 0xFF70D8FFu};
    if (fam == FAM_MAXIM) return {light ? 0xFF9B0638u : 0xFFFFB184u, light ? 0xFFFFFAEDu : 0xFF300B24u, light ? 0xFFBC6374u : 0xFFF05A76u,
                                  light ? 0xFF4D1029u : 0xFFFFF8F3u, light ? 0xFF733449u : 0xFFFFD5C9u, light ? 0xFFAE052Au : 0xFFFF445Du,
                                  light ? 0xFF064E8Du : 0xFF77EAFFu};
    return {0xFF190F46u, light ? 0xFFFFED77u : 0xFFFFD02Fu, 0xFF130D39u, 0xFF130D39u, 0xFF36245Eu, light ? 0xFFBD1035u : 0xFFF82C51u,
            light ? 0xFF8DF3FFu : 0xFF33E7F5u};
}
struct Grad { uint32_t c[3]; int n; };
Grad lampG(int fam, bool light) {
    if (fam == FAM_APEX) return light ? Grad{{0xFFBF1228, 0xFF98122A}, 2} : Grad{{0xFFCC152F, 0xFF95142C}, 2};
    if (fam == FAM_MAXIM) return light ? Grad{{0xFFC01738, 0xFF88052D}, 2} : Grad{{0xFFD51940, 0xFF900725}, 2};
    return light ? Grad{{0xFFCD1242, 0xFFA40831}, 2} : Grad{{0xFFD9164C, 0xFFA50B31}, 2};
}
Grad heatG(bool light) { return light ? Grad{{0xFFFFF5B2, 0xFFFFBD51}, 2} : Grad{{0xFFFFE997, 0xFFFFB238}, 2}; }
Grad quietG(int fam, bool light) {
    if (fam == FAM_APEX) return light ? Grad{{0xFFF3F7F9, 0xFFDBE5E9}, 2} : Grad{{0xFF101D23, 0xFF10181E}, 2};
    if (fam == FAM_MAXIM) return Grad{{0xFF421229, 0xFF220C21}, 2};
    return light ? Grad{{0xFFFFFFFF, 0xFFC4CAFD}, 2} : Grad{{0xFF553DA6, 0xFF292164}, 2};
}
void fillG(Canvas& c, const Path& p, float l, float tp, float r, float b, bool vertical, const Grad& g) {
    if (g.n == 3) fillGrad(c, p, l, tp, r, b, vertical, {g.c[0], g.c[1], g.c[2]});
    else fillGrad(c, p, l, tp, r, b, vertical, {g.c[0], g.c[1]});
}
}  // namespace

// Feldursprung (1024er-Raster) und Hüllrechteck des Ruhebilds (lokal, inklusive Kontur, Schatten, Stern)
static void fieldBox(int fam, bool brake, float& ox, float& oy, float& l, float& tp, float& r, float& b) {
    if (fam == FAM_APEX) { if (!brake) { ox = 33; oy = 71; l = -2; tp = -2; r = 302; b = 74; } else { ox = 700; oy = 71; l = -2; tp = -2; r = 294; b = 74; } }
    else if (fam == FAM_MAXIM) { if (!brake) { ox = 150; oy = 343; l = -12; tp = -2; r = 246; b = 56; } else { ox = 262; oy = 66; l = -26; tp = -2; r = 274; b = 61; } }
    else { if (!brake) { ox = 40; oy = 366; l = -5; tp = -6; r = 237; b = 80; } else { ox = 754; oy = 366; l = -7; tp = -6; r = 245; b = 74; } }
}

/** Gangfeld. u = Fortschritt des Gangimpulses (1 = Ruhe), lvl = wirksame Effektstufe. */
void Painter::gearField(Canvas& c, const DriveView& v, float u, int lvl) {
    const bool light = !t.night; const SW sw = swTheme(fam, light);
    const Face& B = F.face[F_INTER_B]; const Face& FF = F.face[F_BARLOW_BI];
    const bool A3 = fam == FAM_APEX, MX = fam == FAM_MAXIM, N = fam == FAM_NITRO;
    const int g = v.gearKind;
    const bool has = g == GK_GEAR, rev = g == GK_REVERSE, free = g == GK_COAST, stop = g == GK_STAND, unknown = g == GK_UNKNOWN;
    const bool dim = stop || unknown, w = has && v.unsure();
    const uint32_t z = dim ? sw.mut : rev && !N ? sw.rc : sw.gc;
    const char* text = rev ? "R\xC3\x9C" "CKW\xC3\x84RTS" : free ? "AUSGEKUPPELT" : stop ? "STAND" : unknown ? "UNBEKANNT" : w ? "UNSICHER" : "GESCH\xC3\x84TZT";
    const float h = u >= 1 ? 0.f : std::sin((float)M_PI * u);
    const float amp = lvl >= FLOW_VIVID ? 1.f : 0.5f;
    float ox, oy, bl, bt, br, bb; fieldBox(fam, false, ox, oy, bl, bt, br, bb);
    int n0 = c.save();
    c.scale(1.25f, 1.25f);
    c.translate(ox, oy);
    auto meaning = [&](float x, float y, float k, uint32_t zz, uint32_t cf) {
        Lens l(c, x, y, k, k);
        if (has) {
            approx(c, -24, 0, 22, zz);
            char d[2] = {(char)('0' + clampv(v.gear, 1, 9)), 0};
            text3(c, d, 8, 18, A3 ? B : FF, A3 ? 48.f : 57.f, zz, AL_CENTER, -0.9f);
            if (w) text3(c, "?", 30, -3, B, 24 / k, cf, AL_CENTER, 0);
        }
        if (dim) strokeP(c, G().dash, zz, 4);
        if (free) { approx(c, -23, 0, 20, zz); strokeP(c, G().coast, zz, 3.8f); }
        if (rev) { text3(c, "R", 4, 17, A3 ? B : FF, A3 ? 47.f : 54.f, zz, AL_CENTER, 0); strokeP(c, G().rArrow, zz, 3); }
    };
    if (A3) {
        const Path& d = G().apexGear;
        fillG(c, d, 0, 0, 288, 72, false, light ? Grad{{0xFFFDFEFD, 0xFFE2EDE8, 0xFFF3F8F5}, 3} : Grad{{0xFF16232B, 0xFF0A1517, 0xFF0B1E15}, 3});
        c.drawPath(G().apexGearEdge, Paint::strokeP(sw.bd, 1, CAP_BUTT, JOIN_MITER));
        c.drawRect(0, 0, 6, 72, Paint(z));
        for (int i = 0; i < 3; i++) {
            float x = 267 + 8.f * i; Path f; f.moveTo(x, 71); f.lineTo(x + 12, 49); f.lineTo(x + 16, 49); f.lineTo(x + 4, 71); f.close();
            fillP(c, f, A(z, 0.82f - 0.23f * i));
        }
        seg(c, 93, 11, 93, 61, sw.bd, 1);
        text3(c, "GANG", 106, 26, B, 15, sw.mut, AL_LEFT, 2.1f);
        text3(c, text, 105, 54, B, rev ? 22.f : free ? 17.f : 16.f, sw.fg, AL_LEFT, 0.1f);
        meaning(52, 36, 1, z, sw.fg);
        if (w) dashed(c, 9, 70, 88, 70, z, 2); else seg(c, 9, 70, 88, 70, z, 1);
        if (h > 0) {
            c.save(); c.clipPath(d);
            float x = u * 352 - 32;
            Path e; e.moveTo(x, 0); e.lineTo(x - 32, 72); e.lineTo(x - 11, 72); e.lineTo(x + 21, 0); e.close();
            fillP(c, e, A(z, 0.28f * h * amp));
            c.restore();
        }
    } else if (MX) {
        fillP(c, G().maximGear, sw.gb);
        fillP(c, G().maximGearFrame, z);
        fillP(c, G().maximFin1, z);
        fillP(c, G().maximFin2, A(z, 0.54f));
        if (w) dashed(c, 101, 8, 84, 47, sw.bd, 1.8f); else seg(c, 101, 8, 84, 47, sw.bd, 1.8f);
        text3(c, "GANG", 113, 21, FF, 16, sw.mut, AL_LEFT, 2.6f);
        text3(c, text, 103, 44, FF, free ? 18.f : 22.f, sw.fg, AL_LEFT, 0.4f);
        meaning(55, 26, 0.9f, z, sw.fg);
        if (h > 0)
            for (int i = 0; i < 3; i++) {
                float x = 242 + 8.f * i - 6 * (1 - u); Path e; e.moveTo(x, 2); e.lineTo(x - 18, 42); e.lineTo(x - 14, 42); e.lineTo(x + 4, 2); e.close();
                fillP(c, e, A(z, h * (1 - i * 0.25f) * amp));
            }
    } else {
        const Path& d = G().nitroGear;
        float s2 = std::sin(2 * (float)M_PI * u) * h * amp;
        {
            Lens lz(c, 115, 35, 1 + 0.025f * s2, 1 - 0.08f * s2);
            c.translate(-115, -35);
            c.save(); c.translate(0, 5); fillP(c, d, 0xFF5221A9); strokeP(c, d, sw.bd, 5); c.restore();
            Grad tone = rev ? (light ? Grad{{0xFFD3FFFF, 0xFF67E8FF, 0xFF59B8FB}, 3} : Grad{{0xFFAEFFFF, 0xFF42F0FF, 0xFF199DE6}, 3})
                      : dim ? (light ? Grad{{0xFFFFFFFF, 0xFFCCD8FD, 0xFF9AABE0}, 3} : Grad{{0xFFE6DCFF, 0xFFBAA3FF, 0xFF9867FF}, 3})
                            : (light ? Grad{{0xFFFFF399, 0xFFFFE42E, 0xFFFFAB13}, 3} : Grad{{0xFFFFF491, 0xFFFFD22E, 0xFFFF8D09}, 3});
            fillG(c, d, 0, -3, 234, 72, true, tone);
            strokeP(c, d, sw.bd, 4.4f);
            fillP(c, G().nitroGearHi, A(W, 0.74f));
            text3(c, "GANG", 105, 28, FF, 19, sw.mut, AL_LEFT, 2.5f);
            text3(c, text, 93, 53, FF, free ? 19.f : 23.f, sw.fg, AL_LEFT, 0.4f);
            meaning(56, 35, 1.11f, sw.fg, sw.fg);
            if (!dim) star(c, 211, 8, 12, W, 13);
        }
        if (h > 0 && lvl >= FLOW_VIVID) { star(c, 218 + 13 * u, -10 * u, 13 * h, 0xFFFFF5A6, 14); star(c, 184, 3 - 18 * u, 6 * h, W, 8); }
    }
    c.restoreToCount(n0);
}

/** Bremsfeld (Pedal bzw. PEDAL —, Verzoegerung, Handbremse). u = Fortschritt des Pedalimpulses (1 = Ruhe). */
void Painter::brakeField(Canvas& c, const DriveView& v, float u, int lvl) {
    const bool light = !t.night; const SW sw = swTheme(fam, light);
    const Face& B = F.face[F_INTER_B]; const Face& FF = F.face[F_BARLOW_BI];
    const bool A3 = fam == FAM_APEX, MX = fam == FAM_MAXIM;
    const bool ha = v.hand == DS_ON, small = v.hand == DS_UNK;
    const bool on = v.brake == BK_PEDAL_ON, dec = v.brake == BK_DECEL, rest = v.brake == BK_PEDAL_OFF, pu = v.brake == BK_NONE;
    const bool hot = on || ha;
    const float h = u >= 1 ? 0.f : std::sin((float)M_PI * u);
    const float amp = lvl >= FLOW_VIVID ? 1.f : 0.5f;
    const Grad LIT = hot ? lampG(fam, light) : dec ? heatG(light) : quietG(fam, light);
    const uint32_t fg = hot ? W : dec ? INK_DEC : A3 ? sw.mut : MX ? 0xFFFFE5E0 : light ? 0xFF261456 : 0xFFFAF3FF;
    const char* footName = on ? "FUSSBREMSE" : dec ? "VERZ\xC3\x96GERUNG" : pu ? "PEDAL \xE2\x80\x94" : "PEDAL GEL\xC3\x96ST";
    float ox, oy, bl, bt, br, bb; fieldBox(fam, true, ox, oy, bl, bt, br, bb);
    int n0 = c.save();
    c.scale(1.25f, 1.25f);
    c.translate(ox, oy);
    // Maxim/Nitro: marks() der Fahrprobe
    auto marks = [&](float x, float y, float width, float height) {
        const Face& unit = FF;
        if (ha) {
            float uu = height * 0.24f;
            uint32_t f = on ? W : dec ? 0xFF241728 : MX ? 0xFFFFE5E0 : light ? 0xFF261456 : 0xFFFAF3FF;
            seg(c, x - 1, y, x + width, y, 0xFFFFD7E1, 1.2f, 0.56f);
            lever(c, x + 17, y + uu, 0.68f, W);
            text3(c, "HANDBREMSE", x + 37, y + uu + 6, unit, 20, W, AL_LEFT, 0.4f);
            if (dec) decel(c, x + 17, y - uu + 2, 0.65f, f);
            else if (!pu) pedal(c, x + 17, y - uu + 1, 0.65f, f, on ? 3.5f : 2.f);
            text3(c, footName, x + 37, y - uu + 6, unit, 20, f, AL_LEFT, 0.3f);
            return;
        }
        float iconX = x + (small ? 17 : 22), fs = small ? 22.f : MX ? (dec ? 24.f : 27.f) : (dec ? 22.f : 25.f);
        float nn = on ? 1 - 0.1f * h * amp : 1;
        float labelx = x + (small ? 38 : 51);
        if (on || rest) pedal(c, iconX, y + 1, nn * (small ? 0.8f : 1.f), fg, on ? 3.f : 2.f);
        else if (dec) decel(c, iconX, y + 3, small ? 0.77f : 0.92f, fg);
        if (pu) text3(c, footName, x + (small ? 75 : 99), y + 8, unit, fs, fg, AL_CENTER, 1.4f);
        else text3(c, footName, labelx, y + 8, unit, rest ? fs * 0.9f : fs, fg, AL_LEFT, 0.1f);
        if (small) noHand(c, x + width - 46, y, fg);
    };
    if (A3) {
        const Path& d = G().apexBrake;
        fillG(c, d, 0, 0, 292, 72, true, LIT);
        c.drawPath(G().apexBrakeEdge, Paint::strokeP(hot ? 0xFFFFC3C2 : sw.bd, 1, CAP_BUTT, JOIN_MITER));
        c.drawRect(286, 0, 292, 72, Paint(hot ? 0xFFFFCBD0 : dec ? 0xFFAB5B18 : sw.bd));
        if (ha && !on) {
            c.save(); c.clipPath(d);
            Path r; r.addRect(2, 2, 286, 36); fillG(c, r, 2, 2, 286, 36, true, dec ? heatG(light) : quietG(fam, light));
            c.restore();
        }
        const uint32_t mut = sw.mut;
        if (ha) {
            uint32_t top = on ? W : dec ? 0xFF241728 : mut;
            seg(c, 25, 36, 281, 36, 0xFFFFD7E1, 1.2f, 0.56f);
            if (dec) decel(c, 54, 20, 0.89f, top);
            else if (!pu) pedal(c, 54, 20, 0.8f, top, on ? 3.5f : 2.f);
            text3(c, footName, 78, 26, B, 20, top, AL_LEFT, 0.3f);
            lever(c, 54, 55, 0.84f, W);
            text3(c, "HANDBREMSE", 78, 61, B, 20, W, AL_LEFT, 0.4f);
        } else {
            float x = small ? 43.f : 53.f;
            if (dec) decel(c, x, 38, small ? 0.86f : 0.98f, fg);
            else if (!pu) pedal(c, x, 37, (on ? 1 - 0.1f * h * amp : 1) * (small ? 0.86f : 1.f), fg, on ? 3.f : 2.f);
            if (pu) text3(c, footName, small ? 133.f : 152.f, 42, B, light ? 17.f : 19.f, mut, AL_CENTER, light ? 0.8f : 1.4f);
            else text3(c, footName, small ? 65.f : 80.f, 44, B, 22, fg, AL_LEFT, 0);
            if (small) noHand(c, 242, 36, fg);
        }
        float ra = ha ? 0.f : hot ? 0.68f : 0.16f;
        if (ra > 0) c.drawLine(10, 4, 282, 4, Paint::strokeP(A(fg, ra), 1.5f, CAP_BUTT, JOIN_ROUND));
        if (h > 0 && on)
            for (int i = 0; i < 3; i++) {
                float x = 26 - 6.f * i - 13 * u; Path e; e.moveTo(x, 71); e.lineTo(x - 11, 51); e.lineTo(x - 15, 51); e.lineTo(x - 4, 71); e.close();
                fillP(c, e, A(sw.red, h * (1 - i * 0.17f) * amp));
            }
    } else if (MX) {
        const Path& d = G().maximBrake;
        c.save(); c.translate(0, 3); fillP(c, d, A(0xFF230B24, 0.86f)); c.restore();
        fillG(c, d, 0, 0, 244, 56, true, LIT);
        c.drawPath(d, Paint::strokeP(hot ? 0xFFFFE5BD : 0xFFF99B92, 1.6f, CAP_BUTT, JOIN_MITER));
        float sa = ha ? 0.f : hot ? 0.74f : 0.2f;
        if (sa > 0) fillP(c, G().maximShine, A(fg, sa));
        if (ha && !on) {
            c.save(); c.clipPath(d);
            Path r; r.addRect(1, 1, 244, 28); fillG(c, r, 1, 1, 244, 28, true, dec ? heatG(light) : quietG(fam, light));
            c.restore();
        }
        marks(26, 28, 199, 52);
        static const uint32_t HOT[3] = {0xFFFFF2CB, 0xFFFF5363, 0xFFE60D43};
        for (int side = 0; side < 2; side++)
            for (int i = 0; i < 3; i++) {
                float x = side ? 249 + 9.f * i : 15 - 9.f * i;
                Path e; e.moveTo(x, 5); e.lineTo(x - 20, 51); e.lineTo(x - 15, 51); e.lineTo(x + 5, 5); e.close();
                fillP(c, e, A(hot ? HOT[i] : dec ? 0xFFFFC266 : 0xFFFFAF9E, (hot ? 1.f : 0.6f) - i * 0.12f));
            }
        if (h > 0 && on) {
            float a = h * amp;
            seg(c, -13 - 14 * u, 53, 4, 53, 0xFFFFF2AD, 3, a);
            seg(c, 242, 4, 256 + 20 * u, 4, 0xFFFFF2AD, 3, a);
        }
    } else {
        const Path& d = G().nitroBrake;
        float s2 = std::sin(2 * (float)M_PI * u) * h * amp;
        {
            Lens lz(c, 116, 35, 1 - 0.026f * s2, 1 + 0.083f * s2);
            c.translate(-116, -35);
            c.save(); c.translate(0, 5); fillP(c, d, 0xFF411174); strokeP(c, d, sw.bd, 5); c.restore();
            fillG(c, d, -3, -3, 238, 66, true, LIT);
            strokeP(c, d, sw.bd, 4.4f);
            fillP(c, G().nitroBrakeHi, A(W, 0.56f));
            if (ha && !on) {
                c.save(); c.clipPath(d);
                Path r; r.addRect(0, 0, 237, 35); fillG(c, r, 0, 0, 237, 35, true, dec ? heatG(light) : quietG(fam, light));
                c.restore();
                strokeP(c, d, sw.bd, 4.4f);
            }
            marks(18, 35, 201, 57);
            if (hot) star(c, 230, 12, 12, 0xFFFFF0AD, -13);
        }
        if (h > 0 && on && lvl >= FLOW_VIVID) {
            // Astra §2: bei eingeblendetem Tempolimit die Zierpartikel aus dessen Zone (y < 379) clippen
            if (dvSign) { c.save(); c.clipRect(-100, 379 - oy, 300, 200); }
            for (int i = 0; i < 3; i++) {
                float x = 4 - 5.f * i - 15 * u, y = 15 + 9.f * i;
                Path e; e.moveTo(x, y); e.lineTo(x - 17, y - 11); e.lineTo(x - 5, y + 4); e.close();
                fillP(c, e, A(i == 1 ? W : 0xFFFFD133, h));
                c.drawPath(e, Paint::strokeP(A(sw.bd, h), 1.3f, CAP_BUTT, JOIN_MITER));
            }
            if (dvSign) c.restore();
        }
    }
    c.restoreToCount(n0);
}

void Painter::text3(Canvas& c, const char* s, float x, float y, const Face& f, float size, uint32_t col, Align a, float spacing) {
    // SVG letter-spacing beginnt am Ursprung (drawText setzt wie Android die halbe Laufweite davor)
    TextStyle st; st.face = &f; st.size = size; st.align = a; st.spacing = spacing;
    c.drawText(s, x - spacing / 2, y, st, col);
}

/** Ruhebild eines Feldes in eine kleine Zieltextur (Displaypixel, ganzzahlig ausgerichtet); true = Textur nutzbar. */
bool Painter::driveTex(DriveTex& f, bool brake, const DriveView& v, uint64_t key) {
    float ox, oy, l, tp, r, b; fieldBox(fam, brake, ox, oy, l, tp, r, b);
    // logisch (1280er) -> Display: x * k + this->ox, (y - ly0) * k + this->oy
    float L = (ox + l) * 1.25f, T = (oy + tp) * 1.25f, R = (ox + r) * 1.25f, Bm = (oy + b) * 1.25f;
    int px0 = (int)std::floor(L * k + this->ox), py0 = (int)std::floor((T - ly0) * k + this->oy);
    int px1 = (int)std::ceil(R * k + this->ox), py1 = (int)std::ceil((Bm - ly0) * k + this->oy);
    uint64_t full = key ^ ((uint64_t)(uint32_t)px0 << 20) ^ ((uint64_t)(uint32_t)py0 << 34) ^ ((uint64_t)(uint32_t)(px1 - px0) << 46) ^ ((uint64_t)F.gen << 58);
    f.l = (px0 - this->ox) / k; f.t = (py0 - this->oy) / k + ly0; f.r = (px1 - this->ox) / k; f.b = (py1 - this->oy) / k + ly0;
    if (f.tex && f.key == full) return true;
    int w = px1 - px0, h = py1 - py0;
    if (w <= 0 || h <= 0) return false;
    if (!f.tex || f.tex->w != w || f.tex->h != h) {
        f.tex = g.makeTarget(w, h, std::min(4, g.maxSamples));
        if (!f.tex) { f.key = 0; return false; }
    }
    Canvas s(g, w, h, f.tex.get());
    s.begin(); s.clear(0);
    s.translate(this->ox - px0, this->oy - py0); s.scale(k, k); s.translate(0, -ly0);
    if (brake) brakeField(s, v, 1, 0); else gearField(s, v, 1, 0);
    s.end();
    f.key = full;
    driveTexBuilds++;
    return true;
}

/** 2.20: beide Felder je Bild (vor den Kacheln). Ruhe = zwei Texturvierecke; Impulse direkt, hoechstens 30 Bilder/s. */
void Painter::driveFields(Canvas& c, bool animate, bool demo) {
    DriveView v;
    int64_t next = INT64_MAX;
    if (demo) { v.gearKind = GK_GEAR; v.gear = 5; v.stable = true; v.brake = BK_NONE; v.hand = DS_OFF; }
    else if (hasPreviewDrive) v = previewDrive;
    else v = drive().view(nowE, &next);
    int lvl = demo || !animate ? FLOW_OFF : fx.caps.level;
    float ug = 1, ub = 1;
    if (!demo) {
        if (!dvInit) { dvInit = true; dvGearSeen = v.gearAt; dvPedalSeen = v.pedalAt; gearFxAt = pedalFxAt = 0; }   // Rueckkehr: alte Impulse ueberspringen
        if (v.gearAt != dvGearSeen) { dvGearSeen = v.gearAt; if (v.gearKind == GK_GEAR) gearFxAt = v.gearAt; }
        if (v.gearKind != GK_GEAR) gearFxAt = 0;          // R, Stand, ungueltig: laufender Gangimpuls endet sofort
        if (v.pedalAt != dvPedalSeen) { dvPedalSeen = v.pedalAt; if (v.brake == BK_PEDAL_ON) pedalFxAt = v.pedalAt; }
        if (v.brake != BK_PEDAL_ON) pedalFxAt = 0;
        const float dg = fam == FAM_APEX ? 230.f : fam == FAM_MAXIM ? 270.f : 340.f;
        const float db = fam == FAM_APEX ? 210.f : fam == FAM_MAXIM ? 250.f : 310.f;
        if (lvl > FLOW_OFF && gearFxAt != 0) ug = sat((nowE - gearFxAt) / dg);
        if (lvl > FLOW_OFF && pedalFxAt != 0) ub = sat((nowE - pedalFxAt) / db);
        if (ug >= 1) gearFxAt = 0;
        if (ub >= 1) pedalFxAt = 0;
        if (animate && next != INT64_MAX) famNext = std::min(famNext, std::max<int64_t>(1, next));
        if (animate && (ug < 1 || ub < 1)) famNext = std::min<int64_t>(famNext, 33);
    }
    uint64_t base = ((uint64_t)fam << 8) | (t.night ? 0x80u : 0u);
    uint64_t kg = base ^ ((uint64_t)(v.gearKind & 7) << 12) ^ ((uint64_t)(v.gear & 15) << 16) ^ ((uint64_t)(v.unsure() ? 1 : 0) << 11);
    uint64_t kb = base ^ ((uint64_t)(v.brake & 7) << 12) ^ ((uint64_t)(v.hand + 1) << 16) ^ 0x1000000ull;
    bool layered = animate && !demo;
    if (ug < 1 || !layered || !driveTex(dtGear, false, v, kg)) gearField(c, v, ug, lvl);
    else c.drawTexture(dtGear.tex.get(), dtGear.l, dtGear.t, dtGear.r, dtGear.b, 1, false);
    if (ub < 1 || !layered || !driveTex(dtBrake, true, v, kb)) brakeField(c, v, ub, lvl);
    else c.drawTexture(dtBrake.tex.get(), dtBrake.l, dtBrake.t, dtBrake.r, dtBrake.b, 1, false);
}

}  // namespace k706
