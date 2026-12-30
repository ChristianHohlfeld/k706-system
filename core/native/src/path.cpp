#include "path.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace k706 {

Mat Mat::rotateDeg(float deg) {
    double r = deg * M_PI / 180.0; float c = (float)std::cos(r), s = (float)std::sin(r);
    Mat m; m.a = c; m.b = s; m.c = -s; m.d = c; return m;
}
Mat Mat::inverse() const {
    double det = (double)a * d - (double)b * c;
    Mat r;
    if (std::fabs(det) < 1e-12) return r;
    double id = 1.0 / det;
    r.a = (float)(d * id); r.b = (float)(-b * id); r.c = (float)(-c * id); r.d = (float)(a * id);
    r.e = (float)((c * (double)f - d * (double)e) * id); r.f = (float)((b * (double)e - a * (double)f) * id);
    return r;
}
float Mat::maxScale() const {
    float sx = std::sqrt(a * a + b * b), sy = std::sqrt(c * c + d * d);
    return std::max(sx, sy);
}

void Path::ensureMove() { if (!open) { ops.push_back(MOVE); pts.push_back(lx); pts.push_back(ly); sx = lx; sy = ly; open = true; } }
void Path::moveTo(float x, float y) { ops.push_back(MOVE); pts.push_back(x); pts.push_back(y); lx = sx = x; ly = sy = y; open = true; }
void Path::lineTo(float x, float y) { ensureMove(); ops.push_back(LINE); pts.push_back(x); pts.push_back(y); lx = x; ly = y; }
void Path::rLineTo(float dx, float dy) { lineTo(lx + dx, ly + dy); }
void Path::quadTo(float x1, float y1, float x, float y) {
    ensureMove(); ops.push_back(QUAD); float p[] = {x1, y1, x, y}; pts.insert(pts.end(), p, p + 4); lx = x; ly = y;
}
void Path::cubicTo(float x1, float y1, float x2, float y2, float x, float y) {
    ensureMove(); ops.push_back(CUBIC); float p[] = {x1, y1, x2, y2, x, y}; pts.insert(pts.end(), p, p + 6); lx = x; ly = y;
}
void Path::close() { if (open) { ops.push_back(CLOSE); lx = sx; ly = sy; open = false; } }

void Path::addRect(float l, float t, float r, float b) { moveTo(l, t); lineTo(r, t); lineTo(r, b); lineTo(l, b); close(); }

static const float KAPPA = 0.5522847498f;

void Path::addRoundRect(float l, float t, float r, float b, float rx, float ry, bool ccw) {
    float w = r - l, h = b - t;
    if (w <= 0 || h <= 0) return;
    rx = std::min(std::max(rx, 0.f), w / 2); ry = std::min(std::max(ry, 0.f), h / 2);
    if (rx <= 0 || ry <= 0) {
        if (!ccw) addRect(l, t, r, b);
        else { moveTo(l, t); lineTo(l, b); lineTo(r, b); lineTo(r, t); close(); }
        return;
    }
    float kx = rx * KAPPA, ky = ry * KAPPA;
    if (!ccw) {
        moveTo(l + rx, t); lineTo(r - rx, t);
        cubicTo(r - rx + kx, t, r, t + ry - ky, r, t + ry); lineTo(r, b - ry);
        cubicTo(r, b - ry + ky, r - rx + kx, b, r - rx, b); lineTo(l + rx, b);
        cubicTo(l + rx - kx, b, l, b - ry + ky, l, b - ry); lineTo(l, t + ry);
        cubicTo(l, t + ry - ky, l + rx - kx, t, l + rx, t); close();
    } else {
        moveTo(l + rx, t);
        cubicTo(l + rx - kx, t, l, t + ry - ky, l, t + ry); lineTo(l, b - ry);
        cubicTo(l, b - ry + ky, l + rx - kx, b, l + rx, b); lineTo(r - rx, b);
        cubicTo(r - rx + kx, b, r, b - ry + ky, r, b - ry); lineTo(r, t + ry);
        cubicTo(r, t + ry - ky, r - rx + kx, t, r - rx, t); close();
    }
}

