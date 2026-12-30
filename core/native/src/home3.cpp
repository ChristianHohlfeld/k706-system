// v2.15 (Astra Rev. 3): HOME der drei Familien Apex, Maxim, Nitro – Geometrie 1:1 aus K706-Studio.html (1280 x 720).
// Statische Ebene (ein FBO je Familie/Helligkeit/Farbe/Version), darueber Wetter, Fahrfluss (FlowMotion), Live-Werte,
// 2D-Fluessigkeitstank (FluidState/FluidMask/FluidView), Tempowarnung, Kacheln. Keine Wert-Deltas, keine Pops.
#include "painter.h"
#include <cstdio>
#include <cstring>
#include "emblem.h"
#include "k706.h"
#include "live.h"
#include "torque.h"

namespace k706 {

static uint32_t A(uint32_t c, float a) { return (c & 0x00FFFFFFu) | ((uint32_t)clampv(jround(255 * a), 0, 255) << 24); }
static float sat(float x) { return std::max(0.f, std::min(1.f, x)); }
static float rad(float deg) { return (float)(deg * M_PI / 180.0); }
static const float RPM_STEP = 10.f, PX_PER_KMH = 7.f;

// ------------------------------------------------------------------ Symbole (Studio ico(), 24er-Raster)
enum { IC_WIFI, IC_BATTERY, IC_LOCK, IC_WEB, IC_CHAT, IC_YT, IC_GRID, IC_TANK, IC_TEMP, IC_RPM, IC_PIN, IC_BOLT, IC_LEFT, IC_RIGHT,
       IC_CLOCK, IC_CHECK, IC_ROUTE, IC_COUNT };
static const char* const ICON_D[IC_COUNT] = {
    "M1 8Q12 -1 23 8M5 12Q12 6 19 12M9 16Q12 13 15 16M12 20h.2",
    "M2 7h20v13H2zM6 4h3m6 0h3M5 13h4m6 0h4m-2 -2v4",
    "M5 10h14v11H5zM8 10V7a4 4 0 018 0v3M12 15v2",
    "M22 12a10 10 0 11-20 0a10 10 0 1120 0M2 12h20M12 2C5 6 5 18 12 22C19 18 19 6 12 2",
    "M5 17C-1 10 5 3 12 3C25 3 26 21 11 20L3 22ZM8 12h.2m3.8 0h.2m3.8 0h.2",
    "M6 4h12Q23 4 23 9v6q0 5-5 5H6q-5 0-5-5V9q0-5 5-5zM10 9l5 3-5 3Z",
    "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z",
    "M2 21H14M4 20V3H14V20M4 10H14M14 13Q17 12 17 16V18Q17 22 21 19V9L17 5M21 11L18 9V7",
    "M9 13V5A3 3 0 0115 5V13a5 5 0 11-6 0M12 10V18M18 5H21M18 9H20",
    "M4 19a10 10 0 1116 0M12 14L18 7M7 9L6 8M12 6V5M10 15a2 2 0 104 0a2 2 0 10-4 0",
    "M12 22C-9 -4 33 -4 12 22ZM15 10a3 3 0 11-6 0a3 3 0 116 0",
    "M11 1L3 14h7l-2 9L22 9h-8l3-8Z",
    "M21 12H3M11 4L3 12L11 20",
    "M9 5L16 12L9 19",
    "M22 12a10 10 0 11-20 0a10 10 0 1120 0M12 6v6l4 2",
    "M4 13l5 5L20 6",
    "M4 19h12a4 4 0 000-8H8a3 3 0 010-6h10M17 2l4 3-4 3",
};
static const Path& iconPath(int id) {
    static Path P[IC_COUNT]; static bool init = false;
    if (!init) { for (int i = 0; i < IC_COUNT; i++) parseSvg(ICON_D[i], P[i]); init = true; }
    return P[clampv(id, 0, IC_COUNT - 1)];
}
static const int TILE_ICON[4] = {IC_WEB, IC_CHAT, IC_YT, IC_GRID};
static const char* const TILE_NAME[4] = {"Browser", "Grokbot", "YouTube", "Apps"};

void Painter::ico3(Canvas& c, float x, float y, int id, float w, uint32_t col, float sw) {
    int n = c.save();
    c.translate(x, y); c.scale(w / 24.f, w / 24.f); c.translate(-12, -12);
    if (id == IC_BOLT) c.drawPath(iconPath(id), Paint(col));
    c.drawPath(iconPath(id), Paint::strokeP(col, sw, CAP_ROUND, JOIN_ROUND));
    c.restoreToCount(n);
}

static Path svg(const char* d) { Path p; parseSvg(d, p); return p; }
static void fillPath(Canvas& c, const Path& p, uint32_t col) { c.drawPath(p, Paint(col)); }
static void fillShader(Canvas& c, const Path& p, const Shader& s, float alpha = 1) { Paint q(A(0xFF000000, alpha)); q.shader = &s; c.drawPath(p, q); }
static void strokePath(Canvas& c, const Path& p, uint32_t col, float w) { c.drawPath(p, Paint::strokeP(col, w, CAP_ROUND, JOIN_ROUND)); }
static Shader vgrad(float y0, float y1, std::initializer_list<uint32_t> cs) { return Shader::linear(0, y0, 0, y1, cs); }
static Shader hgrad(float x0, float x1, std::initializer_list<uint32_t> cs) { return Shader::linear(x0, 0, x1, 0, cs); }
static Shader radialN(float cx, float cy, float r, std::initializer_list<uint32_t> cs) {
    Shader s = Shader::radial(cx, cy, r, 0, 0); s.n = 0;
    for (uint32_t c : cs) if (s.n < 8) s.colors[s.n++] = c;
    for (int i = 0; i < s.n; i++) s.pos[i] = s.n > 1 ? (float)i / (s.n - 1) : 0;
    return s;
}
static void arcStroke(Canvas& c, float cx, float cy, float r, float a0, float a1, uint32_t col, float w, Cap cap = CAP_BUTT) {
    if (a1 - a0 <= 0.01f) return;
    Path p; p.arcTo(cx - r, cy - r, cx + r, cy + r, a0, a1 - a0, true);
    c.drawPath(p, Paint::strokeP(col, w, cap, JOIN_ROUND));
}
static void spoke(Canvas& c, float cx, float cy, float r1, float r2, float deg, uint32_t col, float w) {
    float co = std::cos(rad(deg)), si = std::sin(rad(deg));
    c.drawLine(cx + r1 * co, cy + r1 * si, cx + r2 * co, cy + r2 * si, Paint::strokeP(col, w, CAP_BUTT, JOIN_ROUND));
}
/** Schraffur der Studie ("dash": 2-px-Streifen alle 8 px, um 32 Grad gedreht, ink 8 %) innerhalb clip. */
static void hatch(Canvas& c, const Path& clip, uint32_t ink, float alpha) {
    c.save(); c.clipPath(clip);
    float nx = std::cos(rad(32)), ny = std::sin(rad(32)), dx = -ny, dy = nx;
    Paint p = Paint::strokeP(A(ink, 0.08f * alpha), 2, CAP_BUTT, JOIN_ROUND);
    for (float d = -1500; d <= 1500; d += 8) {
        float px = nx * d + 1, py = ny * d;
        c.drawLine(px - dx * 1600, py - dy * 1600, px + dx * 1600, py + dy * 1600, p);
    }
    c.restore();
}
static void star4(Canvas& c, float x, float y, float r, uint32_t col, float rot) {
    static Path s = svg("M0 -1L.23 -.22L.8 0L.2 .2L0 1L-.21 .2L-.85 0L-.22 -.2Z");
    int n = c.save(); c.translate(x, y); c.rotate(rot); c.scale(r, r); c.drawPath(s, Paint(col)); c.restoreToCount(n);
}
/** Nitro-Schild (Studio shield()). */
static void shield(Canvas& c, float x, float y, float w, float h, const Shader& top, uint32_t bot, uint32_t key, float sl) {
    char b[512];
    snprintf(b, sizeof b, "M%g 0H%gL%g 13L%g %gL%g %gH12L0 %gZ", sl, w - 10, w, w - sl, h - 10, w - sl - 13, h, h - 14);
    Path p = svg(b);
    snprintf(b, sizeof b, "M%g 6H%gL%g 14L%g %gL%g %gH13L8 %gZ", sl + 4, w - 12, w - 6, w - sl - 8, h - 24, w - sl - 24, h - 13, h - 23);
    Path in = svg(b);
    snprintf(b, sizeof b, "M%g 6H%gL%g 12H%gL%g 81Z", sl + 4, w - 13, w - 10, sl + 4, sl - 7);
    Path hi = svg(b);
    int n = c.save(); c.translate(x, y);
    c.save(); c.translate(0, 7); fillPath(c, p, key); strokePath(c, p, key, 6); c.restore();
    fillPath(c, p, bot); strokePath(c, p, key, 6);
    fillShader(c, in, top);
    fillPath(c, hi, A(0xFFFFFFFF, 0.52f));
    c.restoreToCount(n);
}

// ------------------------------------------------------------------ Text
void Painter::textSX(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t col, Align a, float spacing, float sx) {
    if (sx == 1.f) { text(c, s, x, y, f, size, col, a, spacing); return; }
    int n = c.save(); c.translate(x, y); c.scale(sx, 1); text(c, s, 0, 0, f, size, col, a, spacing); c.restoreToCount(n);
}
/** Kontur wie paint-order=stroke: Text in Konturfarbe um r versetzt (16 Richtungen), danach die Fuellung. */
void Painter::textOutline(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t fill, uint32_t line, float r, Align a, float spacing) {
    int dirs = r > 4 ? 16 : 8;
    for (int i = 0; i < dirs; i++) {
        float an = (float)(i * 2 * M_PI / dirs);
        text(c, s, x + r * std::cos(an), y + r * std::sin(an), f, size, line, a, spacing);
        if (r > 4) text(c, s, x + r * 0.55f * std::cos(an), y + r * 0.55f * std::sin(an), f, size, line, a, spacing);
    }
    if (fill) text(c, s, x, y, f, size, fill, a, spacing);
}

void Painter::vw3(Canvas& c, float x, float y, uint32_t col, float alpha) {
    static Path m = svg("M-10 -17L-1.6 0H1.6L10 -17H6.5L0 -4L-6.5 -17ZM-18 -7L-9 13H-6L0 2.8L6 13H9L18 -7L16 -10L7.5 9L1.8 1.5H-1.8L-7.5 9L-16 -10Z");
    if (alpha <= 0.001f) return;
    uint32_t cc = A(col, alpha * ((col >> 24) / 255.f));
    c.drawCircle(x, y, 19.5f, Paint::strokeP(cc, 2.4f, CAP_ROUND));
    c.save(); c.translate(x, y); c.drawPath(m, Paint(cc)); c.restore();
}

// ------------------------------------------------------------------ Kenngroessen
struct Painter::H3 {
    bool spValid = false, gps = false; float sp = -1, bandSp = 0; int v = NONE;
    LimitState ls; bool over = false, strong = false, showSign = false; int signLimit = 0; uint32_t warn = 0;
    bool rpmValid = false; float rpm = -1; int rpmShown = NONE;
    bool tOk = false; float temp = 0; float fuel = -1, frac = -1; bool capOk = false;
    bool course = false; int bearing = 0;
    bool demo = false;
};

static const char* courseDir(int b) { static const char* const d[] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"}; return d[jround(b / 45.f) % 8]; }

// ================================================================== statische Ebene
void Painter::famStatic(Canvas& c, bool headless) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B]; const Face& BB = F.face[F_BARLOW_B]; const Face& BI = F.face[F_BARLOW_BI];
    (void)headless;
    if (fam == FAM_APEX) {
        uint32_t acc = light ? 0xFF23813F : p.a, blk = light ? 0xFF122023 : 0xFF080C10, gr = light ? 0xFFE7ECEF : 0xFF10161B;
        Shader bg = vgrad(0, 720, {p.sky, p.bg, p.bg});
        Path full; full.addRect(0, 0, 1280, 720);
        fillShader(c, full, bg);
        hatch(c, svg("M0 66H1280V173L899 264H381L0 173Z"), p.ink, 1);
        for (int side = -1; side <= 1; side += 2) {
            c.save(); c.translate(640, 350); c.scale((float)side, 1);
            fillShader(c, svg("M216 -127L660 -225V182L220 145Z"), Shader::linear(0, -350, 0, 370, {p.sky, p.bg, p.bg}));
            strokePath(c, svg("M210 -127L662 -219M201 148L669 187"), p.edge, 1.4f);
            strokePath(c, svg("M240 -137L388 -168M240 151L385 162"), acc, 2.4f);
            c.restore();
        }
        // Lichtkegel hinter dem Zifferblatt
        c.save(); c.translate(640, 343); c.scale(1, 278.f / 415.f);
        Shader lg = Shader::radial(0, 0, 415, A(p.a, light ? 0.09f : 0.18f), A(p.a, 0));
        Path el; el.addCircle(0, 0, 415); fillShader(c, el, lg);
        c.restore();
        // Kopfzeile (statisch)
        if (!headless) {
            c.drawLine(151, 28, 151, 53, Paint::strokeP(p.edge, 2, CAP_BUTT, JOIN_ROUND));
            text(c, "APEX", 177, 50, FB, 23, p.ink, AL_LEFT, 4);
            for (int i = 0; i < 3; i++) { char b[64]; snprintf(b, sizeof b, "M%d 50l7 -16h5l-7 16Z", 271 + 9 * i); fillPath(c, svg(b), acc); }
        }
        // Zifferblatt
        c.save(); c.translate(640, 344);
        c.drawCircle(0, 0, 269, Paint(blk));
        Shader metal = light ? vgrad(-266, 266, {0xFFFBFDFE, 0xFF7B898D, 0xFFE5EBEC, 0xFF909B9F, 0xFFEFF3F5})
                             : vgrad(-266, 266, {0xFF899BA6, 0xFF222E38, 0xFF566471, 0xFF151C24, 0xFF3D4853});
        Path c266; c266.addCircle(0, 0, 266); fillShader(c, c266, metal);
        Shader gauge = light ? radialN(0, 0, 264, {0xFFFFFFFF, 0xFFF7F9F9, 0xFFE0E6E7, 0xFFB1BCBE}) : radialN(0, 0, 264, {0xFF182128, 0xFF12191E, 0xFF0C1115, 0xFF020508});
        Path c264; c264.addCircle(0, 0, 264); fillShader(c, c264, gauge);
        c.drawCircle(0, 0, 254, Paint::strokeP(p.edge, 1, CAP_BUTT));
        c.drawCircle(0, 0, 243, Paint::strokeP(p.edge, 3, CAP_BUTT));
        arcStroke(c, 0, 0, 245, 145, 395, p.rail, 12);
        for (int i = 0; i <= 90; i++) {
            float ag = 145 + 250 * i / 90.f; bool big = i % 10 == 0, mid = i % 5 == 0;
            spoke(c, 0, 0, big ? 206.f : mid ? 214.f : 224.f, 235, ag, big ? p.ink : A(p.sub, 0.86f), big ? 3.5f : mid ? 2.2f : 1.35f);
            if (big) text(c, std::to_string(2 * i), 180 * std::cos(rad(ag)), 180 * std::sin(rad(ag)) + 10, BB, 29, p.ink, AL_CENTER);
        }
        arcStroke(c, 0, 0, 152, 145, 395, A(p.edge, 0.75f), 1.5f);
        arcStroke(c, 0, 0, 149, 212, 328, A(p.edge, 0.6f), 1);
        text(c, "KM/H", 0, -77, FB, 18, p.sub, AL_CENTER, 3.8f);
        c.drawLine(-63, 85, 63, 85, Paint::strokeP(acc, 3, CAP_BUTT, JOIN_ROUND));
        arcStroke(c, 0, 0, 246, 51, 129, p.edge, 2);
        for (int i = 0; i < 9; i++) spoke(c, 0, 0, 233, 241, 74 + i * 4.f, A(acc, 0.75f), 1.4f);
        c.restore();
        // links: Drehzahl
        text(c, "DREHZAHL", 48, 229, FB, 18, p.sub, AL_LEFT, 1.9f);
        text(c, "U/min", 346, 306, FB, 21, p.sub, AL_RIGHT);
        for (int i = 0; i < 35; i++) c.drawRoundRect(49 + 8.6f * i, 333, 49 + 8.6f * i + 6.1f, 350, 1, 1, Paint(p.rail));
        for (int i = 0; i < 4; i++) c.drawLine(48, 388 + i * 67 / 3.f, 346, 388 + i * 67 / 3.f, Paint::strokeP(A(p.edge, 0.6f), 1, CAP_BUTT, JOIN_ROUND));
        text(c, "\xE2\x88\x92" "30 s", 48, 483, FI, 18, p.sub, AL_LEFT);
        text(c, "Jetzt", 345, 483, FI, 18, p.sub, AL_RIGHT);
        // rechts: 2.21 Minimap statt Tankring (Rahmen je Bild, minimap.cpp); Tank und Aussentemperatur teilen die Zeile y432–484 RP
        (void)gr;
        c.drawLine(46, 540, 313, 562, Paint::strokeP(p.edge, 1, CAP_BUTT, JOIN_ROUND));
        ico3(c, 951, 574, IC_TANK, 29, acc, 1.9f);
        c.drawLine(1069, 552, 1069, 596, Paint::strokeP(p.edge, 1.5f, CAP_BUTT, JOIN_ROUND));
        ico3(c, 1101, 571, IC_TEMP, 29, acc, 1.9f);
        c.drawLine(40, 620, 1240, 620, Paint::strokeP(p.edge, 1.4f, CAP_BUTT, JOIN_ROUND));
        for (int i = 0; i < 4; i++) {
            float x = 40 + i * 300.f;
            if (i) c.drawLine(x, 646, x, 685, Paint::strokeP(p.edge, 1.5f, CAP_BUTT, JOIN_ROUND));
            ico3(c, x + 75, 666, TILE_ICON[i], 30, acc, 1.9f);
            text(c, TILE_NAME[i], x + 109, 674, FB, 23, p.ink, AL_LEFT);
        }
        text(c, host.version, 1240, 710, FI, 16, p.sub, AL_RIGHT);
    } else if (fam == FAM_MAXIM) {
        uint32_t co = light ? 0xFF54102D : 0xFFFFFFFF;
        Path full; full.addRect(0, 0, 1280, 720);
        fillShader(c, full, vgrad(0, 720, {0xFF590C26, 0xFF260719, 0xFF11081B}));
        // Rennstrecke (statischer Teil von road(), Clip M317 0H1125V548H316Z)
        c.save(); c.clipPath(svg("M317 0H1125V548H316Z"));
        { Path r; r.addRect(0, 0, 1120, 340); fillShader(c, r, light ? vgrad(0, 340, {0xFFFFA2A0, 0xFFFFD5BA, 0xFFFFF7D8}) : vgrad(0, 340, {0xFF360E38, 0xFFA21D47, 0xFFFF9866})); }
        c.drawCircle(826, 276, 89, Paint(light ? 0xFFFFFCE1 : 0xFFFFCC91));
        for (int i = 0; i < 6; i++) c.drawLine(729, 276 + i * 10.f, 922, 276 + i * 10.f, Paint::strokeP(light ? 0xFFFFBF94 : 0xFFF06B67, 1 + 0.83f * i, CAP_BUTT, JOIN_ROUND));
        fillPath(c, svg("M360 310L610 202L660 241L719 253L753 285L820 310L881 261L927 245L952 210L982 215L1071 139L1128 180V348H360Z"), light ? 0xFFE88C85 : 0xFFAC2350);
        fillPath(c, svg("M550 276L599 240L688 272L725 307L794 323L840 307L918 289L970 258L1002 256L1047 212L1120 193V345H550Z"), light ? 0xFFC24D68 : 0xFF6A143B);
        uint32_t near = light ? 0xFF50253D : 0xFF260F29;
        fillPath(c, svg("M583 254L800 329L861 332L1120 214V356H583Z"), near);
        for (int i = 0; i < 10; i++) {
            float dx = 40 + i * i * 4.f, ht = 6 + 0.22f * dx, x = 839 + dx, y = 333 - dx * 0.29f;
            c.drawLine(x, y, x, y - ht, Paint::strokeP(near, 1 + dx / 65, CAP_BUTT, JOIN_ROUND));
            c.drawLine(x, y - ht, x - ht * 0.34f, y - ht, Paint::strokeP(near, ht * 0.115f, CAP_BUTT, JOIN_ROUND));
        }
        c.drawRect(0, 338, 1120, 549, Paint(near));
        fillPath(c, svg("M808 337H854L1214 550H88Z"), light ? 0xFF845770 : 0xFF4B223E);
        fillPath(c, svg("M817 337L400 552H179ZM848 337L1128 483V561H1091Z"), light ? 0xFFC55C70 : 0xFF7D2042);
        fillPath(c, svg("M814 337L302 549H391ZM850 337L1120 502V533Z"), 0xFFFA3054);
        c.restore();
        fillShader(c, svg("M0 0H757L500 543H0Z"), light ? vgrad(0, 543, {0xFFFFF9ED, 0xFFFFECD9, 0xFFFFD2BD}) : vgrad(0, 543, {0xFF12091F, 0xFF420D2C, 0xFF8F0D38}));
        hatch(c, svg("M0 0H711L462 533H0Z"), p.ink, 0.35f);
        fillShader(c, svg("M485 531L740 0H765L508 531Z"), hgrad(485, 765, {0xFF630029, 0xFFDD0F43, 0xFFFF5C60, 0xFFFFAA74}));
        fillPath(c, svg("M520 522L685 179L534 522Z"), light ? 0xFF5A082C : 0xFFFFAD87);
        c.drawRect(0, 0, 1120, 71, Paint(light ? 0xFFFFEEE2 : 0xFF230B1E));
        c.drawLine(0, 71, 1120, 71, Paint::strokeP(0xFFC11940, 2, CAP_BUTT, JOIN_ROUND));
        // Marke
        for (int i = 0; i < 3; i++) { char b[64]; snprintf(b, sizeof b, "M%d 50l11 -27h9l-11 27Z", 35 + i * 14); fillPath(c, svg(b), i == 2 ? co : 0xFFFF3B5D); }
        text(c, "MAXIM", 92, 50, BI, 39, co, AL_LEFT, 4);
        fillPath(c, svg("M44 160H531L523 165H44Z"), p.a);
        text(c, "KM/H", 70, 481, BI, 38, co, AL_LEFT, 4);
        // 2.20: die drei Zierstriche hinter KM/H entfallen – dort steht das Gangfeld (signals3.cpp)
        fillPath(c, svg("M730 91H1104V159H698Z"), 0xFF300B24);
        text(c, "U/min", 866, 138, BB, 24, 0xFFFFBDBB, AL_LEFT);
        for (int j = 0; j < 7; j++) { char b[64]; snprintf(b, sizeof b, "M%d 139l12 -27h16l-12 27Z", 940 + j * 21); fillPath(c, svg(b), 0xFF905066); }
        fillShader(c, svg("M0 505H545L617 471H1124V720H0Z"), vgrad(471, 720, {0xFF590C26, 0xFF260719, 0xFF11081B}));
        strokePath(c, svg("M0 505H545L617 471H1124"), 0xFFF44064, 4);
        for (int i = 0; i < 38; i++) {
            float x = 40 + 27.1f * i, y = 523 - 34 * sat((x - 544) / 75);
            Path f; f.moveTo(x, y); f.lineTo(x + 23, y); f.lineTo(x + 16, y + 14); f.lineTo(x - 7, y + 14); f.close();
            fillPath(c, f, 0xFF744054);
        }
        text(c, "DREHZAHL", 39, 583, BI, 22, 0xFFFFC1C0, AL_LEFT, 1.6f);
        text(c, "30 s", 279, 583, FI, 18, 0xFFE7B4BE, AL_RIGHT);
        for (int i = 0; i < 4; i++) c.drawLine(43, 607 + i * 76 / 3.f, 281, 607 + i * 76 / 3.f, Paint::strokeP(A(p.edge, 0.6f), 1, CAP_BUTT, JOIN_ROUND));
        c.drawLine(319, 570, 292, 690, Paint::strokeP(0xFF7B354C, 2, CAP_BUTT, JOIN_ROUND));
        text(c, "MOMENT", 350, 582, BI, 22, 0xFFFFC1C0, AL_LEFT, 1.8f);
        text(c, "Nm", 422, 664, BB, 26, 0xFFFFC1C0, AL_LEFT);
        text(c, "LEISTUNG", 514, 582, BI, 22, 0xFFFFC1C0, AL_LEFT, 1.8f);
        text(c, "kW", 592, 664, BB, 26, 0xFFFFC1C0, AL_LEFT);
        text(c, "AUSSEN", 689, 582, BI, 22, 0xFFFFC1C0, AL_LEFT, 1.8f);
        text(c, "\xC2\xB0" "C", 765, 665, BB, 27, 0xFFFFC1C0, AL_LEFT);
        ico3(c, 864, 565, IC_TANK, 27, 0xFFFFA6AE, 1.9f);
        text(c, "TANK", 888, 574, BI, 23, 0xFFFFC1C0, AL_LEFT, 1.8f);
        // Dock rechts
        c.drawRect(1110, 0, 1280, 720, Paint(0xFF170915));
        c.drawLine(1110, 0, 1110, 720, Paint::strokeP(0xFFBE1B48, 3, CAP_BUTT, JOIN_ROUND));
        c.save(); c.clipRect(1112, 0, 1280, 26);
        c.drawRect(1112, 0, 1280, 26, Paint(0xFF351024));
        for (int row = 0; row < 2; row++) for (int col = -2; col < 14; col++) if ((row + col) % 2 == 0) {
            float y0 = row * 13.f, x0 = 1112 + col * 13.f - y0 * 0.3057f;
            Path q; q.moveTo(x0, y0); q.lineTo(x0 + 13, y0); q.lineTo(x0 + 13 - 13 * 0.3057f, y0 + 13); q.lineTo(x0 - 13 * 0.3057f, y0 + 13); q.close();
            fillPath(c, q, 0xFFFFFFFF);
        }
        c.restore();
        for (int i = 0; i < 4; i++) {
            float y = 27 + i * 169.f;
            c.save(); c.translate(1114, y);
            fillPath(c, svg("M0 2H166V136L0 166Z"), i % 2 ? 0xFF3E1026 : 0xFF59142E);
            fillPath(c, svg("M0 158L166 128V136L0 166Z"), 0xFF9C2048);
            ico3(c, 82, 58, TILE_ICON[i], 39, i == 3 ? p.tip : 0xFFFFF9ED, 1.8f);
            text(c, TILE_NAME[i], 82, 115, BI, 29, 0xFFFFF5EC, AL_CENTER, 0.5f);
            c.restore();
        }
        text(c, host.version, 1100, 712, FI, 16, 0xFFE7B4BE, AL_RIGHT);
    } else {   // Nitro
        Path full; full.addRect(0, 0, 1280, 720);
        fillShader(c, full, vgrad(0, 720, {p.sky, p.bg, p.bg}));
        for (int i = 0; i < 26; i++) {
            float ang = (float)(i * M_PI / 13), X = std::cos(ang), Y = std::sin(ang);
            Path w; w.moveTo(640 + X * 185, 370 + Y * 160); w.lineTo(640 + X * 1200, 370 + Y * 1100);
            w.lineTo(640 + std::cos(ang + 0.11f) * 1200, 370 + std::sin(ang + 0.11f) * 1100); w.close();
            fillPath(c, w, A(i % 2 ? p.b : p.a, light ? 0.085f : 0.125f));
        }
        // Punktraster (13 px, -16 Grad, r 2,6, Akzent 28 %)
        c.save(); c.clipPath(svg("M0 265L290 720H0ZM1020 0L1280 216V0Z"));
        { float co = std::cos(rad(-16)), si = std::sin(rad(-16));
          for (int gy = -20; gy < 80; gy++) for (int gx = -40; gx < 120; gx++) {
              float lx = gx * 13.f + 4, ly = gy * 13.f + 4, x = lx * co - ly * si, y = lx * si + ly * co;
              if (!((x < 300 && y > 255) || (x > 1010 && y < 226))) continue;
              if (x < -5 || x > 1285 || y < -5 || y > 725) continue;
              c.drawCircle(x, y, 2.6f, Paint(A(p.a, 0.28f)));
          } }
        c.restore();
        fillPath(c, svg("M0 593L365 526L325 561L601 546L0 720ZM1280 420L1040 589L1150 561L950 720H1280Z"), A(p.b, 0.19f));
        c.save(); c.translate(640, 343); c.scale(1, 278.f / 415.f);
        { Shader lg = Shader::radial(0, 0, 415, A(p.a, light ? 0.09f : 0.18f), A(p.a, 0)); Path el; el.addCircle(0, 0, 415); fillShader(c, el, lg); }
        c.restore();
        // Band (Schiene)
        c.drawLine(56, 142, 1224, 142, Paint::strokeP(p.key, 33, CAP_ROUND, JOIN_ROUND));
        c.drawLine(56, 142, 1224, 142, Paint::strokeP(p.rail, 24, CAP_ROUND, JOIN_ROUND));
        // Blitzbrett
        Path board = svg("M409 353L444 289L418 291L494 220L550 251L731 220L852 275L810 303L816 352L803 382L809 448L694 436L652 499L538 451L426 482L468 396Z");
        fillShader(c, board, vgrad(220, 499, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D}));
        strokePath(c, board, p.key, 8);
        Path flare = svg("M416 329L493 296L449 344L492 348L408 389L448 340Z");
        fillShader(c, flare, vgrad(296, 389, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}));
        strokePath(c, flare, p.key, 4);
        star4(c, 818, 262, 25, p.tip, 13); star4(c, 470, 225, 17, 0xFFFFFFFF, 5); star4(c, 794, 451, 16, p.tip, 4);
        // Panels
        Shader bp1 = light ? vgrad(199, 513, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : vgrad(199, 513, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
        // 2.20: Traeger enden bei y485 (Astra 388 x 1,25), darunter Gang- und Bremslasche
        shield(c, 32, 199, 347, 286, bp1, light ? 0xFF889EDC : 0xFF261660, p.key, 24);
        // 2.21: rechter Schild = Minimap (bis y331 RP) mit Zeile Tank/Aussentemperatur (y332–359 RP); 12 RP Eckschnitt, 4 RP Kontur
        {
            const float L = 940, T = 188, R = 1252.5f, B = 456, k2 = 15;
            Path sp; sp.moveTo(L + k2, T); sp.lineTo(R - k2, T); sp.lineTo(R, T + k2); sp.lineTo(R, B - k2); sp.lineTo(R - k2, B); sp.lineTo(L + k2, B); sp.lineTo(L, B - k2); sp.lineTo(L, T + k2); sp.close();
            c.save(); c.translate(0, 7); fillPath(c, sp, p.key); strokePath(c, sp, p.key, 5); c.restore();
            fillShader(c, sp, bp1);
            c.drawPath(sp, Paint::strokeP(p.key, 5, CAP_BUTT, JOIN_MITER));
            c.drawLine(1084, 421, 1078, 446, Paint::strokeP(A(p.sub, 0.8f), 2, CAP_BUTT, JOIN_ROUND));
            ico3(c, 982.5f, 433.75f, IC_TANK, 26, p.a, 1.9f);
            ico3(c, 1112.5f, 432.5f, IC_TEMP, 27, p.a, 1.9f);
        }
        ico3(c, 89, 237, IC_RPM, 28, p.a, 1.9f);
        text(c, "DREHZAHL", 113, 245, BI, 23, p.sub, AL_LEFT, 0.9f);
        text(c, "U/min", 344, 321, BB, 26, p.sub, AL_RIGHT);
        for (int i = 0; i < 4; i++) c.drawLine(65, 357 + i * 55 / 3.f, 325, 357 + i * 55 / 3.f, Paint::strokeP(A(p.edge, 0.6f), 1, CAP_BUTT, JOIN_ROUND));
        text(c, "\xE2\x88\x92" "30 s", 64, 438, FI, 18, p.sub, AL_LEFT);
        text(c, "Jetzt", 326, 438, FI, 18, p.sub, AL_RIGHT);
        text(c, "km/h", 640, 461, BI, 35, light ? p.ink : 0xFFFFFFFF, AL_CENTER, 1);
        c.drawRoundRect(539, 518, 747, 529, 5, 5, Paint(p.rail));
        text(c, "Schub", 539, 555, FI, 16, p.sub, AL_LEFT);
        text(c, "Zug", 747, 555, FI, 16, p.sub, AL_RIGHT);
        // Dock
        Shader vio = vgrad(573, 684, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D});
        for (int i = 0; i < 4; i++) {
            float x = 32 + 305.f * i;
            shield(c, x, 573, 294, 111, vio, 0xFF210959, p.key, 26);
            ico3(c, x + 67, 624, TILE_ICON[i], 34, p.tip, 2.4f);
            textOutline(c, TILE_NAME[i], x + 104, 636, BI, 34, 0xFFFFFFFF, 0xFF1B125F, 2.5f, AL_LEFT, 0.3f);
        }
        text(c, host.version, 1248, 712, FI, 16, p.sub, AL_RIGHT);
    }
}

