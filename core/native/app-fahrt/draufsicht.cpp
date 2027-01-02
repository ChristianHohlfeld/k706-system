// 2.22: Draufsicht aus dem Kachel-Zwischenspeicher der 3D-Fahrt. Siehe draufsicht.h. Laeuft nie im GL-Thread.
#include "draufsicht.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include "../fahrt/p2_daten.h"
#include "kern/geo/earcut.h"
#include "kern/geo/roads.h"
#include "mvt.h"
#include "tiles.h"
namespace draufsicht {
namespace {
constexpr double PI = 3.14159265358979323846;
struct Bau {
    std::vector<float> xy[ARTEN];
    float k = 1;
    void ecke(int a, float x, float y) { xy[a].push_back(x * k); xy[a].push_back(-y * k); }
    void dreieck(int a, kern::Vec2 p, kern::Vec2 q, kern::Vec2 r) { ecke(a, p.x, p.y); ecke(a, q.x, q.y); ecke(a, r.x, r.y); }
    /** Band der Breite w (m) entlang einer Linie; stumpfe Stoesse, Ecken durch Ueberlappung geschlossen. */
    void band(int a, const std::vector<kern::Vec2>& p, float w, bool zu) {
        const size_t n = p.size(), m = zu ? n : n - 1;
        for (size_t i = 0; i < m && n >= 2; ++i) {
            kern::Vec2 u = p[i], v = p[(i + 1) % n];
            float dx = v.x - u.x, dy = v.y - u.y, len = std::hypot(dx, dy);
            if (len < .05f) continue;
            float ex = dx / len * w * .5f, ey = dy / len * w * .5f, nx = -ey, ny = ex;
            kern::Vec2 a0{u.x - ex + nx, u.y - ey + ny}, a1{u.x - ex - nx, u.y - ey - ny}, b0{v.x + ex + nx, v.y + ey + ny}, b1{v.x + ex - nx, v.y + ey - ny};
            dreieck(a, a0, a1, b1); dreieck(a, a0, b1, b0);
        }
    }
    void flaeche(int a, const std::vector<std::vector<kern::Vec2>>& ringe, kern::Earcut& ec, std::vector<kern::f64>& c, std::vector<kern::u32>& loch, std::vector<kern::u32>& tri) {
        c.clear(); loch.clear(); tri.clear();
        for (size_t r = 0; r < ringe.size(); ++r) {
            if (ringe[r].size() < 3) { if (r == 0) return; continue; }
            if (r) loch.push_back(static_cast<kern::u32>(c.size() / 2));
            for (const auto& q : ringe[r]) { c.push_back(q.x); c.push_back(q.y); }
        }
        if (c.size() < 6) return;
        ec.triangulate(c.data(), static_cast<kern::u32>(c.size() / 2), loch.data(), static_cast<kern::u32>(loch.size()), tri);
        for (size_t i = 0; i + 2 < tri.size(); i += 3)
            for (int j = 0; j < 3; ++j) ecke(a, static_cast<float>(c[tri[i + j] * 2]), static_cast<float>(c[tri[i + j] * 2 + 1]));
    }
};
// Eigener Zugang zum selben Cache-Ordner wie die 3D-Fahrt (gleiche Dateien, gleiche Grenze, atomare Ersetzung).
struct Abruf : p2::Netz {
    const Holen* holen = nullptr;
    int get(const std::string& url, std::vector<uint8_t>& body, uint64_t& n) override { return holen && *holen ? (*holen)(url, body, n) : -1; }
};
// Zwei Zugaenge zum selben Ordner: einer liest nur Dateien, einer darf abrufen. So wartet das Lesen vorhandener Kacheln
// nie auf einen langsamen Abruf (M3). Gleichzeitige Abrufe derselben Kachel verhindert der Kachelcache selbst (M4).
// Nie abgebaut: Ein Worker kann beim Prozessende noch in einem Abruf stecken.
std::mutex &platte_mu = *new std::mutex, &netz_mu = *new std::mutex;
Abruf& abruf = *new Abruf;
p2::Kachelcache &platte = *new p2::Kachelcache, &netz = *new p2::Kachelcache;
std::string &platte_ordner = *new std::string, &netz_ordner = *new std::string;
}  // namespace

void nummer(double lat, double lon, int z, int& x, int& y) { const sc::TileKey k = sc::tile_at(lon, lat, z); x = k.x; y = k.y; }

void rechteck(int z, int x, int y, double lat0, double lon0, double radius, float& l, float& t, float& r, float& b) {
    sc::TileKey key; key.z = z; key.x = x; key.y = y;
    double lon, lat, c = std::cos(lat0 * PI / 180), f = radius * PI / 180;
    sc::tile_lonlat(key, 0, 0, lon, lat); l = static_cast<float>((lon - lon0) * c * f); t = static_cast<float>(-(lat - lat0) * f);
    sc::tile_lonlat(key, 1, 1, lon, lat); r = static_cast<float>((lon - lon0) * c * f); b = static_cast<float>(-(lat - lat0) * f);
}

Stand lesen(const std::string& ordner, int z, int x, int y, double lat0, double lon0, double radius, const Holen& holen, Kachel& out) {
    out = Kachel(); out.z = z; out.x = x; out.y = y;
    out.zelle.assign(static_cast<size_t>(ARTEN) * FAECHER + 1, 0);       // auch leere Kacheln (Meer) tragen eine gueltige Ordnung
    if (z < ZOOM_GROB || z > ZOOM || x < 0 || y < 0 || x >= (1 << z) || y >= (1 << z)) return ABGELEHNT;
    rechteck(z, x, y, lat0, lon0, radius, out.l, out.t, out.r, out.b);
    std::vector<uint8_t> bytes;
    int st = -1;
    if (ordner.empty()) return FEHLT;
    if (!holen) {
        std::lock_guard<std::mutex> l(platte_mu);
        if (ordner != platte_ordner) { platte.init(ordner, nullptr); platte_ordner = ordner; }
        st = platte.lade(z, x, y, bytes);
    } else {
        std::lock_guard<std::mutex> l(netz_mu);
        if (ordner != netz_ordner) { netz.init(ordner, &abruf); netz_ordner = ordner; }
        abruf.holen = &holen;
        st = netz.lade(z, x, y, bytes);
        abruf.holen = nullptr;
    }
    if (st == -2) return ABGELEHNT;
    if (st < 0 || bytes.empty()) return holen ? NETZ : FEHLT;
    out.da = true;
    if (bytes.size() <= 1) return DA;                                    // leere Kachel (Meer)
    sc::mvt::Tile tile;
    const bool fein = z >= ZOOM;                                         // Gebaeude nur in der feinsten Stufe
    if (!(fein ? sc::mvt::decode(kern::Span<const kern::u8>(bytes.data(), bytes.size()), tile, {"building", "transportation", "water", "park", "landcover"})
               : sc::mvt::decode(kern::Span<const kern::u8>(bytes.data(), bytes.size()), tile, {"transportation", "water", "park", "landcover"}))) {
        // Beschaedigte Datei im Zwischenspeicher: entfernen, damit der naechste Abruf sie ersetzt (sonst bliebe sie fuer immer).
        std::remove((ordner + "/omt/" + std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y) + ".mvt").c_str());
        out.da = false; return ABGELEHNT;
    }
    kern::GeoProjector proj;
    if (!proj.init(lon0, lat0)) { out.da = false; return ABGELEHNT; }
    sc::TileKey key; key.z = z; key.x = x; key.y = y;
    const float bf = breite(z);
    sc::MapFeatures f;
    sc::extract(tile, key, proj, f);
    Bau bau; bau.k = static_cast<float>(radius / kern::GeoProjector::kEarthRadius);
    kern::Earcut ec; std::vector<kern::f64> c; std::vector<kern::u32> loch, tri;
    for (const auto& a : f.areas) {
        const int art = a.kind == sc::AreaKind::water ? WASSER : (a.kind == sc::AreaKind::park || a.kind == sc::AreaKind::wood || a.kind == sc::AreaKind::grass) ? GRUEN : -1;
        if (art >= 0) bau.flaeche(art, a.rings, ec, c, loch, tri);
    }
    for (const auto& r : f.roads) {
        if (r.points.size() < 2) continue;
        if (sc::road_is_water(r.cls)) { bau.band(WASSER, r.points, std::max(3.f * bf, sc::road_width(r.cls)), false); continue; }
        const bool gross = r.cls <= sc::RoadClass::secondary, klein = r.cls >= sc::RoadClass::service;
        // Breiten in m: echte Fahrbahnbreite, mindestens so breit, dass die Strasse im Stadtmassstab sichtbar bleibt.
        bau.band(gross ? HAUPT : klein ? WEG : STRASSE, r.points, std::max((gross ? 9.f : klein ? 3.f : 5.5f) * bf, sc::road_width(r.cls)), false);
        ++out.wege;
    }
    if (fein) for (const auto& h : f.buildings) {
        if (h.rings.empty() || h.rings[0].size() < 3) continue;
        bau.flaeche(HAUS, h.rings, ec, c, loch, tri);                  // nur die Flaeche: Umrisse wuerden die Dreieckszahl verdoppeln
        ++out.haeuser;
    }
    size_t n = 0; for (auto& v : bau.xy) n += v.size();
    out.xy.reserve(n); out.art.reserve(n / 2);
    out.zelle.assign(static_cast<size_t>(ARTEN) * FAECHER + 1, 0);
    const float zw = (out.r - out.l) / ZELLEN, zh = (out.b - out.t) / ZELLEN;
    std::vector<uint32_t> fach, zahl(FAECHER);
    for (int a = 0; a < ARTEN; ++a) {
        out.start[a] = static_cast<uint32_t>(out.art.size());
        const std::vector<float>& v = bau.xy[a]; const size_t tris = v.size() / 6;
        fach.assign(tris, 0); std::fill(zahl.begin(), zahl.end(), 0u);
        for (size_t i = 0; i < tris; ++i) {                              // Fach je Dreieck: Zelle des Schwerpunkts, grosse ins letzte Fach
            const float* q = &v[i * 6];
            const float x0 = std::min({q[0], q[2], q[4]}), x1 = std::max({q[0], q[2], q[4]}), y0 = std::min({q[1], q[3], q[5]}), y1 = std::max({q[1], q[3], q[5]});
            uint32_t f = ZELLEN * ZELLEN;
            if (zw > 0 && zh > 0 && x1 - x0 <= zw && y1 - y0 <= zh) {
                const int ci = std::clamp(static_cast<int>(((q[0] + q[2] + q[4]) / 3 - out.l) / zw), 0, ZELLEN - 1);
                const int cj = std::clamp(static_cast<int>(((q[1] + q[3] + q[5]) / 3 - out.t) / zh), 0, ZELLEN - 1);
                f = static_cast<uint32_t>(cj * ZELLEN + ci);
            }
            fach[i] = f; ++zahl[f];
        }
        const size_t basis = out.xy.size(); uint32_t lauf = 0;
        std::vector<uint32_t> ziel(FAECHER);
        for (int f = 0; f < FAECHER; ++f) { out.zelle[static_cast<size_t>(a) * FAECHER + f] = static_cast<uint32_t>(basis / 2) + lauf * 3; ziel[f] = lauf; lauf += zahl[f]; }
        out.xy.resize(basis + v.size());
        for (size_t i = 0; i < tris; ++i) { const uint32_t z = ziel[fach[i]]++; for (int k = 0; k < 6; ++k) out.xy[basis + static_cast<size_t>(z) * 6 + k] = v[i * 6 + k]; }
        out.art.insert(out.art.end(), v.size() / 2, static_cast<uint8_t>(a));
    }
    out.start[ARTEN] = static_cast<uint32_t>(out.art.size());
    out.zelle.back() = out.start[ARTEN];
    return DA;
}

