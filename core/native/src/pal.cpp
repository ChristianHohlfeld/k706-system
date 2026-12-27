#include "pal.h"
#include "k706.h"
#include <cmath>
#include <algorithm>

namespace k706 {

static Pal mk(bool n, uint32_t bg, uint32_t tile, uint32_t pressed, uint32_t toast, uint32_t text, uint32_t text2, uint32_t accent,
              uint32_t track, uint32_t tick, uint32_t divider, uint32_t over, uint32_t hint, uint32_t crit, uint32_t histTop, uint32_t histBot, uint32_t accent2) {
    return Pal{n, bg, tile, pressed, toast, text, text2, accent, track, tick, divider, over, hint, crit, histTop, histBot, accent2};
}
const Pal PAL_NIGHT = mk(true, 0xFF20272B, 0xFF2D363B, 0xFF294536, 0xFF334247, 0xFFF6F8F9, 0xFFC0C9CD,
        0xFF69FF76, 0xFF4B595F, 0xFFA4B3B9, 0xFF435157, 0xFFFFE3C0, 0xFFFFC16B, 0xFFFF8686, 0x7069FF76, 0x0069FF76, 0xFF3BD95A);
const Pal PAL_DAY = mk(false, 0xFFEBEFF0, 0xFFFFFFFF, 0xFFD6EBDD, 0xFFFFFFFF, 0xFF142025, 0xFF45575E,
        0xFF087438, 0xFFB8C6C9, 0xFF5D747A, 0xFFC4D0D3, 0xFF462C1B, 0xFF9B4800, 0xFFB32624, 0x70087438, 0x00087438, 0xFF168348);

static Pal preset(bool n, uint32_t bg, uint32_t tile, uint32_t pressed, uint32_t toast, uint32_t text, uint32_t text2, uint32_t accent, uint32_t track,
                  uint32_t tick, uint32_t divider, uint32_t histTop, uint32_t histBot, uint32_t accent2) {
    const Pal& b = n ? PAL_NIGHT : PAL_DAY;
    return mk(n, bg, tile, pressed, toast, text, text2, accent, track, tick, divider, b.over, b.hint, b.crit, histTop, histBot, accent2);
}
const Pal PAL_PRESET[5][2] = {
    {PAL_DAY, PAL_NIGHT},
    {preset(false, 0xFFF1EDF8, 0xFFFFFFFF, 0xFFE9D9CF, 0xFFFFFCFF, 0xFF241D38, 0xFF534964, 0xFF8B4F2C, 0xFFCBC1D8, 0xFF77558F, 0xFFAF9FB9, 0x55A565D2, 0x00A565D2, 0xFF6850BB),
     preset(true, 0xFF101020, 0xFF25203B, 0xFF473952, 0xFF312947, 0xFFFCF8FC, 0xFFCBC3D9, 0xFFFFD6A8, 0xFF4B425E, 0xFFBFA9D7, 0xFF565067, 0x55CA93F3, 0x00C391E9, 0xFF9786EE)},
    {preset(false, 0xFFF1F2F1, 0xFFFFFFFF, 0xFFF1E2CA, 0xFFFFFFFF, 0xFF15191F, 0xFF46515B, 0xFF985600, 0xFFB7C1C9, 0xFF596675, 0xFF9FA9B1, 0x60D59013, 0x02D59013, 0xFFE99900),
     preset(true, 0xFF101216, 0xFF1B1F25, 0xFF3C3420, 0xFF272D34, 0xFFF7F9FA, 0xFFB4BCC6, 0xFFFFD128, 0xFF333A41, 0xFF848B92, 0xFF38404A, 0x60FFCD21, 0x02FFCD21, 0xFFFFE555)},
    {preset(false, 0xFFF1F1E9, 0xFFFFFFFF, 0xFFD9EDE5, 0xFFFFFFFF, 0xFF122D30, 0xFF4A6263, 0xFF007D71, 0xFFBCCFC9, 0xFF667F7B, 0xFFAEBDB8, 0x60189D85, 0x02189D85, 0xFF29AA88),
     preset(true, 0xFF101E20, 0xFF1C3434, 0xFF284B46, 0xFF223F3E, 0xFFF0F9F6, 0xFFB0CBC5, 0xFF65DEC3, 0xFF36504C, 0xFF91B4AC, 0xFF39554E, 0x604DCEB9, 0x024DCEB9, 0xFF7DFAD3)},
    // v2.9 Maxim (Astra, Racing HUD Rev. 02, Maxim-Tokens.json); over/hint/crit wie vererbt
    {preset(false, 0xFFF5F1F1, 0xFFFFFFFF, 0xFFF0D8DD, 0xFFFFF9FA, 0xFF220E18, 0xFF503240, 0xFFAA0032, 0xFFC9B6BF, 0xFF7E5F6F, 0xFFC09DA9, 0x64BB1646, 0x02BB1646, 0xFF7A1530),
     preset(true, 0xFF100B12, 0xFF4D1821, 0xFF78253B, 0xFF400F20, 0xFFFFFCF8, 0xFFE4D6DF, 0xFFFF5373, 0xFF57323F, 0xFFBC99A9, 0xFF653146, 0x8AFF305B, 0x04FF305B, 0xFFFF93A0)}};

const char* const ACCENT_NAMES[NACCENTS] = {"CRT-Grün", "Türkis", "Cosmic Orange", "Blau", "Magenta", "Neutral", "Burgunder", "Eigene"};
static const uint32_t ORANGE_17 = 0xFFF77E2D, BURGUNDY_18 = 0xFF4D1821;
const uint32_t ACCENTS[NACCENTS - 1][6] = {
    {0xFF69FF76, 0xFF3BD95A, 0xFF294536, 0xFF087438, 0xFF168348, 0xFFD6EBDD},
    {0xFF80CBC4, 0xFF4DB6AC, 0xFF3E5054, 0xFF006F69, 0xFF00897B, 0xFFD2E7E5},
    {ORANGE_17, 0xFFD9661A, 0xFF4A3020, ORANGE_17, 0xFFD9661A, 0xFFFBE0CC},
    {0xFF64B5F6, 0xFF42A5F5, 0xFF2A3F55, 0xFF0B5FA5, 0xFF1976D2, 0xFFD3E3F3},
    {0xFFF48FB1, 0xFFEC6A9A, 0xFF4A2F3B, 0xFFA0285A, 0xFFC2185B, 0xFFF3D6E1},
    {0xFFE8EEF0, 0xFFB0BEC5, 0xFF3E4A50, 0xFF142025, 0xFF37474F, 0xFFD5DDE0},
    {0xFFC24A60, 0xFF9E3247, BURGUNDY_18, BURGUNDY_18, 0xFF6E2632, 0xFFEBD3D7}};
const char* const SURFACE_NAMES[2][NSURF] = {{"Graphit", "Schwarz", "Marine", "Burgunder"}, {"Standard", "Warm", "Kühl", "Rosé"}};
const uint32_t SURFACES[2][NSURF][5] = {
    {{0xFF20272B, 0xFF2D363B, 0xFF334247, 0xFF4B595F, 0xFF435157},
     {0xFF000000, 0xFF15191C, 0xFF22292D, 0xFF333B40, 0xFF2A3236},
     {0xFF121A24, 0xFF1E2835, 0xFF2A3747, 0xFF3A4859, 0xFF2E3B4A},
     {0xFF1C0C10, BURGUNDY_18, 0xFF5C2430, 0xFF5E3038, 0xFF4A2229}},
    {{0xFFEBEFF0, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFB8C6C9, 0xFFC4D0D3},
     {0xFFF1ECE3, 0xFFFFFCF6, 0xFFFFFCF6, 0xFFCBC1B2, 0xFFD6CDBF},
     {0xFFE3EAF0, 0xFFF8FBFD, 0xFFF8FBFD, 0xFFB3C3D0, 0xFFC0CEDA},
     {0xFFF4ECED, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFCDB8BC, 0xFFD9C6CA}}};
const char* const OVER_NAMES[3] = {"Rot", "Gelb", "Magenta"};
const uint32_t OVER_COLORS[3][2] = {{0xFFFF453A, 0xFFD70015}, {0xFFFFD60A, 0xFF9A7400}, {0xFFFF2D92, 0xFFC2006B}};
const char* const STYLE_NAMES[5] = {"Eigen", "Amethyst", "Clubsport", "Porzellan", "Maxim"};

uint32_t accentColor(int idx, bool night, uint32_t custom) {
    return idx == ACC_CUSTOM ? custom | 0xFF000000 : ACCENTS[clampv(idx, 0, NACCENTS - 2)][night ? 0 : 3];
}

static int R(uint32_t c) { return (c >> 16) & 255; }
static int G(uint32_t c) { return (c >> 8) & 255; }
static int B(uint32_t c) { return c & 255; }

uint32_t mixColor(uint32_t a, uint32_t b, float wa) {
    int r = jround(R(a) * wa + R(b) * (1 - wa)), g = jround(G(a) * wa + G(b) * (1 - wa)), bl = jround(B(a) * wa + B(b) * (1 - wa));
    return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)bl;
}