void Painter::ensureFamLayer(int w, int h, bool headless) {
    (void)w; (void)h;
    int lw = std::max(1, jround(1280 * k)), lh = std::max(1, jround(720 * k));
    uint64_t key = ((uint64_t)fr3.rev << 32) ^ ((uint64_t)F.gen << 20) ^ ((uint64_t)lw << 4) ^ (headless ? 1u : 0u) ^ ((uint64_t)std::hash<std::string>()(host.version) << 8);
    if (famLayer && famKey == key) return;
    if (!famLayer || famLayer->w != lw || famLayer->h != lh) {
        famLayer = g.makeTarget(lw, lh, std::min(4, g.maxSamples));
        if (!famLayer) { famKey = 0; return; }
    }
    Canvas s(g, lw, lh, famLayer.get());
    s.begin(); s.clear(P3.bg); s.scale(k, k); famStatic(s, headless); s.end();
    famKey = key;
}

// ================================================================== Live
void Painter::chart3(Canvas& c, bool demo, float x, float y, float w, float h, float lw) {
    if (demo) {   // Studio chart(): fester Verlauf
        static const float D[31] = {.23f, .25f, .35f, .37f, .45f, .5f, .5f, .48f, .5f, .6f, .65f, .36f, .33f, .32f, .4f, .43f, .45f, .61f, .66f, .72f,
                                    .74f, .53f, .52f, .52f, .57f, .6f, .69f, .78f, .8f, .82f, .84f};
        Path ln, ar; ar.moveTo(x, y + h);
        for (int i = 0; i <= 30; i++) {
            float v = i < 25 ? D[i] * 0.68f + 0.06f : D[i] * 0.8f, px = x + i * w / 30, py = y + h * (1 - v);
            if (i == 0) ln.moveTo(px, py); else ln.lineTo(px, py);
            ar.lineTo(px, py);
        }
        ar.lineTo(x + w, y + h); ar.close();
        Shader hf = vgrad(y, y + h, {A(P3.a, 0x60 / 255.f), A(P3.a, 0x02 / 255.f)});
        fillShader(c, ar, hf);
        c.drawPath(ln, Paint::strokeP(P3.a, lw, CAP_ROUND, JOIN_ROUND));
        float ey = y + h * (1 - D[30] * 0.8f);
        c.drawCircle(x + w, ey, 6, Paint(P3.a)); c.drawCircle(x + w, ey, 6, Paint::strokeP(P3.panel, 2, CAP_BUTT));
        return;
    }
    int n = histCopy();
    if (n == 0) return;
    int64_t step = std::max<int64_t>(40, jroundl(30000.0 / w));
    int64_t q = nowE - nowE % step;
    float gapMax = gapMaxCached;
    auto HX = [&](int64_t age) { return x + w - w * age / 30000.f; };
    auto HY = [&](float rpm) { return y + h * (1 - sat(rpm / 6000.f)); };
    if (q != hcNow || n != hcN || hT[0] != hcFirst || hT[n - 1] != hcLast || gapMax != hcGap || hcRect != x + y * 7 + w * 13) {
        hcNow = q; hcN = n; hcFirst = hT[0]; hcLast = hT[n - 1]; hcGap = gapMax; hcRect = x + y * 7 + w * 13;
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
                    float px = HX(q - hT[r]), py = HY(hV[r]);
                    if (r == i) { hist.moveTo(px, py); area.moveTo(px, y + h); area.lineTo(px, py); }
                    else { hist.lineTo(px, py); area.lineTo(px, py); }
                }
                area.lineTo(HX(q - hT[j]), y + h); area.close();
                hcDot[2 * kk] = NAN;
            } else { hcDot[2 * kk] = HX(q - hT[i]); hcDot[2 * kk + 1] = HY(hV[i]); }
            i = j + 1;
        }
    }
    Shader hf = vgrad(y, y + h, {A(P3.a, 0x60 / 255.f), A(P3.a, 0x02 / 255.f)});
    c.save();
    c.clipRect(x, y - 12, x + w + 1, y + h + 1);
    Paint fp(0xFF000000); fp.shader = &hf;
    Paint sp = Paint::strokeP(P3.a, lw, CAP_ROUND, JOIN_ROUND);
    for (int kk = 0; kk < hcSeg; kk++) {
        if (std::isnan(hcDot[2 * kk])) { c.drawPath(hcArea[kk], fp); c.drawPath(hcLine[kk], sp); }
        else c.drawCircle(hcDot[2 * kk], hcDot[2 * kk + 1], lw / 2, Paint(P3.a));
    }
    c.restore();
    if (nowE - hT[n - 1] <= SHOW_1HZ) {
        float px = HX(q - hT[n - 1]), py = HY(hV[n - 1]);
        c.drawCircle(px, py, 6, Paint(P3.a)); c.drawCircle(px, py, 6, Paint::strokeP(P3.panel, 2, CAP_BUTT));
    }
    famNext = std::min(famNext, step - nowE % step + 1);
}

