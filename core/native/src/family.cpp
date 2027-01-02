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
// 2.22.3: Farben der Seiten aus dem Cockpit-Theme (Astra P3.2, Profile.json), nicht mehr aus den frueheren Familien.
const FamPal FAM_BASE[FAM_COUNT][2] = {
    {{0xFF1C1049, 0xFF3B2D84, 0xFF5143A1, 0xFF7F6FD0, 0xFFFFFFFF, 0xFFD9D1FF, 0xFF6BF9FF, 0xFF9A66FF, 0xFFFFD43A, 0xFF4A3C96, 0xFF100B33, 0xFF2A1A6B, 0xFFFFCE69, 0xFFFF9AA8, 0xFFFFD43A},
     {0xFFEDE8FF, 0xFFFCFBFF, 0xFFDED1FF, 0xFFA899DC, 0xFF211344, 0xFF51447E, 0xFF511DA7, 0xFF7A3FE0, 0xFFFFD43A, 0xFFC9BEEB, 0xFF20134A, 0xFFDED1FF, 0xFF8A4300, 0xFFB60936, 0xFF511DA7}},
    {{0xFF081813, 0xFF102920, 0xFF1A3B2E, 0xFF2D5444, 0xFFEFFBF3, 0xFFB6D7C6, 0xFF66FFAD, 0xFF2FB877, 0xFF66FFAD, 0xFF26634C, 0xFF051811, 0xFF0C211A, 0xFFF6B955, 0xFFFF7479, 0xFF69FFAF},
     {0xFFF4F9F5, 0xFFE2EFE7, 0xFFC9DFD2, 0xFF9EBCAE, 0xFF102D24, 0xFF254D3C, 0xFF00673B, 0xFF2E8B5E, 0xFF00673B, 0xFFB4CDBF, 0xFF051811, 0xFFFAFDFB, 0xFF8A4600, 0xFFBD153A, 0xFF006336}},
    {{0xFF051328, 0xFF0E263F, 0xFF18395A, 0xFF2B5270, 0xFFF9FCFF, 0xFFC4D6E8, 0xFF60EDFF, 0xFFF74151, 0xFF60EDFF, 0xFF22425F, 0xFF041128, 0xFF081A30, 0xFFFFC063, 0xFFFF7C85, 0xFFFF4659},
     {0xFFECF4FB, 0xFFD8E5F0, 0xFFBFD2E3, 0xFF94ADBF, 0xFF081D36, 0xFF3A536D, 0xFF00627B, 0xFFBA1638, 0xFF00627B, 0xFFB7C9D8, 0xFF0D2034, 0xFFF7FBFF, 0xFF8A4600, 0xFFB00F31, 0xFFDE1533}}};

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
    // Alle anderen Rollen bleiben: Grund, Flaechen, Goldflaeche (tip), dunkler Rand (key), Warnfarben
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
