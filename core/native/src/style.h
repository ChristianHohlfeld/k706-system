// Cockpit-Designs (Port von CockpitStyle.java + CockpitIcons.java, Astra-Spezifikation). Reine Daten/Mathematik.
#pragma once
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace k706 {

enum { ST_CUSTOM = 0, ST_AMETHYST = 1, ST_CLUBSPORT = 2, ST_PORZELLAN = 3, ST_MAXIM = 4, ST_COUNT = 5 };
enum { TH_AUTO = 0, TH_LIGHT = 1, TH_DARK = 2 };

inline int styleSanitize(int v) { return v >= 1 && v <= 4 ? v : ST_CUSTOM; }
inline bool styleNight(int mode, bool systemNight) { return mode == TH_LIGHT ? false : (mode == TH_DARK || systemNight); }
inline int styleResolve(bool night, int day, int nightStyle) { return styleSanitize(night ? nightStyle : day); }
inline bool stylePrimary(int style, bool night) { return style == ST_PORZELLAN ? !night : (style == ST_CLUBSPORT || style == ST_AMETHYST || style == ST_MAXIM) && night; }
uint32_t cockpitColor(int style, bool night, uint32_t argb);

inline float styleX(int s, float u) {
    switch (s) { case ST_CLUBSPORT: return 53.f + 1174.f * u; case ST_PORZELLAN: return 55.f + 1170.f * u; case ST_MAXIM: return 56.f + 1168.f * u; default: return 54.f + 1172.f * u; }
}
inline float styleY(int s, float u) {
    switch (s) {
        case ST_CLUBSPORT: return 147.f + 54.f * (float)std::pow(std::max(0.0, 1.0 - u / .39), 2.1);
        case ST_PORZELLAN: return 140.f + 51.f * (2.f * u - 1.f) * (2.f * u - 1.f);
        case ST_MAXIM: return 134.f;
        default: return 137.f + 24.f * (1.f - (float)std::cos(2.0 * M_PI * u));
    }
}

struct Rail {
    float heights[201]; float left, span;
    explicit Rail(int s) {
        left = styleX(s, 0.f); span = styleX(s, 1.f) - left;
        for (int i = 0; i <= 200; ++i) heights[i] = styleY(s, i / 200.f);
    }
    float atX(float u) const { return left + span * std::min(1.f, std::max(0.f, u)); }
    float atY(float u) const {
        float t = 200.f * std::min(1.f, std::max(0.f, u));
        int k = std::min(199, (int)t);
        return heights[k] + (heights[k + 1] - heights[k]) * (t - k);
    }
};

inline void filament(float t, float* out) {
    out[0] = -50.f; out[1] = 402.f + 159.f * t; out[2] = 72.f; out[3] = 601.f + 104.f * t;
    out[4] = 277.f - 132.f * t; out[5] = 475.f + 116.f * t; out[6] = 467.f + 62.f * t; out[7] = 609.f - 43.f * t;
    out[8] = 565.f; out[9] = 654.f; out[10] = 618.f; out[11] = 657.f; out[12] = 809.f; out[13] = 701.f;
}
inline int filamentAlpha(float t) { float s = 1.f - t; return (int)std::floor(255.f * (.075f + .18f * s * s * s + .15f * t * t * t) + 0.5f); }
inline void blade(int i, float* xy) {
    float a = i / 90.f, b = (i + .78f) / 90.f;
    float ax = styleX(ST_CLUBSPORT, a), ay = styleY(ST_CLUBSPORT, a), bx = styleX(ST_CLUBSPORT, b), by = styleY(ST_CLUBSPORT, b);
    xy[0] = ax - 3; xy[1] = ay + 12; xy[2] = ax + 4; xy[3] = ay - 12; xy[4] = bx + 4; xy[5] = by - 12; xy[6] = bx - 3; xy[7] = by + 12;
}
inline bool signVisible(bool warning, bool onlyOver, int limit) { return limit > 0 && (warning || !onlyOver); }
inline int warningBandAlpha(int s, bool strong) { return strong ? 255 : (s == ST_CLUBSPORT ? 168 : 150); }
inline float speedTextSize(int s) { switch (s) { case ST_AMETHYST: return 241; case ST_CLUBSPORT: return 258; case ST_PORZELLAN: return 224; case ST_MAXIM: return 239; default: return 198; } }
inline float speedBaseline(int s) { return s == ST_PORZELLAN ? 408.f : (s == ST_CLUBSPORT || s == ST_AMETHYST) ? 417.f : s == ST_MAXIM ? 423.f : 424.f; }
inline float speedTrackingPx(int s) { return s == ST_CLUBSPORT || s == ST_MAXIM ? -4.f : s == ST_PORZELLAN ? -11.f : -6.f; }
inline float styleScaleX(int s) { return s == ST_MAXIM ? 1.10f : s == ST_CLUBSPORT ? 1.08f : (s == ST_AMETHYST || s == ST_PORZELLAN) ? .97f : 1.f; }
/** Maxim: maximale Tintenbreite 318 px (Astra Rev. 02, Abschnitt 05), sonst 350 px. */
inline float speedMaxInk(int s) { return s == ST_MAXIM ? 318.f : 350.f; }
inline float fitSpeedX(int s, float ink) { return ink > 0 ? std::min(styleScaleX(s), speedMaxInk(s) / ink) : styleScaleX(s); }

// Iconpfade im 24er-System (Spezifikation Anhang B)
enum { I_WEB = 0, I_GROK, I_VIDEO, I_APPS, I_WIFI, I_LOCK, I_GPS, I_MODE, I_BATTERY, I_TEMP, I_TANK, I_NAV, I_RPM, I_LOAD, I_COUNT };
extern const char* const ICON_SRC[I_COUNT];
extern const char* const CLUB_MASK;
extern const char* const AMETHYST_RIM_L;
extern const char* const AMETHYST_RIM_R;
extern const char* const AMETHYST_WAVE;
extern const char* const AMETHYST_NEEDLE;
extern const char* const CLUB_FRAME_L;
extern const char* const CLUB_FRAME_R;
extern const char* const VIDEO_PLAY;

}  // namespace k706