Stand strassen(const std::string& ordner, int x, int y, double lat0, double lon0, double radius, std::vector<Linie>& out) {
    out.clear();
    if (ordner.empty()) return FEHLT;
    std::vector<uint8_t> bytes; int st = -1;
    {
        std::lock_guard<std::mutex> l(platte_mu);
        if (ordner != platte_ordner) { platte.init(ordner, nullptr); platte_ordner = ordner; }
        st = platte.lade(ZOOM, x, y, bytes);
    }
    if (st < 0 || bytes.empty()) return FEHLT;
    if (bytes.size() <= 1) return DA;
    sc::mvt::Tile tile;
    if (!sc::mvt::decode(kern::Span<const kern::u8>(bytes.data(), bytes.size()), tile, {"transportation"})) return ABGELEHNT;
    const int at = tile.layer("transportation");
    if (at < 0) return DA;
    const sc::mvt::Layer& l = tile.layers[static_cast<size_t>(at)];
    const double ext = l.extent ? l.extent : 4096, c = std::cos(lat0 * PI / 180), f = radius * PI / 180;
    sc::TileKey key; key.z = ZOOM; key.x = x; key.y = y;
    static const char* const NAMEN[] = {"motorway", "trunk", "primary", "secondary", "tertiary", "minor", "service", "track"};
    for (const auto& m : l.features) {
        if (m.type != sc::mvt::GeomType::line) continue;
        const std::string_view cls = l.text(m, "class");
        int k = -1; for (int i = 0; i < 8; ++i) if (cls == NAMEN[i]) k = i;
        if (k < 0) continue;                                             // Fusswege, Bahn, Faehre, Baustelle: dort faehrt kein Auto
        const std::string_view b = l.text(m, "brunnel");
        Linie v; v.klasse = static_cast<uint8_t>(k); v.ebene = b == "bridge" ? 1 : b == "tunnel" ? 2 : 0;
        const double ein = l.number(m, "oneway", 0); v.einbahn = ein > 0 ? 1 : ein < 0 ? -1 : 0;
        // Kacheln wiederholen Linien 26 m in die Nachbarn hinein: je Kachel zaehlt nur ihr eigenes Quadrat.
        auto punkt = [&](double px, double py) { double lon, lat; sc::tile_lonlat(key, px / ext, py / ext, lon, lat); v.en.push_back((lon - lon0) * c * f); v.en.push_back((lat - lat0) * f); };
        auto ende = [&] { if (v.en.size() >= 4) out.push_back(v); v.en.clear(); };
        for (const auto& teil : m.parts) {
            for (size_t i = 0; i + 1 < teil.size(); ++i) {
                const double ax = teil[i].x, ay = teil[i].y, dx = teil[i + 1].x - ax, dy = teil[i + 1].y - ay;
                double u0 = 0, u1 = 1;
                auto schnitt = [&](double p, double q) { if (p == 0) { if (q < 0) u1 = -1; } else if (p < 0) u0 = std::max(u0, q / p); else u1 = std::min(u1, q / p); };
                schnitt(-dx, ax); schnitt(dx, ext - ax); schnitt(-dy, ay); schnitt(dy, ext - ay);
                if (u0 > u1 || (u0 == u1 && (dx != 0 || dy != 0))) { ende(); continue; }
                if (v.en.empty()) punkt(ax + dx * u0, ay + dy * u0);
                punkt(ax + dx * u1, ay + dy * u1);
                if (u1 < 1) ende();
            }
            ende();
        }
    }
    return DA;
}
}  // namespace draufsicht
