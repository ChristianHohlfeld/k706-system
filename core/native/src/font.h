// Schriften (v2.6 nativ): TrueType-Leser (glyf/loca/cmap 4+12/hmtx, zusammengesetzte Glyphen), exakter
// Flaechen-Rasterizer (Abdeckung je Pixel) und Glyphen-Atlas (R8-Textur) mit Subpixel-Positionen.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "path.h"

namespace k706 {

class Font {
  public:
    static std::shared_ptr<Font> load(std::vector<uint8_t> bytes, const char* name);
    int glyph(uint32_t cp) const;              // 0 = fehlt
    float advance(int gid) const;              // Font-Einheiten
    bool box(int gid, float& x0, float& y0, float& x1, float& y1) const;   // Font-Einheiten, y nach oben
    void outline(int gid, Path& out, float scaleX, float scaleY, float ox, float oy) const;   // Pixel, y nach unten
    int upem = 1000;
    std::string name;
  private:
    bool parse();
    void outlineRec(int gid, Path& out, const float m[6], int depth) const;
    uint16_t u16(size_t o) const { return o + 2 <= data.size() ? (uint16_t)(data[o] << 8 | data[o + 1]) : 0; }
    int16_t s16(size_t o) const { return (int16_t)u16(o); }
    uint32_t u32(size_t o) const { return o + 4 <= data.size() ? (uint32_t)data[o] << 24 | data[o + 1] << 16 | data[o + 2] << 8 | data[o + 3] : 0; }
    bool glyfRange(int gid, size_t& off, size_t& len) const;
    std::vector<uint8_t> data;
    size_t glyf = 0, loca = 0, hmtx = 0, cmap4 = 0, cmap12 = 0;
    int numGlyphs = 0, numHM = 0; bool longLoca = false;
};
using FontRef = std::shared_ptr<Font>;

/** Schriftschnitt: Kette aus Hauptschrift und Ausweichschriften (fehlende Zeichen). */
struct Face {
    std::vector<FontRef> chain;
    float zoom = 1;                // Groesse gegen die Vorlage (breite Schrift im Platz einer schmalen)
    bool valid() const { return !chain.empty() && chain[0]; }
    /** Zeichen -> (Schrift, Glyph). Fehlt es ueberall: Schrift 0, Glyph 0. */
    void lookup(uint32_t cp, const Font*& f, int& gid) const;
};

/** UTF-8 -> Codepunkte. */
void utf8Decode(const char* s, std::vector<uint32_t>& out);
std::string utf8Encode(uint32_t cp);

/** Glyphen-Atlas auf der CPU (Upload erledigt der Renderer ueber dirty-Rechtecke). */
struct GlyphSlot { int x, y, w, h; float left, top; bool empty; };

class GlyphAtlas {
  public:
    static const int SIZE = 2048;
    GlyphAtlas() : pix(SIZE * SIZE, 0) {}
    /** Glyph in Pixelgroesse sx/sy (em in px) und Subpixel-Versatz holen bzw. rastern. nullptr = Atlas voll. */
    const GlyphSlot* get(const Font* f, int gid, float sx, float sy, int subX);
    void clear();
    float usage() const { return (float)(shelfY + shelfH) / SIZE; }
    std::vector<uint8_t> pix;
    int dirtyY0 = SIZE, dirtyY1 = 0;   // geaenderte Zeilen seit dem letzten Upload
    uint32_t generation = 0;           // steigt bei clear()
  private:
    struct Key { const Font* f; int gid, sx, sy, sub; bool operator==(const Key& o) const { return f == o.f && gid == o.gid && sx == o.sx && sy == o.sy && sub == o.sub; } };
    struct KeyH { size_t operator()(const Key& k) const { return std::hash<const void*>()(k.f) ^ (size_t)k.gid * 2654435761u ^ (size_t)k.sx * 40503u ^ (size_t)k.sy * 9176u ^ (size_t)k.sub * 7u; } };
    std::unordered_map<Key, GlyphSlot, KeyH> map;
    int shelfX = 0, shelfY = 0, shelfH = 0;
};

/** Abdeckungs-Rasterizer fuer abgeflachte Konturen (Nicht-Null, ueberlagerte Konturen gekappt). */
void rasterizeCoverage(const std::vector<std::vector<Pt>>& contours, int w, int h, std::vector<float>& acc, uint8_t* out, int stride);

}  // namespace k706