void Path::addOval(float l, float t, float r, float b, bool ccw) {
    float cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2, kx = rx * KAPPA, ky = ry * KAPPA;
    moveTo(r, cy);
    if (!ccw) {
        cubicTo(r, cy + ky, cx + kx, b, cx, b); cubicTo(cx - kx, b, l, cy + ky, l, cy);
        cubicTo(l, cy - ky, cx - kx, t, cx, t); cubicTo(cx + kx, t, r, cy - ky, r, cy);
    } else {
        cubicTo(r, cy - ky, cx + kx, t, cx, t); cubicTo(cx - kx, t, l, cy - ky, l, cy);
        cubicTo(l, cy + ky, cx - kx, b, cx, b); cubicTo(cx + kx, b, r, cy + ky, r, cy);
    }
    close();
}
void Path::addCircle(float cx, float cy, float r, bool ccw) { addOval(cx - r, cy - r, cx + r, cy + r, ccw); }

void Path::arcTo(float l, float t, float r, float b, float startDeg, float sweepDeg, bool forceMoveTo) {
    float cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2;
    double a0 = startDeg * M_PI / 180.0, sw = sweepDeg * M_PI / 180.0;
    float x0 = cx + rx * (float)std::cos(a0), y0 = cy + ry * (float)std::sin(a0);
    if (forceMoveTo || !open) moveTo(x0, y0); else lineTo(x0, y0);
    int n = (int)std::ceil(std::fabs(sw) / (M_PI / 2) - 1e-9); if (n < 1) n = 1;
    double step = sw / n, k = 4.0 / 3.0 * std::tan(step / 4);
    double a = a0;
    for (int i = 0; i < n; i++) {
        double bb = a + step;
        double ca = std::cos(a), sa = std::sin(a), cb = std::cos(bb), sb = std::sin(bb);
        cubicTo(cx + rx * (float)(ca - k * sa), cy + ry * (float)(sa + k * ca),
                cx + rx * (float)(cb + k * sb), cy + ry * (float)(sb - k * cb),
                cx + rx * (float)cb, cy + ry * (float)sb);
        a = bb;
    }
}

void Path::addPath(const Path& p, float dx, float dy) {
    size_t k = 0;
    for (uint8_t op : p.ops) {
        switch (op) {
            case MOVE: moveTo(p.pts[k] + dx, p.pts[k + 1] + dy); k += 2; break;
            case LINE: lineTo(p.pts[k] + dx, p.pts[k + 1] + dy); k += 2; break;
            case QUAD: quadTo(p.pts[k] + dx, p.pts[k + 1] + dy, p.pts[k + 2] + dx, p.pts[k + 3] + dy); k += 4; break;
            case CUBIC: cubicTo(p.pts[k] + dx, p.pts[k + 1] + dy, p.pts[k + 2] + dx, p.pts[k + 3] + dy, p.pts[k + 4] + dx, p.pts[k + 5] + dy); k += 6; break;
            case CLOSE: close(); break;
        }
    }
}

void Path::transform(const Mat& m) {
    for (size_t i = 0; i + 1 < pts.size(); i += 2) { float x, y; m.map(pts[i], pts[i + 1], x, y); pts[i] = x; pts[i + 1] = y; }
    m.map(lx, ly, lx, ly); m.map(sx, sy, sx, sy);
}

bool Path::bounds(float& l, float& t, float& r, float& b) const {
    if (pts.empty()) return false;
    l = r = pts[0]; t = b = pts[1];
    for (size_t i = 0; i + 1 < pts.size(); i += 2) { l = std::min(l, pts[i]); r = std::max(r, pts[i]); t = std::min(t, pts[i + 1]); b = std::max(b, pts[i + 1]); }
    return true;
}

