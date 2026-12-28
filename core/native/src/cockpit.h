// Cockpit-Designs Amethyst, Clubsport und Porzellan (Port von Cockpit.java, Astra-Spezifikation v2.5.13).
// Keine Datenlogik: Messwerte, Warnzustaende und Freigaben kommen fertig vom Painter (genau ein LimitState je Bild).
#pragma once
#include <memory>
#include <string>
#include "flow.h"
#include "gfx.h"
#include "pal.h"
#include "style.h"
#include "ui.h"

namespace k706 {

/** v2.9 Maxim-Token (Astra, Maxim-Tokens.json und Abschnitt 03), je Licht explizit. */
struct MaximTok {
    uint32_t text, text2, accent, track, tick, divider, digit, needle, needleRim, inactive, tileIcon, tileInk, edge, inner, gridH, gridV, dockLine;
    uint32_t rail[4], tach[3], line[2], dock[2], ground[5], mid[3], side[3], reserve[2];
};

class Cockpit {
  public:
    Cockpit(Gfx& g, Fonts& f, int style, bool night, const Pal& pal, const std::string& version);
    const int style; const bool night; const int fontGen; const Pal pal;
    uint32_t cText, cSub, cLine, cAcc, cDot, cTrack;
    static float u(float kmh) { return std::max(0.f, std::min(1.f, kmh / 180.f)); }
    void drawStatic(Canvas& c);
    void drawAccent(Canvas& c);
    void band(Canvas& c, const Texture* accent, bool valid, float kmh, bool over, int limit, int measured, bool strong, uint32_t warn, uint32_t ring);
    void scaleLabels(Canvas& c, int reached);
    void speed(Canvas& c, int v, bool gps, bool strongOver, uint32_t warn, bool over);
    void sign(Canvas& c, int L, int excess, bool strong, uint32_t warn, bool held, bool zone, uint32_t ok);
    void rpm(Canvas& c, bool valid, int rpm);
    void temp(Canvas& c, bool ok, float t);
    void tank(Canvas& c, int litres, float frac);
    /** v2.14 (Chris): Maxim zeigt den Tank als Fluessigkeit wie Eigen (Painter::liquidFill mit derselben Schwapp-Physik).
     *  Der Painter zeichnet die Fluessigkeit VOR tank(); tank() zeichnet danach Rand und Literzahl. Sonst nullptr. */
    struct Vessel { Path clip; float l, t, r, b; Shader liq; uint32_t surface; };
    const Vessel* vessel() const { return style == ST_MAXIM ? &mxVessel : nullptr; }
    float histX() const { return 56; }
    float histW() const { return style == ST_PORZELLAN ? 304.f : 300.f; }
    void history(Canvas& c, int64_t nowE, const int64_t* hT, const float* hV, int n, float gapMax, bool fresh);
    void load(Canvas& c, bool ok, int nm, int kw, float tq, float maxTq, bool bar, uint32_t schub);
    void clock(Canvas& c, const std::string& s);
    void status(Canvas& c, float volt, uint32_t hint, bool wifi, bool vpn, bool gnss);
    void course(Canvas& c, float bearing);
    void tileOverlay(Canvas& c, int i, float a);
    void preview(Canvas& c, bool logo);
    /** v2.9 Maxim: Drehzahlbogen um die Geschwindigkeit (rpmVis, stetig); andere Designs: nichts. */
    void tach(Canvas& c, bool valid, float rpm);
    void icon(Canvas& c, int id, float x, float y, float d, uint32_t color, float w);
    /** v2.7 Flow: Band- und Lastbalken-Geometrie dieses Designs. */
    FlowRail flowRail() const { FlowRail r; r.rail = &rail; r.width = style == ST_AMETHYST || style == ST_MAXIM ? 10.f : style == ST_CLUBSPORT ? 20.f : 16.f; return r; }
    FlowBar flowBar() const;
  private:
    // Maxim hat zwei explizite Paletten (Astra Rev. 02) und keine automatische Umfaerbung
    uint32_t col(uint32_t argb) const { return style == ST_MAXIM ? argb : cockpitColor(style, night, argb); }
    const Face& base(bool bold) const;
    const Face& barlow() const { return F.face[F_BARLOW_B]; }
    void text(Canvas& c, const std::string& s, float x, float y, float size, uint32_t color, const Face& f, int align, float spacing, float scale);
    void text(Canvas& c, const std::string& s, float x, float y, float size, uint32_t color, bool bold, int align, float spacing) {
        text(c, s, x, y, size, color, base(bold), align, spacing, 1.f);
    }
    float measure(Canvas& c, const std::string& s, float size, const Face& f, float spacing);
    void fill(Canvas& c, const Path& p, uint32_t color, const Shader* sh);
    void stroke(Canvas& c, const Path& p, uint32_t color, const Shader* sh, float w, Cap cap);
    void line(Canvas& c, float x1, float y1, float x2, float y2, float w, uint32_t color, const Shader* sh = nullptr, Cap cap = CAP_BUTT);
    void rect(Canvas& c, float x, float y, float w, float h, float r, uint32_t color, const Shader* sh);
    void rectStroke(Canvas& c, float x, float y, float w, float h, float r, uint32_t color, const Shader* sh, float lw);
    void dot(Canvas& c, float x, float y, float r, uint32_t color);
    void ring(Canvas& c, float x, float y, float r, uint32_t color, float lw);
    void haze(Canvas& c, float x, float y, float rx, float ry, uint32_t color);
    void bandStroke(Canvas& c, float from, float to, float dy, uint32_t color, const Shader* sh, float w, Cap cap);
    void amethystTick(Canvas& c, int i, uint32_t color);
    void amethystStatic(Canvas& c);
    void side(Canvas& c, bool flip);
    void ribbon(Path& p, float t);
    void clubsportStatic(Canvas& c);
    void blip(Canvas& c, float x, float y, float h, uint32_t color);
    void porzellanStatic(Canvas& c);
    void tileFace(Canvas& c, int i);
    void loadStatic(Canvas& c);
    void numberUnit(Canvas& c, const std::string& s, float x, float y, float size, uint32_t color, const Face& f, float track,
                    const char* unit, float ux, float uy, float usize, float utrack, float limit);
    void buildGeometry();
    void buildHistory(int n, bool limitCtl);
    void paintHistory(Canvas& c, int n, bool fresh);
    void historyReference(Canvas& c);
    void slantedClip(float m, float n);
    float histY() const { return style == ST_AMETHYST ? 375.f : style == ST_CLUBSPORT ? 390.f : style == ST_MAXIM ? 383.f : 380.f; }
    float histH() const { return style == ST_PORZELLAN ? 94.f : style == ST_MAXIM ? 91.f : 88.f; }
    // ---- v2.9 Maxim (cockpit_maxim.cpp)
    void maximInit();
    void maximStatic(Canvas& c);
    void maximGround(Canvas& c);
    void maximStripes(Canvas& c, float x, float y, float h);
    void maximPoly(Path& p, float lo, float hi, float inside, float outside) const;
    void maximBand(Canvas& c, const Texture* accent, bool valid, float kmh, bool over, int limit, int measured, bool strong, uint32_t warn, uint32_t ring);
    void maximScale(Canvas& c, int reached);
    void maximRpm(Canvas& c, const std::string& s, uint32_t color);
    void maximTemp(Canvas& c, bool ok, const std::string& s);
    void maximTank(Canvas& c, int litres, float frac);
    void maximLoad(Canvas& c, bool ok, const std::string& n, const std::string& k, float tq, float maxTq, bool bar, uint32_t schub);
    void maximTile(Canvas& c, int i);
    const MaximTok* mx = nullptr;
    Path mxRail, mxInner, mxSegs, mxSeg[70], mxGroup[7], mxPart, mxTab, mxTicks;
    Shader mxTachSh, mxLineSh, mxDockSh[4];
    Vessel mxVessel;
    TexRef mxCircuit;
    float mxTip[8][4];                  // Skalenstriche P(k/7,12)->P(k/7,19)
    float mxDigit[8][2];                // Ziffermitte P(k/7,34) + (0,7)
    float mxLabelW[4] = {};             // Dock-Beschriftungsbreiten
    float mxVerW = 0;
    std::string mxRpmS, mxTempS, mxTankS, mxNmS, mxKwS;   // Messung nur bei geaendertem Text
    float mxRpmW = 0, mxTempW = 0, mxDegW = 0, mxTankW = 0, mxNmW = 0, mxKwW = 0;

