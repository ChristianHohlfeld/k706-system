// 2.21 Kartengestaltung (Astra Streckenkarte v2 / Minimap): Farben, Raster, Licht, Fahrzeugmarke. Siehe mapstyle.h.
#include "mapstyle.h"
#include <algorithm>
#include <cmath>
#include "family.h"

namespace k706 {

MapLook mapLook(int fam, bool night) {
    MapLook L{};
    L.night = night;
    auto set = [&L](std::initializer_list<uint32_t> v) {
        const uint32_t* p = v.begin();
        L.land = p[0]; L.land2 = p[1]; L.fine = p[2]; L.mid = p[3]; L.main = p[4]; L.sep = p[5]; L.rim = p[6];
        L.ac = p[7]; L.hi = p[8]; L.bg = p[9]; L.plate = p[10]; L.ink = p[11]; L.sub = p[12]; L.line = p[13]; L.control = p[14]; L.route = p[15];
    };
    if (fam == FAM_MAXIM) {
        if (night) set({0xFF211420, 0xFF392331, 0xFF513044, 0xFF7A4B5E, 0xFFBA8090, 0xFF130B14, 0xFF170B16, 0xFFFF5267, 0xFFFA274C,
                        0xFF150813, 0xFF411021, 0xFFFFFBFC, 0xFFE8BECB, 0xFF753146, 0xFF361021, 0xFFFF5C76});
        else set({0xFFEADDD9, 0xFFFAF3EE, 0xFFD4BEBB, 0xFFBB989A, 0xFFFFFFFF, 0xFFAB8184, 0xFFFFF9F5, 0xFFB00035, 0xFFCE123C,
                  0xFFF5E9E6, 0xFFFFF9F3, 0xFF340D20, 0xFF724051, 0xFFD4A6A7, 0xFFFFF5F2, 0xFFAF0033});
    } else if (fam == FAM_NITRO) {
        if (night) set({0xFF17153F, 0xFF282458, 0xFF3B376C, 0xFF5E5795, 0xFF9D94DB, 0xFF0C0D2B, 0xFF0C0C30, 0xFF5BF7FF, 0xFFFFDB39,
                        0xFF161245, 0xFF352586, 0xFFFFFFFF, 0xFFDFD9FF, 0xFF6F50C0, 0xFF201450, 0xFF52F6FF});
        else set({0xFFDFE2F8, 0xFFF2F4FF, 0xFFBFC4E4, 0xFF979BCD, 0xFFFFFFFF, 0xFF8384BD, 0xFFFBFAFF, 0xFF154AB5, 0xFF5523B8,
                  0xFFD8E4FF, 0xFFF6F7FF, 0xFF161048, 0xFF473F80, 0xFF9A9DD3, 0xFFF1F1FF, 0xFF004DD3});
    } else {
        if (night) set({0xFF131D27, 0xFF1F3241, 0xFF334551, 0xFF506674, 0xFF869EAC, 0xFF0B1119, 0xFF051117, 0xFFA1FF38, 0xFF8EEE30,
                        0xFF090E12, 0xFF172026, 0xFFF2F9FB, 0xFFADBDC6, 0xFF33424C, 0xFF1A252F, 0xFF93FF46});
        else set({0xFFDDE5E6, 0xFFF5FAF8, 0xFFC0CFD2, 0xFF97AEB4, 0xFFFFFFFF, 0xFF81969B, 0xFFFFFFFF, 0xFF146A34, 0xFF208243,
                  0xFFEBF1EF, 0xFFFFFFFF, 0xFF101F23, 0xFF465C64, 0xFFB4C7C4, 0xFFFDFEFE, 0xFF087333});
    }
    return L;
}

uint32_t mapMix(uint32_t a, uint32_t b, float t) {
    t = std::max(0.f, std::min(1.f, t));
    auto ch = [&](int s) { float x = ((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t; return (uint32_t)std::lround(x) << s; };
    return (a & 0xFF000000u) | ch(16) | ch(8) | ch(0);
}

uint32_t mapAlpha(uint32_t c, float a) {
    return (c & 0x00FFFFFFu) | ((uint32_t)std::max(0, std::min(255, (int)std::lround(((c >> 24) & 255) * a))) << 24);
}

void mapRoadColors(const MapLook& L, uint32_t out[MC_N]) {
    const uint32_t mid = mapMix(L.land, L.land2, 0.5f);
    out[MC_SHADOW] = mapMix(mid, 0xFF000000u, L.night ? 0.29f : 0.12f);       // weicher Schatten, deckend vorgemischt
    out[MC_FINE] = L.fine;
    out[MC_NORMAL] = L.mid;
    out[MC_SEP] = L.sep;
    out[MC_STRONG] = L.main;
    out[MC_LIGHT] = L.night ? mapMix(L.main, 0xFFFFFFFFu, 0.34f) : mapMix(L.main, L.sep, 0.15f);
}

void mapGridPixels(const MapLook& L, int px, std::vector<uint32_t>& out) {
    out.assign((size_t)px * px, 0);
    const float u = px / 80.f;                                 // Texel je RP
    const uint32_t ink = L.night ? 0xFFFFFFFFu : L.ink;
    auto put = [&](int x, int y, float a) {
        x = ((x % px) + px) % px; y = ((y % px) + px) % px;
        uint32_t& d = out[(size_t)y * px + x];
        float old = ((d >> 24) & 255) / 255.f, na = std::max(old, a);
        d = mapAlpha(ink, na);
    };
    // Punkte alle 20 RP (Radius ~0,9 RP, 12 %), Passkreuz in der Kachelecke (Arme 4 RP, 1 RP breit, 18 %)
    const float r = 0.95f * u;
    for (int gy = 0; gy < 4; gy++) for (int gx = 0; gx < 4; gx++) {
        if (gx == 0 && gy == 0) continue;
        float cx = gx * 20 * u, cy = gy * 20 * u;
        for (int y = (int)std::floor(cy - r - 1); y <= (int)std::ceil(cy + r + 1); y++)
            for (int x = (int)std::floor(cx - r - 1); x <= (int)std::ceil(cx + r + 1); x++) {
                float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
                float a = std::max(0.f, std::min(1.f, r + 0.5f - d));
                if (a > 0) put(x, y, 0.12f * a);
            }
    }
    const float arm = 4 * u, hw = 0.5f * u;
    for (int y = (int)std::floor(-arm); y <= (int)std::ceil(arm); y++)
        for (int x = (int)std::floor(-arm); x <= (int)std::ceil(arm); x++) {
            float fx = x + 0.5f, fy = y + 0.5f;
            bool h = std::fabs(fy) <= hw + 0.5f && std::fabs(fx) <= arm, v = std::fabs(fx) <= hw + 0.5f && std::fabs(fy) <= arm;
            if (!h && !v) continue;
            float a = 1;
            if (h && !v) a = std::max(0.f, std::min(1.f, hw + 0.5f - std::fabs(fy)));
            if (v && !h) a = std::max(0.f, std::min(1.f, hw + 0.5f - std::fabs(fx)));
            put(x, y, 0.18f * a);
        }
}

void mapGround(Canvas& c, const MapLook& L, float l, float tp, float r, float b, float cx, float cy) {
    Shader g = Shader::radial(cx, cy, 0.61f * (r - l), L.land2, L.land);
    Paint p(0xFF000000); p.shader = &g;
    c.drawRect(l, tp, r, b, p);
}

void mapGrid(Canvas& c, const Texture* tile, float l, float tp, float r, float b, float step, float ox, float oy, float alpha) {
    if (!tile || !(step > 1)) return;
    Shader s; s.kind = Shader::PATTERN;
    s.tex = TexRef(TexRef(), const_cast<Texture*>(tile));         // nicht besitzend (Painter haelt die Kachel)
    s.local = Mat::translate(ox, oy) * Mat::scale(step / tile->w, step / tile->h);
    Paint p(mapAlpha(0xFFFFFFFFu, alpha)); p.shader = &s;
    c.drawRect(l, tp, r, b, p);
}

void mapEdgeFade(Canvas& c, const MapLook& L, float l, float tp, float r, float b) {
    const float w = r - l, h = b - tp;
    auto band = [&](float x0, float y0, float x1, float y1, float gx0, float gy0, float gx1, float gy1, float a) {
        Shader s = Shader::linear(gx0, gy0, gx1, gy1, {mapAlpha(L.land, a), mapAlpha(L.land, 0)});
        Paint p(0xFF000000); p.shader = &s;
        c.drawRect(x0, y0, x1, y1, p);
    };
    const float sx = 0.10f * w, sy = 0.18f * h;
    band(l, tp, l + sx, b, l, 0, l + sx, 0, 0.35f);
    band(r - sx, tp, r, b, r, 0, r - sx, 0, 0.35f);
    band(l, tp, r, tp + sy, 0, tp, 0, tp + sy, 0.54f);
    band(l, b - sy, r, b, 0, b, 0, b - sy, 0.54f);
}

// ------------------------------------------------------------------ Fahrzeugmarke (Vektor nach K706-Marker.png)
void mapArrowColors(int fam, uint32_t& lite, uint32_t& dark, uint32_t& edge) {
    if (fam == FAM_MAXIM) { lite = 0xFFFF5A70; dark = 0xFFD81F45; edge = 0xFF2A0716; }
    else if (fam == FAM_NITRO) { lite = 0xFF38EBFF; dark = 0xFF1A86D6; edge = 0xFF120F3E; }
    else { lite = 0xFFB4FF4A; dark = 0xFF5DB22A; edge = 0xFF0C1A1E; }
}

static void ringP(Canvas& c, float r, uint32_t col, float w) { c.drawCircle(0, 0, r, Paint::strokeP(col, w, CAP_BUTT)); }
static void arcP(Canvas& c, float r, float a0, float sweep, uint32_t col, float w) {
    Path p; p.arcTo(-r, -r, r, r, a0, sweep, true);
    c.drawPath(p, Paint::strokeP(col, w, CAP_ROUND, JOIN_ROUND));
}
static void bolt(Canvas& c, float x, float y, float s, float rot, uint32_t fill, uint32_t edge) {
    c.save(); c.translate(x, y); c.rotate(rot); c.scale(s, s);
    Path b; b.moveTo(-9, 3); b.lineTo(2, -7); b.lineTo(0, -1); b.lineTo(9, -4); b.lineTo(-2, 7); b.lineTo(0, 1); b.close();
    c.drawPath(b, Paint::strokeP(edge, 2.6f, CAP_ROUND, JOIN_ROUND));
    c.drawPath(b, Paint(fill));
    c.restore();
}

void mapMarkerBase(Canvas& c, int fam, bool night, float sc, bool halo) {
    c.save(); c.scale(sc, sc);
    if (fam == FAM_MAXIM) {
        const uint32_t red = night ? 0xFFFF4D66 : 0xFFE0234A, pale = night ? 0xFFFF8A9A : 0xFF8E1736;
        if (halo) { Shader h = Shader::radial(0, 0, 62, mapAlpha(0xFFFF3B5C, night ? 0.26f : 0.16f), 0x00FF3B5C); Paint p(0xFF000000); p.shader = &h; c.drawCircle(0, 0, 62, p); }
        arcP(c, 31.5f, 200, 140, pale, 2.6f);                         // obere Teilbogen
        arcP(c, 31.5f, 20, 140, pale, 2.6f);                          // untere Teilbogen
        c.drawCircle(0, 0, 27.5f, Paint(red));
        c.drawCircle(0, 0, 25, Paint(0xFF290D1A));
        // Rennstreifen oben und unten (zwei Schraegbalken, aufrecht)
        for (int s = -1; s <= 1; s += 2) for (int i = 0; i < 2; i++) {
            float x = -6 + i * 7.f, y = s * 36.f;
            Path q; q.moveTo(x, y - 3.5f); q.lineTo(x + 4.5f, y - 3.5f); q.lineTo(x + 1.5f, y + 3.5f); q.lineTo(x - 3, y + 3.5f); q.close();
            c.drawPath(q, Paint(i ? (night ? 0xFFFFFFFF : 0xFF5E0B24) : red));
        }
    } else if (fam == FAM_NITRO) {
        if (halo) { Shader h = Shader::radial(0, 0, 62, mapAlpha(0xFF7B5CFF, night ? 0.30f : 0.18f), 0x007B5CFF); Paint p(0xFF000000); p.shader = &h; c.drawCircle(0, 0, 62, p); }
        c.drawCircle(0, 0, 29, Paint(0xFF120F3E));
        c.drawCircle(0, 0, 27, Paint(0xFF4BEFFF));
        c.drawCircle(0, 0, 24.5f, Paint(0xFF15103F));
        bolt(c, -21, -26, 1.15f, -18, 0xFFFFD43A, 0xFF120F3E);
        bolt(c, 21, 26, 1.15f, -18, 0xFFFFD43A, 0xFF120F3E);
    } else {
        const uint32_t acc = night ? 0xFFA1FF38 : 0xFF1C7A3A, soft = night ? 0xFF8EEE30 : 0xFF2E8B4B;
        if (halo) { Shader h = Shader::radial(0, 0, 64, mapAlpha(night ? 0xFFA1FF38 : 0xFF6FCB3A, night ? 0.22f : 0.14f), 0x00A1FF38); Paint p(0xFF000000); p.shader = &h; c.drawCircle(0, 0, 64, p); }
        if (!night) c.drawCircle(0, 0, 31, Paint(0xFFE4EBE6));
        ringP(c, 31, mapAlpha(acc, 0.85f), 1.3f);
        arcP(c, 35, 300, 60, soft, 2.2f);                              // Teilbogen rechts oben / links unten
        arcP(c, 35, 120, 60, soft, 2.2f);
        for (int q = 0; q < 4; q++) {                                  // Fadenkreuz-Kerben
            float an = (float)(q * M_PI / 2), co = std::cos(an), si = std::sin(an);
            c.drawLine(co * 30, si * 30, co * 40, si * 40, Paint::strokeP(acc, 2.2f, CAP_BUTT));
        }
        c.drawCircle(0, 0, 26.5f, Paint(acc));
        c.drawCircle(0, 0, 25, Paint(0xFF0B1A1F));
    }
    c.restore();
}

void mapMarkerArrow(Canvas& c, int fam, bool night, float sc, bool arrow, float deg) {
    (void)night;
    uint32_t lite, dark, edge;
    mapArrowColors(fam, lite, dark, edge);
    c.save(); c.scale(sc, sc);
    if (!arrow) {                                                      // Kurs unbekannt: nur ein Punkt auf der Basis
        c.drawCircle(0, 0, 8.5f, Paint(0xFFFFFFFF));
        c.drawCircle(0, 0, 6, Paint(lite));
        c.restore();
        return;
    }
    c.rotate(deg);
    Path a; a.moveTo(0, -24); a.lineTo(17, 17); a.lineTo(0, 9); a.lineTo(-17, 17); a.close();
    c.drawPath(a, Paint::strokeP(edge, 7.4f, CAP_ROUND, JOIN_ROUND));       // dunkle Einfassung
    c.drawPath(a, Paint::strokeP(0xFFFFFFFF, 4, CAP_ROUND, JOIN_ROUND));    // weisser Rand 2 RP
    Path l; l.moveTo(0, -24); l.lineTo(-17, 17); l.lineTo(0, 9); l.close();
    Path r; r.moveTo(0, -24); r.lineTo(17, 17); r.lineTo(0, 9); r.close();
    c.drawPath(l, Paint(lite));
    c.drawPath(r, Paint(dark));
    Path h; h.moveTo(0, -18); h.lineTo(-5.5f, -2); h.lineTo(0, -4); h.close();    // Lichtkante der Facette
    c.drawPath(h, Paint(mapAlpha(0xFFFFFFFFu, 0.45f)));
    c.restore();
}

void mapMarkerLost(Canvas& c, const MapLook& L, float sc) {
    c.save(); c.scale(sc, sc);
    c.drawCircle(0, 0, 17, Paint::strokeP(L.night ? 0xFF0B0E12 : 0xFFFFFFFF, 7, CAP_BUTT));
    c.drawCircle(0, 0, 17, Paint::strokeP(L.night ? 0xFFB6BDCB : 0xFF606573, 3.5f, CAP_BUTT));
    c.restore();
}

}  // namespace k706