static int segsFor(float dd, float tol) {   // dd = Abweichungsmass in px
    int n = (int)std::ceil(std::sqrt(dd / tol));
    return std::max(1, std::min(n, 200));
}

void Path::flatten(const Mat& m, float tol, std::vector<std::vector<Pt>>& out, std::vector<bool>& closed) const {
    out.clear(); closed.clear();
    std::vector<Pt>* cur = nullptr;
    size_t k = 0;
    Pt last{0, 0};
    auto mp = [&](size_t i) { Pt p; m.map(pts[i], pts[i + 1], p.x, p.y); return p; };
    for (uint8_t op : ops) {
        switch (op) {
            case MOVE: {
                out.emplace_back(); closed.push_back(false); cur = &out.back();
                last = mp(k); cur->push_back(last); k += 2; break;
            }
            case LINE: { Pt p = mp(k); k += 2; if (cur) cur->push_back(p); last = p; break; }
            case QUAD: {
                Pt p1 = mp(k), p2 = mp(k + 2); k += 4;
                float dx = last.x - 2 * p1.x + p2.x, dy = last.y - 2 * p1.y + p2.y;
                int n = segsFor(std::sqrt(dx * dx + dy * dy) * 0.25f * 4, tol);
                for (int i = 1; i <= n; i++) {
                    float t = (float)i / n, u = 1 - t;
                    cur->push_back({u * u * last.x + 2 * u * t * p1.x + t * t * p2.x, u * u * last.y + 2 * u * t * p1.y + t * t * p2.y});
                }
                last = p2; break;
            }
            case CUBIC: {
                Pt p1 = mp(k), p2 = mp(k + 2), p3 = mp(k + 4); k += 6;
                float ax = last.x - 2 * p1.x + p2.x, ay = last.y - 2 * p1.y + p2.y;
                float bx = p1.x - 2 * p2.x + p3.x, by = p1.y - 2 * p2.y + p3.y;
                float dd = std::max(std::sqrt(ax * ax + ay * ay), std::sqrt(bx * bx + by * by)) * 0.75f * 4;
                int n = segsFor(dd, tol);
                for (int i = 1; i <= n; i++) {
                    float t = (float)i / n, u = 1 - t;
                    float a0 = u * u * u, a1 = 3 * u * u * t, a2 = 3 * u * t * t, a3 = t * t * t;
                    cur->push_back({a0 * last.x + a1 * p1.x + a2 * p2.x + a3 * p3.x, a0 * last.y + a1 * p1.y + a2 * p2.y + a3 * p3.y});
                }
                last = p3; break;
            }
            case CLOSE:
                if (cur) { closed.back() = true; if (!cur->empty()) last = cur->front(); }
                cur = nullptr;
                break;
        }
        if (op != MOVE && op != CLOSE && !cur) { // Zeichnen nach close ohne moveTo: neue Kontur ab letztem Punkt
        }
    }
    // doppelte Punkte entfernen
    for (auto& c : out) {
        if (c.size() < 2) continue;
        std::vector<Pt> q; q.reserve(c.size());
        for (auto& p : c) if (q.empty() || std::fabs(p.x - q.back().x) > 1e-4f || std::fabs(p.y - q.back().y) > 1e-4f) q.push_back(p);
        c.swap(q);
    }
}

// ------------------------------------------------------------------ Strich
static void addTri(std::vector<Pt>& t, Pt a, Pt b, Pt c) { t.push_back(a); t.push_back(b); t.push_back(c); }

static void roundFan(std::vector<Pt>& t, Pt c, float r, float a0, float a1) {
    // Faecher von a0 nach a1 (kuerzerer Weg beruecksichtigt Vorzeichen)
    float sweep = a1 - a0;
    int n = std::max(2, (int)std::ceil(std::fabs(sweep) * std::max(r, 1.f) / 2.5f));
    n = std::min(n, 64);
    Pt prev{c.x + r * std::cos(a0), c.y + r * std::sin(a0)};
    for (int i = 1; i <= n; i++) {
        float a = a0 + sweep * i / n;
        Pt p{c.x + r * std::cos(a), c.y + r * std::sin(a)};
        addTri(t, c, prev, p); prev = p;
    }
}

