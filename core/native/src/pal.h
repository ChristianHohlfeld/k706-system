// Paletten (Port von DashView.Painter.Pal und den Tabellen PRESET/ACCENTS/SURFACES).
#pragma once
#include <cstdint>

namespace k706 {

struct Pal {
    bool night;
    uint32_t bg, tile, pressed, toast, text, text2, accent, track, tick, divider, over, hint, crit, histTop, histBot, accent2;
    bool operator==(const Pal& o) const {
        return night == o.night && bg == o.bg && tile == o.tile && pressed == o.pressed && toast == o.toast && text == o.text &&
               text2 == o.text2 && accent == o.accent && track == o.track && tick == o.tick && divider == o.divider && over == o.over &&
               hint == o.hint && crit == o.crit && histTop == o.histTop && histBot == o.histBot && accent2 == o.accent2;
    }
    bool operator!=(const Pal& o) const { return !(*this == o); }
};

extern const Pal PAL_NIGHT, PAL_DAY;
extern const Pal PAL_PRESET[4][2];   // [Design 1..3][0 Tag, 1 Nacht]
static const uint32_t SIGN_RING = 0xFFD53339, SIGN_IN = 0xFFFFFFFF, SIGN_NUM = 0xFF14181B;
// v2.6.4: gruener Ring ums Schild bei eingehaltenem Limit [0 Nacht, 1 Tag] (wie DashView.Painter.OK_RING)
static const uint32_t OK_RING[2] = {0xFF30D158, 0xFF248A3D};
static const int NACCENTS = 8, NSURF = 4, ACC_CUSTOM = 7;
extern const char* const ACCENT_NAMES[NACCENTS];
extern const uint32_t ACCENTS[NACCENTS - 1][6];
extern const char* const SURFACE_NAMES[2][NSURF];
extern const uint32_t SURFACES[2][NSURF][5];
extern const char* const OVER_NAMES[3];
extern const uint32_t OVER_COLORS[3][2];
extern const char* const STYLE_NAMES[4];
static const uint32_t DEFAULT_CUSTOM = 0xFF4FC3F7;

uint32_t accentColor(int idx, bool night, uint32_t custom);
Pal derivePal(const Pal& b, int idx, int surf, uint32_t custom);
uint32_t mixColor(uint32_t a, uint32_t b, float wa);
uint32_t blendColor(uint32_t a, uint32_t b, float u);
void colorToHSV(uint32_t c, float hsv[3]);
uint32_t hsvToColor(const float hsv[3], uint32_t alpha = 0xFF);

}  // namespace k706
