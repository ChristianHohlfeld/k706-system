// Zeichenschicht (v2.6 nativ): Teilmenge von android.graphics.Canvas auf OpenGL ES 3.
//  - Fuellungen: konvex direkt, sonst Stencil-Nicht-Null + Deckflaeche; Striche: Dreiecke, durchscheinend per Stencil
//  - Kantenglaettung ueber MSAA (Fenster 4x, Ebenen-FBOs bis 8x), Text ueber den Glyphen-Atlas
//  - Farbverlaeufe linear/radial, Muster, weiche Schatten (analytisch), Texturen; Clip: Rechteck (Scissor) + ein Pfad (Stencil)
#pragma once
#include <GLES3/gl3.h>
#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include "font.h"
#include "k706.h"
#include "path.h"

namespace k706 {

struct Texture {
    GLuint id = 0; int w = 0, h = 0; bool flipY = false;   // flipY: aus einem FBO (Zeile 0 = unten)
    uint32_t gen = 0;                                      // v2.15: Inhaltsstand (Bildvergleich), steigt bei jedem Zeichnen/Hochladen
    GLuint fbo = 0, msFbo = 0, msColor = 0, msDepth = 0; int samples = 0;
    ~Texture();
    void release();
};
using TexRef = std::shared_ptr<Texture>;

struct Shader {
    enum Kind { LINEAR, RADIAL, PATTERN } kind = LINEAR;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0, r = 0;     // linear: Punkte; radial: Mitte x0,y0, Radius r
    int n = 0; uint32_t colors[8] = {}; float pos[8] = {};
    Mat local;                                        // setLocalMatrix
    TexRef tex;                                       // Muster (REPEAT)
    static Shader linear(float x0, float y0, float x1, float y1, std::initializer_list<uint32_t> cs);
    static Shader radial(float cx, float cy, float r, uint32_t c0, uint32_t c1);
};

enum Xfer { XF_SRC_OVER, XF_CLEAR };

struct Paint {
    uint32_t color = 0xFF000000;      // ARGB, nicht vormultipliziert; mit Shader: nur Alpha moduliert
    bool stroke = false;
    float width = 0;
    Cap cap = CAP_BUTT; Join join = JOIN_MITER; float miter = 4;
    const Shader* shader = nullptr;
    Xfer xfer = XF_SRC_OVER;
    Paint() {}
    explicit Paint(uint32_t c) : color(c) {}
    static Paint fill(uint32_t c) { return Paint(c); }
    static Paint strokeP(uint32_t c, float w, Cap cap = CAP_BUTT, Join j = JOIN_ROUND) { Paint p(c); p.stroke = true; p.width = w; p.cap = cap; p.join = j; return p; }
    Paint& alpha(int a) { color = (color & 0x00FFFFFF) | ((uint32_t)clampv(a, 0, 255) << 24); return *this; }
    Paint& sh(const Shader* s) { shader = s; return *this; }
};

enum Align { AL_LEFT = 0, AL_CENTER = 1, AL_RIGHT = 2 };

struct TextStyle {
    const Face* face = nullptr;
    float size = 12;
    float spacing = 0;   // Buchstabenabstand in px (Android: letterSpacing * size)
    float scaleX = 1;
    Align align = AL_LEFT;
};

class Gfx;

/** Ecke im Vertex-Puffer (20 Bytes). */
struct GfxVertex { float x, y, u, v; uint32_t c; };

/** v2.15 (Strom): aufgezeichneter GL-Befehl einer Leinwand (a..d je nach Befehl, Gleitkommawerte in CanvasScratch::fl). */
struct GlOp { uint32_t op; int32_t a, b, c, d; };

/**
 * v2.6.1: Arbeitsspeicher einer Leinwand (Vertex-Puffer ~80 KiB und Hilfslisten). Liegt in einem Vorrat im Gfx und
 * wird von Bild zu Bild wiederverwendet statt je Canvas neu reserviert (Astra-Verbesserung 1).
 */
struct CanvasScratch {
    std::vector<GfxVertex> verts;
    std::vector<std::vector<Pt>> cs; std::vector<bool> cl; std::vector<Pt> tris;
    std::vector<uint32_t> cps; std::vector<const Font*> fts; std::vector<int> gids; std::vector<float> advs;
    // v2.15: Bildaufzeichnung (Befehle, Uniform-Werte, alle Ecken des Bildes in einem Puffer)
    std::vector<GlOp> ops; std::vector<float> fl; std::vector<GfxVertex> arena;
};

class Canvas;

/** Gemeinsamer GL-Zustand (Programme, Puffer, Atlas) fuer alle Leinwaende eines Kontexts. */
class Gfx {
  public:
    bool init();
    void destroy();
    GlyphAtlas atlas;
    TexRef atlasTex;
    uint32_t atlasGen = ~0u;
    GLuint prog = 0, vao = 0, vbo = 0, markeProg = 0, markeVao = 0; GLint markeNr = -1; uint32_t marke = 0;
    GLint uView, uFlip, uMode, uTex, uM0, uM1, uStops, uPos, uN, uAlpha, uRect, uSig;
    int maxSamples = 4;
    void uploadAtlas();
    /**
     * Zeichenziel (Textur + FBO, bei samples > 1 zusaetzlich MSAA-FBO). v2.6.2: beide FBOs werden geprueft;
     * unvollstaendig -> nullptr und fboError gesetzt (der Renderer schaltet dann auf den Canvas-Rueckfall).
     */
    TexRef makeTarget(int w, int h, int samples);
    /** 2.22.1: zweite Farbtextur gleicher Groesse fuer ein Zeichenziel. tausche() haengt sie anstelle der bisherigen an das
     *  Ziel: Das fertige Bild bleibt in `zwilling` sichtbar, waehrend das Ziel das naechste aufbaut (ein MSAA-Puffer fuer beide). */
    TexRef makeTwin(const Texture& ziel);
    void tausche(Texture* ziel, Texture* zwilling);
    /** Letzter FBO-Fehler (nur Render-Thread; leer = keiner). */
    std::string fboError;
    TexRef makeTexture(int w, int h, const uint32_t* argb, bool repeat, bool filter);
    /** 2.22.7: Kachelmarke auf das fertige Fensterbild, direkt vor jedem Swap. Die GPU des K706 (Mali) schreibt eine Kachel (16 x 16)
     *  nicht, wenn sie der zuletzt gezeichneten gleicht. Auf dem Radio blieb dann in einzelnen Bildpuffern alter oder schwarzer
     *  Inhalt stehen, und das Display wechselte zwischen den Puffern (Flackern). Die Marke aendert je Kachel drei Bildpunkte um
     *  hoechstens vier von 255 Stufen, bei jedem Bild an anderer Stelle (256 Lagen): Keine Kachel gleicht der vorigen, jede wird geschrieben. */
    void kachelmarke(int w, int h);
    static bool hasStencil;
    /** Leinwand-Arbeitsspeicher aus dem Vorrat (nur Render-Thread). */
    CanvasScratch* takeScratch();
    void giveScratch(CanvasScratch* s);
    std::atomic<int> scratchAllocs{0};   // neu angelegte Arbeitsspeicher (Test: bleibt nach dem ersten Bild konstant)
    // ---- v2.15 (Strom): Bildvergleich des Fensters
    /** Neuer Inhaltsstand einer Textur (nach Erzeugen, Hochladen oder Zeichnen hinein). */
    void touch(Texture* t) { if (t) t->gen = ++genCounter; }
    /** Atlas leeren: vorher alle offenen Aufzeichnungen ausfuehren (deren Glyphen stehen noch im alten Atlas). */
    void clearAtlas();
    /** Hash des zuletzt praesentierten Fensterbildes; shownValid = false erzwingt das naechste Bild (Fenster neu, Swap-Fehler). */
    uint64_t shownHash = 0; bool shownValid = false;
    int64_t framesSkipped = 0, framesDrawn = 0;
    std::vector<Canvas*> openCanvases;
    uint32_t genCounter = 0;
  private:
    std::vector<std::unique_ptr<CanvasScratch>> scratchPool;
};

class Canvas {
  public:
    Canvas(Gfx& g, int w, int h, Texture* target);   // target nullptr = aktuelles Fenster (FBO 0)
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    void begin();                    // Ziel binden, Zustand setzen
    void end();                      // Rest zeichnen, ggf. MSAA aufloesen
    /** 2.22.1: end() loest nur die Zeilen y0 bis y1 (von oben) auf; die uebrigen Zeilen der Zieltextur bleiben, wie sie sind.
     *  Damit laesst sich ein Bild ueber mehrere Aufrufe streifenweise aufbauen (je Aufruf ein Streifen, mit clipRect). */
    void resolveRows(int y0, int y1) { rsY0 = y0; rsY1 = y1; }
    int width() const { return W; }
    int height() const { return H; }
    // Zustand
    int save();
    void restore();
    void restoreToCount(int n);
    void translate(float x, float y);
    void scale(float sx, float sy);
    void scale(float sx, float sy, float px, float py);
    void rotate(float deg);
    void concat(const Mat& m);
    const Mat& matrix() const { return st.back().m; }
    void clipRect(float l, float t, float r, float b);
    void clipPath(const Path& p);
    // Zeichnen
    void clear(uint32_t argb);
    /** 2.22.1: aktuellen rechteckigen Ausschnitt (clipRect) deckend fuellen – als Loeschen mit Scissor, ohne Zeichenaufruf.
     *  Nicht fuer Pfad-Ausschnitte (clipPath) und nicht fuer durchsichtige Farben. */
    void fillClip(uint32_t argb);
    void drawColor(uint32_t argb);
    void drawRect(float l, float t, float r, float b, const Paint& p);
    void drawRoundRect(float l, float t, float r, float b, float rx, float ry, const Paint& p);
    void drawCircle(float cx, float cy, float r, const Paint& p);
    void drawOval(float l, float t, float r, float b, const Paint& p);
    void drawLine(float x0, float y0, float x1, float y1, const Paint& p);
    void drawArc(float l, float t, float r, float b, float start, float sweep, bool useCenter, const Paint& p);
    void drawPath(const Path& path, const Paint& p, bool convex = false);
    /** v2.15: Dreiecksliste mit Farbe je Ecke (ARGB, nicht vormultipliziert), logische Koordinaten; n = Ecken (Vielfaches von 3).
     *  Ein Stapel ohne Stencil (Ueberlappungen mischen sich) – fuer Bewegungsspuren und Partikel (ein Draw-Call). */
    void drawTriangles(const float* xy, const uint32_t* argb, int n);
    /** 2.22 (Leistung): fertige Ecken anhaengen – Zielkoordinaten und vormultiplizierte Farbe stehen schon drin (der Karten-
     *  Worker rechnet sie aus); hier nur eine Kopie, keine Rechnung je Ecke. Gleicher Stapel wie drawTriangles. */
    void drawRaw(const GfxVertex* v, int n);
    /** Logischer Punkt -> Zielkoordinate mit der aktuellen Abbildung (fuer vorab gerechnete Ecken). */
    void mapPoint(float x, float y, float& ox, float& oy) const;
    // P3.2: shared RGBA glyph/icon atlas, positions transformed by this canvas.
    void drawAtlas(const Texture* tex, const GfxVertex* v, int n);
    int triangles = 0;
    /** 2.19: konvexes Vieleck (m <= 16 Ecken, logische Koordinaten) einfarbig als Faecher um Ecke 0 – dieselben Ecken in derselben
     *  Reihenfolge wie drawTriangles mit (q0, qi, qi+1), aber jede Ecke nur einmal transformiert und die Farbe einmal
     *  vormultipliziert (Regen-/Schneekapseln). */
    void drawFan(const float* xy, int m, uint32_t argb);
    /** 2.19: gefuellter Kreis, pixelgleich zu drawCircle(cx, cy, r, Paint(argb)) (gleiche Ecken, gleiche Faecherfolge), ohne
     *  Pfadobjekt und Zwischenpuffer (Schneeflocken im Stand). */
    void fillCircle(float cx, float cy, float r, uint32_t argb);
    void drawTexture(const Texture* t, float l, float tp, float r, float b, float alpha = 1, bool filter = true);
    void drawTextureRegion(const Texture* t, float sl, float st_, float sr, float sb, float l, float tp, float r, float b, float alpha);
    /** Kreisausschnitt (cx, cy, rad) des in l..b gezeichneten Bilds um deg im Uhrzeigersinn gedreht noch einmal darueber legen
     *  (Nordzeichen der kleinen Karte: gleiche Textur wie die Platte, kein weiterer Zeichenaufruf). */
    void drawTextureDisc(const Texture* t, float l, float tp, float r, float b, float cx, float cy, float rad, float deg);
    /** Schatten wie Paint.setShadowLayer(radius, dx, dy, color) unter einem Rundrechteck/Kreis. */
    void drawShadowRRect(float l, float t, float r, float b, float rad, float blur, float dx, float dy, uint32_t color);
    // Text
    float measureText(const char* s, const TextStyle& ts);
    void textBounds(const char* s, const TextStyle& ts, float& l, float& t, float& r, float& b);
    void drawText(const char* s, float x, float y, const TextStyle& ts, uint32_t color);
    /** Text, der hoechstens maxW breit ist (sonst mit "…" gekuerzt) – wie Painter.cut. */
    std::string cut(const char* s, float maxW, const TextStyle& ts);
    /** Laufenden Stapel abschliessen (wird aufgezeichnet; ausgefuehrt erst in end()). */
    void flush();
    int drawCalls = 0;
    Gfx& g;
    /**
     * v2.15 (Strom): Fensterbild darf entfallen, wenn es bitgenau dem zuletzt praesentierten entspricht (gleiche Befehle,
     * Ecken, Uniforms, Texturstaende, Groesse). skipped = end() hat nichts ausgefuehrt; frameHash = Hash dieses Bildes.
     */
    bool skippable = false, skipped = false;
    uint64_t frameHash = 0;
    int rsY0 = -1, rsY1 = -1;
    /** Bisher Aufgezeichnetes sofort ausfuehren (z. B. vor dem Leeren des Atlas); das Bild ist danach nicht mehr ueberspringbar. */
    void commit();
  private:
    using V = GfxVertex;
    struct State { Mat m; float cl, ct, cr, cb; int clipId; std::shared_ptr<Path> clipPath; Mat clipM; };
    enum Mode { M_SOLID = 0, M_TEX = 1, M_GLYPH = 2, M_LINEAR = 3, M_RADIAL = 4, M_PATTERN = 5, M_SHADOW = 6, M_ATLAS = 7 };
    void setBatch(int mode, const Texture* tex, int stencil, Xfer xf);
    void applyScissor();
    void applyClipPath();
    void emitTris(const std::vector<Pt>& tris, uint32_t pm);
    void paintTris(const std::vector<Pt>& tris, const Paint& p, bool overlapping, bool nonzeroFan, float bl, float bt, float br, float bb);
    void setPaintUniforms(const Paint& p, int& mode, const Texture*& tex);
    void pushQuad(float l, float t, float r, float b, float u0, float v0, float u1, float v1, uint32_t c);
    void layout(const char* s, const TextStyle& ts, std::vector<uint32_t>& cps, std::vector<const Font*>& fs, std::vector<int>& gids, std::vector<float>& adv);
    float tol() const;
    int W, H;
    Texture* target;
    CanvasScratch* sc;
    std::vector<State> st;
    std::vector<V>& verts;
    int curMode = -1; GLuint curTex = 0; int curStencil = -1; Xfer curXf = XF_SRC_OVER;
    // v2.15 Aufzeichnung
    bool open = false, noSkip = false; int segs = 0;
    void op(uint32_t o, int32_t a = 0, int32_t b = 0, int32_t c = 0, int32_t d = 0) { ops.push_back({o, a, b, c, d}); }
    void opF(uint32_t o, GLint loc, const float* v, int n, int vec = 0);
    void replay();
    void reset();
    uint64_t hashFrame() const;
    int appliedClip = 0, clipCounter = 0;
    bool scissorDirty = true;
    std::vector<std::vector<Pt>>& cs; std::vector<bool>& cl; std::vector<Pt>& tris;
    std::vector<uint32_t>& cps; std::vector<const Font*>& fts; std::vector<int>& gids; std::vector<float>& advs;
    std::vector<GlOp>& ops; std::vector<float>& fl; std::vector<GfxVertex>& arena;
};

uint32_t premul(uint32_t argb, float alphaMul = 1);

}  // namespace k706