void strokeTriangles(const std::vector<std::vector<Pt>>& contours, const std::vector<bool>& closedV, float width,
                     Cap cap, Join join, float miterLimit, std::vector<Pt>& t) {
    float hw = width / 2;
    if (hw <= 0) hw = 0.5f;   // Haarlinie
    for (size_t ci = 0; ci < contours.size(); ci++) {
        const auto& c = contours[ci];
        bool closed = closedV[ci];
        size_t n = c.size();
        if (n == 0) continue;
        if (n == 1 || (n == 2 && closed && c[0].x == c[1].x && c[0].y == c[1].y)) {
            // Nullstrecke: nur Kappe (rund -> Punkt, eckig -> Quadrat)
            if (cap == CAP_ROUND) roundFan(t, c[0], hw, 0, (float)(2 * M_PI));
            else if (cap == CAP_SQUARE) { Pt p = c[0]; addTri(t, {p.x - hw, p.y - hw}, {p.x + hw, p.y - hw}, {p.x + hw, p.y + hw}); addTri(t, {p.x - hw, p.y - hw}, {p.x + hw, p.y + hw}, {p.x - hw, p.y + hw}); }
            continue;
        }
        size_t segs = closed ? n : n - 1;
        auto P = [&](size_t i) { return c[i % n]; };
        for (size_t i = 0; i < segs; i++) {
            Pt a = P(i), b = P(i + 1);
            float dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-6f) continue;
            float nx = -dy / len * hw, ny = dx / len * hw;
            Pt a0{a.x + nx, a.y + ny}, a1{a.x - nx, a.y - ny}, b0{b.x + nx, b.y + ny}, b1{b.x - nx, b.y - ny};
            if (!closed && cap == CAP_SQUARE) {
                float ex = dx / len * hw, ey = dy / len * hw;
                if (i == 0) { a0.x -= ex; a0.y -= ey; a1.x -= ex; a1.y -= ey; }
                if (i == segs - 1) { b0.x += ex; b0.y += ey; b1.x += ex; b1.y += ey; }
            }
            addTri(t, a0, b0, b1); addTri(t, a0, b1, a1);
        }
        // Verbindungen
        size_t jFrom = closed ? 0 : 1, jTo = closed ? n : n - 1;
        for (size_t i = jFrom; i < jTo; i++) {
            Pt p = P(i), pa = P(i + n - 1), pb = P(i + 1);
            float d1x = p.x - pa.x, d1y = p.y - pa.y, d2x = pb.x - p.x, d2y = pb.y - p.y;
            float l1 = std::sqrt(d1x * d1x + d1y * d1y), l2 = std::sqrt(d2x * d2x + d2y * d2y);
            if (l1 < 1e-6f || l2 < 1e-6f) continue;
            d1x /= l1; d1y /= l1; d2x /= l2; d2y /= l2;
            float cross = d1x * d2y - d1y * d2x, dot = d1x * d2x + d1y * d2y;
            if (std::fabs(cross) < 1e-5f && dot > 0) continue;   // gerade
            // Aussenseite: bei cross > 0 (Rechtskurve im y-unten-System) liegt die Aussenseite links (-n)
            float s = cross > 0 ? -1.f : 1.f;
            Pt o1{p.x - d1y * hw * s, p.y + d1x * hw * s}, o2{p.x - d2y * hw * s, p.y + d2x * hw * s};
            if (join == JOIN_ROUND) {
                float a1 = std::atan2(o1.y - p.y, o1.x - p.x), a2 = std::atan2(o2.y - p.y, o2.x - p.x);
                float sw = a2 - a1;
                while (sw > M_PI) sw -= (float)(2 * M_PI);
                while (sw < -M_PI) sw += (float)(2 * M_PI);
                roundFan(t, p, hw, a1, a1 + sw);
            } else {
                addTri(t, p, o1, o2);   // Fase
                if (join == JOIN_MITER) {
                    float cosHalf = std::sqrt(std::max(0.f, (1 + dot) / 2));
                    if (cosHalf > 1e-4f && 1.f / cosHalf <= miterLimit) {
                        float mx = (o1.x + o2.x) / 2 - p.x, my = (o1.y + o2.y) / 2 - p.y;
                        float ml = std::sqrt(mx * mx + my * my);
                        if (ml > 1e-6f) {
                            float L = hw / cosHalf;
                            Pt tip{p.x + mx / ml * L, p.y + my / ml * L};
                            addTri(t, o1, tip, o2);
                        }
                    }
                }
            }
        }
        if (!closed && cap == CAP_ROUND) {
            Pt a = c[0], b = c[1];
            float ang = std::atan2(b.y - a.y, b.x - a.x);
            roundFan(t, a, hw, ang + (float)(M_PI / 2), ang + (float)(3 * M_PI / 2));
            Pt e = c[n - 1], f = c[n - 2];
            ang = std::atan2(e.y - f.y, e.x - f.x);
            roundFan(t, e, hw, ang - (float)(M_PI / 2), ang + (float)(M_PI / 2));
        }
    }
}

