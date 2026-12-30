// Vektorpfade wie android.graphics.Path (Teilmenge): Befehle in lokalen Koordinaten, Abflachung zur
// Zeichenzeit passend zur Geraeteskalierung, Strich-Tessellierung (Kappen/Verbindungen) und SVG-Pfadleser.
#pragma once
#include <vector>
#include <string>
#include <cstdint>

namespace k706 {

struct Mat {
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;      // x' = a x + c y + e ; y' = b x + d y + f
    static Mat translate(float x, float y) { Mat m; m.e = x; m.f = y; return m; }
    static Mat scale(float sx, float sy) { Mat m; m.a = sx; m.d = sy; return m; }
    static Mat rotateDeg(float deg);
    Mat operator*(const Mat& o) const {   // this nach o: (this * o)(p) = this(o(p))
        Mat r;
        r.a = a * o.a + c * o.b; r.b = b * o.a + d * o.b;
        r.c = a * o.c + c * o.d; r.d = b * o.c + d * o.d;
        r.e = a * o.e + c * o.f + e; r.f = b * o.e + d * o.f + f;
        return r;
    }
    void map(float x, float y, float& ox, float& oy) const { ox = a * x + c * y + e; oy = b * x + d * y + f; }
    Mat inverse() const;
    float maxScale() const;
    bool isTranslateScale() const { return b == 0 && c == 0; }
};

struct Pt { float x, y; };

class Path {
  public:
    enum Op : uint8_t { MOVE, LINE, QUAD, CUBIC, CLOSE };
    void reset() { ops.clear(); pts.clear(); }
    bool empty() const { return ops.empty(); }
    void moveTo(float x, float y);
    void lineTo(float x, float y);
    void rLineTo(float dx, float dy);
    void quadTo(float x1, float y1, float x, float y);
    void cubicTo(float x1, float y1, float x2, float y2, float x, float y);
    void close();
    void addRect(float l, float t, float r, float b);
    void addRoundRect(float l, float t, float r, float b, float rx, float ry, bool ccw = false);
    void addCircle(float cx, float cy, float r, bool ccw = false);
    void addOval(float l, float t, float r, float b, bool ccw = false);
    /** Canvas.drawArc/Path.arcTo: Winkel in Grad, 0 = 3 Uhr, positiv im Uhrzeigersinn (y nach unten). */
    void arcTo(float l, float t, float r, float b, float startDeg, float sweepDeg, bool forceMoveTo);
    void addPath(const Path& p, float dx, float dy);
    void transform(const Mat& m);
    bool bounds(float& l, float& t, float& r, float& b) const;
    /** Abflachen unter Matrix m (Geraetekoordinaten), Toleranz tol px. Ausgabe: Konturen + geschlossen-Flags. */
    void flatten(const Mat& m, float tol, std::vector<std::vector<Pt>>& out, std::vector<bool>& closed) const;
    bool isConvexSingle() const { return convexHint; }
    bool convexHint = false;      // vom Erzeuger gesetzt (Rechteck, Kreis, Rundrechteck)
    std::vector<uint8_t> ops;
    std::vector<float> pts;
  private:
    float lx = 0, ly = 0, sx = 0, sy = 0; bool open = false;
    void ensureMove();
};

/** SVG-Pfadleser (Port von SvgPath.java: M L H V C S Q T A Z, absolut/relativ, Boegen als Kubiken <= 90 Grad). */
bool parseSvg(const char* d, Path& out);

enum Cap { CAP_BUTT, CAP_ROUND, CAP_SQUARE };
enum Join { JOIN_MITER, JOIN_ROUND, JOIN_BEVEL };

/** Strich in Dreiecke (Geraetekoordinaten). width bereits in Geraetepixeln. Ueberlappungen moeglich. */
void strokeTriangles(const std::vector<std::vector<Pt>>& contours, const std::vector<bool>& closed, float width,
                     Cap cap, Join join, float miterLimit, std::vector<Pt>& tris);
/** Fuellung als Faecherdreiecke je Kontur (fuer Stencil-Nicht-Null oder konvexe Direktzeichnung). */
void fanTriangles(const std::vector<std::vector<Pt>>& contours, std::vector<Pt>& tris);
/** 2.19: Kreis wie Path::addCircle + flatten (gleiche Kontrollpunkte, gleiche Unterteilung, gleiches Entdoppeln), aber ohne
 *  Pfad- und Konturpuffer. out braucht hoechstens 801 Punkte; Rueckgabe = Anzahl. */
int circlePolygon(const Mat& m, float cx, float cy, float r, float tol, Pt* out);

}  // namespace k706