void Painter::sign3(Canvas& c, float cx, float cy, const H3& d) {
    const LimitFrame& fr = d.ls.frame;
    int L = d.signLimit, overBy = d.over ? fr.excess : 0;
    uint32_t ok = fr.kept(L) ? OK_RING[t.night ? 0 : 1] : 0;
    bool held = !d.over && d.ls.signHeld;
    if (overBy > 0) c.drawCircle(cx, cy, d.strong ? 54.f : 51.f, Paint::strokeP(d.strong ? d.warn : P3.ink, d.strong ? 7.f : 3.f, CAP_BUTT));
    else if (ok) c.drawCircle(cx, cy, 51, Paint::strokeP(ok, 3, CAP_BUTT));
    c.drawCircle(cx, cy, 44, Paint(SIGN_RING));
    c.drawCircle(cx, cy, 36, Paint(SIGN_IN));
    bool three = L >= 100;
    text(c, std::to_string(L), cx, cy + (three ? 11.f : 14.f), F.face[F_INTER_B], three ? 32.f : 39.f, SIGN_NUM, AL_CENTER);
    const Face& lf = fam == FAM_APEX ? F.face[F_INTER_B] : F.face[F_BARLOW_BI];
    if (overBy > 0) text(c, "+" + std::to_string(overBy), cx, cy + 78, lf, 22, d.strong ? d.warn : P3.ink, AL_CENTER);
    else text(c, held ? "OSM \xC2\xB7" : "OSM", cx, cy + 73, F.face[F_INTER], 18, P3.sub, AL_CENTER);
    if (d.ls.zone) text(c, "Zone", cx, cy + 95, F.face[F_INTER], 18, P3.sub, AL_CENTER);
}