int circlePolygon(const Mat& m, float cx0, float cy0, float rad, float tol, Pt* out) {
    // exakt die Ausdruecke von addCircle -> addOval (im Uhrzeigersinn) und flatten (MOVE, 4 × CUBIC, CLOSE)
    const float l = cx0 - rad, t = cy0 - rad, r = cx0 + rad, b = cy0 + rad;
    const float cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2, kx = rx * KAPPA, ky = ry * KAPPA;
    const float P[26] = {r, cy,
                         r, cy + ky, cx + kx, b, cx, b,      cx - kx, b, l, cy + ky, l, cy,
                         l, cy - ky, cx - kx, t, cx, t,      cx + kx, t, r, cy - ky, r, cy};
    auto mp = [&](int i) { Pt p; m.map(P[i], P[i + 1], p.x, p.y); return p; };
    int n = 0;
    Pt last = mp(0); out[n++] = last;
    for (int s = 0; s < 4; s++) {
        Pt p1 = mp(2 + 6 * s), p2 = mp(4 + 6 * s), p3 = mp(6 + 6 * s);
        float ax = last.x - 2 * p1.x + p2.x, ay = last.y - 2 * p1.y + p2.y;
        float bx = p1.x - 2 * p2.x + p3.x, by = p1.y - 2 * p2.y + p3.y;
        float dd = std::max(std::sqrt(ax * ax + ay * ay), std::sqrt(bx * bx + by * by)) * 0.75f * 4;
        int ns = segsFor(dd, tol);
        for (int i = 1; i <= ns; i++) {
            float tt = (float)i / ns, u = 1 - tt;
            float a0 = u * u * u, a1 = 3 * u * u * tt, a2 = 3 * u * tt * tt, a3 = tt * tt * tt;
            out[n++] = {a0 * last.x + a1 * p1.x + a2 * p2.x + a3 * p3.x, a0 * last.y + a1 * p1.y + a2 * p2.y + a3 * p3.y};
        }
        last = p3;
    }
    int k = 0;                                                     // doppelte Punkte entfernen (wie flatten)
    for (int i = 0; i < n; i++) if (k == 0 || std::fabs(out[i].x - out[k - 1].x) > 1e-4f || std::fabs(out[i].y - out[k - 1].y) > 1e-4f) out[k++] = out[i];
    return n < 2 ? n : k;
}

