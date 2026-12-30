// v2.19 Streckenkarte, 2.21 Streckenkarte v2 (Astra 30.12.2026): Fahrtgeometrie, Live-Ring und gemeinsamer Kartenrenderer
// fuer Uebersicht und Grossansicht. Zeichnen in Rasterpunkten (1024 × 576, der Aufrufer skaliert einmal um 1,25).
// Reihenfolge (Astra §3): Grund mit Raster, Strassen, Randabblendung, Spur (Licht, Schatten, Saum, Kern, Reflex,
// Richtungswinkel), Lueckenenden, Start/Ende bzw. Fahrzeugmarke, danach feste Beschriftung, Rahmen und Legende.
// Welt nur ueber save/clip/Transform/restore.
#include "tripmap.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include "k706.h"
#include "painter.h"
#include "flow.h"
#include "mapstyle.h"

namespace k706 {

// ================================================================== Geometriepakete
std::shared_ptr<TripGeo> tripGeoMake(int req, const std::string& id, int flags, int64_t durMs, double totalKm,
                                     const std::vector<GeoIn>& in, const LocalPlane* keepPlane) {
    auto g = std::make_shared<TripGeo>();
    g->req = req; g->id = id; g->flags = flags; g->durMs = durMs; g->totalKm = totalKm;
    if ((flags & TG_GPSOFF) && !(flags & TG_ENDPOINTS)) return g;           // Aufzeichnung ohne GPS: keine Punkte verwenden
    double la, lo;
    if (keepPlane && keepPlane->ok) {
        g->plane = *keepPlane;
        // weit vom Ursprung (> 40 km): beide Schichten zusammen neu bezogen (Painter erkennt den neuen Ursprung)
        for (auto it = in.rbegin(); it != in.rend(); ++it) {
            if (!std::isfinite(it->lat)) continue;
            if (geoDist(it->lat, it->lon, keepPlane->lat0, keepPlane->lon0) > 40000) g->plane.ok = false;
            break;
        }
    }
    if (!g->plane.ok && geoCenter(in, la, lo)) g->plane.set(la, lo);
    if (!g->plane.ok) return g;
    g->track = geoBuild(in, g->plane);
    g->info = geoClassify(g->track, durMs, (flags & TG_LIVE) ? -1 : totalKm, (flags & TG_LIVE) != 0, (flags & TG_DAMAGED) != 0,
                          (flags & TG_ENDPOINTS) != 0);
    return g;
}

TripLive& TripLive::get() { static TripLive* l = new TripLive(); return *l; }

int TripLive::ringSize() { std::lock_guard<std::mutex> g(mu); return (int)ring.size(); }

int TripLive::openSize() { std::lock_guard<std::mutex> g(mu); return (int)all.size(); }

void TripLive::close() {
    std::lock_guard<std::mutex> g(mu);
    if (openId.empty() && all.capacity() == 0) return;                   // 1 Hz ohne offene Fahrt: nichts zu tun
    openId.clear(); all.clear(); all.shrink_to_fit();
}

std::shared_ptr<TripGeo> TripLive::rebuild() {
    auto g = tripGeoMake(openReq, openId, openFlags, openDur, -1, all, &plane);
    if (g->plane.ok) plane = g->plane;
    g->fixAt = lastFixAt; g->gpsKmh = lastKmh; g->seq = ++seq;
    return g;
}

std::shared_ptr<TripGeo> TripLive::open(int req, const std::string& id, int flags, int64_t durMs, double totalKm, std::vector<GeoIn> in) {
    std::lock_guard<std::mutex> g(mu);
    if (!(flags & TG_LIVE)) {
        openId.clear(); all.clear();
        auto r = tripGeoMake(req, id, flags, durMs, totalKm, in);
        r->seq = ++seq;
        return r;
    }
    openId = id; openReq = req; openFlags = flags; openDur = durMs; plane = LocalPlane();
    all = std::move(in);
    int32_t last = INT32_MIN;
    for (const GeoIn& p : all) last = std::max(last, p.ms);
    if (id == ringId) {                                                   // Live-Anhang jenseits der Uebergabemarke, je Punkt einmal
        bool first = true;
        for (const GeoIn& p : ring) if (p.ms > last) {
            GeoIn q = p;
            if (first && !all.empty() && (q.flags & GI_BREAK) == 0 && q.ms - last > 3000) q.flags |= GI_BREAK;
            all.push_back(q); last = q.ms; first = false;
        }
    } else { lastFixAt = 0; lastKmh = NAN; }
    if (!all.empty()) openDur = std::max<int64_t>(openDur, all.back().ms);
    return rebuild();
}

std::shared_ptr<TripGeo> TripLive::fix(const std::string& id, const GeoIn& f, int64_t fixAt, bool gpsOn, bool build) {
    std::lock_guard<std::mutex> g(mu);
    if (id != ringId) { ring.clear(); ringId = id; lastFixAt = 0; lastKmh = NAN; }
    if (!gpsOn) {                                                         // GPS-Abschaltung: Puffer sofort verwerfen
        ring.clear(); lastFixAt = 0; lastKmh = NAN;
        if (id == openId) { all.clear(); openFlags |= TG_GPSOFF; return build ? rebuild() : nullptr; }
        return nullptr;
    }
    if (!ring.empty() && f.ms <= ring.back().ms) return nullptr;          // gleiche Fixzeit nicht erneut als Bewegung werten
    ring.push_back(f);
    if (ring.size() > 180) ring.pop_front();
    bool fresh = std::isfinite(f.lat);
    if (fresh) { lastFixAt = fixAt; lastKmh = f.kmh; } else lastKmh = NAN;
    if (id != openId) return nullptr;
    openFlags &= ~TG_GPSOFF;
    if (all.empty() || f.ms > all.back().ms) all.push_back(f);
    openDur = std::max<int64_t>(openDur, f.ms);
    return build ? rebuild() : nullptr;                                   // verdeckt: kein Aufbau, kein Bild (K2)
}

std::shared_ptr<TripMapState::Thumb> tripThumbParse(const std::string& s) {
    auto t = std::make_shared<TripMapState::Thumb>();
    size_t a = 0;
    if (s.size() > 1 && s[0] == 'm') {
        size_t e = s.find(';');
        t->ext = (float)strtod(s.c_str() + 1, nullptr);
        if (e != std::string::npos && e + 2 < s.size() && s[e + 1] == 'p') { t->partial = s[e + 2] == '1'; size_t e2 = s.find(';', e + 1); a = e2 == std::string::npos ? s.size() : e2 + 1; }
        else a = e == std::string::npos ? s.size() : e + 1;
    }
    std::vector<float> cur;
    const char* p = s.c_str() + a; const char* end = s.c_str() + s.size();
    while (p < end) {
        if (*p == '|') { if (!cur.empty()) t->segs.push_back(cur); cur.clear(); p++; continue; }
        if (*p == ' ') { p++; continue; }
        char* q; float x = strtof(p, &q);
        if (q == p || *q != ',') { p++; continue; }
        float y = strtof(q + 1, &q);
        cur.push_back(x); cur.push_back(y);
        p = q;
    }
    if (!cur.empty()) t->segs.push_back(cur);
    return t;
}

// ================================================================== Gestaltung (2.21 Streckenkarte v2, Astra 30.12.2026)
namespace {
const char* const DASH = "\xE2\x80\x94";
const char* const OSM = "\xC2\xA9 OpenStreetMap contributors";
/** Kartenform (Astra §2): Apex Radius 15, Maxim zwei gegenueberliegende Schraegen 16, Nitro vier Eckschnitte 14. */
Path mapShape(int fam, float w, float h) {
    Path p;
    if (fam == FAM_MAXIM) { const float k = 16; p.moveTo(k, 0); p.lineTo(w, 0); p.lineTo(w, h - k); p.lineTo(w - k, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else if (fam == FAM_NITRO) { const float k = 14; p.moveTo(k, 0); p.lineTo(w - k, 0); p.lineTo(w, k); p.lineTo(w, h - k); p.lineTo(w - k, h); p.lineTo(k, h); p.lineTo(0, h - k); p.lineTo(0, k); p.close(); }
    else p.addRoundRect(0, 0, w, h, 15, 15);
    return p;
}
/** Nur der kartografische Teil der Blockform (Karte oben, Legende unten getrennt). */
Path mapTop(int fam, float w, float h) {
    Path p;
    if (fam == FAM_MAXIM) { const float k = 16; p.moveTo(k, 0); p.lineTo(w, 0); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else if (fam == FAM_NITRO) { const float k = 14; p.moveTo(k, 0); p.lineTo(w - k, 0); p.lineTo(w, k); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else { p.moveTo(15, 0); p.lineTo(w - 15, 0); p.quadTo(w, 0, w, 15); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, 15); p.quadTo(0, 0, 15, 0); p.close(); }
    return p;
}
float smooth(float u) { u = std::max(0.f, std::min(1.f, u)); return u * u * (3 - 2 * u); }

// ------------------------------------------------------------------ Spurband ohne Doppeldeckung (Astra §4 / §6.3)
/**
 * Ein Band der Spur als Dreiecke. Innenseite einer Kurve endet fuer beide Kanten auf dem Gehrungspunkt (gleiche
 * Querschnittslinie, keine Ueberlagerung halbdurchsichtiger Baender), Aussenseite als Ringfaecher, dessen Farbwechsel genau
 * auf der Winkelhalbierenden liegt. r0 = 0: volles Band in c0; sonst Ring r0..r1 je Seite mit Verlauf c0 -> c1.
 * Kanten mit Deckkraft 0 (c0 und c1) entfallen samt ihrer Fugen. prevDir: Anschluss an eine bereits gezeichnete Kante
 * (Aussenfaecher am Anfang, keine Kappe). Punkte ohne Laenge vorher entfernen.
 */
struct BandW { float r0, r1, dy; };
void bandMesh(const float* P, int n, const uint32_t* c0, const uint32_t* c1, const BandW& B, bool capS, bool capE, const float* prevDir,
              std::vector<float>& xy, std::vector<uint32_t>& col) {
    if (n < 2) return;
    const int E = n - 1;
    static thread_local std::vector<float> DX, DY, LN, MX, MY;
    static thread_local std::vector<uint8_t> MIT;
    DX.resize(E); DY.resize(E); LN.resize(E); MX.resize(n); MY.resize(n); MIT.assign(2 * (size_t)n, 0);
    for (int e = 0; e < E; e++) {
        float x = P[2 * e + 2] - P[2 * e], y = P[2 * e + 3] - P[2 * e + 1], l = std::sqrt(x * x + y * y);
        LN[e] = l; if (l > 1e-9f) { DX[e] = x / l; DY[e] = y / l; } else { DX[e] = 1; DY[e] = 0; }
    }
    auto vis = [&](int e) { return ((c0[e] | c1[e]) >> 24) != 0; };
    const bool full = B.r0 <= 0;
    auto push = [&](float x, float y, uint32_t c) { xy.push_back(x); xy.push_back(y + B.dy); col.push_back(c); };
    for (int k = 1; k < E; k++) {
        float ax = DX[k - 1], ay = DY[k - 1], bx = DX[k], by = DY[k];
        float cr = ax * by - ay * bx, dt = ax * bx + ay * by;
        float turn = std::atan2(cr, dt);
        MX[k] = (-ay - by) / (1 + dt); MY[k] = (ax + bx) / (1 + dt);
        bool ok = dt > -0.9f && B.r1 * std::fabs(std::tan(turn / 2)) <= 0.98f * std::min(LN[k - 1], LN[k]);
        for (int si = 0; si < 2; si++) {
            float s = si == 0 ? 1.f : -1.f;
            bool inner = s * cr > 0 || std::fabs(turn) < 0.02f;
            MIT[2 * k + si] = inner && ok && vis(k - 1) && vis(k);
        }
    }
    auto off = [&](int e, bool atEnd, int si, float r, float& ox, float& oy) {
        int k = atEnd ? e + 1 : e;
        float s = si == 0 ? r : -r;
        if (k > 0 && k < E && MIT[2 * k + si]) { ox = P[2 * k] + s * MX[k]; oy = P[2 * k + 1] + s * MY[k]; }
        else { ox = P[2 * k] - s * DY[e]; oy = P[2 * k + 1] + s * DX[e]; }
    };
    auto fan = [&](float cx, float cy, float a0, float sw, uint32_t a0c, uint32_t a1c, uint32_t b0c, uint32_t b1c) {
        int st = std::max(2, 2 * (int)std::ceil(std::fabs(sw) / 0.9f));     // gerade Zahl: Farbwechsel auf der Halbierenden
        float pc = std::cos(a0), ps = std::sin(a0);
        for (int i = 1; i <= st; i++) {
            float a = a0 + sw * i / st, qc = std::cos(a), qs = std::sin(a);
            uint32_t k0 = i <= st / 2 ? a0c : b0c, k1 = i <= st / 2 ? a1c : b1c;
            if (full) { push(cx, cy, k0); push(cx + B.r1 * pc, cy + B.r1 * ps, k0); push(cx + B.r1 * qc, cy + B.r1 * qs, k0); }
            else {
                push(cx + B.r0 * pc, cy + B.r0 * ps, k0); push(cx + B.r1 * pc, cy + B.r1 * ps, k1); push(cx + B.r1 * qc, cy + B.r1 * qs, k1);
                push(cx + B.r0 * pc, cy + B.r0 * ps, k0); push(cx + B.r1 * qc, cy + B.r1 * qs, k1); push(cx + B.r0 * qc, cy + B.r0 * qs, k0);
            }
            pc = qc; ps = qs;
        }
    };
    for (int e = 0; e < E; e++) {
        if (!vis(e)) continue;
        if (full) {
            float a1x, a1y, a2x, a2y, b1x, b1y, b2x, b2y;
            off(e, false, 0, B.r1, a1x, a1y); off(e, false, 1, B.r1, a2x, a2y); off(e, true, 0, B.r1, b1x, b1y); off(e, true, 1, B.r1, b2x, b2y);
            uint32_t c = c0[e];
            push(a1x, a1y, c); push(a2x, a2y, c); push(b1x, b1y, c); push(b1x, b1y, c); push(a2x, a2y, c); push(b2x, b2y, c);
        } else for (int si = 0; si < 2; si++) {
            float A0x, A0y, A1x, A1y, B0x, B0y, B1x, B1y;
            off(e, false, si, B.r0, A0x, A0y); off(e, false, si, B.r1, A1x, A1y); off(e, true, si, B.r0, B0x, B0y); off(e, true, si, B.r1, B1x, B1y);
            push(A0x, A0y, c0[e]); push(A1x, A1y, c1[e]); push(B1x, B1y, c1[e]);
            push(A0x, A0y, c0[e]); push(B1x, B1y, c1[e]); push(B0x, B0y, c0[e]);
        }
    }
    // Aussenfaecher an den Fugen (Innenseite: Gehrung oben; bei zu spitzem Winkel einfache Normalen)
    for (int k = 1; k < E; k++) {
        if (!vis(k - 1) || !vis(k)) continue;
        float ax = DX[k - 1], ay = DY[k - 1], bx = DX[k], by = DY[k];
        float cr = ax * by - ay * bx, turn = std::atan2(cr, ax * bx + ay * by);
        if (std::fabs(turn) < 0.02f) continue;
        float s = cr > 0 ? -1.f : 1.f;                                    // Aussenseite
        fan(P[2 * k], P[2 * k + 1], std::atan2(s * ax, -s * ay), turn, c0[k - 1], c1[k - 1], c0[k], c1[k]);
    }
    if (prevDir && vis(0)) {
        float l = std::hypot(prevDir[0], prevDir[1]);
        if (l > 1e-9f) {
            float ax = prevDir[0] / l, ay = prevDir[1] / l, bx = DX[0], by = DY[0];
            float cr = ax * by - ay * bx, turn = std::atan2(cr, ax * bx + ay * by);
            if (std::fabs(turn) >= 0.02f) { float s = cr > 0 ? -1.f : 1.f; fan(P[0], P[1], std::atan2(s * ax, -s * ay), turn, c0[0], c1[0], c0[0], c1[0]); }
        }
    }
    if (capS && vis(0)) fan(P[0], P[1], std::atan2(DX[0], -DY[0]), (float)M_PI, c0[0], c1[0], c0[0], c1[0]);
    if (capE && vis(E - 1)) fan(P[2 * E], P[2 * E + 1], std::atan2(-DX[E - 1], DY[E - 1]), (float)M_PI, c0[E - 1], c1[E - 1], c0[E - 1], c1[E - 1]);
}

/** Querprofil der Spur (Astra §4, Gesamtbreiten in RP): Aussenlicht 32, Innenlicht 23, Schatten 17,5 (y +1,9), Saum 16,3,
 *  Kern 10,6, Reflex 4,4. Die Lichtstufen laufen weich aus (Innenring 16,3 -> 23, Aussenring 23 -> 32). */
enum { TB_LIGHT_IN, TB_LIGHT_OUT, TB_SHADOW, TB_RIM, TB_CORE, TB_DASH, TB_REFLEX, TB_N };
struct TrackLook { uint32_t spd[5]; float aIn, aOut, aShadow, aReflex; uint32_t rim, chev; };
TrackLook trackLook(const MapLook& L) {
    TrackLook t;
    for (int i = 0; i < 5; i++) t.spd[i] = geoSpeedColor(i, L.night);
    t.aIn = L.night ? 0.11f : 0.073f; t.aOut = L.night ? 0.055f : 0.035f;
    t.aShadow = L.night ? 0.40f : 0.16f; t.aReflex = L.night ? 0.22f : 0.10f;
    t.rim = L.rim; t.chev = L.night ? 0xFF0A1116 : 0xFFFFFFFF;          // dunkel auf leuchtender, weiss auf dunkler Spur
    return t;
}
/** Alle Baender einer Polylinie (Welt, Massstab S m/RP) in die Zeichenpuffer je Band. cls je Kante (4 = ohne Tempo). */
void trackBands(const float* P, int n, const int* cls, double S, const TrackLook& K, bool capS, bool capE, const float* prevDir,
                std::vector<float>* xy, std::vector<uint32_t>* col) {
    if (n < 2) return;
    static thread_local std::vector<uint32_t> A, B2;
    const int E = n - 1;
    A.resize(E); B2.resize(E);
    const float s = (float)S;
    auto run = [&](int band, BandW w) { w.r0 *= s; w.r1 *= s; w.dy *= s; bandMesh(P, n, A.data(), B2.data(), w, capS, capE, prevDir, xy[band], col[band]); };
    for (int e = 0; e < E; e++) { bool nv = cls[e] >= 4; A[e] = nv ? 0 : mapAlpha(K.spd[cls[e]], K.aIn + K.aOut); B2[e] = nv ? 0 : mapAlpha(K.spd[cls[e]], K.aOut); }
    run(TB_LIGHT_IN, {8.15f, 11.5f, 0});
    for (int e = 0; e < E; e++) { bool nv = cls[e] >= 4; A[e] = nv ? 0 : mapAlpha(K.spd[cls[e]], K.aOut); B2[e] = nv ? 0 : K.spd[cls[e]] & 0x00FFFFFFu; }
    run(TB_LIGHT_OUT, {11.5f, 16.f, 0});
    for (int e = 0; e < E; e++) { A[e] = mapAlpha(0xFF000000u, K.aShadow); B2[e] = mapAlpha(0xFF000000u, K.aShadow * 0.45f); }
    run(TB_SHADOW, {6.f, 8.75f, 1.9f});
    for (int e = 0; e < E; e++) A[e] = B2[e] = K.rim;
    run(TB_RIM, {5.0f, 8.15f, 0});
    for (int e = 0; e < E; e++) A[e] = B2[e] = cls[e] >= 4 ? 0 : K.spd[cls[e]];
    run(TB_CORE, {0, 5.3f, 0});
    for (int e = 0; e < E; e++) A[e] = B2[e] = cls[e] >= 4 ? 0 : mapAlpha(0xFFFFFFFFu, K.aReflex);
    run(TB_REFLEX, {0, 2.2f, 0});
}
/** Neutrale Kurzstriche (gueltige Geometrie ohne Tempo): 7 RP Strich, 6 RP Pause, Phase aus der kumulierten Weglaenge. */
void trackDashes(const float* P, int n, const int* cls, const float* cum, double S, uint32_t col, std::vector<float>& xy, std::vector<uint32_t>& c) {
    const float on = (float)(7 * S), per = (float)(13 * S), hw = (float)(3.2 * S);
    for (int e = 0; e + 1 < n; e++) {
        if (cls[e] < 4) continue;
        float x0 = P[2 * e], y0 = P[2 * e + 1], x1 = P[2 * e + 2], y1 = P[2 * e + 3];
        float L = std::hypot(x1 - x0, y1 - y0); if (L < 1e-6f) continue;
        float u0 = cum[e], u1 = cum[e + 1], span = std::max(1e-6f, u1 - u0);
        float dx = (x1 - x0) / L, dy = (y1 - y0) / L, nx = -dy * hw, ny = dx * hw;
        for (float k = std::floor(u0 / per) * per; k < u1; k += per) {
            float a = std::max(u0, k), b = std::min(u1, k + on);
            if (b <= a) continue;
            float ta = (a - u0) / span * L, tb = (b - u0) / span * L;
            float ax = x0 + dx * ta, ay = y0 + dy * ta, bx = x0 + dx * tb, by = y0 + dy * tb;
            float q[12] = {ax + nx, ay + ny, ax - nx, ay - ny, bx + nx, by + ny, bx + nx, by + ny, ax - nx, ay - ny, bx - nx, by - ny};
            for (int i = 0; i < 6; i++) { xy.push_back(q[2 * i]); xy.push_back(q[2 * i + 1]); c.push_back(col); }
        }
    }
}
/** Punktmarke (ein einzelner Messpunkt bleibt ein Punkt): Saum und Kern als Scheiben. */
void trackDot(float x, float y, double S, uint32_t rim, uint32_t core, std::vector<float>* xy, std::vector<uint32_t>* col) {
    auto disc = [&](int band, float r, uint32_t c) {
        const int st = 16;
        for (int i = 0; i < st; i++) {
            float a = (float)(2 * M_PI * i / st), b = (float)(2 * M_PI * (i + 1) / st);
            float v[6] = {x, y, x + r * std::cos(a), y + r * std::sin(a), x + r * std::cos(b), y + r * std::sin(b)};
            for (int k = 0; k < 3; k++) { xy[band].push_back(v[2 * k]); xy[band].push_back(v[2 * k + 1]); col[band].push_back(c); }
        }
    };
    disc(TB_RIM, (float)(8.15 * S), rim);
    disc(TB_CORE, (float)(5.3 * S), core);
}
}  // namespace

// ------------------------------------------------------------------ Spuraufbau (nur bei neuem Paket / Ausschnitt / Massstab)
namespace {
/**
 * Spur in Weltmetern (x = Ost, y = −Nord) mit Ladebereich half um (cE, cN). Farbe je Originalkante (geoKeptClasses),
 * Baender in Zeichenreihenfolge in tm.trXY/trC. Richtungswinkel alle 96 RP ab dem stabilen Segmentursprung (kumulierte
 * Weglaenge der Originalpunkte), mindestens 15 RP von jeder Farbgrenze, ausgelassen bei Ueberlagerung/Rueckfahrt/Knick.
 */
void buildTrack(TripMapState& tm, const GeoTrack& T, bool live, double cE, double cN, double half, double s, const TrackLook& K) {
    static thread_local std::vector<float> bxy[TB_N];
    static thread_local std::vector<uint32_t> bc[TB_N];
    for (int i = 0; i < TB_N; i++) { bxy[i].clear(); bc[i].clear(); }
    tm.chv.clear(); tm.chvXY.clear(); tm.chvC.clear(); tm.tipPrev = false;
    std::vector<int> keep, cls; std::vector<float> P, cum, kc; std::vector<int> pc;
    const double CH = 96 * s, CLR = 15 * s, NEAR = 24 * s;
    // Punkte im Ladebereich (Ueberlagerungspruefung der Richtungswinkel): Weltposition, Segment, Weglaenge
    struct AP { float e, n, u; int sg; };
    std::vector<AP> area;
    std::vector<std::vector<float>> cums(T.segments());
    for (int sg = 0; sg < T.segments(); sg++) {
        int a = T.segStart[sg], b = T.segEnd(sg);
        auto& cu = cums[sg]; cu.resize(b - a);
        double acc = 0;
        for (int i = a; i < b; i++) {
            if (i > a) acc += std::hypot(T.pts[i].e - T.pts[i - 1].e, T.pts[i].n - T.pts[i - 1].n);
            cu[i - a] = (float)acc;
            if (!live || (std::fabs(T.pts[i].e - cE) <= half && std::fabs(T.pts[i].n - cN) <= half)) area.push_back({T.pts[i].e, T.pts[i].n, (float)acc, sg});
        }
    }
    auto inArea = [&](int i) { return !live || (std::fabs(T.pts[i].e - cE) <= half && std::fabs(T.pts[i].n - cN) <= half); };
    for (int sg = 0; sg < T.segments(); sg++) {
        const int a = T.segStart[sg], bSeg = T.segEnd(sg);
        int b = bSeg;
        const bool liveEnd = live && sg == T.segments() - 1 && bSeg - a >= 2;
        if (liveEnd) b = bSeg - 1;                                          // letzte Kante laeuft live mit (Endstueck je Bild)
        const auto& cu = cums[sg];
        if (b - a == 1 && !(live && sg == T.segments() - 1 && bSeg - a >= 2)) {    // einzelner Punkt
            if (inArea(a)) trackDot(T.pts[a].e, -T.pts[a].n, s, K.rim, K.spd[geoSpeedBucket(T.pts[a].kmh)], bxy, bc);
            continue;
        }
        int i = a;
        while (i < b) {
            if (live) while (i < b && !inArea(i)) i++;
            if (i >= b) break;
            int j = i;
            if (live) while (j < b && inArea(j)) j++; else j = b;
            int i0 = std::max(a, i - 1), j0 = std::min(b, j + 1);
            geoSimplify(T.pts, i0, j0, (float)(0.5 * s), keep);
            geoKeptClasses(T.pts, keep, cls);                                // Pflichtkorrektur: Klasse der ersten Originalkante
            // doppelte Positionen entfernen (Kante ohne Laenge), Klasse der folgenden Kante bleibt
            P.clear(); pc.clear(); kc.clear();
            for (size_t q = 0; q < keep.size(); q++) {
                float x = T.pts[keep[q]].e, y = -T.pts[keep[q]].n;
                if (!P.empty() && std::fabs(x - P[P.size() - 2]) < 1e-3f && std::fabs(y - P.back()) < 1e-3f) continue;
                if (!P.empty()) pc.push_back(q - 1 < cls.size() ? cls[q - 1] : 4);
                P.push_back(x); P.push_back(y); kc.push_back(cu[keep[q] - a]);
            }
            const int np = (int)P.size() / 2;
            const bool joinTip = liveEnd && j0 == b;
            if (np == 1) trackDot(P[0], P[1], s, K.rim, K.spd[geoSpeedBucket(T.pts[keep[0]].kmh)], bxy, bc);
            else {
                trackBands(P.data(), np, pc.data(), s, K, true, !joinTip, nullptr, bxy, bc);
                trackDashes(P.data(), np, pc.data(), kc.data(), s, K.spd[4], bxy[TB_DASH], bc[TB_DASH]);
                if (joinTip) { tm.tipPrev = true; tm.tipPrevE = P[2 * np - 2] - P[2 * np - 4]; tm.tipPrevN = P[2 * np - 1] - P[2 * np - 3]; }
            }
            // Richtungswinkel auf den Originalkanten dieses Laufs
            if (j0 - i0 >= 2) {
                float u0 = cu[i0 - a], u1 = cu[j0 - 1 - a];
                auto posAt = [&](float u, float& x, float& y, int& edge) {
                    int lo = i0, hi = j0 - 1;
                    while (hi - lo > 1) { int m = (lo + hi) / 2; if (cu[m - a] <= u) lo = m; else hi = m; }
                    edge = lo;
                    float sp = cu[hi - a] - cu[lo - a], t = sp > 1e-6f ? (u - cu[lo - a]) / sp : 0;
                    t = std::max(0.f, std::min(1.f, t));
                    x = T.pts[lo].e + (T.pts[hi].e - T.pts[lo].e) * t; y = -(T.pts[lo].n + (T.pts[hi].n - T.pts[lo].n) * t);
                };
                for (double L = std::ceil(u0 / CH) * CH; L <= u1; L += CH) {
                    if (L <= 0) continue;
                    float x, y; int ed; posAt((float)L, x, y, ed);
                    int cl = geoEdgeClass(T.pts, ed);
                    if (cl >= 4) continue;                                      // ohne Tempo: Kurzstriche statt Winkel
                    // Farbgrenzen in der Naehe (Originalkanten, beidseitig)
                    bool nearB = false;
                    for (int q = ed; q > a && cu[ed - a] - cu[q - a] < CLR + 1e-3 && !nearB; q--)
                        if (geoEdgeClass(T.pts, q - 1) != geoEdgeClass(T.pts, q) && L - cu[q - a] < CLR) nearB = true;
                    for (int q = ed + 1; q < bSeg - 1 && cu[q - a] - L < CLR && !nearB; q++)
                        if (geoEdgeClass(T.pts, q - 1) != geoEdgeClass(T.pts, q)) nearB = true;
                    if (nearB) continue;
                    float xa, ya, xb, yb; int e2;
                    posAt((float)std::max<double>(u0, L - 6 * s), xa, ya, e2); posAt((float)std::min<double>(u1, L + 6 * s), xb, yb, e2);
                    float d1x = x - xa, d1y = y - ya, d2x = xb - x, d2y = yb - y, l1 = std::hypot(d1x, d1y), l2 = std::hypot(d2x, d2y);
                    if (l1 < 1e-3 || l2 < 1e-3 || (d1x * d2x + d1y * d2y) / (l1 * l2) < 0.77f) continue;   // Knick > 40°: unklar
                    bool clash = false;
                    for (const auto& c : tm.chv) if (std::hypot(c.e - x, -c.n - y) < NEAR) { clash = true; break; }
                    for (size_t q = 0; q < area.size() && !clash; q++) {                         // Rueckfahrt / Ueberlagerung
                        const AP& o = area[q];
                        if ((o.sg != sg || std::fabs(o.u - L) > 3 * CH) && std::hypot(o.e - x, -o.n - y) < 12 * s) clash = true;
                    }
                    if (clash) continue;
                    float ux = xb - xa, uy = yb - ya, ul = std::hypot(ux, uy); ux /= ul; uy /= ul;
                    float vx = -uy, vy = ux, h = (float)(1.55 * s), wd = (float)(3.1 * s), hw = (float)(1.225 * s);
                    float tx = x + ux * h, ty = y + uy * h;
                    TripMapState::Chev cv{x, -y, (uint32_t)tm.chvXY.size() / 2, 0};
                    for (int sd = -1; sd <= 1; sd += 2) {                       // zwei Schenkel, an der Spitze ueberlappend (deckend)
                        float ax = x - ux * h + vx * wd * sd, ay = y - uy * h + vy * wd * sd;
                        float dx = tx - ax, dy = ty - ay, dl = std::hypot(dx, dy); dx /= dl; dy /= dl;
                        float ex = tx + dx * hw * 0.7f, ey = ty + dy * hw * 0.7f, nx = -dy * hw, ny = dx * hw;
                        float q[12] = {ax + nx, ay + ny, ax - nx, ay - ny, ex + nx, ey + ny, ex + nx, ey + ny, ax - nx, ay - ny, ex - nx, ey - ny};
                        for (int k = 0; k < 6; k++) { tm.chvXY.push_back(q[2 * k]); tm.chvXY.push_back(q[2 * k + 1]); tm.chvC.push_back(K.chev); }
                    }
                    cv.cnt = (uint32_t)tm.chvXY.size() / 2 - cv.at;
                    tm.chv.push_back(cv);
                }
            }
            i = j;
        }
    }
    tm.trXY.clear(); tm.trC.clear();
    for (int i = 0; i < TB_N; i++) { tm.trXY.insert(tm.trXY.end(), bxy[i].begin(), bxy[i].end()); tm.trC.insert(tm.trC.end(), bc[i].begin(), bc[i].end()); }
}
}  // namespace

// ================================================================== Painter: Pakete annehmen
int MapSprites::add(const Canvas& c, float l, float t, float r, float b, const std::string& k, std::function<void(Canvas&)> paint) {
    Piece q; q.l = l; q.t = t; q.r = r; q.b = b; q.paint = std::move(paint);
    const Mat& m = c.matrix();
    q.direct = !on || std::fabs(m.b) > 1e-6f || std::fabs(m.c) > 1e-6f || m.a <= 0 || m.d <= 0 || std::fabs(m.a - m.d) > 1e-5f;
    if (!q.direct) {
        float dl = m.a * l + m.e, dt = m.d * t + m.f;
        q.ix = (int)std::floor(dl); q.iy = (int)std::floor(dt);
        float fx = dl - q.ix, fy = dt - q.iy;
        q.w = (int)std::ceil(m.a * (r - l) + fx); q.h = (int)std::ceil(m.d * (b - t) + fy);
        q.ma = m.a; q.md = m.d; q.me = m.e; q.mf = m.f;
        if (q.w <= 0 || q.h <= 0 || q.w > 2048) q.direct = true;
        else {
            if (shelfX + q.w > 1536) { shelfY += shelfH + 2; shelfX = 0; shelfH = 0; }      // Regalpackung, 2 px Abstand
            q.sx = shelfX; q.sy = shelfY; shelfX += q.w + 2; shelfH = std::max(shelfH, q.h);
            packW = std::max(packW, q.sx + q.w); packH = std::max(packH, q.sy + q.h);
            char nb[96];
            snprintf(nb, sizeof nb, "#%d,%d,%d,%d,%d,%d,%.4f|", q.sx, q.sy, q.w, q.h, (int)std::lround(fx * 256), (int)std::lround(fy * 256), m.a);
            key += nb; key += k;
        }
    }
    P.push_back(std::move(q));
    return (int)P.size() - 1;
}

bool MapSprites::ready(Gfx& g) {
    ok = false;
    if (!on || packW <= 0) return false;
    if (tex && (ctx.expired() || ctx.lock() != g.atlasTex)) { tex->id = tex->fbo = tex->msFbo = tex->msColor = tex->msDepth = 0; tex.reset(); built.clear(); failed = false; }
    // Groesse auf 64 px gerundet; eine groessere vorhandene Ebene wird weiterverwendet (kein Neuanlegen je Kleinigkeit)
    const int aw = (packW + 63) / 64 * 64, ah = (packH + 63) / 64 * 64;
    if (!tex || tex->w < aw || tex->h < ah) {
        if (failed) return false;                                     // unvollstaendiges FBO: nicht je Bild neu versuchen
        tex.reset(); built.clear();
        tex = g.makeTarget(aw, ah, std::min(4, g.maxSamples));
        ctx = g.atlasTex; failed = !tex;
        if (!tex) return false;
    }
    if (built != key) {
        Canvas s(g, tex->w, tex->h, tex.get());
        s.begin(); s.clear(0);
        for (Piece& q : P) {
            if (q.direct) continue;
            s.save();
            s.clipRect((float)q.sx, (float)q.sy, (float)(q.sx + q.w), (float)(q.sy + q.h));
            s.translate(q.sx - q.ix + q.me, q.sy - q.iy + q.mf); s.scale(q.ma, q.md);
            q.paint(s);
            s.restore();
        }
        s.end();
        built = key;
    }
    ok = true;
    return true;
}

void MapSprites::draw(Canvas& c, int i) {
    if (i < 0 || i >= (int)P.size()) return;
    Piece& q = P[i];
    if (q.direct || !ok) { q.paint(c); return; }
    float l = (q.ix - q.me) / q.ma, t = (q.iy - q.mf) / q.md, r = (q.ix + q.w - q.me) / q.ma, b = (q.iy + q.h - q.mf) / q.md;
    c.drawTextureRegion(tex.get(), (float)q.sx, (float)q.sy, (float)(q.sx + q.w), (float)(q.sy + q.h), l, t, r, b, 1);
}

void Painter::tripGeoIn(std::shared_ptr<const TripGeo> g) {
    if (!g || g->id != tripId || g->req != tripReq) return;                // fremde Fahrt / veraltete Anfrage
    if (tmap.geo && tmap.geo->id == g->id && g->seq <= tmap.geoSeq && tmap.geo->req == g->req) return;
    // A data event can arrive long after the previous frame. Use its receipt time.
    const int64_t eventU=uptime();
    tmap.geo = g; tmap.geoSeq = g->seq;
    if (!(g->flags & TG_LIVE) || !g->plane.ok) return;
    // Live-Kamera: neuer Ursprung -> Kamera neu aufsetzen; neue Punkte einspeisen
    bool fresh = tmap.camId != g->id || g->plane.lat0 != tmap.camLat0 || g->plane.lon0 != tmap.camLon0;
    if (fresh) { tmap.cam = LiveCam(); tmap.camId = g->id; tmap.camLastMs = -1; tmap.camLat0 = g->plane.lat0; tmap.camLon0 = g->plane.lon0; tmap.clsShown = tmap.clsCand = -1; tmap.clsCandN = 0; }
    tmap.cam.calm = prefs.flowCalm != 0;
    const auto& P = g->track.pts;
    int from = 0;
    while (from < (int)P.size() && P[from].ms <= tmap.camLastMs) from++;
    if (from >= (int)P.size()) return;
    if (tmap.camLastMs >= 0 && (int)P.size() - from > 3) {                // Nachholpaket (Karte war verdeckt, K2): wie beim Oeffnen
        tmap.cam = LiveCam(); tmap.cam.calm = prefs.flowCalm != 0; tmap.camLastMs = -1; from = 0;
    }
    bool init = tmap.camLastMs < 0;
    if (init) from = std::max(0, (int)P.size() - 6);
    int n = (int)P.size() - from;
    bool moved = false;
    for (int i = from; i < (int)P.size(); i++) {
        int64_t at = init ? eventU - (int64_t)(P.size() - 1 - i) * 1000 : eventU;
        // neuer Abschnitt nach bestaetigter Luecke: Kamera direkt aufsetzen, keine Fahrt durch unbekanntes Gebiet
        bool segStart = std::find(g->track.segStart.begin(), g->track.segStart.end(), i) != g->track.segStart.end();
        if (segStart && !init && tmap.camLastMs >= 0) { tmap.cam.fix({at, P[i].e, P[i].n, P[i].kmh, P[i].course, -1, -1}); tmap.cam.settle(at); tmap.reacquireAt = eventU; }
        else tmap.cam.fix({at, P[i].e, P[i].n, P[i].kmh, P[i].course, -1, -1});
        moved |= P[i].kmh >= 6;
    }
    (void)n;
    if (init) { tmap.cam.settle(eventU); tmap.reacquireAt = eventU; }
    else if (moved) tmap.moveFixAt = eventU;
    if (tmap.wasLost && !init) tmap.reacquireAt = eventU;
    // 2.21 Akzent (Astra §5): erster gueltiger Fix, Wiederempfang, stabiler Wechsel der aktuellen Tempoklasse (zwei gueltige
    // Werte bestaetigen); mindestens 1,5 s Abstand, kein Aufstauen. Werte, Legende und Spur folgen sofort.
    auto accent = [&] { if (tmap.accentAt == 0 || eventU - tmap.accentAt >= 1500) tmap.accentAt = eventU; };
    if (init || tmap.wasLost) accent();
    int cl = geoLegendActive(g->gpsKmh);
    if (cl < 0) tmap.clsCandN = 0;
    else if (tmap.clsShown < 0 || cl == tmap.clsShown) { tmap.clsShown = cl; tmap.clsCandN = 0; }
    else {
        if (cl == tmap.clsCand) tmap.clsCandN++; else { tmap.clsCand = cl; tmap.clsCandN = 1; }
        if (tmap.clsCandN >= 2) { tmap.clsShown = cl; tmap.clsCandN = 0; accent(); }
    }
    tmap.wasLost = false;
    tmap.camLastMs = P.back().ms;
}

// ================================================================== Karte zeichnen (Rasterpunkte; der Aufrufer skaliert um 1,25)
bool Painter::tripMap(Canvas& c, const MapBox& B) {
    auto tc0 = std::chrono::steady_clock::now();
    const TripGeo* G = tmap.geo && tmap.geo->id == tripId && tmap.geo->req == tripReq ? tmap.geo.get() : nullptr;
    const bool night = t.night;
    const MapLook ML = mapLook(fam, night);
    const TrackLook TK = trackLook(ML);
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B];
    const float W = B.w, H = B.h - B.legend;
    const bool live = G && (G->flags & TG_LIVE);
    const bool hasPts = G && !G->track.pts.empty();
    const bool calm = prefs.flowCalm != 0;
    tmap.load.thermal = flowGovernor().thermal;
    const int lv = tmap.load.eff();                                       // Notstufe nur bei echter Ueberhitzung (0..2)
    const bool plain = calm;                                              // "Bewegung reduzieren": Endbild, keine Impulse
    bool fast = false;                                                    // kurzer Uebergang laeuft (Blende, Akzent): 30 Bilder/s
    bool anim = false;
    int64_t lostMs = live && hasPts && G->fixAt > 0 ? nowU - G->fixAt : -1;
    // K2: Karte eben wieder sichtbar und das Paket stammt von vorher -> erst das naechste Paket abwarten (kein falsches "GPS fehlt")
    bool stale = live && hasPts && G->fixAt > 0 && G->fixAt < tmap.shownAt && nowU - tmap.shownAt < 2500;
    bool lost = live && hasPts && !stale && (G->fixAt == 0 || lostMs >= 2000);
    if (live && lost) tmap.wasLost = true;
    tmap.hdrLive = live; tmap.hdrLost = lost; tmap.hdrLostMs = lost && G->fixAt ? lostMs : 0;
    tmap.hdrKmh = live && hasPts && !lost ? G->gpsKmh : NAN;
    const float ppd = k * 1.25f * hs;                                     // echte Bildpunkte je Rasterpunkt
    // Akzent (erster Fix, Wiederempfang, stabiler Klassenwechsel): Dauer je Theme, Endbild bei "Bewegung reduzieren"
    const float accDur = fam == FAM_MAXIM ? 180.f : fam == FAM_NITRO ? 200.f : 220.f;
    const float au = plain || tmap.accentAt == 0 ? 1.f : std::min(1.f, (nowU - tmap.accentAt) / accDur);
    const bool accent = live && hasPts && !lost && au < 1;
    if (accent) { anim = true; fast = true; }

    // ---------------------------------------------------------------- Kamera
    // Vorgabe (v2.19-Nachtrag): Die Karte dreht sich in keinem Theme und keinem Zustand – Norden immer oben, nur der Pfeil
    // dreht. Der Kartenwinkel ist deshalb eine Konstante (jede Zuweisung waere ein Uebersetzungsfehler).
    constexpr double theta = 0;
    double cE = 0, cN = 0, s = 1.6; float ax = W / 2, ay = H / 2;
    bool cam = false;
    if (hasPts && live) {
        tmap.cam.calm = calm;
        if (lost) tmap.cam.lost();
        tmap.cam.step(nowU);
        cE = tmap.cam.camE; cN = tmap.cam.camN; s = tmap.cam.s * ppd;
        ay = H * tmap.cam.anchorY;
        anim |= tmap.cam.moving;
        cam = true;
    } else if (hasPts) {
        if (tmap.viewFor != G || std::fabs(tmap.viewW - W) > 0.5f || std::fabs(tmap.viewH - H) > 0.5f) {
            // belegte Flaechen (Astra §2): Nordzeichen, Kurzinfo, Gross/Klein, Massstab, Nachweis
            std::vector<GeoRect> occ = {{15, 15, 73, 73}, {86, 18, std::min(W - 70, 420.f), 58}, {W - 61, 17, W - 17, 61},
                                        {12, H - 39, 163, H - 11}, {W - 249, H - 39, W - 12, H - 11}};
            tmap.view = geoArchiveView(G->track, G->info, W, H, occ);
            tmap.viewFor = G; tmap.viewW = W; tmap.viewH = H;
        }
        cE = tmap.view.cE; cN = tmap.view.cN; s = tmap.view.s;
        cam = tmap.view.ok;
    }

    // ---------------------------------------------------------------- Strassen anfordern / uebernehmen
    MapService& MS = MapService::get();
    bool roads = false, gridOnly = false, patchy = false;
    if (cam && lv >= 2) gridOnly = true;                                  // Notstufe 2 (kritisch heiss): nur GPS-Spur, keine Kachelauftraege
    else if (cam && G->plane.ok) {
        // Nordkarte ohne Drehung: sichtbare Halbachsen vom Anker aus (kein Drehvorrat noetig -> weniger Kacheln und Ecken)
        double visE = std::max(ax, W - ax) * s, visN = std::max(ay, H - ay) * s;
        double ext = std::max(visE, visN);
        auto covers = [&](const MapReq& r) {
            double hN = r.halfN < 0 ? r.half : r.halfN;
            return r.plane.lat0 == G->plane.lat0 && r.plane.lon0 == G->plane.lon0 && std::fabs(cE - r.cE) + visE <= r.half && std::fabs(cN - r.cN) + visN <= hN &&
                   s / r.s > 0.85 && s / r.s < 1.18;
        };
        if (!tmap.reqValid || !covers(tmap.req) || tmap.reqIndexGen != MS.indexGen()) {
            MapReq r; r.plane = G->plane; r.cE = cE; r.cN = cN; r.s = s;
            double mg = live ? std::max(250.0, 0.35 * ext) : 0.06 * std::max(visE, visN);
            r.half = visE + mg; r.halfN = visN + mg; r.visHalf = visE; r.visHalfN = visN;
            r.shortSideM = std::min(W, H) * s;
            if (live) { r.density = true; r.dE = tmap.cam.camE; r.dN = tmap.cam.camN; }
            r.gen = MS.request(r);
            tmap.cacheHeld = true;
            tmap.req = r; tmap.reqValid = true; tmap.reqIndexGen = MS.indexGen();
        }
        auto m = MS.latest();
        if (m && m->plane.ok && m->plane.lat0 == G->plane.lat0 && m->plane.lon0 == G->plane.lon0 && m->indexGen == MS.indexGen()) {
            if (m != tmap.mesh) {
                if (!tmap.mesh && m->roads()) tmap.meshShownAt = nowU;
                tmap.mesh = m;
                if (live && m->density >= 0) tmap.cam.densityEval(m->density, m->densityGood, nowU, m->cE, m->cN);
            }
        } else if (m && !(m->plane.lat0 == G->plane.lat0 && m->plane.lon0 == G->plane.lon0)) tmap.mesh.reset();
        if (tmap.mesh && tmap.mesh->plane.lat0 == G->plane.lat0 && tmap.mesh->plane.lon0 == G->plane.lon0) {
            const MapMesh& M = *tmap.mesh;
            roads = M.roads();
            gridOnly = !roads && (M.tooMany || M.noIndex || M.present == 0);
            patchy = roads && (M.missing + M.bad) > 0;
        } else gridOnly = !MS.hasIndex();
    }
    // Strassenfarben (gleiche Geometrie fuer Hell/Dunkel), einmalige ruhige Blende hoechstens 160 ms
    float fade = roads ? (plain ? 1.f : std::min(1.f, (nowU - tmap.meshShownAt) / 160.f)) : 1.f;
    if (fade < 1) { anim = true; fast = true; }
    if (roads) {
        uint32_t key = (uint32_t)fam * 7919u + (night ? 1u : 0u) + (uint32_t)(fade * 255) * 31u;
        if (tmap.argbFor != tmap.mesh.get() || tmap.argbKey != key) {
            uint32_t col[MC_N];
            mapRoadColors(ML, col);
            const MapMesh& M = *tmap.mesh;
            tmap.roadArgb.resize(M.cls.size());
            for (size_t i = 0; i < M.cls.size(); i++) {
                uint32_t cc = col[M.cls[i] < MC_N ? M.cls[i] : 0];
                if (fade < 1) cc = (cc & 0x00FFFFFFu) | ((uint32_t)(255 * fade) << 24);
                tmap.roadArgb[i] = cc;
            }
            tmap.argbFor = tmap.mesh.get(); tmap.argbKey = key;
        }
    }

    // ---------------------------------------------------------------- Spur (Welt), nur bei Aenderung neu
    if (cam) {
        // K3: Auswahlquadrat um die Kamera mit Vorrat (wie der Strassenauftrag). Neu trianguliert wird nur bei neuem Paket
        // (1 Hz), Tag/Nacht, Theme, Massstab ±7 % oder wenn der sichtbare Ausschnitt (Nordkarte: Halbachsen vE/vN) den Vorrat
        // in Ost ODER Nord verlaesst – nicht bei jeder Kamerabewegung. Breiten in RP konstant (auch Grossansicht).
        const double vE = std::max(ax, W - ax) * s, vN = std::max(ay, H - ay) * s;
        double half = live ? std::max(vE, vN) + std::max(250.0, 0.35 * std::max(vE, vN)) : 1e12;
        const float wKey = (float)(fam * 2 + (night ? 1 : 0));
        bool rebuild = tmap.trackFor != G || tmap.trackNight != night || tmap.trackW != wKey || s / tmap.trackS < 0.93 || s / tmap.trackS > 1.07 ||
                       (live && (std::fabs(cE - tmap.trackCE) + vE > tmap.trackHalf || std::fabs(cN - tmap.trackCN) + vN > tmap.trackHalf));
        if (rebuild) {
            buildTrack(tmap, G->track, live, cE, cN, half, s, TK);
            tmap.trackBuilds++;
            tmap.trackFor = G; tmap.trackNight = night; tmap.trackW = wKey; tmap.trackS = s; tmap.trackCE = cE; tmap.trackCN = cN; tmap.trackHalf = half;
        }
    }

    // ---------------------------------------------------------------- Rasterkachel (einmal je Modus, Painter-Textur)
    {
        uint32_t gk = (uint32_t)(fam * 2 + (night ? 1 : 0)) + 1;
        // Kontextverlust (Renderer::recoverContext ersetzt den Glyphenatlas): alten Namen nicht im neuen Kontext loeschen
        if (tmap.gridTex && (tmap.gridCtx.expired() || tmap.gridCtx.lock() != g.atlasTex)) { tmap.gridTex->id = 0; tmap.gridTex.reset(); }
        if (!tmap.gridTex || tmap.gridKey != gk) {
            std::vector<uint32_t> px;
            mapGridPixels(ML, 128, px);
            tmap.gridTex = g.makeTexture(128, 128, px.data(), true, true);
            tmap.gridKey = tmap.gridTex ? gk : 0; tmap.gridCtx = g.atlasTex;
        }
    }

    // ---------------------------------------------------------------- Flaeche
    c.save();
    c.translate(B.x, B.y);
    Path block = mapShape(fam, W, B.h), top = mapTop(fam, W, H);
    const uint32_t legBg = night ? mapMix(ML.bg, ML.plate, 0.55f) : ML.plate;
    c.drawPath(block, Paint(legBg));
    // ---------------------------------------------------------------- bildfeste Stuecke (eine Ebene, s. MapSprites)
    // Fahrzeugbasis (Anker fest, Basis dreht nie), Nordzeichen, Nachweis, Gross/Klein und Legende. Waehrend des
    // Groessenwechsels (Breite aendert sich je Bild) direkt.
    const uint32_t plateC = mapAlpha(ML.plate, night ? 0.9f : 0.94f);
    auto plate = [this, plateC](Canvas& c, float l, float tp, float r, float b, float rad) {
        if (fam == FAM_MAXIM) { Path p; p.moveTo(l + 5, tp); p.lineTo(r, tp); p.lineTo(r - 5, b); p.lineTo(l, b); p.close(); c.drawPath(p, Paint(plateC)); }
        else if (fam == FAM_NITRO) { Path p; const float k2 = 5; p.moveTo(l + k2, tp); p.lineTo(r - k2, tp); p.lineTo(r, tp + k2); p.lineTo(r, b - k2); p.lineTo(r - k2, b); p.lineTo(l + k2, b); p.lineTo(l, b - k2); p.lineTo(l, tp + k2); p.close(); c.drawPath(p, Paint(plateC)); }
        else rrect(c, l, tp, r, b, rad, plateC);
    };
    MapSprites& CS = tmap.chromeSp;
    const bool steadyW = std::fabs(W - tmap.chromeW) < 0.01f;
    tmap.chromeW = W;
    CS.begin(tripLayerOk && fx.pageShift() <= 0 && steadyW);
    char mk[48];
    snprintf(mk, sizeof mk, "%d|%d|%d|", fam, night ? 1 : 0, (int)F.gen);
    const std::string mkey = mk;
    int spBase = -1, spNorth = -1, spOsm = -1, spTog = -1, spLeg = -1;
    if (cam && live && !lost)
        spBase = CS.add(c, ax - 70, ay - 70, ax + 70, ay + 70, "base|" + mkey, [=](Canvas& c) { c.save(); c.translate(ax, ay); mapMarkerBase(c, fam, night, 1, true); c.restore(); });
    if (cam) {
        // Nordzeichen (44,44) r 29, fester Buchstabe N, Nadel nach Norden
        spNorth = CS.add(c, 12, 12, 76, 76, "north|" + mkey, [=, &ML, &FB](Canvas& c) {
            const float kx = 44, ky = 44;
            circle(c, kx, ky, 29, plateC);
            ring(c, kx, ky, 29, mapAlpha(ML.line, 0.9f), 1.2f);
            for (int i = 0; i < 8; i++) {
                float an = (float)((i * 45 - 90) * M_PI / 180), co = std::cos(an), si = std::sin(an);
                float r0 = i % 2 == 0 ? 22.f : 24.5f;
                ln(c, kx + co * r0, ky + si * r0, kx + co * 27, ky + si * 27, mapAlpha(ML.sub, i % 2 == 0 ? 0.9f : 0.5f), 1.1f, CAP_BUTT);
            }
            uint32_t needle = fam == FAM_MAXIM ? (night ? 0xFFFF5267 : 0xFFB00035) : fam == FAM_NITRO ? (night ? 0xFFFFD43A : 0xFF5523B8) : ML.ac;
            Path nd; nd.moveTo(kx, ky - 6); nd.lineTo(kx + 6.5f, ky + 14); nd.lineTo(kx, ky + 10); nd.lineTo(kx - 6.5f, ky + 14); nd.close();
            c.drawPath(nd, Paint(needle));
            text(c, "N", kx, ky - 11, FB, 13, ML.ink, AL_CENTER);
        });
    }
    // Kartennachweis rechts unten (W−249, H−39) auf 237 × 28, Inter 14,1 ohne Kuerzung (Flaeche waechst bei Bedarf)
    tmap.osmText.clear();
    if (cam && roads) {
        float tw = measure(c, OSM, FI, 14.1f), pw = std::max(237.f, tw + 16);
        tmap.osmText = OSM; tmap.osmTextW = tw; tmap.osmPlateW = pw;
        char ok2[32]; snprintf(ok2, sizeof ok2, "osm|%.2f|%.2f|%.2f|", W, H, pw);
        spOsm = CS.add(c, W - 14 - pw, H - 41, W - 10, H - 9, ok2 + mkey, [=, &ML, &FI](Canvas& c) {
            plate(c, W - 12 - pw, H - 39, W - 12, H - 11, 6);
            text(c, OSM, W - 12 - pw / 2, H - 20.5f, FI, 14.1f, ML.ink, AL_CENTER);
        });
    }
    // Gross/Klein (W−39, 39): Bild 44 × 44, Trefferflaeche 56 × 56; vier Ecken nach aussen (klein) bzw. innen (gross)
    const float tx = W - 39, ty = 39;
    {
        const bool pr = pressed == (int)hits.size() + 1;
        const bool big = B.big;
        char tk[48]; snprintf(tk, sizeof tk, "tog|%.2f|%d|%d|", W, pr ? 1 : 0, big ? 1 : 0);
        spTog = CS.add(c, tx - 24, ty - 24, tx + 24, ty + 24, tk + mkey, [=, &ML](Canvas& c) {
            plate(c, tx - 22, ty - 22, tx + 22, ty + 22, fam == FAM_APEX ? 9.f : 4.f);
            if (pr) rrect(c, tx - 22, ty - 22, tx + 22, ty + 22, fam == FAM_APEX ? 9.f : 4.f, mapAlpha(ML.ink, 0.12f));
            if (fam == FAM_APEX) { Path p; p.addRoundRect(tx - 22, ty - 22, tx + 22, ty + 22, 9, 9); c.drawPath(p, Paint::strokeP(mapAlpha(ML.line, 0.8f), 1, CAP_BUTT)); }
            float o = 11, k2 = 6.5f, d = big ? -1.f : 1.f;
            for (int q = 0; q < 4; q++) {
                float sx = q & 1 ? 1.f : -1.f, sy = q & 2 ? 1.f : -1.f;
                float px = tx + sx * (big ? 3.5f : o), py = ty + sy * (big ? 3.5f : o);
                ln(c, px, py, px - sx * k2 * d, py, ML.ink, 2.2f, CAP_ROUND);
                ln(c, px, py, px, py - sy * k2 * d, ML.ink, 2.2f, CAP_ROUND);
            }
        });
    }
    // Tempolegende: fuenf feste Zellen, aktive Klasse hinterlegt (aus dem ganzzahligen GPS-Tempo)
    tmap.legendActive = -1;
    if (B.legend > 0 && hasPts) {
        const int act = live && !lost ? geoLegendActive(G->gpsKmh) : -1;
        tmap.legendActive = act;
        const float BL = B.legend;
        char lk[48]; snprintf(lk, sizeof lk, "leg|%.2f|%.2f|%.2f|%d|", W, H, BL, act);
        spLeg = CS.add(c, 0, H, W, H + BL, lk + mkey, [=, &ML, &TK, &FB](Canvas& c) {
            static const char* const LB[5] = {"0\xE2\x80\x93" "29", "30\xE2\x80\x93" "59", "60\xE2\x80\x93" "99", "100+", "ohne Wert"};
            const float ly = H + BL / 2, base = ly + 5.5f, pr = 12;
            const float unit0 = fam == FAM_MAXIM ? 62.f : 69.f;
            const float swW = fam == FAM_APEX ? 17.f : 18.f;
            float fs = 15.5f, unit = unit0, cell = 0, last = 0, need[5];
            for (int guard = 0;; guard++) {                             // nie abschneiden: erst Einheitenbreite, dann Schrift
                for (int i = 0; i < 5; i++) need[i] = swW + 8 + measure(c, LB[i], FB, fs) + 18;
                unit = unit0; cell = (W - unit - pr) / 5; last = cell;
                float unitMin = measure(c, "km/h", FB, fs - 1) + 26;
                if (need[4] > cell) { float u2 = std::max(unitMin, unit - (need[4] - cell)); last = cell + (unit - u2); unit = u2; }
                float maxN = std::max(std::max(need[0], need[1]), std::max(need[2], need[3]));
                bool fits = maxN <= cell && need[4] <= last;
                if (fits || guard >= 12) { tmap.legendFits = fits; break; }
                fs -= 0.5f;
            }
            tmap.legendCellMin = cell;
            text(c, "km/h", 18, base, FB, fs - 1, ML.sub, AL_LEFT);
            float x = unit;
            for (int i = 0; i < 5; i++) {
                float w = i == 4 ? last : cell;
                float cw = swW + 8 + measure(c, LB[i], FB, fs), cx0 = x + (w - cw) / 2;
                uint32_t col = TK.spd[i];
                if (i == act) {
                    float l = std::max(x + 2, cx0 - 12), r = std::min(x + w - 2, cx0 + cw + 12), t0 = ly - 18, b0 = ly + 18;
                    uint32_t fill = mapAlpha(col, night ? 0.13f : 0.09f), edge = mapAlpha(col, night ? 0.95f : 0.85f);
                    if (fam == FAM_APEX) { rrect(c, l, t0, r, b0, 8, fill); Path p; p.addRoundRect(l, t0, r, b0, 8, 8); c.drawPath(p, Paint::strokeP(edge, 1.3f, CAP_BUTT)); }
                    else { const float k2 = fam == FAM_MAXIM ? 7.f : 8.f; Path p; p.moveTo(l + k2, t0); p.lineTo(r, t0); p.lineTo(r - k2, b0); p.lineTo(l, b0); p.close();
                           c.drawPath(p, Paint(fill)); c.drawPath(p, Paint::strokeP(edge, 1.3f, CAP_BUTT, JOIN_MITER)); }
                }
                float sy = ly - 0.5f;
                if (i == 4) { for (int q = 0; q < 2; q++) c.drawRoundRect(cx0 + q * 9.5f, sy - 2.5f, cx0 + q * 9.5f + 7.5f, sy + 2.5f, 2.5f, 2.5f, Paint(col)); }
                else if (fam == FAM_APEX) c.drawRoundRect(cx0, sy - 3, cx0 + swW, sy + 3, 3, 3, Paint(col));
                else { Path p; p.moveTo(cx0 + 4, sy - 3.5f); p.lineTo(cx0 + swW, sy - 3.5f); p.lineTo(cx0 + swW - 4, sy + 3.5f); p.lineTo(cx0, sy + 3.5f); p.close(); c.drawPath(p, Paint(col)); }
                uint32_t tc = i == act ? (night ? col : mapMix(col, 0xFF000000u, 0.1f)) : i == 4 ? ML.sub : ML.ink;
                text(c, LB[i], cx0 + swW + 8, base, FB, fs, tc, AL_LEFT);
                x += w;
            }
        });
    }
    CS.ready(g);
    c.save();
    c.clipPath(top);
    auto toScreen = [&](double e, double n, float& x, float& y) { double X, Y; geoScreen(e - cE, n - cN, theta, s, ax, ay, X, Y); x = (float)X; y = (float)Y; };
    // 1 Grund: ruhiges, bildfestes radiales Licht mit der Mitte am Fahrzeug
    mapGround(c, ML, 0, 0, W, H, ax, ay);
    // Raster mit Weltbezug (Teilung im 1/2/5-Massstab, Referenz 100 m je 80 RP), ohne Spur neutral und bildfest
    bool waiting = live && !hasPts && !(G && (G->flags & TG_GPSOFF));
    if (tmap.gridTex) {
        if (cam) {
            GeoBar gb = geoScaleBar(s, 120);
            double M = gb.meters > 0 ? gb.meters : 100, step = M / s;
            double ox = std::fmod(ax - cE / s, step), oy = std::fmod(ay + cN / s, step);
            mapGrid(c, tmap.gridTex.get(), 0, 0, W, H, (float)step, (float)ox, (float)oy, 1);
        } else mapGrid(c, tmap.gridTex.get(), 0, 0, W, H, 80, std::fmod(W / 2, 80.f), std::fmod(H / 2, 80.f), 1);
    }
    if (cam) {
        c.save();
        c.translate(ax, ay); c.rotate((float)-theta); c.scale((float)(1 / s), (float)(1 / s)); c.translate((float)-cE, (float)cN);
        if (roads) {
            // nur Zellen im sichtbaren Ausschnitt (invers transformierte Ecken der Kartenflaeche + eine Zelle Rand)
            const MapMesh& M = *tmap.mesh;
            const int NC = MAP_CELLS * MAP_CELLS;
            if (M.cell.size() == (size_t)MC_N * NC + 1 && M.cell.back() == tmap.roadArgb.size()) {
                double x0 = cE - ax * s, x1 = cE + (W - ax) * s, y0 = -cN - ay * s, y1 = -cN + (H - ay) * s;
                int i0 = std::max(0, (int)std::floor((x0 - M.gx0) / M.gcw) - 1), i1 = std::min(MAP_CELLS - 1, (int)std::floor((x1 - M.gx0) / M.gcw) + 1);
                int j0 = std::max(0, (int)std::floor((y0 - M.gy0) / M.gch) - 1), j1 = std::min(MAP_CELLS - 1, (int)std::floor((y1 - M.gy0) / M.gch) + 1);
                // Notstufe 1 (ernst heiss): ohne feine Strassen
                for (int cl = 0; cl < MC_N && i0 <= i1; cl++) for (int j = j0; j <= j1; j++) {
                    if (cl == MC_FINE && lv >= 1) break;
                    size_t b0 = M.cell[(size_t)cl * NC + j * MAP_CELLS + i0];
                    size_t b1 = M.cell[(size_t)cl * NC + j * MAP_CELLS + i1 + 1];      // Zeilenende = Anfang der naechsten Zelle
                    if (b1 > b0) c.drawTriangles(&M.xy[b0 * 2], &tmap.roadArgb[b0], (int)(b1 - b0));
                }
            } else c.drawTriangles(M.xy.data(), tmap.roadArgb.data(), (int)tmap.roadArgb.size());
        }
        c.restore();
    }
    // 3 Rand: nur der Untergrund laeuft in die Grundfarbe zurueck; die Spur bleibt bis zur Schnittkante voll sichtbar
    mapEdgeFade(c, ML, 0, 0, W, H);
    if (cam) {
        c.save();
        c.translate(ax, ay); c.rotate((float)-theta); c.scale((float)(1 / s), (float)(1 / s)); c.translate((float)-cE, (float)cN);
        // 4 Spur: alle Baender in einem Aufruf (Licht, Schatten, Saum, Kern, Kurzstriche, Reflex)
        c.drawTriangles(tmap.trXY.data(), tmap.trC.data(), (int)tmap.trC.size());
        // beweglicher Endabschnitt: vorletzter Punkt bis zur angezeigten Position (keine Bewegung ueber den juengsten Fix hinaus)
        const GeoTrack& T = G->track;
        if (live && T.pts.size() >= 2 && T.segments() > 0 && (int)T.pts.size() - T.segStart.back() >= 2) {
            const GeoPt& p0 = T.pts[T.pts.size() - 2];
            float seg[4] = {p0.e, -p0.n, (float)tmap.cam.camE, (float)-tmap.cam.camN};
            if (std::hypot(seg[2] - seg[0], seg[3] - seg[1]) > 1e-3f) {
                static thread_local std::vector<float> txy[TB_N]; static thread_local std::vector<uint32_t> tcc[TB_N];
                for (int i = 0; i < TB_N; i++) { txy[i].clear(); tcc[i].clear(); }
                int cl = geoEdgeClass(T.pts, (int)T.pts.size() - 2);       // derselbe Helfer wie die feste Spur
                float pd[2] = {(float)tmap.tipPrevE, (float)tmap.tipPrevN};
                trackBands(seg, 2, &cl, s, TK, !tmap.tipPrev, true, tmap.tipPrev ? pd : nullptr, txy, tcc);
                if (cl >= 4) { float cu[2] = {0, (float)std::hypot(seg[2] - seg[0], seg[3] - seg[1])}; trackDashes(seg, 2, &cl, cu, s, TK.spd[4], txy[TB_DASH], tcc[TB_DASH]); }
                tmap.tipXY.clear(); tmap.tipC.clear();
                for (int i = 0; i < TB_N; i++) { tmap.tipXY.insert(tmap.tipXY.end(), txy[i].begin(), txy[i].end()); tmap.tipC.insert(tmap.tipC.end(), tcc[i].begin(), tcc[i].end()); }
                c.drawTriangles(tmap.tipXY.data(), tmap.tipC.data(), (int)tmap.tipC.size());
            }
        }
        // Richtungswinkel: nur mit mindestens 32 RP Abstand zum Fahrzeug (Abstand je Bild, Lage fest an der Weglaenge)
        tmap.chvTmpXY.clear(); tmap.chvTmpC.clear(); tmap.chvDrawn = 0; tmap.chvMinDist = 1e9f;
        for (const auto& cv : tmap.chv) {
            float x, y; toScreen(cv.e, cv.n, x, y);
            if (x < -20 || y < -20 || x > W + 20 || y > H + 20) continue;
            float d = live ? std::hypot(x - ax, y - ay) : 1e9f;
            if (live && d < 32) continue;
            tmap.chvTmpXY.insert(tmap.chvTmpXY.end(), tmap.chvXY.begin() + cv.at * 2, tmap.chvXY.begin() + (cv.at + cv.cnt) * 2);
            tmap.chvTmpC.insert(tmap.chvTmpC.end(), tmap.chvC.begin() + cv.at, tmap.chvC.begin() + cv.at + cv.cnt);
            tmap.chvDrawn++; tmap.chvMinDist = std::min(tmap.chvMinDist, d);
        }
        if (!tmap.chvTmpC.empty()) c.drawTriangles(tmap.chvTmpXY.data(), tmap.chvTmpC.data(), (int)tmap.chvTmpC.size());
        c.restore();
        // Lueckenenden: offener Ring r 5, Saum und neutrale Kontur
        for (int sg = 1; sg < T.segments(); sg++) {
            for (int idx : {T.segStart[sg] - 1, T.segStart[sg]}) {
                float x, y; toScreen(T.pts[idx].e, T.pts[idx].n, x, y);
                if (x < -10 || y < -10 || x > W + 10 || y > H + 10) continue;
                ring(c, x, y, 5, TK.rim, 4); ring(c, x, y, 5, TK.spd[4], 2);
            }
        }
        // 5 Marker: Start / Ende (Archiv) bzw. Fahrzeug (live) mit fester Basis und drehendem Pfeil
        const uint32_t white = 0xFFFFFFFF, dark = night ? 0xFF0B1116 : 0xFF1B2228;
        uint32_t aLite, aDark, aEdge; mapArrowColors(fam, aLite, aDark, aEdge);
        auto ringMark = [&](float x, float y, float r) { circle(c, x, y, r, dark); ring(c, x, y, r - 4.5f, white, 3); circle(c, x, y, r - 8.5f, aLite); };
        auto squareMark = [&](float x, float y) { c.drawRect(x - 12, y - 12, x + 12, y + 12, Paint(dark)); c.drawRect(x - 9, y - 9, x + 9, y + 9, Paint(white)); c.drawRect(x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, Paint(aDark)); };
        if (!live) {
            float fx, fy, lx, ly;
            toScreen(T.pts.front().e, T.pts.front().n, fx, fy); toScreen(T.pts.back().e, T.pts.back().n, lx, ly);
            bool same = std::hypot(fx - lx, fy - ly) < 8;
            if (G->info.kind == GK_SINGLE) ringMark(fx, fy, 12.5f);
            else if (same) { circle(c, fx, fy, 18, dark); ring(c, fx, fy, 15.5f, white, 3); squareMark(lx, ly); }   // Rundfahrt: Ring um Quadrat
            else { ringMark(fx, fy, 12.5f); squareMark(lx, ly); }
        } else {
            c.save(); c.translate(ax, ay);
            if (lost) mapMarkerLost(c, ML, 1);                              // offener Standortring statt Basis und Pfeil
            else {
                c.restore();
                CS.draw(c, spBase);                                         // Basis aus der Ebene (gleiche Pixel)
                c.save(); c.translate(ax, ay);
                if (accent) {                                               // einmaliger Akzent je Theme (gemeinsame Uhr)
                    float e = smooth(au), a = 1 - e;
                    if (fam == FAM_APEX) {
                        c.drawCircle(0, 0, 36 + 13 * e, Paint::strokeP(mapAlpha(ML.ac, 0.85f * a), 1.6f, CAP_BUTT));
                        for (int q = 0; q < 2; q++) {
                            float an = (float)((q ? 135 : -45) * M_PI / 180), co = std::cos(an), si = std::sin(an), r0 = 46 - 5 * e;
                            c.drawLine(co * r0, si * r0, co * (r0 + 6), si * (r0 + 6), Paint::strokeP(mapAlpha(ML.ac, a), 2.2f, CAP_ROUND));
                        }
                    } else if (fam == FAM_MAXIM) {
                        for (int q = 0; q < 3; q++) {
                            float x0 = 33 + 6.5f * q + 4 * (1 - e);
                            Path n2; n2.moveTo(x0 + 3, -6); n2.lineTo(x0 + 6.5f, -6); n2.lineTo(x0 + 3.5f, 6); n2.lineTo(x0, 6); n2.close();
                            c.drawPath(n2, Paint(mapAlpha(q == 2 ? 0xFFFFFFFFu : ML.ac, a)));
                        }
                    } else {
                        for (int q = 0; q < 2; q++) {
                            float sx = q ? 1.f : -1.f, bx = 21 * sx, by = 26 * sx, len = 12 * (1 - e);
                            Path sp; sp.moveTo(bx + sx * 2, by - 6 * sx); sp.lineTo(bx + sx * (6 + len), by + sx * (2 + len * 0.6f)); sp.lineTo(bx - sx * 2, by + sx * 4); sp.close();
                            c.drawPath(sp, Paint(mapAlpha(0xFFFFD43Au, a)));
                        }
                    }
                }
                bool arrow = tmap.cam.arrow && !std::isnan(tmap.cam.markerDeg);
                mapMarkerArrow(c, fam, night, 1, arrow, tmap.cam.markerDeg);   // Nordkarte: Pfeilwinkel = (geglaetteter) Kurs
            }
            c.restore();
        }
    }
    c.restore();   // Clip

    // ---------------------------------------------------------------- Leerzustaende
    auto center = [&](const std::string& a, const std::string& b2) {
        float cy = H / 2;
        if (!a.empty()) { float w = std::max(measure(c, a, FB, 20), b2.empty() ? 0.f : measure(c, b2, FI, 16)) + 48;
            rrect(c, W / 2 - w / 2, cy - 64, W / 2 + w / 2, cy + (b2.empty() ? 30 : 50), 14, ML.plate);
            tripNoGps(c, W / 2, cy - 30, 34, ML.sub);
            text(c, a, W / 2, cy + 18, FB, 20, ML.ink, AL_CENTER);
            if (!b2.empty()) text(c, b2, W / 2, cy + 40, FI, 16, ML.sub, AL_CENTER); }
    };
    std::string legendStatus;
    if (!G) {}
    else if (waiting) { center("Warte auf GPS", ""); legendStatus = "Warte auf GPS"; }
    else if ((G->flags & TG_GPSOFF) && !hasPts) { center("GPS-Aufzeichnung aus", ""); legendStatus = "GPS-Aufzeichnung aus"; }
    else if (!hasPts) {
        const TripSeries* sp = nullptr;
        for (const auto& se : trip.P) if (se.key == "kmh" || se.key == "gpsKmh") { sp = &se; break; }
        bool vals = false;
        if (sp) for (float v : sp->mx) if (!std::isnan(v)) { vals = true; break; }
        legendStatus = "Keine GPS-Punkte erfasst";
        if (vals) {                                                         // kleine Zeitreihe "Tempo über Zeit" mit echten Luecken
            float l = 40, r = W - 40, tp = 70, b = H - 50;
            text(c, "Tempo \xC3\xBC" "ber Zeit", l, 44, FB, 17, ML.ink, AL_LEFT);
            text(c, sp->maxText, r, 44, FI, 15, ML.sub, AL_RIGHT);
            ln(c, l, b, r, b, ML.line, 1.2f, CAP_BUTT);
            int n = (int)sp->mx.size();
            Path pa; bool open = false;
            for (int i = 0; i < n; i++) {
                float v = sp->mx[i];
                if (std::isnan(v)) { if (open) { c.drawPath(pa, Paint::strokeP(ML.ac, 2.5f, CAP_ROUND, JOIN_ROUND)); pa.reset(); open = false; } continue; }
                float x = l + (r - l) * (i + 0.5f) / n, y = b - (b - tp) * std::max(0.f, std::min(1.f, (v - sp->lo) / std::max(1e-3f, sp->hi - sp->lo)));
                if (!open) { pa.moveTo(x, y); open = true; } else pa.lineTo(x, y);
            }
            if (open) c.drawPath(pa, Paint::strokeP(ML.ac, 2.5f, CAP_ROUND, JOIN_ROUND));
            char tb[32]; int64_t m = sp->dur / 60000;
            snprintf(tb, sizeof tb, "%lld:%02lld", (long long)(m / 60), (long long)(m % 60));
            text(c, "0:00", l, b + 22, FI, 15, ML.sub, AL_LEFT); text(c, tb, r, b + 22, FI, 15, ML.sub, AL_RIGHT);
            text(c, "Keine GPS-Punkte erfasst", W / 2, b + 22, FI, 15, ML.sub, AL_CENTER);
        } else center("Keine GPS-Punkte erfasst", "");
    }

    // ---------------------------------------------------------------- feste Beschriftung (Bildschirmraum)
    // direkt: Massstab (folgt dem Zoom), Kurzinfo, Rahmen; danach die Ebenenstuecke in einem Zug (keine Ueberdeckung)
    if (cam) {
        // Massstab links unten (12, H−39) auf 151 × 28; Laenge = Meter / aktuelle Meter je RP (auch waehrend des Zooms)
        GeoBar bar = geoScaleBar(s, 90);
        if (bar.px > 0) {
            float tw = measure(c, bar.text, FB, 14), pw = std::max(151.f, 12 + bar.px + 12 + tw + 12);
            plate(c, 12, H - 39, 12 + pw, H - 11, 6);
            float bx0 = 24, by0 = H - 21;
            ln(c, bx0, by0, bx0 + bar.px, by0, ML.ink, 1.6f, CAP_BUTT);
            ln(c, bx0, by0 - 5, bx0, by0 + 0.8f, ML.ink, 1.6f, CAP_BUTT); ln(c, bx0 + bar.px, by0 - 5, bx0 + bar.px, by0 + 0.8f, ML.ink, 1.6f, CAP_BUTT);
            ln(c, bx0 + bar.px / 2, by0 - 3, bx0 + bar.px / 2, by0, ML.ink, 1.2f, CAP_BUTT);
            text(c, bar.text, bx0 + bar.px + 12, H - 20, FB, 14, ML.ink, AL_LEFT);
        }
    }
    // Kurzinfo (Archiv) bzw. Kartengrundlage ("Nur GPS-Spur", "Straßennetz lückenhaft"); der GPS-Zustand steht im Seitenkopf
    if (G && hasPts) {
        std::string a, b2;
        const std::string dauer = [&] { for (const auto& e : trip.O) if (e.k == "Dauer") return e.v; return std::string(DASH); }();
        if (!live) {
            if (G->info.kind == GK_REGULAR && !G->info.discrepancy && B.big) a = (trip.kBig.empty() ? DASH : trip.kBig) + " \xC2\xB7 " + dauer;
            else a = G->info.label;
            if (G->info.kind == GK_PARTIAL && B.big) b2 = "Gesamt " + (trip.kBig.empty() ? std::string(DASH) : trip.kBig);
            else if (G->info.discrepancy && B.big) b2 = "Gesamt " + (trip.kBig.empty() ? std::string(DASH) : trip.kBig);
        }
        std::string mapNote = gridOnly ? "Nur GPS-Spur" : patchy ? "Stra\xC3\x9F" "ennetz l\xC3\xBC" "ckenhaft" : (G->flags & TG_DAMAGED) ? "Teilarchiv" : "";
        if (!mapNote.empty()) b2 = b2.empty() ? mapNote : b2 + " \xC2\xB7 " + mapNote;
        // Grossansicht im Archiv: Uhrzeiten der Spur (nicht zwangslaeufig Fahrtbeginn/-ende), nie Koordinaten
        if (!live && B.big && trip.rFirst.size() >= 5 && trip.rLast.size() >= 5) {
            std::string f5 = trip.rFirst.substr(0, 5), l5 = trip.rLast.substr(0, 5);
            std::string tl = f5 == l5 ? "GPS-Punkt " + f5 : "Erster GPS-Punkt " + f5 + " \xC2\xB7 Letzter GPS-Punkt " + l5;
            b2 = b2.empty() ? tl : b2 + " \xC2\xB7 " + tl;
        }
        if (a.empty() && !b2.empty()) { a = b2; b2.clear(); }
        if (!a.empty()) {
            const float x0 = 86, maxW = W - 72 - x0 - 24;
            float tw = std::min(maxW, std::max(measure(c, a, FB, 15.5f), b2.empty() ? 0.f : measure(c, b2, FI, 13.5f)));
            float h2 = b2.empty() ? 34.f : 52.f;
            plate(c, x0, 27, x0 + tw + 24, 27 + h2, 8);
            text(c, cut(c, a, maxW, FB, 15.5f), x0 + 12, 27 + 22.5f, FB, 15.5f, ML.ink, AL_LEFT);
            if (!b2.empty()) text(c, cut(c, b2, maxW, FI, 13.5f), x0 + 12, 27 + 42, FI, 13.5f, ML.sub, AL_LEFT);
        }
    }
    // Rahmen und Trennlinie zur Legende
    if (fam == FAM_NITRO) {
        c.drawPath(block, Paint::strokeP(0xFF120F3E, 3, CAP_BUTT, JOIN_MITER));
        uint32_t cA = night ? 0xFF4BEFFF : 0xFF154AB5, cB = night ? 0xFF7B5CFF : 0xFF8384BD, cC = night ? 0xFFFFD43A : 0xFF5523B8;
        ln(c, 16, 1.5f, 104, 1.5f, cA, 2.5f, CAP_BUTT); ln(c, W * 0.33f, 1.5f, W * 0.59f, 1.5f, cB, 2.5f, CAP_BUTT); ln(c, W - 120, 1.5f, W - 16, 1.5f, cC, 2.5f, CAP_BUTT);
    } else if (fam == FAM_MAXIM) {
        c.drawPath(block, Paint::strokeP(mapAlpha(ML.line, 0.95f), 1.6f, CAP_BUTT, JOIN_MITER));
        uint32_t red = night ? 0xFFFF4D66 : 0xFFD81F45;
        Path tl; tl.moveTo(0, 32); tl.lineTo(0, 16); tl.lineTo(16, 0); tl.lineTo(64, 0);
        c.drawPath(tl, Paint::strokeP(red, 3, CAP_BUTT, JOIN_MITER));
        Path br; br.moveTo(W, B.h - 32); br.lineTo(W, B.h - 16); br.lineTo(W - 16, B.h); br.lineTo(W - 64, B.h);
        c.drawPath(br, Paint::strokeP(red, 3, CAP_BUTT, JOIN_MITER));
        for (int q = 0; q < 3; q++) { Path sl; float x0 = 126 + 7.f * q; sl.moveTo(x0 + 3, -1); sl.lineTo(x0 + 7, -1); sl.lineTo(x0 + 5, 3); sl.lineTo(x0 + 1, 3); sl.close(); c.drawPath(sl, Paint(mapAlpha(red, 0.75f))); }
    } else c.drawPath(block, Paint::strokeP(mapAlpha(ML.line, 0.95f), 1.4f, CAP_BUTT, JOIN_MITER));
    if (B.legend > 0) ln(c, 0, H, W, H, mapAlpha(ML.line, 0.9f), 1.2f, CAP_BUTT);

    CS.draw(c, spNorth); CS.draw(c, spOsm); CS.draw(c, spTog); CS.draw(c, spLeg);
    if (B.legend > 0 && !hasPts && !legendStatus.empty()) {
        text(c, legendStatus, 24, H + B.legend / 2 + 5.5f, FB, 15.5f, ML.sub, AL_LEFT);           // Legende -> wirklicher Status
    }
    c.restore();

    // ---------------------------------------------------------------- Trefferflaechen (Seitenkoordinaten in RP, hitD skaliert)
    if (G) {
        hitD(B.x, B.y, B.x + W, B.y + H, [this] { tripBig = !tripBig; tmap.bigT0 = uptime(); });
        tmap.togL = B.x + tx - 28; tmap.togT = B.y + ty - 28; tmap.togR = B.x + tx + 28; tmap.togB = B.y + ty + 28;
        hitD(tmap.togL, tmap.togT, tmap.togR, tmap.togB, [this] { tripBig = !tripBig; tmap.bigT0 = uptime(); });
        if (roads && cam) {
            float pw = std::max(237.f, measure(c, OSM, FI, 14.1f) + 16);
            hitD(B.x + W - 12 - pw, B.y + H - 39 - 10, B.x + W - 12, B.y + H - 39 + 38, [this] { tmap.sources = true; });   // Trefferhoehe 48
        }
    }
    float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - tc0).count();
    if (tmap.costUs.size() < 512) tmap.costUs.push_back(us); else { tmap.costUs[tmap.costI] = us; tmap.costI = (tmap.costI + 1) % 512; }
    tmap.fast = fast;
    if (live && hasPts && !lost && tmap.cam.moving) anim = true;
    return anim;
}

// ================================================================== Datenquellen der Karte (lokal, keine Verbindung)
void Painter::tripMapSources(Canvas& c) {
    const FamPal& p = P3;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    float B = tripB();
    rrect(c, 60, 110, 80 + B - 20, 590, 18, (p.panel & 0x00FFFFFFu) | 0xF5000000u);
    bool pr = pressed == (int)hits.size();
    if (pr) rrect(c, 66, 116, 330, 186, 12, t.pressed);
    ln(c, 108, 151, 94, 137, p.ink, 3); ln(c, 94, 137, 108, 123, p.ink, 3);
    text(c, "Kartendaten", 126, 160, FB, 28, p.ink, AL_LEFT);
    hit(66, 116, 330, 186, [this] { tmap.sources = false; });
    std::string ds = MapService::get().datenstand();
    const std::pair<const char*, std::string> rows[] = {
        {"Quelle", "\xC2\xA9 OpenStreetMap contributors"},
        {"Lizenz", "Open Database License (ODbL) 1.0"},
        {"Datenstand", ds.empty() ? std::string(DASH) : ds},
        {"Urheberrecht", "https://www.openstreetmap.org/copyright"},
        {"Lizenztext", "https://opendatacommons.org/licenses/odbl/1-0/"},
        {"Verwendung", "Stra\xC3\x9F" "ennetz aus dem lokalen Index auf dem Ger\xC3\xA4t, ohne Netzverbindung"},
    };
    float y = 226;
    for (const auto& r : rows) {
        text(c, r.first, 96, y, FI, 20, p.sub, AL_LEFT);
        text(c, cut(c, r.second, B - 270, FB, 21), 290, y, FB, 21, p.ink, AL_LEFT);
        y += 54;
    }
}

}  // namespace k706