/** Kopfzeile je Familie: Uhr, Marke/Meldungsfeld, Spannung, WLAN, VPN, GNSS (Tippen oeffnet die Einstellungen). */
bool Painter::header3(Canvas& c, const H3& d) {
    const FamPal& p = P3; bool light = !t.night;
    int64_t min = wallMs() / 60000;
    if (min != clockMin) { clockText = clockNow3(); clockMin = min; }
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    uint32_t co = fam == FAM_MAXIM ? (light ? 0xFF54102D : 0xFFFFFFFF) : p.ink;
    const std::string clk = d.demo ? std::string("17:44") : clockText;
    float v = d.demo ? 14.2f : cd.displayVolt(nowE);
    uint32_t vc = v > 0 && (v < 11.8f || v > 15.0f) ? p.caution : co;
    std::string vs = "\xE2\x80\x94 V";
    if (v > 0) { int key = jround(v * 10); if (key != voltKey) { voltKey = key; voltStr = fmtGerman1(key / 10.f) + " V"; } vs = voltStr; }
    bool gnssOk = d.demo || cd.fixFresh(5000, nowE), wifiOn = d.demo || host.wifi || host.paused, vpnOn = d.demo || host.vpn;
    uint32_t off = A(co, 0.38f);
    std::string course = d.course ? std::string(courseDir(d.bearing)) + "   " + std::to_string(d.bearing) + "\xC2\xB0" : "";
    if (fam == FAM_APEX) {
        text(c, clk, 45, 52, FB, 28, co, AL_LEFT);
        float bx = 994, by = 51;
        ico3(c, bx, by - 8, IC_BATTERY, 26, vc, 1.9f); text(c, vs, bx + 24, by, FB, 21, v > 0 ? vc : p.sub, AL_LEFT);
        ico3(c, bx + 121, by - 8, IC_WIFI, 28, wifiOn ? co : off, 1.9f);
        ico3(c, bx + 171, by - 8, IC_LOCK, 23, vpnOn ? co : off, 1.9f);
        ico3(c, bx + 220, by - 8, IC_PIN, 23, gnssOk ? co : off, 1.9f);
        hit(880, 0, 1280, 80, [this] { mode = mode == SETTINGS ? HOME : SETTINGS; });
    } else if (fam == FAM_MAXIM) {
        float bx = 851, by = 46;
        ico3(c, bx, by - 8, IC_BATTERY, 26, vc, 1.9f); text(c, vs, bx + 24, by, FB, 21, v > 0 ? vc : p.sub, AL_LEFT);
        ico3(c, bx + 121, by - 8, IC_WIFI, 28, wifiOn ? co : off, 1.9f);
        ico3(c, bx + 171, by - 8, IC_LOCK, 23, vpnOn ? co : off, 1.9f);
        ico3(c, bx + 220, by - 8, IC_PIN, 23, gnssOk ? co : off, 1.9f);
        hit(760, 0, 1108, 72, [this] { mode = mode == SETTINGS ? HOME : SETTINGS; });
    } else {
        text(c, clk, 40, 52, FB, 30, co, AL_LEFT);
        if (!course.empty()) text(c, course, 724, 49, FI, 22, p.sub, AL_LEFT);
        ico3(c, 924, 40, IC_BATTERY, 30, vc, 1.9f); text(c, vs, 950, 49, FB, 23, v > 0 ? vc : p.sub, AL_LEFT);
        ico3(c, 1062, 40, IC_WIFI, 30, wifiOn ? co : off, 1.9f);
        ico3(c, 1116, 40, IC_LOCK, 25, vpnOn ? co : off, 1.9f);
        ico3(c, 1167, 40, IC_PIN, 25, gnssOk ? co : off, 1.9f);
        c.drawCircle(1222, 40, 13, Paint::strokeP(co, 2, CAP_BUTT));
        { Path hp; hp.arcTo(1209, 27, 1235, 53, -90, 180, true); hp.close(); c.drawPath(hp, Paint(co)); }
        hit(880, 0, 1280, 80, [this] { mode = mode == SETTINGS ? HOME : SETTINGS; });
    }
    if (d.demo) { vw3(c, 640, fam == FAM_APEX ? 39.f : fam == FAM_MAXIM ? 36.f : 41.f, fam == FAM_MAXIM ? co : p.ink, 1); return false; }
    return slot(c, true);
}