void fanTriangles(const std::vector<std::vector<Pt>>& contours, std::vector<Pt>& t) {
    for (const auto& c : contours) {
        if (c.size() < 3) continue;
        for (size_t i = 1; i + 1 < c.size(); i++) addTri(t, c[0], c[i], c[i + 1]);
    }
}

// ------------------------------------------------------------------ SVG
namespace {
struct SvgP {
    const char* s; size_t i = 0, n;
    explicit SvgP(const char* d) : s(d), n(strlen(d)) {}
    void skip() { while (i < n && (s[i] == ' ' || s[i] == ',' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++; }
    bool num(float& out) {
        skip(); size_t st = i;
        if (i < n && (s[i] == '-' || s[i] == '+')) i++;
        bool dot = false, dig = false;
        while (i < n) { char c = s[i]; if (c >= '0' && c <= '9') { dig = true; i++; } else if (c == '.' && !dot) { dot = true; i++; } else break; }
        if (i < n && (s[i] == 'e' || s[i] == 'E')) { i++; if (i < n && (s[i] == '-' || s[i] == '+')) i++; while (i < n && s[i] >= '0' && s[i] <= '9') i++; }
        if (!dig) return false;
        out = (float)strtod(std::string(s + st, i - st).c_str(), nullptr);
        return true;
    }
    bool flag(bool& f) { skip(); if (i >= n) return false; char c = s[i++]; if (c != '0' && c != '1') return false; f = c == '1'; return true; }
};

double angleOf(double ux, double uy, double vx, double vy) { return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy); }

void svgArc(Path& o, float x1, float y1, float rx, float ry, float rotDeg, bool large, bool sweep, float x2, float y2) {
    if (x1 == x2 && y1 == y2) return;
    if (rx == 0 || ry == 0) { o.lineTo(x2, y2); return; }
    double phi = rotDeg * M_PI / 180.0, cs = std::cos(phi), sn = std::sin(phi);
    double ax = std::fabs(rx), ay = std::fabs(ry);
    double dx = (x1 - x2) / 2.0, dy = (y1 - y2) / 2.0;
    double xp = cs * dx + sn * dy, yp = -sn * dx + cs * dy;
    double lam = xp * xp / (ax * ax) + yp * yp / (ay * ay);
    if (lam > 1) { double r = std::sqrt(lam); ax *= r; ay *= r; }
    double num = ax * ax * ay * ay - ax * ax * yp * yp - ay * ay * xp * xp;
    double den = ax * ax * yp * yp + ay * ay * xp * xp;
    double co = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
    if (large == sweep) co = -co;
    double cxp = co * ax * yp / ay, cyp = -co * ay * xp / ax;
    double ccx = cs * cxp - sn * cyp + (x1 + x2) / 2.0, ccy = sn * cxp + cs * cyp + (y1 + y2) / 2.0;
    double t1 = angleOf(1, 0, (xp - cxp) / ax, (yp - cyp) / ay);
    double dt = angleOf((xp - cxp) / ax, (yp - cyp) / ay, (-xp - cxp) / ax, (-yp - cyp) / ay);
    if (!sweep && dt > 0) dt -= 2 * M_PI; else if (sweep && dt < 0) dt += 2 * M_PI;
    int nn = (int)std::ceil(std::fabs(dt) / (M_PI / 2) - 1e-9); if (nn < 1) nn = 1;
    double step = dt / nn, k = 4.0 / 3.0 * std::tan(step / 4), a = t1;
    auto mapP = [&](double ux, double uy, float& X, float& Y) {
        double x = ux * ax, y = uy * ay;
        X = (float)(cs * x - sn * y + ccx); Y = (float)(sn * x + cs * y + ccy);
    };
    for (int j = 0; j < nn; j++) {
        double b = a + step, ca = std::cos(a), sa = std::sin(a), cb = std::cos(b), sb = std::sin(b);
        float q[6];
        mapP(ca - k * sa, sa + k * ca, q[0], q[1]);
        mapP(cb + k * sb, sb - k * cb, q[2], q[3]);
        if (j == nn - 1) { q[4] = x2; q[5] = y2; } else mapP(cb, sb, q[4], q[5]);
        o.cubicTo(q[0], q[1], q[2], q[3], q[4], q[5]);
        a = b;
    }
}
}  // namespace

bool parseSvg(const char* d, Path& o) {
    SvgP p(d);
    float cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;
    char cmd = 0, prev = 0;
    auto isL = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    while (true) {
        p.skip();
        if (p.i >= p.n) break;
        char ch = p.s[p.i];
        if (isL(ch)) { cmd = ch; p.i++; }
        else if (cmd == 0) return false;
        else if (cmd == 'M') cmd = 'L';
        else if (cmd == 'm') cmd = 'l';
        bool rel = cmd >= 'a' && cmd <= 'z';
        float ox = rel ? cx : 0, oy = rel ? cy : 0;
        char U = rel ? (char)(cmd - 32) : cmd;
        float a1, a2, a3, a4, a5, a6;
        switch (U) {
            case 'M': if (!p.num(a1) || !p.num(a2)) return false; cx = ox + a1; cy = oy + a2; sx = cx; sy = cy; o.moveTo(cx, cy); lcx = cx; lcy = cy; break;
            case 'L': if (!p.num(a1) || !p.num(a2)) return false; cx = ox + a1; cy = oy + a2; o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
            case 'H': if (!p.num(a1)) return false; cx = ox + a1; o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
            case 'V': if (!p.num(a1)) return false; cy = oy + a1; o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
            case 'C': {
                if (!p.num(a1) || !p.num(a2) || !p.num(a3) || !p.num(a4) || !p.num(a5) || !p.num(a6)) return false;
                float x1 = ox + a1, y1 = oy + a2, x2 = ox + a3, y2 = oy + a4; cx = ox + a5; cy = oy + a6;
                o.cubicTo(x1, y1, x2, y2, cx, cy); lcx = x2; lcy = y2; break;
            }
            case 'S': {
                bool c = prev && strchr("CcSs", prev);
                float x1 = c ? 2 * cx - lcx : cx, y1 = c ? 2 * cy - lcy : cy;
                if (!p.num(a3) || !p.num(a4) || !p.num(a5) || !p.num(a6)) return false;
                float x2 = ox + a3, y2 = oy + a4; cx = ox + a5; cy = oy + a6;
                o.cubicTo(x1, y1, x2, y2, cx, cy); lcx = x2; lcy = y2; break;
            }
            case 'Q': {
                if (!p.num(a1) || !p.num(a2) || !p.num(a3) || !p.num(a4)) return false;
                float x1 = ox + a1, y1 = oy + a2; cx = ox + a3; cy = oy + a4;
                o.quadTo(x1, y1, cx, cy); lcx = x1; lcy = y1; break;
            }
            case 'T': {
                bool q = prev && strchr("QqTt", prev);
                float x1 = q ? 2 * cx - lcx : cx, y1 = q ? 2 * cy - lcy : cy;
                if (!p.num(a3) || !p.num(a4)) return false;
                cx = ox + a3; cy = oy + a4;
                o.quadTo(x1, y1, cx, cy); lcx = x1; lcy = y1; break;
            }
            case 'A': {
                bool lg, sw;
                if (!p.num(a1) || !p.num(a2) || !p.num(a3) || !p.flag(lg) || !p.flag(sw) || !p.num(a4) || !p.num(a5)) return false;
                float x = ox + a4, y = oy + a5;
                svgArc(o, cx, cy, a1, a2, a3, lg, sw, x, y);
                cx = x; cy = y; lcx = cx; lcy = cy; break;
            }
            case 'Z': o.close(); cx = sx; cy = sy; lcx = cx; lcy = cy; break;
            default: return false;
        }
        prev = cmd;
    }
    return true;
}

}  // namespace k706