    Gfx& g; Fonts& F;
    std::string versionText;
    Rail rail;
    uint32_t cNeedle, cNeedleRim, cPorcelainOuter, cPorcelainMid, cPorcelainCore;
    Path icons[I_COUNT]; bool hasIcon[I_COUNT] = {};
    Path videoPlay, blades, pointerPath, blockPath, tankBlock, tankBlocks, needle, capsule, porcelainBar, clipPoly, tilePath[4];
    Shader bandShader, histFill, histStroke, loadShader, tankShader, tankFillShader;
    bool hasHistStroke = false;
    TexRef pattern;
    uint32_t tankTrack = 0, tankTrackDim = 0, tankRim = 0, tankRimDim = 0;
    float px[512], py[512]; bool brk[512];
    // Verlaufs-Cache
    bool hcValid = false; int64_t hcNow = 0, hcFirst = 0, hcLast = 0; int hcN = 0, hcSeg = 0; float hcGap = 0;
    std::vector<Path> hcCurve, hcArea; std::vector<int> hcDot;
    // Textcaches
    int nmShown = MISSING_I, kwShown = MISSING_I, deltaShown = -1, rpmShown = MISSING_I, tempShown = MISSING_I, voltShown = MISSING_I, courseShown = -1;
    std::string nmText = "—", kwText = "—", deltaText, rpmText, tempText, voltText, courseText, spMeasured; float spInkL = 0, spInkR = 0, spInkW = 0;
    static const int MISSING_I = (int)0x80000000;
};

std::string numStr(int v);              // Cockpit.num: Minus als U+2212
std::string fmtGerman1(float v);        // "%.1f" mit Komma
std::string fmtGroup(int v);            // "%,d" mit Punkt
std::string minusSign(std::string s);   // '-' -> '−'

}  // namespace k706