std::string Painter::clockNow3() {
    time_t s = (time_t)(wallMs() / 1000); struct tm tmv; localtime_r(&s, &tmv);
    char b[8]; snprintf(b, sizeof b, "%02d:%02d", tmv.tm_hour, tmv.tm_min); return b;
}

void tileRect3(int fam, int i, float& l, float& tp, float& r, float& b) {
    if (fam == FAM_APEX) { l = 40 + 300.f * i; tp = 622; r = l + 300; b = 712; }
    else if (fam == FAM_MAXIM) { l = 1112; tp = 27 + 169.f * i; r = 1280; b = tp + 166; }
    else { l = 32 + 305.f * i; tp = 573; r = l + 294; b = 691; }
}

bool Painter::tiles3(Canvas& c) {
    bool anim = false;
    if (demoRender) return false;
    for (int i = 0; i < 4; i++) {
        float l, tp, r, b;
        tileRect3(fam, i, l, tp, r, b);
        float a = 0;
        if (pressed >= 0 && pressed == (int)hits.size()) a = 1;
        else if (fadeTile == i) {
            float u = std::min(1.f, (nowU - fadeStart) / 120.f);
            a = 1 - u;
            if (u >= 1.f) fadeTile = -1; else anim = true;
        }
        if (a > 0) {
            uint32_t ov = A(fam == FAM_NITRO ? 0xFFFFFFFF : P3.press, (fam == FAM_NITRO ? 0.22f : 0.55f) * a);
            if (fam == FAM_APEX) c.drawRoundRect(l + 6, tp + 4, r - 6, b - 4, 14, 14, Paint(ov));
            else if (fam == FAM_MAXIM) { c.save(); c.translate(1114, tp); fillPath(c, svg("M0 2H166V136L0 166Z"), ov); c.restore(); }
            else { static Path sh = svg("M26 0H284L294 13L268 101L255 111H12L0 97Z"); c.save(); c.translate(l, tp); fillPath(c, sh, ov); c.restore(); }
        }
        hit(l, tp, r, b, [this, i] { openTile(i); });
    }
    return anim;
}

