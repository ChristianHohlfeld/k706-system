#include "family.h"
#include <algorithm>
#include <cmath>
#include "k706.h"
#include "style.h"

namespace k706 {

bool FamPal::operator==(const FamPal& o) const {
    return bg == o.bg && panel == o.panel && press == o.press && edge == o.edge && ink == o.ink && sub == o.sub && a == o.a && b == o.b &&
           tip == o.tip && rail == o.rail && key == o.key && sky == o.sky && caution == o.caution && danger == o.danger && trail == o.trail;
}

// Reihenfolge: bg panel press edge ink sub a b tip rail key sky caution danger trail
const FamPal FAM_BASE[FAM_COUNT][2] = {
    {{0xFF060A0E, 0xFF0C1419, 0xFF15232B, 0xFF34414D, 0xFFF6FAFC, 0xFFA7B4BF, 0xFF83FF32, 0xFF09CF84, 0xFFBAFF59, 0xFF28353D, 0xFF071018,
      0xFF192228, 0xFFF6B955, 0xFFFF7479, 0xFFBEFF83},
     {0xFFE6E9E9, 0xFFFFFFFF, 0xFFCDD4D8, 0xFFA6B0B5, 0xFF10171A, 0xFF42515D, 0xFF136736, 0xFF09944B, 0xFFA6FF27, 0xFFB8C2C5, 0xFF071018,
      0xFFFFFFFF, 0xFF8A4600, 0xFFBD153A, 0xFF176533}},
    {{0xFF160816, 0xFF280D23, 0xFF4D1821, 0xFF88415A, 0xFFFFFFF9, 0xFFEBCEDC, 0xFFFF5973, 0xFFC20A45, 0xFFFFE05D, 0xFF65304D, 0xFF200918,
      0xFF4D1821, 0xFFFFB65C, 0xFFFF777D, 0xFFFFAC96},
     {0xFFFFF5E9, 0xFFFFFDF7, 0xFFF4DCCE, 0xFFBA8D8B, 0xFF430E26, 0xFF723047, 0xFFAF0033, 0xFFD72C4B, 0xFFFFD84E, 0xFFD8ABA8, 0xFF1D0920,
      0xFFFFE6DD, 0xFF864011, 0xFFA80B25, 0xFF93213C}},
    {{0xFF14154A, 0xFF2A2875, 0xFF4937B8, 0xFF7872DE, 0xFFFFFEFF, 0xFFD8DEFF, 0xFF52F6FF, 0xFFB06BFF, 0xFFFFDA32, 0xFF474091, 0xFF0A0C35,
      0xFF4822A8, 0xFFFFCE69, 0xFFFF7C91, 0xFFFFD941},
     {0xFFE7F5FF, 0xFFFFFFFF, 0xFFCDEBFF, 0xFF78A0E0, 0xFF101545, 0xFF35497B, 0xFF0044B8, 0xFF7134E8, 0xFFFFDB39, 0xFFAECDF5, 0xFF0A0C35,
      0xFFBCDFFF, 0xFF8A4300, 0xFFB60936, 0xFF5329BB}}};

const char* const FAM_NAME[FAM_COUNT] = {"Violett-Neon", "Vektor", "Flutlicht"};
const char* const FAM_ID[FAM_COUNT] = {"apex", "maxim", "nitro"};
const char* const FAM_SIGNATURE[FAM_COUNT] = {"Violett und Neon", "Grüne Linien", "Klar im Flutlicht"};

int famParse(const std::string& s) {
    if(s=="violett")return 0;
    if(s=="vektor"||s=="peilstation")return 1;
    if(s=="flutlicht")return 2;
    for (int i = 0; i < FAM_COUNT; i++) if (s == FAM_ID[i]) return i;
    return -1;
}

static float lin(float c) { return c <= 0.04045f ? c / 12.92f : (float)std::pow((c + 0.055f) / 1.055f, 2.4f); }
static float gam(float c) { c = std::max(0.f, std::min(1.f, c)); return c <= 0.0031308f ? c * 12.92f : 1.055f * (float)std::pow(c, 1 / 2.4f) - 0.055f; }

float famLuma(uint32_t c) {
    float r = lin(((c >> 16) & 255) / 255.f), g = lin(((c >> 8) & 255) / 255.f), b = lin((c & 255) / 255.f);
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}
float famContrast(uint32_t a, uint32_t b) {
    float la = famLuma(a), lb = famLuma(b);
    return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
}

/** Mischung in linearem sRGB: u = 0 -> c, u = 1 -> Ziel. */
static uint32_t mixLin(uint32_t c, uint32_t to, float u) {
    float o[3];
    for (int i = 0; i < 3; i++) {
        int sh = 16 - 8 * i;
        float a = lin(((c >> sh) & 255) / 255.f), b = lin(((to >> sh) & 255) / 255.f);
        o[i] = gam(a + (b - a) * u);
    }
    return 0xFF000000u | (uint32_t)jround(o[0] * 255) << 16 | (uint32_t)jround(o[1] * 255) << 8 | (uint32_t)jround(o[2] * 255);
}

/** Akzent so weit aufhellen/abdunkeln, bis er auf der Flaeche min erreicht; sonst fallback. */
static uint32_t ensureContrast(uint32_t c, uint32_t surface, float min, uint32_t fallback) {
    c |= 0xFF000000u;
    if (famContrast(c, surface) >= min) return c;
    uint32_t to = famLuma(surface) > 0.18f ? 0xFF000000u : 0xFFFFFFFFu;
    for (int i = 1; i <= 20; i++) {
        uint32_t m = mixLin(c, to, i / 20.f);
        if (famContrast(m, surface) >= min) return m;
    }
    return fallback;
}

FamPal famPal(int fam, bool night, bool colorOn, uint32_t color) {
    fam = famSanitize(fam);
    FamPal p = FAM_BASE[fam][night ? 0 : 1];
    if (!colorOn) return p;
    uint32_t a = ensureContrast(color, p.bg, 3.f, p.ink);
    a = ensureContrast(a, p.panel, 3.f, p.ink);
    p.b = ensureContrast(mixColor(a, p.b, 0.25f) | 0xFF000000u, p.bg, 3.f, p.b);
    p.a = a;
    p.trail = mixColor(a, 0xFFFFFFFFu, night ? 0.6f : 0.85f) | 0xFF000000u;
    // Nitro: goldene Tabflaeche (tip) und dunkler Rand (key) bleiben; Maxim: Burgundgrund (bg/panel/sky) bleibt
    return p;
}

FamResolved resolveFamily(int fam, int theme, bool systemNight, bool colorOn, uint32_t color) {
    FamResolved r;
    r.fam = famSanitize(fam);
    r.night = styleNight(theme, systemNight);
    r.p = famPal(r.fam, r.night, colorOn, color);
    r.rev = famRev(r.fam, r.night, colorOn, color);
    return r;
}

uint32_t famRev(int fam, bool night, bool colorOn, uint32_t color) {
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t v) { for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 255; h *= 16777619u; } };
    mix((uint32_t)famSanitize(fam)); mix(night ? 1 : 0); mix(colorOn ? 1 : 0); mix(colorOn ? color : 0);
    return h;
}

Pal famToPal(const FamPal& p, bool night) {
    const Pal& b = night ? PAL_NIGHT : PAL_DAY;
    Pal o;
    o.night = night;
    o.bg = p.bg; o.tile = p.panel; o.pressed = p.press; o.toast = p.panel; o.text = p.ink; o.text2 = p.sub; o.accent = p.a;
    o.track = p.rail; o.tick = p.sub; o.divider = p.edge; o.over = b.over; o.hint = p.caution; o.crit = p.danger;
    o.histTop = (p.a & 0x00FFFFFFu) | 0x60000000u; o.histBot = (p.a & 0x00FFFFFFu) | 0x02000000u; o.accent2 = p.b;
    return o;
}

}  // namespace k706