uint32_t blendColor(uint32_t a, uint32_t b, float u) {
    return 0xFF000000u | (uint32_t)jround(R(a) + (R(b) - R(a)) * u) << 16 | (uint32_t)jround(G(a) + (G(b) - G(a)) * u) << 8 | (uint32_t)jround(B(a) + (B(b) - B(a)) * u);
}

// Skia SkRGBToHSV / SkHSVToColor (Android Color.colorToHSV / HSVToColor)
void colorToHSV(uint32_t c, float hsv[3]) {
    int r = R(c), g = G(c), b = B(c);
    int mn = std::min(r, std::min(g, b)), mx = std::max(r, std::max(g, b)), d = mx - mn;
    float v = mx / 255.f;
    if (d == 0) { hsv[0] = 0; hsv[1] = 0; hsv[2] = v; return; }
    float s = (float)d / mx, h;
    if (r == mx) h = (float)(g - b) / d;
    else if (g == mx) h = 2 + (float)(b - r) / d;
    else h = 4 + (float)(r - g) / d;
    h *= 60; if (h < 0) h += 360;
    hsv[0] = h; hsv[1] = s; hsv[2] = v;
}

uint32_t hsvToColor(const float hsv[3], uint32_t a) {
    float s = clampv(hsv[1], 0.f, 1.f), v = clampv(hsv[2], 0.f, 1.f);
    int vb = jround(v * 255);
    if (std::fabs(s) <= 1.f / 4096) return a << 24 | (uint32_t)vb << 16 | (uint32_t)vb << 8 | (uint32_t)vb;
    float hx = (hsv[0] < 0 || hsv[0] >= 360.f) ? 0 : hsv[0] / 60.f;
    float w = std::floor(hx), f = hx - w;
    int p = jround((1 - s) * v * 255), q = jround((1 - s * f) * v * 255), t = jround((1 - s * (1 - f)) * v * 255);
    int r, g, b;
    switch ((int)w) {
        case 0: r = vb; g = t; b = p; break;
        case 1: r = q; g = vb; b = p; break;
        case 2: r = p; g = vb; b = t; break;
        case 3: r = p; g = q; b = vb; break;
        case 4: r = t; g = p; b = vb; break;
        default: r = vb; g = p; b = q; break;
    }
    return a << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

Pal derivePal(const Pal& b, int idx, int surf, uint32_t custom) {
    if (idx < 0 || idx >= NACCENTS) idx = 0;
    if (surf < 0 || surf >= NSURF) surf = 0;
    if (idx == 0 && surf == 0) return b;
    const uint32_t* f = SURFACES[b.night ? 0 : 1][surf];
    uint32_t acc, acc2, pr;
    if (idx == ACC_CUSTOM) {
        float hsv[3]; colorToHSV(custom, hsv);
        float d[3] = {hsv[0], hsv[1], hsv[2] * 0.82f};
        acc = custom | 0xFF000000; acc2 = hsvToColor(d);
        pr = b.night ? mixColor(custom, 0xFF20272B, 0.28f) : mixColor(custom, 0xFFFFFFFF, 0.22f);
    } else {
        const uint32_t* a = ACCENTS[idx]; int o = b.night ? 0 : 3;
        acc = a[o]; acc2 = a[o + 1]; pr = a[o + 2];
    }
    return mk(b.night, f[0], f[1], pr, f[2], b.text, b.text2, acc, f[3], b.tick, f[4], b.over, b.hint, b.crit,
              (acc & 0x00FFFFFF) | 0x70000000, acc & 0x00FFFFFF, acc2);
}

}  // namespace k706