bool Painter::famHome(Canvas& c, bool animate, bool headless) {
    return astraHome(c,animate,headless);
#if 0 // 2.20 HOME retired; helpers remain for non-HOME pages.
    const FamPal& p = P3; bool light = !t.night;
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    famNext = INT64_MAX;
    bool layered = false;
    const bool demo = demoRender;
    if (!demo && animate && famLayer && famKey != 0) { c.drawTexture(famLayer.get(), 0, 0, 1280, 720, 1, false); layered = true; }
    else famStatic(c, headless);
    (void)layered;
    if (!demo) wxAnim = weatherBack(c, animate);
    // ---- Kenngroessen (ein Zustand je Bild)
    H3 d;
    float sp = -1, bandSp = 0, acc = NAN;
    bool anim = false;
    if (demo) {
        // Miniatur der Designseite: fester simulierter Stand (keine Live-CAN-Daten)
        d.demo = true; d.spValid = true; d.sp = sp = 98; d.v = 98; d.bandSp = bandSp = 98; d.rpmValid = true; d.rpm = 3090; d.rpmShown = 3090;
        d.tOk = true; d.temp = 6.5f; d.fuel = 41; d.capOk = true; d.frac = 41.f / 55.f; d.course = true; d.bearing = 108;
        d.warn = OVER_COLORS[0][t.night ? 0 : 1];
    } else {
    d.ls = limitState();
    const LimitFrame& fr = d.ls.frame;
    d.over = fr.warning;
    d.signLimit = d.over ? fr.limit : d.ls.sign;
    d.showSign = signVisible(d.over, prefs.limitSign == 1, d.signLimit) && !(cd.kombiOff && !d.over);
    d.strong = d.over && prefs.overStyle == 1;
    d.warn = OVER_COLORS[clampv(prefs.overColor, 0, 2)][t.night ? 0 : 1];
    if (d.ls.until > nowE) famNext = std::min(famNext, d.ls.until - nowE + 5);
    d.rpmValid = cd.g2show(nowE) && cd.rpm >= 0;
    float lv = animate ? live().rpm.at(nowE) : cd.rpm;
    if (std::isnan(lv)) lv = cd.rpm;
    d.rpm = rpmVis = d.rpmValid ? lv : -1;
    if (d.rpmValid && animate) paceLive(live().rpm, fam == FAM_APEX ? 298.f / 7000.f : 0, 1.f / RPM_STEP);
    rpmHyst = d.rpmValid ? hyst(rpmHyst, rpmVis, 10.f, 6.f) : NONE;
    d.rpmShown = rpmHyst;
    sp = cd.displaySpeed(nowE);
    d.gps = cd.displaySpeedGps(nowE);
    d.spValid = sp >= 0;
    if (d.spValid && !d.gps && animate) {
        float lsp = live().speed.at(nowE);
        if (!std::isnan(lsp)) { sp = lsp; paceLive(live().speed, PX_PER_KMH, 1.f); }
    }
    d.sp = sp;
    spHyst = d.spValid ? hyst(spHyst, sp, 1.f, 0.3f) : NONE;
    d.v = spHyst; d.bandSp = sp;
    if (d.v != NONE && fr.speed != MISSING) {
        if (d.over) { d.v = fr.speed; d.bandSp = (float)fr.speed; }
        else if (fr.limit > 0 && fr.speed <= fr.limit) { if (d.v > fr.limit) d.v = fr.limit; if (d.bandSp > fr.limit) d.bandSp = (float)fr.limit; }
    }
    bandSp = d.spValid ? std::max(0.f, std::min(180.f, d.bandSp)) : 0;
    fxU = d.spValid ? bandSp / 180.f : -1.f;
    bool g2 = cd.g2show(nowE);
    d.tOk = g2 && !std::isnan(cd.outTemp) && cd.outTemp > -60 && cd.outTemp < 80;
    d.temp = d.tOk ? cd.outTemp : 0;
    d.fuel = g2 && cd.fuel >= 0 && cd.fuel < 120 ? cd.fuel : -1;
    d.capOk = prefs.tankCap > 0;
    d.frac = tankStep(d.fuel, prefs.tankCap, animate);
    d.course = cd.fixFresh(2000, nowE) && cd.gpsBearing >= 0 && cd.gpsSpeed >= 10 && cd.gpsBearingAcc >= 0 && cd.gpsBearingAcc <= 20;
    d.bearing = d.course ? jround(cd.gpsBearing) % 360 : 0;
    anim = tankMoving;
    anim |= loadStep(animate);
    acc = previewFlow == 3 ? previewAccel : flowAccel().value(nowE);
    }
    const LimitFrame& fr = d.ls.frame;
    // ---- Fahrfluss (vor den Instrumenten, hinter den Werten)
    if (demo) {
        if (demoEffect) {
            demoMotion.band(bandSp / 180.f, nowU);
            miniMotionCut(demoMotion);
            if (fam == FAM_APEX) demoMotion.drawApex(c, p, t.night);
            else if (fam == FAM_NITRO) demoMotion.drawNitro(c, p, t.night);
        }   // 2.21: Maxim-Fahrbahn liegt vollstaendig unter der Minimap (keine verdeckte Szene zeichnen)
    } else {
        MotionIn mi;
        mi.now = nowU; mi.valid = d.spValid; mi.kmh = d.spValid ? sp : 0; mi.accel = acc;
        // v2.16: Drehzahl und Lastanteil -> Schub (Gas geben sieht man), ohne Quelle NaN = wie bisher
        mi.rpm = d.rpmValid ? d.rpm : NAN;
        mi.load = loadOk ? tqVis / std::max(1.f, maxTq) : NAN;
        if (previewFlow == 1 || previewFlow == 2) { mi.valid = true; mi.kmh = 98; mi.accel = previewFlow == 1 ? 1.9f : -2.2f; mi.load = previewFlow == 1 ? 1.f : 0.f; }
        mi.reverse = cd.mcuReverse == 1; mi.paused = !animate && previewFlow == 0;
        mi.level = fx.caps.level; mi.calm = prefs.flowCalm != 0;
        mi.thermal = previewFlow ? 0 : flowGovernor().thermal;
        mi.precip = prefs.weatherFx && host.wx.valid && (host.wx.rain > 0.1f || host.wx.snow > 0.05f);
        motion.step(mi, fam);
        motion.band(d.spValid ? bandSp / 180.f : -1.f, nowU);
        motion.rpm(d.rpm, d.rpmValid, nowU);
        motion.load(tqVis, loadOk, nowU);
        miniMotionCut(motion);
        if (fam == FAM_APEX) motion.drawApex(c, p, t.night);
        else if (fam == FAM_NITRO) motion.drawNitro(c, p, t.night);
        if (fam != FAM_MAXIM && (motion.running() || motion.boosting()) && (animate || previewFlow)) famNext = std::min(famNext, motion.frameMs());
    }
    bool trails = !demo && fx.caps.any() && !prefs.flowCalm && motion.lines > 0;
    if (!headless) anim |= header3(c, d);
    std::string vs = d.v == NONE ? "\xE2\x80\x94" : std::to_string(d.v);
    uint32_t numCol = d.v == NONE ? p.sub : d.strong ? d.warn : (fam == FAM_MAXIM ? (light ? 0xFF54102D : 0xFFFFFFFF) : p.ink);
    std::string rpmS = d.rpmValid && d.rpmShown != NONE ? fmtGroup(d.rpmShown) : "\xE2\x80\x94";
    bool lOk = demo || loadOk;
    std::string nmS = demo ? "86" : loadOk ? minusSign(std::to_string(nmHyst)) : "\xE2\x80\x94";
    std::string kwS = demo ? "28" : loadOk ? minusSign(std::to_string(kwHyst)) : "\xE2\x80\x94";
    std::string tS = d.tOk ? minusSign(fmtGerman1(jround(d.temp * 10) / 10.f)) : "\xE2\x80\x94";
    std::string fS = d.fuel >= 0 ? std::to_string(jround(d.fuel)) + " L" : "\xE2\x80\x94 L";
    int level = prefs.flowCalm ? 0 : prefs.flow;
    float tq = demo ? 86.f : tqVis;
    if (fam == FAM_APEX) {
        uint32_t acc2 = light ? 0xFF23813F : p.a;
        float angle = 145 + 250 * bandSp / 180.f;
        c.save(); c.translate(640, 344);
        if (d.spValid) {
            // Nachlauf: der Bogen zieht 340 ms hinterher (aufhellend), nur mit Flow
            float old = motion.bandOld(nowU);
            if (trails && old >= 0) {
                float a0 = 145 + 250 * old;
                for (int i = 0; i < 9; i++) {
                    float j = i / 9.f, kk = (i + 1) / 9.f;
                    float s0 = a0 + (angle - a0) * j, s1 = a0 + (angle - a0) * kk;
                    if (std::fabs(s1 - s0) > 0.05f) arcStroke(c, 0, 0, 245, std::min(s0, s1), std::max(s0, s1), A(p.trail, 0.1f + 0.58f * j), 12);
                }
            }
            arcStroke(c, 0, 0, 245, 145, angle, A(light ? 0xFF5FD82D : 0xFF58FB35, 0.22f), 13);
            arcStroke(c, 0, 0, 245, 145, angle, light ? 0xFF3A9810 : p.a, 6);
            for (int i = 0; i <= 90; i++) {
                if (i % 10 == 0 || i > bandSp / 2) continue;
                bool mid = i % 5 == 0;
                spoke(c, 0, 0, mid ? 214.f : 224.f, 235, 145 + 250 * i / 90.f, A(acc2, 0.86f), mid ? 2.2f : 1.35f);
            }
        }
        if (d.over && fr.limit <= 180) {
            float la = 145 + 250 * fr.limit / 180.f;
            if (d.strong && fr.speed != MISSING) arcStroke(c, 0, 0, 245, la, 145 + 250 * std::min(180, fr.speed) / 180.f, d.warn, 6);
            spoke(c, 0, 0, 230, 260, la, p.ink, 3);
        }
        if (d.spValid) {
            c.save(); c.rotate(angle);
            Path nd; nd.moveTo(200, 0); nd.lineTo(260, -6); nd.lineTo(258, 6); nd.close();
            c.drawPath(nd, Paint(light ? 0xFF0B5A2D : 0xFFBAFF4C));
            strokePath(c, nd, light ? 0xFF122023 : 0xFF080C10, 1);
            c.drawRect(204, -1, 254, 1, Paint(0xFFFFFFFF));
            c.restore();
        }
        textSX(c, vs, 0, 54, FB, 158, numCol, AL_CENTER, -8, d.v != NONE && d.v >= 100 ? 0.81f : 0.96f);
        if (d.gps) text(c, "GPS", 0, -50, FB, 16, p.sub, AL_CENTER, 2);
        if (d.course && !d.showSign) text(c, std::string(courseDir(d.bearing)) + "   " + std::to_string(d.bearing) + "\xC2\xB0", 0, 128, FB, 22, p.ink, AL_CENTER, 1);
        c.restore();
        // Drehzahl
        textSX(c, rpmS, 44, 309, FB, 83, d.rpmValid ? p.ink : p.sub, AL_LEFT, -3, 0.94f);
        if (d.rpmValid) for (int i = 0; i < 35 && i < d.rpm / 200; i++) c.drawRoundRect(49 + 8.6f * i, 333, 49 + 8.6f * i + 6.1f, 350, 1, 1, Paint(acc2));
        chart3(c, demo, 48, 388, 298, 67, 3.5f);
        // 2.21: Tank und Aussentemperatur in einer Zeile unter der Minimap (Tankring entfaellt)
        text(c, fS, 977.5f, 587, FB, 31, d.fuel >= 0 ? p.ink : p.sub, AL_LEFT);
        text(c, nmS + " Nm", 48, 585, FB, 29, lOk ? p.ink : p.sub, AL_LEFT);
        text(c, kwS + " kW", 346, 585, FB, 29, lOk ? p.ink : p.sub, AL_RIGHT);
        text(c, tS + " \xC2\xB0" "C", 1233.75f, 587, FB, 31, d.tOk ? p.ink : p.sub, AL_RIGHT);
        if (d.showSign) sign3(c, 640, 515, d);
    } else if (fam == FAM_MAXIM) {
        uint32_t co = light ? 0xFF54102D : 0xFFFFFFFF;
        text(c, d.demo ? std::string("17:44") : clockText.empty() ? clockNow3() : clockText, 44, 134, FB, 28, co, AL_LEFT);
        if (d.course) text(c, std::string(courseDir(d.bearing)) + "   " + std::to_string(d.bearing) + "\xC2\xB0", 174, 132, FB, 22, p.sub, AL_LEFT);
        textSX(c, vs, 262, 418, BI, 342, numCol, AL_CENTER, -6, d.v != NONE && d.v >= 100 ? 1.04f : 1.32f);
        if (d.gps) text(c, "GPS", 70, 446, FB, 16, p.sub, AL_LEFT, 2);
        // Drehzahlfeld
        text(c, rpmS, 744, 140, BI, 47, 0xFFFFFFFF, AL_LEFT, -1);
        if (d.rpmValid) for (int j = 0; j < 7 && j < d.rpm / 1000; j++) {
            Path q; float x = 940 + j * 21.f; q.moveTo(x, 139); q.lineTo(x + 12, 112); q.lineTo(x + 28, 112); q.lineTo(x + 16, 139); q.close();
            fillPath(c, q, p.tip);
        }
        // Tempofelder (Nachlauf: verlassene Felder glimmen nach)
        int nOn = d.spValid ? jround(bandSp * 38 / 180.f) : 0;
        float old = motion.bandOld(nowU);
        int nOld = old >= 0 ? jround(old * 38) : nOn;
        int limF = d.over && fr.limit <= 180 ? jround(fr.limit * 38 / 180.f) : 99;
        for (int i = 0; i < 38; i++) {
            float x = 40 + 27.1f * i, y = 523 - 34 * sat((x - 544) / 75);
            uint32_t col = 0;
            if (i < nOn) col = i == nOn - 1 ? p.tip : (d.strong && i >= limF ? d.warn : 0xFFFF4362);
            else if (trails && i < nOld) col = A(p.trail, 0.25f + 0.5f * (i - nOn + 1) / std::max(1, nOld - nOn));
            if (!col) continue;
            Path f; f.moveTo(x, y); f.lineTo(x + 23, y); f.lineTo(x + 16, y + 14); f.lineTo(x - 7, y + 14); f.close();
            fillPath(c, f, col);
            if (d.over && i == limF) c.drawLine(x - 3, y - 6, x - 8, y + 18, Paint::strokeP(co, 3, CAP_BUTT, JOIN_ROUND));
        }
        chart3(c, demo, 43, 607, 238, 76, 3.5f);
        textSX(c, nmS, 333, 665, BI, 67, lOk ? 0xFFFFFFFF : 0xFFE7B4BE, AL_LEFT, -1, 1);
        textSX(c, kwS, 505, 665, BI, 67, lOk ? 0xFFFFFFFF : 0xFFE7B4BE, AL_LEFT, -1, 1);
        textSX(c, tS, 675, 665, BI, 62, d.tOk ? 0xFFFFFFFF : 0xFFE7B4BE, AL_LEFT, -1, 1);
        text(c, fS, 1071, 577, BI, 44, d.fuel >= 0 ? 0xFFFFFFFF : 0xFFE7B4BE, AL_RIGHT);
        fluidDraw(c, d, animate, level);
        for (int i = 0; i < 3; i++) {
            float x = 828 + 239 - 6.75f * (i + 1), y = 594 + 23.5f * (i + 1);
            c.drawLine(x, y, x - (i == 1 ? 20 : 11), y, Paint::strokeP(0xFFFFF9D1, 2, CAP_BUTT, JOIN_ROUND));
        }
        if (d.showSign) sign3(c, 519, 267, d);
    } else {   // Nitro
        auto X = [](float v) { return 56 + v * 1168 / 180.f; };
        float xz = X(bandSp);
        if (d.spValid) {
            c.save(); c.clipRect(0, 0, xz, 220);
            Path rr; rr.addRoundRect(56, 130, 1224, 154, 12, 12);
            fillShader(c, rr, hgrad(56, 1224, {p.b, p.a, light ? p.a : p.tip}));
            c.restore();
            if (d.strong && fr.limit <= 180 && fr.speed != MISSING) {
                c.save(); c.clipRect(X((float)fr.limit), 0, X((float)std::min(180, fr.speed)), 220);
                Path rr2; rr2.addRoundRect(56, 130, 1224, 154, 12, 12); fillPath(c, rr2, d.warn);
                c.restore();
            }
        }
        for (int i = 0; i < 37; i++) {
            float v = i * 5.f, x = X(v); bool maj = i % 4 == 0, on = d.spValid && v <= bandSp;
            c.drawLine(x, 125, x, maj ? 113.f : 120.f, Paint::strokeP(on ? p.a : p.sub, maj ? 2.6f : 1.5f, CAP_BUTT, JOIN_ROUND));
            if (maj) text(c, std::to_string((int)v), x, 106, BI, 27, on ? p.ink : p.sub, AL_CENTER);
            if (i > 0 && i < 36) c.drawLine(x + 4, 130, x - 5, 154, Paint::strokeP(p.key, 3, CAP_BUTT, JOIN_ROUND));
        }
        if (d.over && fr.limit <= 180) c.drawLine(X((float)fr.limit), 114, X((float)fr.limit), 166, Paint::strokeP(p.ink, 3, CAP_BUTT, JOIN_ROUND));
        if (d.spValid) {
            float old = motion.bandOld(nowU);
            if (trails && old >= 0) {
                float xx = X(old * 180);
                if (std::fabs(xz - xx) >= 1)
                    for (int i = 0; i < 9; i++) {
                        float j = i / 9.f, kk = (i + 1) / 9.f;
                        c.drawLine(xx + (xz - xx) * j, 142, xx + (xz - xx) * kk, 142,
                                   Paint::strokeP(A(xz > xx ? (light ? p.key : 0xFFFFFFFF) : p.a, 0.1f + 0.58f * j), 24 * 0.86f, CAP_BUTT, JOIN_ROUND));
                    }
            }
            Shader gl = Shader::radial(xz, 142, 36, A(p.tip, 0.32f), A(p.tip, 0));
            Path gp; gp.addCircle(xz, 142, 36); fillShader(c, gp, gl);
            c.save(); c.translate(xz, 142);
            Path mk = svg("M-7 -16L0 -10L7 -16V11L0 17L-7 11Z");
            fillPath(c, mk, p.tip); strokePath(c, mk, p.key, 3);
            c.restore();
        }
        // Tempo: Schatten + Kontur + Fuellung (Studio: 16er Kontur +10 px, 13er Kontur)
        {
            const float sx = 1.23f;
            float tw = measure(c, vs, BI, 235, -4) * sx;
            float scale = tw > 380 ? 380 / tw : 1.f;
            c.save(); c.translate(640, 411); c.scale(sx * scale, scale);
            textOutline(c, vs, 0, 10, BI, 235, p.key, p.key, 8, AL_CENTER, -5);
            textOutline(c, vs, 0, 0, BI, 235, numCol == p.ink ? 0xFFFFFFFF : numCol, p.key, 6.5f, AL_CENTER, -4);
            c.restore();
            if (d.gps) text(c, "GPS", 640, 490, FB, 16, p.sub, AL_CENTER, 2);
        }
        text(c, rpmS, 72, 322, BI, 98, d.rpmValid ? p.ink : p.sub, AL_LEFT, -2);
        chart3(c, demo, 65, 357, 260, 55, 5);
        // 2.21: Zeile unter der Minimap (Werte ab x802 / x906 RP, 23 RP Barlow BI); Tankfluessigkeit entfaellt
        text(c, fS, 1002.5f, 444, BI, 28.75f, d.fuel >= 0 ? p.ink : p.sub, AL_LEFT);
        text(c, tS + " \xC2\xB0" "C", 1132.5f, 444, BI, 28.75f, d.tOk ? p.ink : p.sub, AL_LEFT);
        // Last
        text(c, nmS + " Nm", 517, 537, BI, 37, lOk ? p.ink : p.sub, AL_RIGHT);
        text(c, kwS + " kW", 767, 537, BI, 37, lOk ? p.ink : p.sub, AL_LEFT);
        if (lOk || std::fabs(tq) > 0.5f) {
            auto LX = [this](float nm) { return nm >= 0 ? 585 + 162 * std::min(1.f, nm / std::max(1.f, maxTq)) : 585 - 46 * std::min(1.f, -nm / 80.f); };
            float e = LX(tq);
            if (std::fabs(e - 585) > 1) {
                Path rr; rr.addRoundRect(std::min(585.f, e), 518, std::max(585.f, e), 529, 3, 3);
                fillShader(c, rr, hgrad(539, 747, {p.b, p.a, light ? p.a : p.tip}));
            }
            float ob = motion.loadOld(nowU, 220);
            if (trails && std::isfinite(ob)) { float b0 = LX(ob); if (std::fabs(b0 - e) > 1) c.drawLine(b0, 524, e, 524, Paint::strokeP(A(p.a, 0.35f), 8, CAP_BUTT, JOIN_ROUND)); }
            c.drawLine(585, 513, 585, 534, Paint::strokeP(p.sub, 2, CAP_BUTT, JOIN_ROUND));
            c.drawLine(e, 513, e, 534, Paint::strokeP(p.ink, 4, CAP_BUTT, JOIN_ROUND));
        } else c.drawLine(585, 513, 585, 534, Paint::strokeP(p.sub, 2, CAP_BUTT, JOIN_ROUND));
        if (d.showSign) sign3(c, 884, 372, d);
    }
    (void)FI;
    if (!demo && fluid.moving() && (animate || previewFlow)) famNext = std::min<int64_t>(famNext, 33);
    if (trails && motion.bandOld(nowU) >= 0 && std::fabs(motion.bandOld(nowU) - fxU) > 0.002f && animate) famNext = std::min<int64_t>(famNext, 33);
    miniHome(c, animate, demo);          // 2.21 Minimap (Ruhebild als Textur, Fahrzeug je Bild)
    dvSign = d.showSign;
    driveFields(c, animate, demo);       // 2.20 Gang und Bremse: ueber den Instrumenten, vor den Kacheln
    anim |= tiles3(c);
    return anim;
}

#endif
}

void Painter::fluidDraw(Canvas& c, const H3& d, bool animate, int level) {
    if (d.demo) {
        FluidMask& m = demoMask[fam];
        if (m.fam != fam) m.build(fam);
        FluidState s; s.qR = 0.10f; s.qF = 0.06f;
        FluidView v;
        v.draw(c, m, s, d.frac, true, fam, t.night, P3, 2);
        return;
    }
    fluidStep(animate, level);
    fview.draw(c, fmask, fluid, d.frac, d.capOk, fam, t.night, P3, level);
}

void Painter::fluidStep(bool animate, int level) {
    if (fmask.fam != fam) { fmask.build(fam); fview = FluidView(); }
    FluidIn in;
    in.now = nowE;
    in.sensor = tiltInput().snap();
    float acc = previewFlow == 3 ? previewAccel : flowAccel().value(nowE);
    in.longOk = std::isfinite(acc) && cd.g2show(nowE);
    in.aLong = in.longOk ? acc : 0;
    in.latOk = cd.fixFresh(1000, nowE) && nowE - cd.latAt <= 1000 && cd.gpsSpeed >= 15 && std::isfinite(cd.latAcc);
    in.aLat = in.latOk ? cd.latAcc : 0;
    in.level = level;
    in.animate = animate || previewFlow != 0;
    if (fluidAt != nowE) { fluid.step(in); fluidAt = nowE; }
}

}  // namespace k706
