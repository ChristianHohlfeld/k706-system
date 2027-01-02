// P2-Welt, siehe p2_welt.h.
#include "p2_welt.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "kern/core/base.h"
#include "kern/geo/buildings.h"
#include "kern/geo/earcut.h"
#include "kern/geo/mesh_data.h"
#include "p2_astra.h"
#include "tiles.h"

using namespace kern;

namespace p2 {

namespace {
std::atomic<int> g_opt{-1};
}
int optimierung() {
  int v = g_opt.load();
  if (v < 0) {
    const char* e = std::getenv("P2_OPT");
    v = e ? static_cast<int>(std::strtol(e, nullptr, 0)) : kOptAlle;
    g_opt = v;
  }
  return v;
}
void optimierung_setzen(int bits) { g_opt = bits; }


namespace {

int floor_div2(int v) { return v >= 0 ? v / 2 : -((-v + 1) / 2); }

// Höhen der flachen Ebenen (m über Boden 0). Jede Farbe hat ihre eigene Ebene: nichts Verschiedenfarbiges liegt
// koplanar übereinander. 2 cm Abstand: bei Augenhöhe 1,45 m und Tiefenpuffer 24 bit (near 1 m) weit über der
// Auflösung (die Ebenen trennen sich entlang des Sehstrahls um 2 cm * d / 1,45 m).
constexpr float kZFlaeche[] = {0.03f, 0.075f, 0.09f, 0.06f, 0.045f, 0.105f};   // wasser, park, wald, wiese, sand, sport
constexpr float kZStrasse[] = {0.13f, 0.15f, 0.17f, 0.19f, 0.21f, 0.23f, 0.25f};  // weg … autobahn
constexpr float kZMarkierung = 0.28f;

int klasse(sc::RoadClass c) {
  switch (c) {
    case sc::RoadClass::motorway: return static_cast<int>(Strassenklasse::autobahn);
    case sc::RoadClass::trunk: case sc::RoadClass::primary: return static_cast<int>(Strassenklasse::haupt);
    case sc::RoadClass::secondary: case sc::RoadClass::tertiary: return static_cast<int>(Strassenklasse::sammel);
    case sc::RoadClass::minor: return static_cast<int>(Strassenklasse::neben);
    case sc::RoadClass::service: return static_cast<int>(Strassenklasse::zufahrt);
    case sc::RoadClass::pedestrian: return static_cast<int>(Strassenklasse::fussgaenger);
    case sc::RoadClass::track: case sc::RoadClass::path: return static_cast<int>(Strassenklasse::weg);
    default: return -1;   // Wasserlauf
  }
}

int flaeche(sc::AreaKind k) {
  switch (k) {
    case sc::AreaKind::water: return 0;
    case sc::AreaKind::park: return 1;
    case sc::AreaKind::wood: return 2;
    case sc::AreaKind::grass: return 3;
    case sc::AreaKind::sand: return 4;
    default: return 5;
  }
}

Rgb rgb(const Farbe& f) { return {f.r, f.g, f.b}; }

// Sutherland-Hodgman an einem achsparallelen Rechteck (x0, y0, x1, y1).
std::vector<Vec2> ring_schneiden(const std::vector<Vec2>& in, const double r[4]) {
  std::vector<Vec2> a = in, b;
  for (int s = 0; s < 4 && a.size() >= 3; ++s) {
    auto drin = [&](Vec2 p) { return s == 0 ? p.x >= r[0] : s == 1 ? p.x <= r[2] : s == 2 ? p.y >= r[1] : p.y <= r[3]; };
    auto schnitt = [&](Vec2 p, Vec2 q) {
      const double v = s == 0 ? r[0] : s == 1 ? r[2] : s == 2 ? r[1] : r[3];
      const double t = s < 2 ? (v - p.x) / (q.x - p.x) : (v - p.y) / (q.y - p.y);
      return Vec2{static_cast<f32>(p.x + (q.x - p.x) * t), static_cast<f32>(p.y + (q.y - p.y) * t)};
    };
    b.clear();
    for (size_t i = 0; i < a.size(); ++i) {
      const Vec2 p = a[i], q = a[(i + 1) % a.size()];
      const bool dp = drin(p), dq = drin(q);
      if (dp) b.push_back(p);
      if (dp != dq) b.push_back(schnitt(p, q));
    }
    a.swap(b);
  }
  return a.size() >= 3 ? a : std::vector<Vec2>{};
}

void anhaengen(MeshData& dst, const MeshData& src) {
  const u32 base = dst.vertex_count();
  dst.positions.insert(dst.positions.end(), src.positions.begin(), src.positions.end());
  dst.normals.insert(dst.normals.end(), src.normals.begin(), src.normals.end());
  dst.colors.insert(dst.colors.end(), src.colors.begin(), src.colors.end());
  if (src.indices.empty())
    for (u32 i = 0; i < src.vertex_count(); ++i) dst.indices.push_back(base + i);
  else
    for (u32 i : src.indices) dst.indices.push_back(base + i);
}

// Versatzstufen (0..12) für Gebäude: Gebäude mit koplanaren, gleich ausgerichteten Wandstücken (Gebäude und
// Gebäudeteil, gestapelte Bauteile) bekommen verschiedene Stufen. Wände werden nach Richtung (1°) und Abstand der
// Wandebene vom Ursprung (10 cm, Nachbarfach mit) einsortiert; Konflikt, wenn sich die Abschnitte überlappen.
// Startwert aus dem Seed. Je Kachel bzw. für das ganze amtliche Paket berechnet -> über Zellgrenzen gleich.
std::vector<uint8_t> stufen_faerben(const std::vector<const std::vector<std::vector<Vec2>>*>& ringe, const std::vector<uint32_t>& seed) {
  const size_t n = ringe.size();
  std::vector<uint8_t> st(n, 0);
  struct W { uint32_t g; float a, b; };
  std::unordered_map<uint64_t, std::vector<W>> ebenen;
  std::vector<std::vector<uint32_t>> nb(n);
  for (uint32_t g = 0; g < n; ++g) {
    for (size_t ri = 0; ri < ringe[g]->size(); ++ri) {
      const auto& r = (*ringe[g])[ri];
      const size_t m = r.size();
      if (m < 3) continue;
      double fl = 0;
      for (size_t i = 0; i < m; ++i) fl += static_cast<double>(r[i].x) * r[(i + 1) % m].y - static_cast<double>(r[(i + 1) % m].x) * r[i].y;
      const double sg = (fl > 0 ? 1.0 : -1.0) * (ri == 0 ? 1.0 : -1.0);
      for (size_t i = 0; i < m; ++i) {
        const Vec2 p = r[i], q = r[(i + 1) % m];
        const double dx = q.x - p.x, dy = q.y - p.y, l = std::hypot(dx, dy);
        if (l < 0.5) continue;
        const double nx = sg * dy / l, ny = -sg * dx / l;          // Außennormale
        const int ang = static_cast<int>(std::lround(std::atan2(ny, nx) * 57.29578)) % 360;
        const double off = nx * p.x + ny * p.y;                    // Ebenenabstand
        const double ux = -ny, uy = nx;                            // Richtung entlang der Wand
        float a = static_cast<float>(ux * p.x + uy * p.y), b = static_cast<float>(ux * q.x + uy * q.y);
        if (a > b) std::swap(a, b);
        const int o = static_cast<int>(std::floor(off / 0.1));
        for (int da = -1; da <= 1; ++da)
          for (int dof = 0; dof <= 1; ++dof) {
            const uint64_t k = (static_cast<uint64_t>(static_cast<uint32_t>((ang + da + 360) % 360)) << 32) | static_cast<uint32_t>(o + dof);
            auto& v = ebenen[k];
            for (const W& w : v)
              if (w.g != g && w.a < b - 0.05f && a < w.b - 0.05f) { nb[g].push_back(w.g); nb[w.g].push_back(g); }
            if (da == 0) v.push_back({g, a, b});
          }
      }
    }
  }
  for (uint32_t i = 0; i < n; ++i) {
    bool belegt[13] = {};
    for (uint32_t j : nb[i]) if (j < i) belegt[st[j]] = true;
    const int start = static_cast<int>((seed[i] * 2246822519u >> 16) % 13);
    st[i] = static_cast<uint8_t>(start);
    for (int k = 0; k < 13; ++k) if (!belegt[(start + k) % 13]) { st[i] = static_cast<uint8_t>((start + k) % 13); break; }
  }
  return st;
}

}  // namespace

bool punkt_in_polygon(double x, double y, const std::vector<double>& p) {
  bool c = false;
  const size_t n = p.size() / 2;
  for (size_t i = 0, j = n - 1; i < n; j = i++)
    if ((p[i * 2 + 1] > y) != (p[j * 2 + 1] > y) &&
        x < (p[j * 2] - p[i * 2]) * (y - p[i * 2 + 1]) / (p[j * 2 + 1] - p[i * 2 + 1] + 1e-300) + p[i * 2])
      c = !c;
  return c;
}

bool Amtlich::laden(const uint8_t* p, size_t n) {
  const uint8_t* e = p + n;
  auto rd = [&](void* d, size_t k) { if (static_cast<size_t>(e - p) < k) return false; std::memcpy(d, p, k); p += k; return true; };
  char mag[4];
  uint32_t ver = 0, nc = 0, cnt = 0;
  if (!rd(mag, 4) || std::memcmp(mag, "KP2A", 4) || !rd(&ver, 4) || ver != 1 || !rd(&nc, 4)) return false;
  abdeckung.resize(nc * 2);
  if (!rd(abdeckung.data(), nc * 16) || !rd(&cnt, 4)) return false;
  g.resize(cnt);
  for (G& b : g) {
    uint32_t nr = 0;
    if (!rd(&b.seed, 4) || !rd(&b.basis, 4) || !rd(&b.hoehe, 4) || !rd(&nr, 4) || nr > 1000) return false;
    b.ringe.resize(nr);
    for (auto& r : b.ringe) {
      uint32_t k = 0;
      if (!rd(&k, 4) || k > 100000) return false;
      r.resize(k * 2);
      for (uint32_t i = 0; i < k * 2; ++i) { int32_t v; if (!rd(&v, 4)) return false; r[i] = v * 1e-7; }
    }
  }
  return true;
}

// Straßennetz einer Kachel für Astras Straßenvertrag: Wege gleicher Klasse/Breite an Punkten mit genau zwei
// Enden zu Linien verbunden, Bogenlänge fortlaufend (keine Rücksetzung an Zell- oder Wegegrenzen), Knoten an
// Kreuzungen und Breitenwechseln (dort zeichnet uKind 7 eine Fläche ohne Randbänder).
struct AstraNetz {
  struct Linie { int klasse = 0, ebene = 0; float breite = 0, laenge = 0; std::vector<Vec2> p; std::vector<float> s; float b[4] = {}; };
  struct Knoten { Vec2 p; float faktor = 1, breite_max = 0; int klasse_max = 0; bool nur_wege = true; };
  std::vector<Linie> linien;
  std::vector<Knoten> knoten;
};

namespace {
void netz_bauen(const std::vector<sc::MapFeatures::Road>& roads, AstraNetz& n);
}

struct Welt::KachelDaten {
  sc::MapFeatures f;
  AstraNetz netz;
  std::vector<Vec2> mitte;             // Schwerpunkt je Gebäude
  std::vector<uint8_t> geschaetzt;     // Höhe = OpenMapTiles-Standard (5 m), also nicht aus den Daten
  std::vector<uint8_t> stufe;          // Astra: Fassaden-Versatzstufe je Gebäude
  double r[4] = {};
};

struct Welt::Ergebnis {
  int ix = 0, iy = 0, gen = 0;
  MeshData haupt, kanten;
  std::vector<uint8_t> feld;   // Astra-Schattenfeld R8 (kFeld^2), leer = keins
  int feld_x = 0, feld_y = 0, feld_m = 0;
  uint32_t osm = 0, osm_std = 0, amt = 0;
  double bau_ms = 0;
};

Welt::Welt() = default;
Welt::~Welt() { stop(); }

void Welt::kachel_rechteck(int x, int y, double r[4]) const {
  sc::TileKey k;
  k.x = x; k.y = y;
  double lo0, la0, lo1, la1, x0, y0, x1, y1;
  sc::tile_lonlat(k, 0, 0, lo0, la0);
  sc::tile_lonlat(k, 1, 1, lo1, la1);
  proj_.project(lo0, la0, x0, y0);
  proj_.project(lo1, la1, x1, y1);
  r[0] = std::min(x0, x1); r[1] = std::min(y0, y1); r[2] = std::max(x0, x1); r[3] = std::max(y0, y1);
}

bool Welt::start(Renderer* r, Kachelcache* cache, double lon0, double lat0, const Amtlich* a) {
  stop();
  r_ = r;
  cache_ = cache;
  if (!proj_.init(lon0, lat0)) return false;
  amt_.clear(); amt_zellen_.clear(); amt_abdeckung_.clear();
  if (a) {
    for (size_t i = 0; i + 1 < a->abdeckung.size(); i += 2) {
      double x, y;
      proj_.project(a->abdeckung[i], a->abdeckung[i + 1], x, y);
      amt_abdeckung_.insert(amt_abdeckung_.end(), {x, y});
    }
    for (const Amtlich::G& g : a->g) {
      AmtG b{g.seed, g.basis, g.hoehe, 0, 0, {}};
      for (const auto& rr : g.ringe) {
        std::vector<Vec2> m;
        for (size_t i = 0; i + 1 < rr.size(); i += 2) {
          double x, y;
          proj_.project(rr[i], rr[i + 1], x, y);
          m.push_back({static_cast<f32>(x), static_cast<f32>(y)});
        }
        b.ringe.push_back(std::move(m));
      }
      if (b.ringe.empty() || b.ringe[0].size() < 3) continue;
      for (Vec2 p : b.ringe[0]) { b.cx += p.x; b.cy += p.y; }
      b.cx /= b.ringe[0].size(); b.cy /= b.ringe[0].size();
      amt_zellen_[schluessel(static_cast<int>(std::floor(b.cx / kZelle)), static_cast<int>(std::floor(b.cy / kZelle)))].push_back(
          static_cast<uint32_t>(amt_.size()));
      amt_.push_back(std::move(b));
    }
    std::vector<const std::vector<std::vector<Vec2>>*> rr;
    std::vector<uint32_t> sd;
    for (const AmtG& g : amt_) { rr.push_back(&g.ringe); sd.push_back(g.seed); }
    const std::vector<uint8_t> st = stufen_faerben(rr, sd);
    for (size_t i = 0; i < amt_.size(); ++i) amt_[i].stufe = st[i];
  }
  ende_ = false;
  thread_ = std::thread([this] { arbeiter(); });
  return true;
}

void Welt::stop() {
  if (thread_.joinable()) {
    { std::lock_guard<std::mutex> l(mu_); ende_ = true; }
    cv_.notify_all();
    thread_.join();
  }
  if (r_)
    for (auto& [k, z] : zellen_) {
      if (z.haupt) r_->remove(z.id_haupt);
      if (z.feld) AstraWelt::feld_freigeben(z.feld);
    }
  if (r_)
    for (auto& [k, b] : bloecke_) if (b.da) r_->remove(b.id);
  bloecke_.clear();
  zellen_.clear(); kacheln_.clear(); auftraege_.clear(); fertig_.clear();
  st_ = {};
}

// C: siehe p2_welt.h (Ursprungswechsel ohne Warten auf den Lader)
void Welt::netze_freigeben() {
  std::lock_guard<std::mutex> l(mu_);
  if (r_) {
    for (auto& [k, z] : zellen_) {
      if (z.haupt) r_->remove(z.id_haupt);
      if (z.feld) AstraWelt::feld_freigeben(z.feld);
    }
    for (auto& [k, b] : bloecke_) if (b.da) r_->remove(b.id);
  }
  bloecke_.clear();
  zellen_.clear();
  fertig_.clear();
}

void Welt::thema(const Thema& t) {
  std::lock_guard<std::mutex> l(mu_);
  thema_ = std::make_shared<const Thema>(t);
  ++gen_;
  auftraege_.erase(std::remove_if(auftraege_.begin(), auftraege_.end(), [](const Auftrag& a) { return a.art == 1; }), auftraege_.end());
  for (auto& [k, z] : zellen_) z.gen_angefragt = -1;
}

void Welt::arbeiter() {
#ifdef __linux__
  setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);   // 2.22.8: Laden nimmt dem Zeichnen keine Rechenzeit weg
#endif
  for (;;) {
    Auftrag a;
    {
      std::unique_lock<std::mutex> l(mu_);
      cv_.wait(l, [&] { return ende_ || (!pause_ && !auftraege_.empty()); });   // C: pause_ (anhalten)
      if (ende_) return;
      const double x = ax_, y = ay_;
      size_t best = 0;
      double bd = 1e300;
      for (size_t i = 0; i < auftraege_.size(); ++i) {
        const Auftrag& q = auftraege_[i];
        const double d = std::hypot(q.x - x, q.y - y) - (q.art == 0 ? 1500 : 0);   // Kacheln zuerst: sie geben Zellen frei
        if (d < bd) { bd = d; best = i; }
      }
      a = auftraege_[best];
      auftraege_.erase(auftraege_.begin() + static_cast<long>(best));
    }
    if (a.art == 0) {
      kachel_laden(a.a, a.b);
    } else {
      auto e = std::make_unique<Ergebnis>();
      zelle_bauen(a.a, a.b, a.gen, *e);
      std::lock_guard<std::mutex> l(mu_);
      fertig_.push_back(std::move(e));
    }
  }
}

void Welt::kachel_laden(int x, int y) {
  std::vector<uint8_t> bytes;
  int st = cache_->lade(sc::kTileZoom, x, y, bytes);
  sc::mvt::Tile t;
  auto lesbar = [&] { t = {}; return bytes.size() > 1 && sc::mvt::decode(Span<const u8>(bytes.data(), bytes.size()), t); };
  bool gelesen = st >= 0 && lesbar();
  if (st == 0 && !gelesen && bytes.size() > 1) {
    // K706 2.22.1: Die gespeicherte Datei ist beschädigt. Nicht als leere Kachel werten, sondern verwerfen und neu holen;
    // ohne Netz gilt sie als fehlend und wird wie jede fehlende Kachel später nachgeholt.
    cache_->verwerfen(sc::kTileZoom, x, y);
    bytes.clear();
    st = cache_->lade(sc::kTileZoom, x, y, bytes);
    gelesen = st >= 0 && lesbar();
  }
  auto d = std::make_shared<KachelDaten>();
  kachel_rechteck(x, y, d->r);
  bool ok = false;
  if (st >= 0) {
    ok = true;
    if (gelesen) {
      sc::TileKey k;
      k.x = x; k.y = y;
      sc::extract(t, k, proj_, d->f);
    }
    // Amtliche Abdeckung: dort gelten die amtlichen Gebäude, OSM-Gebäude mit Schwerpunkt darin fallen weg.
    std::vector<sc::MapFeatures::Building> bleib;
    for (auto& b : d->f.buildings) {
      double cx = 0, cy = 0;
      for (Vec2 p : b.rings[0]) { cx += p.x; cy += p.y; }
      cx /= b.rings[0].size(); cy /= b.rings[0].size();
      if (!amt_abdeckung_.empty() && punkt_in_polygon(cx, cy, amt_abdeckung_)) continue;
      d->mitte.push_back({static_cast<f32>(cx), static_cast<f32>(cy)});
      d->geschaetzt.push_back(b.base == 0 && std::fabs(b.top - 5.f) < 1e-3f);
      bleib.push_back(std::move(b));
    }
    d->f.buildings.swap(bleib);
    netz_bauen(d->f.roads, d->netz);
    std::vector<const std::vector<std::vector<Vec2>>*> rr;
    std::vector<uint32_t> sd;
    for (const auto& b : d->f.buildings) { rr.push_back(&b.rings); sd.push_back(b.seed); }
    d->stufe = stufen_faerben(rr, sd);
  }
  std::lock_guard<std::mutex> l(mu_);
  auto it = kacheln_.find(schluessel(x, y));
  if (it == kacheln_.end()) return;
  it->second.zustand = ok ? 1 : 2;
  if (ok) it->second.d = d;
  if (!ok) it->second.fehlt_seit = now_ms();
  if (ok && it->second.war_fehlend) {
    // Kachel kam nach (Netz wieder da): Zellen darüber mit ihren Daten neu bauen
    const double* r = it->second.r;
    for (auto& [k, z] : zellen_)
      if (r[0] < (z.ix + 1) * kZelle && r[2] > z.ix * kZelle && r[1] < (z.iy + 1) * kZelle && r[3] > z.iy * kZelle) z.gen_angefragt = -1;
  }
}


namespace {

constexpr int kEbenen = 13;              // Höhenstufen je Straßenklasse
// K706 2.22.1: 1 mm statt 0,5 mm und Scheiben auf 16 statt 8 mm. Oberste Stufe 12 mm < Scheibe 16 mm < nächste Klasse 20 mm.
// Dazu gehört die Lage relativ zum Auge im Vertex-Shader (p2_astra.cpp): ohne sie reicht auch 1 mm nicht überall.
constexpr float kEbeneM = 0.001f;        // bei 200 m und Augenhöhe 1,45 m trennt das entlang des Sehstrahls ~14 cm, der
                                         // 24-bit-Tiefenpuffer löst dort ~2,4 mm auf (Vektor, near 0,42 m: ~5,7 mm)
constexpr float kKnotenZ = 0.016f;       // Knotenscheiben über allen Stufen der Klasse
static_assert((kEbenen - 1) * kEbeneM < kKnotenZ && kKnotenZ < 0.02f, "Stufen und Scheibe passen nicht zwischen zwei Klassen");

uint64_t pkey(Vec2 p) {
  const int64_t qx = std::llround(static_cast<double>(p.x) * 20), qy = std::llround(static_cast<double>(p.y) * 20);   // 5 cm
  return (static_cast<uint64_t>(static_cast<uint32_t>(qx)) << 32) | static_cast<uint32_t>(qy);
}

void netz_bauen(const std::vector<sc::MapFeatures::Road>& roads, AstraNetz& n) {
  struct Weg { int klasse; float breite; const std::vector<Vec2>* p; };
  std::vector<Weg> wege;
  std::unordered_map<uint64_t, int> inz;
  for (const auto& r : roads) {
    if (r.points.size() < 2) continue;
    const int c = klasse(r.cls);
    const float b = static_cast<float>(sc::road_width(r.cls));
    if (c < 0) {   // Wasserlauf: eigene Linie, keine Knoten
      AstraNetz::Linie l;
      l.klasse = -1; l.breite = b; l.p = r.points;
      n.linien.push_back(std::move(l));
      continue;
    }
    wege.push_back({c, b, &r.points});
    inz[pkey(r.points.front())] += 1;
    inz[pkey(r.points.back())] += 1;
    for (size_t i = 1; i + 1 < r.points.size(); ++i) inz[pkey(r.points[i])] += 2;
  }
  auto ende = [&](int i, int e) { return e == 0 ? wege[i].p->front() : wege[i].p->back(); };
  std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> enden;
  for (int i = 0; i < static_cast<int>(wege.size()); ++i)
    for (int e = 0; e < 2; ++e) {
      const uint64_t k = pkey(ende(i, e));
      if (inz[k] == 2) enden[k].push_back({i, e});
    }
  auto partner = [&](int i, int e) -> std::pair<int, int> {
    auto it = enden.find(pkey(ende(i, e)));
    if (it == enden.end() || it->second.size() != 2) return {-1, -1};
    const auto a = it->second[0], b = it->second[1];
    const auto o = (a.first == i && a.second == e) ? b : a;
    if (o.first == i || wege[o.first].klasse != wege[i].klasse || wege[o.first].breite != wege[i].breite) return {-1, -1};
    return o;
  };
  std::vector<uint8_t> besucht(wege.size(), 0);
  auto kette = [&](int i, int e) {
    AstraNetz::Linie l;
    l.klasse = wege[i].klasse; l.breite = wege[i].breite;
    for (;;) {
      besucht[i] = 1;
      const auto& p = *wege[i].p;
      const size_t m = p.size();
      for (size_t k = 0; k < m; ++k) {
        const Vec2 q = e == 0 ? p[k] : p[m - 1 - k];
        if (!l.p.empty() && k == 0) continue;   // gemeinsamer Punkt
        l.p.push_back(q);
      }
      const auto o = partner(i, 1 - e);
      if (o.first < 0 || besucht[o.first]) break;
      i = o.first; e = o.second;
    }
    n.linien.push_back(std::move(l));
  };
  for (int i = 0; i < static_cast<int>(wege.size()); ++i) {
    if (besucht[i]) continue;
    if (partner(i, 0).first < 0) kette(i, 0);
    else if (partner(i, 1).first < 0) kette(i, 1);
  }
  for (int i = 0; i < static_cast<int>(wege.size()); ++i) if (!besucht[i]) kette(i, 0);   // Ringe
  // Faltenfrei: ein Band mit Gehrung faltet sich innen über sich selbst, wenn h * tan(Knick/2) länger als das
  // Nachbarsegment ist (breite Straße, kurze OSM-Segmente) -> koplanare Überlappung mit anderer Bogenlänge = Flimmern.
  // Daher Punkte näher als max(2 h, 3 m) am vorigen auslassen (Enden bleiben) und an Knicken > 75° teilen; dann
  // gilt h * tan(37,5°) = 0,77 h < halbe Segmentlänge. Getrennte Linien bekommen unten verschiedene Höhenstufen.
  for (auto& l : n.linien) {
    if (l.p.size() < 3) continue;
    const float mind = std::max(l.breite, 3.f);   // 2 h
    std::vector<Vec2> q{l.p[0]};
    for (size_t i = 1; i + 1 < l.p.size(); ++i) {
      auto it = inz.find(pkey(l.p[i]));
      const bool knoten = it != inz.end() && it->second >= 3;   // Knotenpunkte bleiben (dort liegt die Scheibe)
      if (knoten || std::hypot(l.p[i].x - q.back().x, l.p[i].y - q.back().y) >= mind) q.push_back(l.p[i]);
    }
    if (q.size() >= 2 && std::hypot(l.p.back().x - q.back().x, l.p.back().y - q.back().y) < mind * 0.5f) q.pop_back();
    q.push_back(l.p.back());
    l.p.swap(q);
  }
  {
    std::vector<AstraNetz::Linie> neu;
    for (auto& l : n.linien) {
      if (l.p.size() < 3) { neu.push_back(std::move(l)); continue; }
      AstraNetz::Linie t;
      t.klasse = l.klasse; t.breite = l.breite;
      t.p.push_back(l.p[0]);
      for (size_t i = 1; i < l.p.size(); ++i) {
        t.p.push_back(l.p[i]);
        if (i + 1 < l.p.size()) {
          const Vec2 a = l.p[i - 1], b = l.p[i], c = l.p[i + 1];
          const float ax = b.x - a.x, ay = b.y - a.y, bx = c.x - b.x, by = c.y - b.y;
          const float cs = (ax * bx + ay * by) / (std::hypot(ax, ay) * std::hypot(bx, by) + 1e-9f);
          if (cs < 0.259f) {   // Knick > 75°
            neu.push_back(t);
            t.p.clear();
            t.p.push_back(l.p[i]);
          }
        }
      }
      if (t.p.size() >= 2) neu.push_back(std::move(t));
    }
    n.linien.swap(neu);
  }
  for (auto& l : n.linien) {
    // Bogenlänge fortlaufend je Linie (vor dem Stückeln unten, damit sie über Stückgrenzen weiterläuft)
    l.s.resize(l.p.size());
    float s = 0;
    l.b[0] = l.b[1] = 1e30f; l.b[2] = l.b[3] = -1e30f;
    for (size_t i = 0; i < l.p.size(); ++i) {
      if (i) s += std::hypot(l.p[i].x - l.p[i - 1].x, l.p[i].y - l.p[i - 1].y);
      l.s[i] = s;
      l.b[0] = std::min(l.b[0], l.p[i].x); l.b[1] = std::min(l.b[1], l.p[i].y);
      l.b[2] = std::max(l.b[2], l.p[i].x); l.b[3] = std::max(l.b[3], l.p[i].y);
    }
  }
  // Für die Höhenstufen in Stücke von 40-80 m teilen, nur an fast geraden Punkten (Knick < 10°): stumpfe Stoßkanten
  // passen dort aufeinander. Die Bogenlänge läuft weiter.
  {
    std::vector<AstraNetz::Linie> neu;
    for (auto& l : n.linien) {
      if (l.klasse < 0 || l.p.size() < 3 || l.s.back() < 80) { neu.push_back(std::move(l)); continue; }
      AstraNetz::Linie t;
      t.klasse = l.klasse; t.breite = l.breite;
      size_t a = 0;
      for (size_t i = 1; i < l.p.size(); ++i) {
        bool schnitt = false;
        if (i + 1 < l.p.size() && l.s[i] - l.s[a] >= 40) {
          const Vec2 o = l.p[i - 1], p = l.p[i], q = l.p[i + 1];
          const float ax = p.x - o.x, ay = p.y - o.y, bx = q.x - p.x, by = q.y - p.y;
          const float cs = (ax * bx + ay * by) / (std::hypot(ax, ay) * std::hypot(bx, by) + 1e-9f);
          schnitt = cs > 0.985f || l.s[i] - l.s[a] >= 80;
        }
        if (schnitt || i + 1 == l.p.size()) {
          t.p.assign(l.p.begin() + a, l.p.begin() + i + 1);
          t.s.assign(l.s.begin() + a, l.s.begin() + i + 1);
          t.b[0] = t.b[1] = 1e30f; t.b[2] = t.b[3] = -1e30f;
          for (Vec2 q : t.p) { t.b[0] = std::min(t.b[0], q.x); t.b[1] = std::min(t.b[1], q.y); t.b[2] = std::max(t.b[2], q.x); t.b[3] = std::max(t.b[3], q.y); }
          neu.push_back(t);
          a = i;
        }
      }
    }
    n.linien.swap(neu);
  }
  // Höhenstufen (kEbeneM) innerhalb einer Klasse: Linienstücke, die sich nahe kommen (Raster 20 m, Breite + 1 m),
  // bekommen verschiedene Stufen -> nie koplanar überlappend (Doppelfahrbahn, Kreuzung ohne gemeinsamen Punkt).
  {
    constexpr float kR = 20;
    struct E { int li; float a; };
    std::unordered_map<uint64_t, std::vector<E>> raster;
    for (int li = 0; li < static_cast<int>(n.linien.size()); ++li) {
      auto& l = n.linien[li];
      l.laenge = l.s.empty() ? 0 : l.s.back() - l.s.front();
      if (l.klasse < 0) continue;
      const float h = l.breite / 2 + 1;
      for (size_t i = 0; i + 1 < l.p.size(); ++i) {
        const Vec2 a = l.p[i], b = l.p[i + 1];
        float w = std::atan2(b.y - a.y, b.x - a.x);
        if (w < 0) w += 3.14159265f;
        const int x0 = static_cast<int>(std::floor((std::min(a.x, b.x) - h) / kR)), x1 = static_cast<int>(std::floor((std::max(a.x, b.x) + h) / kR));
        const int y0 = static_cast<int>(std::floor((std::min(a.y, b.y) - h) / kR)), y1 = static_cast<int>(std::floor((std::max(a.y, b.y) + h) / kR));
        if ((x1 - x0 + 1) * (y1 - y0 + 1) > 4000) continue;
        for (int x = x0; x <= x1; ++x)
          for (int y = y0; y <= y1; ++y) raster[(static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(y)].push_back({li, w});
      }
    }
    std::vector<std::vector<int>> nb(n.linien.size());
    for (auto& [k, v] : raster)
      for (size_t i = 0; i < v.size(); ++i)
        for (size_t j = i + 1; j < v.size(); ++j) {
          if (v[i].li == v[j].li || n.linien[v[i].li].klasse != n.linien[v[j].li].klasse) continue;
          // jede Nähe zählt (parallel wie kreuzend): Kreuzungen ohne gemeinsamen Punkt deckt keine Scheibe
          nb[v[i].li].push_back(v[j].li);
          nb[v[j].li].push_back(v[i].li);
        }
    std::vector<int> ord(n.linien.size());
    for (size_t i = 0; i < ord.size(); ++i) ord[i] = static_cast<int>(i);
    std::sort(ord.begin(), ord.end(), [&](int a, int b) { return n.linien[a].laenge > n.linien[b].laenge; });
    std::vector<int8_t> farbe(n.linien.size(), -1);
    for (int li : ord) {
      if (n.linien[li].klasse < 0) continue;
      int belegt[kEbenen] = {};
      for (int o : nb[li]) if (farbe[o] >= 0) belegt[farbe[o]]++;
      int best = 0;
      for (int e = 0; e < kEbenen; ++e) if (belegt[e] < belegt[best]) best = e;   // erste freie, sonst am wenigsten belegte
      farbe[li] = static_cast<int8_t>(best);
      n.linien[li].ebene = best;
    }
  }
  // Knoten: Punkte mit >= 3 Anschlüssen und nicht verbundene Enden mit 2 Anschlüssen (Klassen-/Breitenwechsel)
  std::unordered_map<uint64_t, int> knoten;
  for (auto& [k, c] : inz) if (c >= 3) knoten[k] = -1;
  for (int i = 0; i < static_cast<int>(wege.size()); ++i)
    for (int e = 0; e < 2; ++e) {
      const uint64_t k = pkey(ende(i, e));
      if (inz[k] == 2 && partner(i, e).first < 0) knoten[k] = -1;
    }
  struct Sammel { Vec2 p; std::vector<Vec2> dir; float breite = 0; int klasse = 0; bool nur_wege = true; };
  std::vector<Sammel> sm;
  for (const Weg& w : wege) {
    const auto& p = *w.p;
    for (size_t v = 0; v < p.size(); ++v) {
      auto it = knoten.find(pkey(p[v]));
      if (it == knoten.end()) continue;
      if (it->second < 0) { it->second = static_cast<int>(sm.size()); sm.push_back({p[v], {}, 0, 0, true}); }
      Sammel& s = sm[it->second];
      for (int d : {-1, 1}) {
        if ((d < 0 && v == 0) || (d > 0 && v + 1 >= p.size())) continue;
        const Vec2 q = p[v + d];
        const float l = std::hypot(q.x - p[v].x, q.y - p[v].y);
        if (l > 1e-3f) s.dir.push_back({(q.x - p[v].x) / l, (q.y - p[v].y) / l});
      }
      s.breite = std::max(s.breite, w.breite);
      s.klasse = std::max(s.klasse, w.klasse);
      s.nur_wege = s.nur_wege && w.klasse <= static_cast<int>(Strassenklasse::fussgaenger);
    }
  }
  for (const Sammel& s : sm) {
    float cmax = -1;   // kleinster Winkel zwischen zwei Richtungen -> größter Kosinus
    for (size_t a = 0; a < s.dir.size(); ++a)
      for (size_t b = a + 1; b < s.dir.size(); ++b) cmax = std::max(cmax, s.dir[a].x * s.dir[b].x + s.dir[a].y * s.dir[b].y);
    const float halb = std::acos(std::clamp(cmax, -1.f, 1.f)) / 2;
    // Radius deckt bei rechtem Winkel die Überlappung ab; spitze Winkel begrenzt (sonst riesige Scheiben an
    // breiten Straßen). Dort trennen die Höhenstufen gleichklassige Bänder im Tiefenpuffer.
    const float f = std::min(1.5f, 1.f / std::max(std::sin(halb), 1e-3f));
    n.knoten.push_back({s.p, f, s.breite, s.klasse, s.nur_wege});
  }
}

// Astra-Netz: Position, Normale, UV (m), Info (xyz, uKind)
struct AMesh {
  MeshData m;
  AMesh() { m.extra_size = 4; }
  u32 v(f32 x, f32 y, f32 z, Vec3 n, f32 u, f32 w, f32 i0, f32 i1, f32 i2, int art) {
    m.positions.insert(m.positions.end(), {x, y, z});
    m.normals.insert(m.normals.end(), {n.x, n.y, n.z});
    m.uvs.insert(m.uvs.end(), {u, w});
    m.extra.insert(m.extra.end(), {i0, i1, i2, static_cast<f32>(art)});
    return m.vertex_count() - 1;
  }
  void t(u32 a, u32 b, u32 c) { m.indices.insert(m.indices.end(), {a, b, c}); }
};

float seed01(uint32_t s) { return static_cast<float>(((s * 2654435761u) >> 8) & 0xFFFFFF) / 16777216.f; }

// kOptVerdeckt: Baukörper zum Prüfen, ob ein Wandstück vollständig im Inneren eines anderen Gebäudes liegt
// (Brandwand zwischen anliegenden Häusern). Solche Stücke sieht man von außen nie; sie werden nicht erzeugt.
struct Koerper {
  const std::vector<std::vector<Vec2>>* ringe;
  float basis, top, b[4];
};
bool im_koerper(const Koerper& k, Vec2 a, Vec2 b) {
  // Strecke a-b ganz im Grundriss (Außenring ohne Löcher): kein Schnitt mit einer Kante und a innen.
  if (std::min(a.x, b.x) < k.b[0] || std::max(a.x, b.x) > k.b[2] || std::min(a.y, b.y) < k.b[1] || std::max(a.y, b.y) > k.b[3]) return false;
  bool innen = false;
  const double dx = static_cast<double>(b.x) - a.x, dy = static_cast<double>(b.y) - a.y;
  for (size_t ri = 0; ri < k.ringe->size(); ++ri) {
    const auto& r = (*k.ringe)[ri];
    const size_t n = r.size();
    bool c = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
      const Vec2 p = r[j], q = r[i];
      if ((q.y > a.y) != (p.y > a.y) && a.x < (static_cast<double>(p.x) - q.x) * (a.y - q.y) / (static_cast<double>(p.y) - q.y) + q.x) c = !c;
      // Schnitt (auch Berührung zählt als Schnitt -> nicht verdeckt, sichere Seite)
      const double ex = static_cast<double>(q.x) - p.x, ey = static_cast<double>(q.y) - p.y;
      const double den = dx * ey - dy * ex;
      const double wx = static_cast<double>(p.x) - a.x, wy = static_cast<double>(p.y) - a.y;
      if (std::fabs(den) < 1e-12) {
        if (std::fabs(wx * dy - wy * dx) < 1e-4 * (std::hypot(dx, dy) + 1e-9)) return false;   // kollinear: unsicher
        continue;
      }
      const double t = (wx * ey - wy * ex) / den, u = (wx * dy - wy * dx) / den;
      if (t >= -1e-6 && t <= 1 + 1e-6 && u >= -1e-6 && u <= 1 + 1e-6) return false;
    }
    if (ri == 0) { if (!c) return false; innen = true; }
    else if (c) return false;
  }
  return innen;
}
struct Verdeckung {
  std::vector<Koerper> k;
  uint64_t weg = 0;   // nicht erzeugte Wandstücke
  void dazu(const std::vector<std::vector<Vec2>>& ringe, float basis, float top) {
    if (ringe.empty() || ringe[0].size() < 3) return;
    Koerper q{&ringe, basis, top, {1e30f, 1e30f, -1e30f, -1e30f}};
    for (Vec2 p : ringe[0]) { q.b[0] = std::min(q.b[0], p.x); q.b[1] = std::min(q.b[1], p.y); q.b[2] = std::max(q.b[2], p.x); q.b[3] = std::max(q.b[3], p.y); }
    k.push_back(q);
  }
  // Wandstück p-q (Außennormale n, Höhe basis..top) des Gebäudes `selbst`: 3 cm nach außen geschoben ganz in einem
  // anderen Körper, der es in der Höhe ganz überdeckt (unten tiefer oder gleich, oben echt höher)?
  bool wand(const std::vector<std::vector<Vec2>>* selbst, Vec2 p, Vec2 q, Vec2 n, float basis, float top) const {
    const Vec2 a{p.x + n.x * 0.03f, p.y + n.y * 0.03f}, b{q.x + n.x * 0.03f, q.y + n.y * 0.03f};
    for (const Koerper& c : k)
      if (c.ringe != selbst && c.basis <= basis && c.top > top && im_koerper(c, a, b)) return true;
    return false;
  }
};

// Wände je Fassade (Ecken > 25° trennen; U läuft über flache Knicke weiter), Dach als Earcut-Fläche.
void astra_haus(AMesh& A, Earcut& ec, uint32_t seed, float basis, float top, const std::vector<std::vector<Vec2>>& ringe_in, int stufe,
                Verdeckung* vd = nullptr) {
  const float sd = seed01(seed), H = top - basis;
  if (H <= 0.05f) return;
  // Deckungsgleiche Fassaden (Gebäude und Gebäudeteil, OSM building:part) wären koplanar mit verschiedenem
  // Fenstermuster -> Flimmern. Jeder Grundriss wird nach seiner Stufe um 0-12 cm nach außen versetzt (1 cm je Stufe):
  // Wände sieht man auch frontal, dort trennt nur der Versatz selbst; der 24-bit-Tiefenpuffer löst bei 200 m und
  // near 1 m etwa 2,4 mm auf (1,5-mm-Stufen flimmerten in der Prüfung noch, New York).
  const float eps = static_cast<float>(stufe) * 0.01f;
  std::vector<std::vector<Vec2>> ringe = ringe_in;
  if (eps > 0)
    for (size_t ri = 0; ri < ringe.size(); ++ri) {
      auto& r = ringe[ri];
      const size_t n = r.size();
      if (n < 3) continue;
      double fl = 0;
      for (size_t i = 0; i < n; ++i) fl += static_cast<double>(ringe_in[ri][i].x) * ringe_in[ri][(i + 1) % n].y - static_cast<double>(ringe_in[ri][(i + 1) % n].x) * ringe_in[ri][i].y;
      const double sg = (fl > 0 ? 1.0 : -1.0) * (ri == 0 ? 1.0 : -1.0);
      const auto& q = ringe_in[ri];
      for (size_t i = 0; i < n; ++i) {
        const Vec2 o = q[(i + n - 1) % n], p = q[i], w = q[(i + 1) % n];
        double ax = p.x - o.x, ay = p.y - o.y, bx = w.x - p.x, by = w.y - p.y;
        const double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
        if (la < 1e-6 || lb < 1e-6) continue;
        ax /= la; ay /= la; bx /= lb; by /= lb;
        double nx = (ay + by) * sg, ny = -(ax + bx) * sg;
        const double ln = std::hypot(nx, ny);
        if (ln < 1e-6) continue;
        nx /= ln; ny /= ln;
        const double c = std::max(0.5, nx * ay * sg - ny * ax * sg);   // Gehrung, begrenzt
        r[i] = {static_cast<f32>(p.x + nx * eps / c), static_cast<f32>(p.y + ny * eps / c)};
      }
    }
  std::vector<f64> xy;
  std::vector<u32> starts, tris;
  for (size_t ri = 0; ri < ringe.size(); ++ri) {
    std::vector<Vec2> r = ringe[ri];
    if (r.size() >= 2 && r.front().x == r.back().x && r.front().y == r.back().y) r.pop_back();
    const size_t n = r.size();
    if (n < 3) { if (ri == 0) return; continue; }
    if (ri) starts.push_back(static_cast<u32>(xy.size() / 2));
    for (Vec2 p : r) xy.insert(xy.end(), {p.x, p.y});
    double fl = 0;
    for (size_t i = 0; i < n; ++i) fl += static_cast<double>(r[i].x) * r[(i + 1) % n].y - static_cast<double>(r[(i + 1) % n].x) * r[i].y;
    const float sg = (fl > 0 ? 1.f : -1.f) * (ri == 0 ? 1.f : -1.f);   // +1: Außenseite rechts der Laufrichtung
    std::vector<uint8_t> ecke(n, 0);
    size_t erste = n;
    for (size_t i = 0; i < n; ++i) {
      const Vec2 o = r[(i + n - 1) % n], p = r[i], q = r[(i + 1) % n];
      const double ax = p.x - o.x, ay = p.y - o.y, bx = q.x - p.x, by = q.y - p.y;
      const double c = (ax * bx + ay * by) / (std::hypot(ax, ay) * std::hypot(bx, by) + 1e-12);
      if (c < 0.906) { ecke[i] = 1; if (erste == n) erste = i; }
    }
    if (erste == n) erste = 0;
    // Fassaden ab der ersten Ecke
    size_t i = erste;
    size_t gemacht = 0;
    while (gemacht < n) {
      std::vector<size_t> kanten;
      float W = 0;
      do {
        const Vec2 p = r[i], q = r[(i + 1) % n];
        W += std::hypot(q.x - p.x, q.y - p.y);
        kanten.push_back(i);
        i = (i + 1) % n;
        ++gemacht;
      } while (gemacht < n && !ecke[i]);
      float U = 0;
      for (size_t k : kanten) {
        const Vec2 p = r[k], q = r[(k + 1) % n];
        const float dx = q.x - p.x, dy = q.y - p.y, l = std::hypot(dx, dy);
        if (l < 1e-4f) continue;
        const Vec3 nn{sg * dy / l, -sg * dx / l, 0};
        if (vd && vd->wand(&ringe_in, p, q, {nn.x, nn.y}, basis, top)) { ++vd->weg; U += l; continue; }
        const u32 a = A.v(p.x, p.y, basis, nn, U, 0, W, H, sd, kWand);
        const u32 b = A.v(q.x, q.y, basis, nn, U + l, 0, W, H, sd, kWand);
        const u32 c = A.v(q.x, q.y, top, nn, U + l, H, W, H, sd, kWand);
        const u32 d = A.v(p.x, p.y, top, nn, U, H, W, H, sd, kWand);
        if (sg > 0) { A.t(a, b, c); A.t(a, c, d); } else { A.t(a, c, b); A.t(a, d, c); }
        U += l;
      }
    }
  }
  if (xy.size() < 6) return;
  ec.triangulate(xy.data(), static_cast<u32>(xy.size() / 2), starts.data(), static_cast<u32>(starts.size()), tris);
  const u32 base = A.m.vertex_count();
  for (size_t k = 0; k < xy.size() / 2; ++k)
    A.v(static_cast<f32>(xy[k * 2]), static_cast<f32>(xy[k * 2 + 1]), top, {0, 0, 1}, static_cast<f32>(xy[k * 2]),
        static_cast<f32>(xy[k * 2 + 1]), 0, 0, 0, kDach);
  for (size_t t = 0; t + 2 < tris.size(); t += 3) {
    u32 a0 = tris[t], a1 = tris[t + 1], a2 = tris[t + 2];
    const double cr = (xy[a1 * 2] - xy[a0 * 2]) * (xy[a2 * 2 + 1] - xy[a0 * 2 + 1]) - (xy[a1 * 2 + 1] - xy[a0 * 2 + 1]) * (xy[a2 * 2] - xy[a0 * 2]);
    if (cr < 0) std::swap(a1, a2);
    A.t(base + a0, base + a1, base + a2);
  }
}

// Linie mit Bogenlänge an einem Rechteck schneiden (Liang-Barsky je Segment), Bogenlänge interpoliert.
void linie_schneiden(const AstraNetz::Linie& l, const double r[4], std::vector<std::vector<std::pair<Vec2, float>>>& out) {
  std::vector<std::pair<Vec2, float>> cur;
  for (size_t i = 0; i + 1 < l.p.size(); ++i) {
    const Vec2 a = l.p[i], b = l.p[i + 1];
    const double dx = b.x - a.x, dy = b.y - a.y;
    double t0 = 0, t1 = 1;
    bool ok = true;
    const double pp[4] = {-dx, dx, -dy, dy}, qq[4] = {a.x - r[0], r[2] - a.x, a.y - r[1], r[3] - a.y};
    for (int k = 0; k < 4 && ok; ++k) {
      if (std::fabs(pp[k]) < 1e-12) { if (qq[k] < 0) ok = false; continue; }
      const double t = qq[k] / pp[k];
      if (pp[k] < 0) t0 = std::max(t0, t); else t1 = std::min(t1, t);
      if (t0 > t1) ok = false;
    }
    if (!ok) { if (cur.size() >= 2) out.push_back(cur); cur.clear(); continue; }
    auto at = [&](double t) { return std::make_pair(Vec2{static_cast<f32>(a.x + dx * t), static_cast<f32>(a.y + dy * t)},
                                                    static_cast<float>(l.s[i] + (l.s[i + 1] - l.s[i]) * t)); };
    if (t0 > 0 || cur.empty()) { if (cur.size() >= 2) out.push_back(cur); cur.clear(); cur.push_back(at(t0)); }
    cur.push_back(at(t1));
    if (t1 < 1) { if (cur.size() >= 2) out.push_back(cur); cur.clear(); }
  }
  if (cur.size() >= 2) out.push_back(cur);
}

// Band entlang einer Linie: Gehrung (Grenze Faktor 2), U = +h links / -h rechts (Straße) bzw. 2h..0 (Weg).
// Die Dreiecke werden exakt am Rechteck r (Zelle ∩ Kachel) geschnitten: jede Straßenfläche gehört genau einer Zelle,
// an Zell- und Kachelgrenzen überlappen keine Bänder (sonst koplanar mit verschiedener Bogenlänge -> Flimmern).
struct BV { f32 x, y, u, v; };
void dreieck_geschnitten(AMesh& A, const BV in[3], const double r[4], float z, int art, float info0) {
  BV a[9], b[9];
  int n = 3;
  for (int i = 0; i < 3; ++i) a[i] = in[i];
  for (int sdx = 0; sdx < 4 && n >= 3; ++sdx) {
    auto wert = [&](const BV& p) { return sdx == 0 ? p.x - r[0] : sdx == 1 ? r[2] - p.x : sdx == 2 ? p.y - r[1] : r[3] - p.y; };
    int m = 0;
    for (int i = 0; i < n; ++i) {
      const BV& p = a[i];
      const BV& q = a[(i + 1) % n];
      const double wp = wert(p), wq = wert(q);
      if (wp >= 0) b[m++] = p;
      if ((wp >= 0) != (wq >= 0)) {
        const f32 t = static_cast<f32>(wp / (wp - wq));
        b[m++] = {p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.u + (q.u - p.u) * t, p.v + (q.v - p.v) * t};
      }
    }
    n = m;
    for (int i = 0; i < n; ++i) a[i] = b[i];
  }
  if (n < 3) return;
  const u32 base = A.m.vertex_count();
  for (int i = 0; i < n; ++i) A.v(a[i].x, a[i].y, z, {0, 0, 1}, a[i].u, a[i].v, info0, 0, 0, art);
  for (int i = 1; i + 1 < n; ++i) A.t(base, base + i, base + i + 1);
}

void band(AMesh& A, const std::vector<std::pair<Vec2, float>>& p, float h, float z, int art, float info0, const double r[4]) {
  const size_t m = p.size();
  std::vector<BV> L(m), R(m);
  bool innen = true;
  for (size_t i = 0; i < m; ++i) {
    Vec2 n{0, 0};
    for (int d : {-1, 1}) {
      if ((d < 0 && i == 0) || (d > 0 && i + 1 >= m)) continue;
      const Vec2 a = d < 0 ? p[i - 1].first : p[i].first, b = d < 0 ? p[i].first : p[i + 1].first;
      const float l = std::hypot(b.x - a.x, b.y - a.y);
      if (l < 1e-5f) continue;
      n.x += -(b.y - a.y) / l; n.y += (b.x - a.x) / l;
    }
    float ln = std::hypot(n.x, n.y);
    if (ln < 1e-5f) { n = {0, 0}; ln = 1; }
    n.x /= ln; n.y /= ln;
    float sc = 1;   // Gehrungslänge 1 / cos(halber Knick), höchstens 2
    if (i > 0 && i + 1 < m) {
      const Vec2 a = p[i - 1].first, b = p[i].first;
      const float l = std::hypot(b.x - a.x, b.y - a.y);
      if (l > 1e-5f) sc = 1.f / std::max(0.5f, std::fabs(n.x * -(b.y - a.y) / l + n.y * (b.x - a.x) / l));
    }
    const Vec2 c = p[i].first;
    const float s = p[i].second, o = h * sc;
    const bool weg = art == kGehweg;
    L[i] = {c.x + n.x * o, c.y + n.y * o, weg ? 2 * h : h, s};
    R[i] = {c.x - n.x * o, c.y - n.y * o, weg ? 0.f : -h, s};
    for (const BV& q : {L[i], R[i]}) innen = innen && q.x >= r[0] && q.x <= r[2] && q.y >= r[1] && q.y <= r[3];
  }
  if (innen) {   // schneller Weg: ganz im Rechteck, Ecken geteilt
    u32 vl = 0, vr = 0;
    for (size_t i = 0; i < m; ++i) {
      const u32 l = A.v(L[i].x, L[i].y, z, {0, 0, 1}, L[i].u, L[i].v, info0, 0, 0, art);
      const u32 rr = A.v(R[i].x, R[i].y, z, {0, 0, 1}, R[i].u, R[i].v, info0, 0, 0, art);
      if (i > 0) { A.t(vl, vr, rr); A.t(vl, rr, l); }
      vl = l; vr = rr;
    }
    return;
  }
  for (size_t i = 1; i < m; ++i) {
    const BV t1[3] = {L[i - 1], R[i - 1], R[i]}, t2[3] = {L[i - 1], R[i], L[i]};
    dreieck_geschnitten(A, t1, r, z, art, info0);
    dreieck_geschnitten(A, t2, r, z, art, info0);
  }
}

}  // namespace

void Welt::zelle_bauen_astra(int ix, int iy, Ergebnis& e, const Thema& T, const std::vector<std::shared_ptr<const KachelDaten>>& ks) {
  const double zr[4] = {ix * kZelle, iy * kZelle, (ix + 1) * kZelle, (iy + 1) * kZelle};
  auto innen = [&](double x, double y) { return x >= zr[0] && x < zr[2] && y >= zr[1] && y < zr[3]; };
  AMesh A;
  Earcut ec;
  // Boden der Zelle (uKind 5, z = 0); trägt das Schattenfeld
  {
    const Vec3 up{0, 0, 1};
    const f32 x0 = static_cast<f32>(zr[0]), y0 = static_cast<f32>(zr[1]), x1 = static_cast<f32>(zr[2]), y1 = static_cast<f32>(zr[3]);
    const u32 a = A.v(x0, y0, 0, up, 0, 0, 0, 0, 0, kBoden), b = A.v(x1, y0, 0, up, 0, 0, 0, 0, 0, kBoden);
    const u32 c = A.v(x1, y1, 0, up, 0, 0, 0, 0, 0, kBoden), d = A.v(x0, y1, 0, up, 0, 0, 0, 0, 0, kBoden);
    A.t(a, b, c); A.t(a, c, d);
  }
  // kOptVerdeckt: alle Baukörper der Zelle und der Umgebung (Kacheln der Zelle, amtlich 3x3 Zellen)
  Verdeckung vdk;
  Verdeckung* vd = nullptr;
  if (optimierung() & kOptVerdeckt) {
    vd = &vdk;
    for (const auto& k : ks)
      for (const auto& b : k->f.buildings) {
        if (b.rings.empty() || b.rings[0].size() < 3) continue;
        bool nah = false;
        for (Vec2 p : b.rings[0]) if (p.x >= zr[0] - 1 && p.x <= zr[2] + 1 && p.y >= zr[1] - 1 && p.y <= zr[3] + 1) { nah = true; break; }
        if (nah) vdk.dazu(b.rings, b.base, b.top + static_cast<float>(b.seed % 7) * 0.004f);
      }
    for (int dx = -1; dx <= 1; ++dx)
      for (int dy = -1; dy <= 1; ++dy)
        if (auto it = amt_zellen_.find(schluessel(ix + dx, iy + dy)); it != amt_zellen_.end())
          for (uint32_t i : it->second) vdk.dazu(amt_[i].ringe, amt_[i].basis, amt_[i].hoehe + static_cast<float>(amt_[i].seed % 7) * 0.004f);
  }
  // Gebäude (Schwerpunkt in der Zelle), Versatzstufe je Kachel bzw. amtlichem Paket gefärbt (stufen_faerben)
  for (const auto& k : ks)
    for (size_t i = 0; i < k->f.buildings.size(); ++i) {
      const Vec2 m = k->mitte[i];
      if (!innen(m.x, m.y)) continue;
      const auto& b = k->f.buildings[i];
      if (b.rings.empty() || b.rings[0].size() < 3) continue;
      astra_haus(A, ec, b.seed, b.base, b.top + static_cast<float>(b.seed % 7) * 0.004f, b.rings, k->stufe[i], vd);
      ++e.osm;
      e.osm_std += k->geschaetzt[i];
    }
  if (auto it = amt_zellen_.find(schluessel(ix, iy)); it != amt_zellen_.end())
    for (uint32_t i : it->second) {
      const AmtG& b = amt_[i];
      astra_haus(A, ec, b.seed, b.basis, b.hoehe + static_cast<float>(b.seed % 7) * 0.004f, b.ringe, b.stufe, vd);
      ++e.amt;
    }
  // Straßen, Wege, Wasserläufe, Knoten; geschnitten an Zelle ∩ Kachel
  for (const auto& k : ks) {
    const double r[4] = {std::max(zr[0], k->r[0]), std::max(zr[1], k->r[1]), std::min(zr[2], k->r[2]), std::min(zr[3], k->r[3])};
    if (r[0] >= r[2] || r[1] >= r[3]) continue;
    std::vector<std::vector<std::pair<Vec2, float>>> teile;
    for (size_t li = 0; li < k->netz.linien.size(); ++li) {
      const auto& l = k->netz.linien[li];
      const float stufe = static_cast<float>(l.ebene) * kEbeneM;   // gleichklassige Überlappungen nie koplanar
      const float h = l.breite * (l.klasse < 0 ? 1.f : T.strasse_breite) / 2;
      if (l.b[2] + h < r[0] || l.b[0] - h > r[2] || l.b[3] + h < r[1] || l.b[1] - h > r[3]) continue;
      if (const char* dp = std::getenv("P2_DEBUG_PUNKT")) {   // Diagnose: welche Linien decken den Punkt?
        double px, py;
        if (std::sscanf(dp, "%lf,%lf", &px, &py) == 2 && px >= r[0] && px < r[2] && py >= r[1] && py < r[3])
          for (size_t i = 0; i + 1 < l.p.size(); ++i) {
            const double ax = l.p[i].x, ay = l.p[i].y, bx = l.p[i + 1].x, by = l.p[i + 1].y;
            const double t = std::clamp(((px - ax) * (bx - ax) + (py - ay) * (by - ay)) / ((bx - ax) * (bx - ax) + (by - ay) * (by - ay) + 1e-12), 0.0, 1.0);
            const double d = std::hypot(ax + (bx - ax) * t - px, ay + (by - ay) * t - py);
            if (d < h + 0.5) { std::fprintf(stderr, "DEBUG Zelle %d,%d Kachel %p Linie %zu klasse %d ebene %d breite %.1f pkte %zu seg %zu d %.2f\n", ix, iy, (const void*)k.get(), li, l.klasse, l.ebene, l.breite, l.p.size(), i, d); }
          }
      }
      teile.clear();
      // Mittellinie am um 2 h erweiterten Rechteck schneiden (Gehrung), die Fläche dann exakt am Rechteck
      const double re[4] = {r[0] - 2 * h, r[1] - 2 * h, r[2] + 2 * h, r[3] + 2 * h};
      linie_schneiden(l, re, teile);
      for (const auto& t : teile) {
        if (l.klasse < 0) band(A, t, h, kZFlaeche[0], kBoden, 1, r);
        else if (l.klasse <= static_cast<int>(Strassenklasse::fussgaenger)) band(A, t, h, kZStrasse[l.klasse] + stufe, kGehweg, 2 * h, r);
        else band(A, t, h, kZStrasse[l.klasse] + stufe, kStrasse, h, r);
      }
    }
    for (const auto& q : k->netz.knoten) {
      if (q.p.x < r[0] || q.p.x >= r[2] || q.p.y < r[1] || q.p.y >= r[3]) continue;
      const float h = q.breite_max * T.strasse_breite / 2, rad = h * q.faktor + 0.05f;
      const float z = kZStrasse[q.klasse_max] + kKnotenZ;
      const int art = q.nur_wege ? kGehweg : kKnoten;
      const float u = q.nur_wege ? h : 0, i0 = q.nur_wege ? 2 * h : h;
      const u32 c = A.v(q.p.x, q.p.y, z, {0, 0, 1}, u, 0, i0, 0, 0, art);
      constexpr int kN = 12;
      for (int j = 0; j < kN; ++j) {
        const float w = 6.2831853f * j / kN;
        A.v(q.p.x + rad * std::cos(w), q.p.y + rad * std::sin(w), z, {0, 0, 1}, u, 0, i0, 0, 0, art);
      }
      for (int j = 0; j < kN; ++j) A.t(c, c + 1 + j, c + 1 + (j + 1) % kN);
    }
  }
  // Flächen
  std::vector<f64> xy;
  std::vector<u32> starts, tris;
  for (const auto& k : ks) {
    const double r[4] = {std::max(zr[0], k->r[0]), std::max(zr[1], k->r[1]), std::min(zr[2], k->r[2]), std::min(zr[3], k->r[3])};
    if (r[0] >= r[2] || r[1] >= r[3]) continue;
    for (const auto& a : k->f.areas) {
      if (a.rings.empty()) continue;
      float bx0 = 1e30f, by0 = 1e30f, bx1 = -1e30f, by1 = -1e30f;
      for (Vec2 p : a.rings[0]) { bx0 = std::min(bx0, p.x); by0 = std::min(by0, p.y); bx1 = std::max(bx1, p.x); by1 = std::max(by1, p.y); }
      if (bx1 < r[0] || bx0 > r[2] || by1 < r[1] || by0 > r[3]) continue;
      xy.clear(); starts.clear(); tris.clear();
      for (size_t ri = 0; ri < a.rings.size(); ++ri) {
        const std::vector<Vec2> c = ring_schneiden(a.rings[ri], r);
        if (c.empty()) { if (ri == 0) break; continue; }
        if (ri) starts.push_back(static_cast<u32>(xy.size() / 2));
        for (Vec2 p : c) xy.insert(xy.end(), {p.x, p.y});
      }
      if (xy.size() < 6) continue;
      ec.triangulate(xy.data(), static_cast<u32>(xy.size() / 2), starts.data(), static_cast<u32>(starts.size()), tris);
      const int fi = flaeche(a.kind);
      const float z = kZFlaeche[fi], wasser = fi == 0 ? 1.f : (fi >= 1 && fi <= 3) ? 2.f : 0.f;   // C: aInfo.x der Art 5: 0 Boden, 1 Wasser, 2 Grün (Park, Wald, Wiese)
      const u32 base = A.m.vertex_count();
      for (size_t i = 0; i < xy.size() / 2; ++i)
        A.v(static_cast<f32>(xy[i * 2]), static_cast<f32>(xy[i * 2 + 1]), z, {0, 0, 1}, 0, 0, wasser, 0, 0, kBoden);
      for (size_t t = 0; t + 2 < tris.size(); t += 3) {
        u32 a0 = tris[t], a1 = tris[t + 1], a2 = tris[t + 2];
        const double cr = (xy[a1 * 2] - xy[a0 * 2]) * (xy[a2 * 2 + 1] - xy[a0 * 2 + 1]) - (xy[a1 * 2 + 1] - xy[a0 * 2 + 1]) * (xy[a2 * 2] - xy[a0 * 2]);
        if (cr < 0) std::swap(a1, a2);
        A.t(base + a0, base + a1, base + a2);
      }
    }
  }
  if (optimierung() & kOptReihenfolge) {
    // Dreiecke in genau umgekehrter Reihenfolge, gezeichnet mit Tiefentest LESS statt LEQUAL (p2_astra.cpp): bei gleicher
    // Tiefe gewinnt dasselbe Dreieck wie vorher (vorher das letzte, jetzt das erste der umgekehrten Folge), sonst
    // entscheidet die Tiefe -> gleiches Bild. Der Zellboden (bisher zuerst) kommt zuletzt und wird unter Gebäuden,
    // Straßen und Flächen vom frühen Tiefentest verworfen statt schattiert.
    auto& ix_ = A.m.indices;
    const size_t nt = ix_.size() / 3;
    for (size_t t = 0; t < nt / 2; ++t)
      for (int k = 0; k < 3; ++k) std::swap(ix_[t * 3 + k], ix_[(nt - 1 - t) * 3 + k]);
  }
  e.haupt = std::move(A.m);
  const float* fx = T.w("Fx", 4);
  if (T.welt_stufe >= 3 && fx && fx[2] > 0) schattenfeld(ix, iy, e, T);
}


// Statisches Lichtfeld (SPEZ 2.2): Dächer und Wände entlang -L auf z = 0 projiziert, schwarz = Schatten.
// 256 x 256 Texel über die Zelle plus 16 m Rand (232 m, 0,91 m/Texel): Astras Randblende (äußere 5 %) liegt im Rand,
// in der Zelle wirkt das Feld voll. Schattenwerfer aus der Zelle und den Nachbarzellen (bis 200 m Schattenlänge).
namespace {
constexpr int kFeld = 256;
constexpr int kFeldRand = 16;
constexpr int kFeinN = 2 * kFeld;

void poly_fuellen(std::vector<uint8_t>& f, int kN, const std::vector<Vec2>& p) {
  if (p.size() < 3) return;
  float y0 = 1e30f, y1 = -1e30f;
  for (Vec2 q : p) { y0 = std::min(y0, q.y); y1 = std::max(y1, q.y); }
  const int r0 = std::max(0, static_cast<int>(std::ceil(y0 - 0.5f))), r1 = std::min(kN - 1, static_cast<int>(std::floor(y1 - 0.5f)));
  std::vector<float> xs;
  for (int row = r0; row <= r1; ++row) {
    const float yc = row + 0.5f;
    xs.clear();
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) {
      const Vec2 a = p[j], b = p[i];
      if ((a.y > yc) != (b.y > yc)) xs.push_back(a.x + (yc - a.y) / (b.y - a.y) * (b.x - a.x));
    }
    std::sort(xs.begin(), xs.end());
    for (size_t k = 0; k + 1 < xs.size(); k += 2) {
      const int c0 = std::max(0, static_cast<int>(std::ceil(xs[k] - 0.5f))), c1 = std::min(kN - 1, static_cast<int>(std::floor(xs[k + 1] - 0.5f)));
      if (c1 >= c0) std::memset(&f[static_cast<size_t>(row) * kN + c0], 0, static_cast<size_t>(c1 - c0 + 1));
    }
  }
}
}  // namespace

void Welt::schattenfeld(int ix, int iy, Ergebnis& e, const Thema& T) {
  const float* L = T.w("Sun", 3);
  if (!L || L[2] <= 0.05f) return;
  const double fx0 = ix * kZelle - kFeldRand, fy0 = iy * kZelle - kFeldRand, fm = kZelle + 2 * kFeldRand;
  const float px = static_cast<float>(kFeinN / fm);   // feine Texel je m
  const float ox = -L[0] / L[2], oy = -L[1] / L[2];   // Versatz je m Höhe
  std::vector<uint8_t> fein(static_cast<size_t>(kFeinN) * kFeinN, 255);   // 2x2-Überabtastung: weiche Kanten
  e.feld_x = static_cast<int>(fx0); e.feld_y = static_cast<int>(fy0); e.feld_m = static_cast<int>(fm);
  // Werfer: alles, dessen Schatten das Feld treffen kann (Zelle +- 200 m)
  const double ar[4] = {fx0 - kZelle, fy0 - kZelle, fx0 + fm + kZelle, fy0 + fm + kZelle};
  std::vector<std::shared_ptr<const KachelDaten>> ks;
  {
    std::lock_guard<std::mutex> l(mu_);
    for (auto& [k, t] : kacheln_)
      if (t.d && t.r[0] < ar[2] && t.r[2] > ar[0] && t.r[1] < ar[3] && t.r[3] > ar[1]) ks.push_back(t.d);
  }
  std::vector<Vec2> poly;
  auto tx = [&](Vec2 p, float h) { return Vec2{static_cast<f32>((p.x + ox * h - fx0) * px), static_cast<f32>((p.y + oy * h - fy0) * px)}; };
  auto werfer = [&](float basis, float top, const std::vector<std::vector<Vec2>>& ringe) {
    if (ringe.empty() || ringe[0].size() < 3) return;
    // grob: liegt der Schatten (Grundriss + Versatz) überhaupt im Feld?
    float bx0 = 1e30f, by0 = 1e30f, bx1 = -1e30f, by1 = -1e30f;
    for (Vec2 p : ringe[0]) for (float h : {basis, top}) {
      const Vec2 q = tx(p, h);
      bx0 = std::min(bx0, q.x); by0 = std::min(by0, q.y); bx1 = std::max(bx1, q.x); by1 = std::max(by1, q.y);
    }
    if (bx1 < 0 || by1 < 0 || bx0 > kFeinN || by0 > kFeinN) return;
    poly.clear();
    for (Vec2 p : ringe[0]) poly.push_back(tx(p, top));
    poly_fuellen(fein, kFeinN, poly);
    for (const auto& r : ringe)
      for (size_t i = 0; i < r.size(); ++i) {
        const Vec2 a = r[i], b = r[(i + 1) % r.size()];
        poly = {tx(a, basis), tx(b, basis), tx(b, top), tx(a, top)};
        poly_fuellen(fein, kFeinN, poly);
      }
  };
  for (const auto& k : ks)
    for (const auto& b : k->f.buildings) werfer(b.base, b.top, b.rings);
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      if (auto it = amt_zellen_.find(schluessel(ix + dx, iy + dy)); it != amt_zellen_.end())
        for (uint32_t i : it->second) werfer(amt_[i].basis, amt_[i].hoehe, amt_[i].ringe);
  e.feld.resize(static_cast<size_t>(kFeld) * kFeld);
  for (int y = 0; y < kFeld; ++y)
    for (int x = 0; x < kFeld; ++x) {
      const uint8_t* a = &fein[static_cast<size_t>(2 * y) * kFeinN + 2 * x];
      e.feld[static_cast<size_t>(y) * kFeld + x] = static_cast<uint8_t>((a[0] + a[1] + a[kFeinN] + a[kFeinN + 1] + 2) / 4);
    }
  // Mips hier im Lade-Thread (Box-Filter), dann nur noch hochladen (SPEZ 3: Mips einmal bei der Bereitstellung)
  size_t von = 0;
  for (int n = kFeld; n > 1; n /= 2) {
    const int m = n / 2;
    const size_t zu = e.feld.size();
    e.feld.resize(zu + static_cast<size_t>(m) * m);
    for (int y = 0; y < m; ++y)
      for (int x = 0; x < m; ++x) {
        const uint8_t* a = &e.feld[von + static_cast<size_t>(2 * y) * n + 2 * x];
        e.feld[zu + static_cast<size_t>(y) * m + x] = static_cast<uint8_t>((a[0] + a[1] + a[n] + a[n + 1] + 2) / 4);
      }
    von = zu;
  }
}

void Welt::zelle_bauen(int ix, int iy, int gen, Ergebnis& e) {
  const f64 t0 = now_ms();
  e.ix = ix; e.iy = iy; e.gen = gen;
  std::vector<std::shared_ptr<const KachelDaten>> ks;
  std::shared_ptr<const Thema> th;
  const double zr[4] = {ix * kZelle, iy * kZelle, (ix + 1) * kZelle, (iy + 1) * kZelle};
  {
    std::lock_guard<std::mutex> l(mu_);
    th = thema_;
    for (auto& [k, t] : kacheln_)
      if (t.d && t.r[0] < zr[2] && t.r[2] > zr[0] && t.r[1] < zr[3] && t.r[3] > zr[1]) ks.push_back(t.d);
  }
  if (!th) return;
  const Thema& T = *th;
  if (T.astra) { zelle_bauen_astra(ix, iy, e, T, ks); e.bau_ms = now_ms() - t0; return; }
  auto innen = [&](double x, double y) { return x >= zr[0] && x < zr[2] && y >= zr[1] && y < zr[3]; };

  // --- Gebäude (Schwerpunkt in der Zelle: jedes genau einmal)
  FootprintStream fs;
  MeshData kanten;
  const Vec3 kf = {T.kanten_farbe.r, T.kanten_farbe.g, T.kanten_farbe.b};
  auto kante = [&](Vec3 a, Vec3 b) {
    kanten.positions.insert(kanten.positions.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
    kanten.colors.insert(kanten.colors.end(), {kf.x, kf.y, kf.z, kf.x, kf.y, kf.z});
  };
  auto haus = [&](uint32_t seed, float basis, float hoehe, const std::vector<std::vector<Vec2>>& ringe, double cx, double cy) {
    // Gleich hohe, sich überdeckende Dächer (Gebäude und Gebäudeteil) trennt ein Versatz von 0-2,4 cm je Gebäude.
    const float top = hoehe + static_cast<float>(seed % 7) * 0.004f;
    fs.begin(seed, basis, top, cx, cy);
    for (const auto& r : ringe) fs.ring(r.data(), static_cast<u32>(r.size()));
    if (T.kanten == 0) return;
    // Linien 4 cm außerhalb der Flächen (entlang der Eckwinkelhalbierenden nach außen, Dachkante 3 cm darüber):
    // genau auf einer Wand oder Dachkante läge die Linie im Tiefenpuffer gleichauf mit der Fläche und flackerte.
    for (size_t ri = 0; ri < ringe.size(); ++ri) {
      const auto& r = ringe[ri];
      const size_t n = r.size();
      if (n < 3) continue;
      double fl = 0;
      for (size_t i = 0; i < n; ++i) fl += static_cast<double>(r[i].x) * r[(i + 1) % n].y - static_cast<double>(r[(i + 1) % n].x) * r[i].y;
      // außen = rechts der Laufrichtung bei Gegenuhrzeigersinn (Außenring), bei Höfen umgekehrt
      const double s = (fl > 0 ? 1.0 : -1.0) * (ri == 0 ? 1.0 : -1.0);
      std::vector<Vec2> aus(n);
      for (size_t i = 0; i < n; ++i) {
        const Vec2 o = r[(i + n - 1) % n], p = r[i], q = r[(i + 1) % n];
        double ax = p.x - o.x, ay = p.y - o.y, bx = q.x - p.x, by = q.y - p.y;
        const double la = std::hypot(ax, ay) + 1e-9, lb = std::hypot(bx, by) + 1e-9;
        ax /= la; ay /= la; bx /= lb; by /= lb;
        double nx = (ay + by) * s, ny = -(ax + bx) * s;   // Mittel der Außennormalen beider Kanten
        const double ln = std::hypot(nx, ny);
        if (ln < 1e-6) { nx = ay * s; ny = -ax * s; } else { nx /= ln; ny /= ln; }
        aus[i] = {static_cast<f32>(p.x + nx * 0.04), static_cast<f32>(p.y + ny * 0.04)};
      }
      for (size_t i = 0; i < n; ++i) {
        const Vec2 p = aus[i], q = aus[(i + 1) % n];
        kante({p.x, p.y, top + 0.03f}, {q.x, q.y, top + 0.03f});
        if (T.kanten == 2) {
          const Vec2 o = r[(i + n - 1) % n], pp = r[i], qq = r[(i + 1) % n];
          const double ax = pp.x - o.x, ay = pp.y - o.y, bx = qq.x - pp.x, by = qq.y - pp.y;
          const double c = (ax * bx + ay * by) / (std::hypot(ax, ay) * std::hypot(bx, by) + 1e-9);
          if (c < 0.87) kante({p.x, p.y, basis}, {p.x, p.y, top + 0.03f});   // Ecke > 30°
        }
      }
    }
  };
  for (const auto& k : ks)
    for (size_t i = 0; i < k->f.buildings.size(); ++i) {
      const Vec2 m = k->mitte[i];
      if (!innen(m.x, m.y)) continue;
      const auto& b = k->f.buildings[i];
      haus(b.seed, b.base, b.top, b.rings, m.x, m.y);
      ++e.osm;
      e.osm_std += k->geschaetzt[i];
    }
  if (auto it = amt_zellen_.find(schluessel(ix, iy)); it != amt_zellen_.end())
    for (uint32_t i : it->second) {
      const AmtG& b = amt_[i];
      haus(b.seed, b.basis, b.hoehe, b.ringe, b.cx, b.cy);
      ++e.amt;
    }
  MeshData& out = e.haupt;
  if (!fs.empty()) {
    BuildingOptions bo;
    bo.chunk_size = 1e5;
    bo.max_buildings = 100000;
    bo.cornice = false;
    bo.wall_records = false;
    bo.style.walls.clear();
    bo.style.roofs.clear();
    for (const Farbe& f : T.wand) bo.style.walls.push_back(rgb(f));
    for (const Farbe& f : T.dach) bo.style.roofs.push_back(rgb(f));
    BuildingBuilder bb;
    if (bb.begin(fs.data(), static_cast<u32>(fs.size()), bo)) {
      while (!bb.step(1e9)) {}
      for (GeoChunk& c : bb.chunks()) { weld(c.mesh); anhaengen(out, c.mesh); }
    }
  }

  // --- Straßen und Wasserläufe: je Farbklasse ein RoadBuilder-Lauf auf eigener Höhe, geschnitten an Zelle ∩ Kachel
  RoadStream rs[static_cast<int>(Strassenklasse::anzahl) + 1];   // letzte = Wasserlauf
  for (const auto& k : ks) {
    const double r[4] = {std::max(zr[0], k->r[0]), std::max(zr[1], k->r[1]), std::min(zr[2], k->r[2]), std::min(zr[3], k->r[3])};
    if (r[0] >= r[2] || r[1] >= r[3]) continue;
    const Vec4 rect{static_cast<f32>(r[0]), static_cast<f32>(r[1]), static_cast<f32>(r[2]), static_cast<f32>(r[3])};
    for (const auto& road : k->f.roads) {
      const int c = klasse(road.cls);
      const int ebene = c < 0 ? static_cast<int>(Strassenklasse::anzahl) : c;
      const bool mark = T.markierung && c >= static_cast<int>(Strassenklasse::sammel);
      const f64 breite = sc::road_width(road.cls) * (c < 0 ? 1.0 : T.strasse_breite);
      for (const auto& teil : sc::clip_line(road.points, rect))
        if (teil.size() >= 2) rs[ebene].road(teil.data(), static_cast<u32>(teil.size()), breite, false, 0, mark ? 1 : -1);
    }
  }
  for (int i = 0; i <= static_cast<int>(Strassenklasse::anzahl); ++i) {
    if (rs[i].size() <= 1) continue;
    const bool wasser = i == static_cast<int>(Strassenklasse::anzahl);
    RoadOptions ro;
    ro.center_x = (zr[0] + zr[2]) / 2;
    ro.center_y = (zr[1] + zr[3]) / 2;
    ro.radius = 1e6;
    ro.chunk_size = 1e5;
    ro.segment_length = 1000;   // flach: keine Unterteilung nötig
    ro.surface_z = wasser ? kZFlaeche[0] : kZStrasse[i];
    ro.curb_z = ro.surface_z - 0.005;
    ro.marking_z = kZMarkierung;
    ro.palette = {rgb(wasser ? T.flaeche[0] : T.strasse[i]), rgb(T.markierung_farbe)};
    RoadBuilder rb;
    if (!rb.begin(rs[i].data(), static_cast<u32>(rs[i].size()), ro, HeightSampler{})) continue;
    while (!rb.step(1e9)) {}
    if (rb.failed()) continue;
    for (GeoChunk& c : rb.chunks()) { weld(c.mesh); anhaengen(out, c.mesh); }
  }

  // --- Flächen (Wasser, Park, Wald, Wiese, Sand, Sport): geschnitten an Zelle ∩ Kachel, Earcut, je Art eigene Höhe
  Earcut ec;
  std::vector<f64> xy;
  std::vector<u32> starts, tris;
  for (const auto& k : ks) {
    const double r[4] = {std::max(zr[0], k->r[0]), std::max(zr[1], k->r[1]), std::min(zr[2], k->r[2]), std::min(zr[3], k->r[3])};
    if (r[0] >= r[2] || r[1] >= r[3]) continue;
    for (const auto& a : k->f.areas) {
      if (a.rings.empty()) continue;
      float bx0 = 1e30f, by0 = 1e30f, bx1 = -1e30f, by1 = -1e30f;
      for (Vec2 p : a.rings[0]) { bx0 = std::min(bx0, p.x); by0 = std::min(by0, p.y); bx1 = std::max(bx1, p.x); by1 = std::max(by1, p.y); }
      if (bx1 < r[0] || bx0 > r[2] || by1 < r[1] || by0 > r[3]) continue;
      xy.clear(); starts.clear(); tris.clear();
      for (size_t ri = 0; ri < a.rings.size(); ++ri) {
        const std::vector<Vec2> c = ring_schneiden(a.rings[ri], r);
        if (c.empty()) { if (ri == 0) break; continue; }
        if (ri) starts.push_back(static_cast<u32>(xy.size() / 2));
        for (Vec2 p : c) xy.insert(xy.end(), {p.x, p.y});
      }
      if (xy.size() < 6) continue;
      ec.triangulate(xy.data(), static_cast<u32>(xy.size() / 2), starts.data(), static_cast<u32>(starts.size()), tris);
      const int fi = flaeche(a.kind);
      const float z = kZFlaeche[fi];
      const Farbe& f = T.flaeche[fi];
      const u32 base = out.vertex_count();
      for (size_t i = 0; i < xy.size() / 2; ++i) {
        out.positions.insert(out.positions.end(), {static_cast<f32>(xy[i * 2]), static_cast<f32>(xy[i * 2 + 1]), z});
        out.normals.insert(out.normals.end(), {0, 0, 1});
        out.colors.insert(out.colors.end(), {f.r, f.g, f.b});
      }
      for (size_t t = 0; t + 2 < tris.size(); t += 3) {
        u32 a0 = tris[t], a1 = tris[t + 1], a2 = tris[t + 2];
        const double cr = (xy[a1 * 2] - xy[a0 * 2]) * (xy[a2 * 2 + 1] - xy[a0 * 2 + 1]) - (xy[a1 * 2 + 1] - xy[a0 * 2 + 1]) * (xy[a2 * 2] - xy[a0 * 2]);
        if (cr < 0) std::swap(a1, a2);   // gegen den Uhrzeigersinn von oben: Vorderseite zeigt nach oben
        out.indices.insert(out.indices.end(), {base + a0, base + a1, base + a2});
      }
    }
  }
  e.kanten = std::move(kanten);
  e.bau_ms = now_ms() - t0;
}

void Welt::tick(double ex, double ey, double budget_ms) {
  ax_ = ex; ay_ = ey;
  std::vector<std::unique_ptr<Ergebnis>> neu;
  {
    std::lock_guard<std::mutex> l(mu_);
    if (!thema_) return;
    const double R = thema_->nebel_ende;
    // Kacheln: Quadrat um die Kamera (Sichtweite + 400 m Vorlauf)
    const double rq = R + 400;
    const double kx = 1.0 / (GeoProjector::kRad * GeoProjector::kEarthRadius * proj_.cos_lat), ky = 1.0 / (GeoProjector::kRad * GeoProjector::kEarthRadius);
    const sc::TileKey a = sc::tile_at(proj_.lon0 + (ex - rq) * kx, proj_.lat0 + (ey + rq) * ky);
    const sc::TileKey b = sc::tile_at(proj_.lon0 + (ex + rq) * kx, proj_.lat0 + (ey - rq) * ky);
    bool neue_auftraege = false;
    // Ohne Netz fehlende Kacheln alle 30 s erneut versuchen (nur wenn ein Netz da ist)
    if (cache_->online())
      for (auto& [k, t] : kacheln_)
        if (t.zustand == 2 && now_ms() - t.fehlt_seit > 30000) {
          t.zustand = 0;
          t.war_fehlend = true;
          auftraege_.push_back({0, t.x, t.y, 0, (t.r[0] + t.r[2]) / 2, (t.r[1] + t.r[3]) / 2});
          neue_auftraege = true;
        }
    for (int x = a.x; x <= b.x; ++x)
      for (int y = a.y; y <= b.y; ++y) {
        auto [it, eingefuegt] = kacheln_.try_emplace(schluessel(x, y));
        if (!eingefuegt) continue;
        it->second.x = x; it->second.y = y;
        kachel_rechteck(x, y, it->second.r);
        auftraege_.push_back({0, x, y, 0, (it->second.r[0] + it->second.r[2]) / 2, (it->second.r[1] + it->second.r[3]) / 2});
        neue_auftraege = true;
      }
    // Zellen im Umkreis Sichtweite + 150 m
    const double rz = R + 150;
    for (int ix = static_cast<int>(std::floor((ex - rz) / kZelle)); ix <= static_cast<int>(std::floor((ex + rz) / kZelle)); ++ix)
      for (int iy = static_cast<int>(std::floor((ey - rz) / kZelle)); iy <= static_cast<int>(std::floor((ey + rz) / kZelle)); ++iy) {
        const double cx = (ix + 0.5) * kZelle, cy = (iy + 0.5) * kZelle;
        if (std::hypot(cx - ex, cy - ey) > rz + kZelle * 0.71) continue;
        Zelle& z = zellen_[schluessel(ix, iy)];
        z.ix = ix; z.iy = iy;
        if (z.gen_angefragt == gen_) continue;
        bool alle = true;
        for (auto& [k, t] : kacheln_)
          if (t.zustand == 0 && t.r[0] < (ix + 1) * kZelle && t.r[2] > ix * kZelle && t.r[1] < (iy + 1) * kZelle && t.r[3] > iy * kZelle) alle = false;
        if (!alle) continue;
        z.gen_angefragt = gen_;
        auftraege_.push_back({1, ix, iy, gen_, cx, cy});
        neue_auftraege = true;
      }
    // Fernes entfernen
    for (auto it = zellen_.begin(); it != zellen_.end();) {
      const Zelle& z = it->second;
      if (std::hypot((z.ix + 0.5) * kZelle - ex, (z.iy + 0.5) * kZelle - ey) > R + 700) {
        if (z.haupt) r_->remove(z.id_haupt);
        if (z.feld) AstraWelt::feld_freigeben(z.feld);
        if (!z.kanten.positions.empty()) bloecke_[schluessel(floor_div2(z.ix), floor_div2(z.iy))].neu = true;
        it = zellen_.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = kacheln_.begin(); it != kacheln_.end();) {
      const Kachel& k = it->second;
      const double dx = std::max({k.r[0] - ex, 0.0, ex - k.r[2]}), dy = std::max({k.r[1] - ey, 0.0, ey - k.r[3]});
      if (std::hypot(dx, dy) > R + 3000) it = kacheln_.erase(it); else ++it;
    }
    if (neue_auftraege) cv_.notify_all();
    neu.swap(fertig_);
  }
  // Hochladen: nächste zuerst, im Budget (mindestens eine Zelle je Bild)
  std::sort(neu.begin(), neu.end(), [&](const auto& p, const auto& q) {
    return std::hypot((p->ix + 0.5) * kZelle - ex, (p->iy + 0.5) * kZelle - ey) < std::hypot((q->ix + 0.5) * kZelle - ex, (q->iy + 0.5) * kZelle - ey);
  });
  const f64 t0 = now_ms();
  size_t i = 0;
  std::shared_ptr<const Thema> th;
  { std::lock_guard<std::mutex> l(mu_); th = thema_; }
  for (; i < neu.size(); ++i) {
    if (i > 0 && now_ms() - t0 > budget_ms) break;
    Ergebnis& e = *neu[i];
    const f64 u0 = now_ms();
    std::lock_guard<std::mutex> l(mu_);
    auto it = zellen_.find(schluessel(e.ix, e.iy));
    if (it == zellen_.end() || e.gen != gen_) continue;   // inzwischen entfernt oder veraltet
    Zelle& z = it->second;
    auto setzen = [&](const MeshData& m, bool linien, u32& id, bool& da, Sphere& k) {
      if (m.positions.empty()) { if (da) r_->remove(id); da = false; return; }
      MeshInput in = m.as_input(0);
      in.pick_bvh = false;
      in.material.roughness = th->rauheit;
      if (th->astra && !linien) {
        // Astra: fertige Displayfarben (kein PBR), kein Kern-Schatten; Schattenfeld über die Material-Parameter
        in.material.unlit = true;
        in.material.cast_shadow = false;
        if (z.feld) { AstraWelt::feld_freigeben(z.feld); z.feld = 0; }
        if (!e.feld.empty()) z.feld = AstraWelt::feld_hochladen(e.feld.data(), kFeld, true);
        in.material.params[0] = static_cast<i32>(z.feld);
        in.material.params[1] = e.feld_x;
        in.material.params[2] = e.feld_y;
        in.material.params[3] = z.feld ? e.feld_m : 0;
      }
      if (linien) {
        in.material.lines = true;
        const float L = th->kanten_leuchten;
        in.material.color = {L, L, L, 1};
      }
      if (!da) id = r_->allocate_id();
      if (!r_->upsert(id, in)) { log(LogLevel::error, "P2: upsert: %s", last_error()); r_->remove(id); da = false; return; }
      r_->set_visible(id, false);
      da = true;
      k = bounding_sphere(m.positions.data(), m.vertex_count());
    };
    setzen(e.haupt, false, z.id_haupt, z.haupt, z.k_haupt);
    z.schatten = true;
    if (!z.kanten.positions.empty() || !e.kanten.positions.empty()) {
      Block& b = bloecke_[schluessel(floor_div2(e.ix), floor_div2(e.iy))];
      b.bx = floor_div2(e.ix); b.by = floor_div2(e.iy); b.neu = true;
    }
    z.kanten = std::move(e.kanten);
    z.gen_fertig = e.gen;
    z.dreiecke = e.haupt.triangle_count();
    z.bytes = e.haupt.bytes() + z.kanten.bytes() + (z.feld ? kFeld * kFeld * 4 / 3 : 0);
    z.amtlich = e.amt > 0;
    st_.uploads++;
    st_.bau_ms_summe += e.bau_ms;
    st_.bau_ms_max = std::max(st_.bau_ms_max, e.bau_ms);
    const f64 u = now_ms() - u0;
    st_.upload_ms_summe += u;
    st_.upload_ms_max = std::max(st_.upload_ms_max, u);
    z.n_osm = e.osm; z.n_std = e.osm_std; z.n_amt = e.amt;
  }
  if (i < neu.size()) {
    std::lock_guard<std::mutex> l(mu_);
    for (; i < neu.size(); ++i) fertig_.push_back(std::move(neu[i]));
  }
  // Kantenblöcke neu zusammensetzen, deren Zellen sich geändert haben
  std::lock_guard<std::mutex> l(mu_);
  thema_upload_ = th;
  // im selben Zeitbudget wie das Hochladen (mindestens ein Block je Bild); nächste Blöcke zuerst
  std::vector<Block*> offen;
  for (auto& [k, b] : bloecke_) if (b.neu) offen.push_back(&b);
  std::sort(offen.begin(), offen.end(), [&](const Block* p, const Block* q) {
    return std::hypot((p->bx + 0.5) * 2 * kZelle - ex, (p->by + 0.5) * 2 * kZelle - ey) < std::hypot((q->bx + 0.5) * 2 * kZelle - ex, (q->by + 0.5) * 2 * kZelle - ey);
  });
  for (size_t j = 0; j < offen.size(); ++j) {
    if (j > 0 && now_ms() - t0 > budget_ms) break;
    block_bauen(*offen[j]);
  }
  for (auto it = bloecke_.begin(); it != bloecke_.end();) {
    if (!it->second.da && !it->second.neu) it = bloecke_.erase(it); else ++it;
  }
}

void Welt::block_bauen(Block& b) {
  b.neu = false;
  MeshData m;
  for (int dx = 0; dx < 2; ++dx)
    for (int dy = 0; dy < 2; ++dy) {
      auto it = zellen_.find(schluessel(b.bx * 2 + dx, b.by * 2 + dy));
      if (it == zellen_.end()) continue;
      const MeshData& k = it->second.kanten;
      m.positions.insert(m.positions.end(), k.positions.begin(), k.positions.end());
      m.colors.insert(m.colors.end(), k.colors.begin(), k.colors.end());
    }
  if (m.positions.empty()) { if (b.da) r_->remove(b.id); b.da = false; return; }
  MeshInput in = m.as_input();
  in.pick_bvh = false;
  in.material.lines = true;
  const float L = thema_upload_ ? thema_upload_->kanten_leuchten : 1.f;
  in.material.color = {L, L, L, 1};
  if (!b.da) b.id = r_->allocate_id();
  if (!r_->upsert(b.id, in)) { log(LogLevel::error, "P2: Kanten: %s", last_error()); r_->remove(b.id); b.da = false; return; }
  r_->set_visible(b.id, false);
  b.da = true;
  b.k = bounding_sphere(m.positions.data(), m.vertex_count());
}

void Welt::sicht(const Frustum& f, const Vec3& eye, const Vec3& blick, float grenze, float schatten_weite) {
  std::lock_guard<std::mutex> l(mu_);
  const float kw = thema_ ? std::min(grenze, thema_->kanten_weite) : grenze;
  st_.zellen_sichtbar = st_.kanten_sichtbar = 0;
  st_.dreiecke_sichtbar = 0;
  st_.amtlich_sichtbar = false;
  uint64_t sh = 0;
  for (auto& [k, z] : zellen_) {
    if (z.haupt) {
      const bool tiefe = thema_ && thema_->astra;
      const float d = (tiefe ? dot(z.k_haupt.center - eye, blick) : length(z.k_haupt.center - eye)) - z.k_haupt.radius;
      const bool v = d < grenze && f.sphere_visible(z.k_haupt);
      r_->set_visible(z.id_haupt, v);
      if (v) { st_.zellen_sichtbar++; st_.dreiecke_sichtbar += z.dreiecke; st_.amtlich_sichtbar |= z.amtlich; sh += (k + 1) * 0x9E3779B97F4A7C15ull; }
      // Schatten werfen nur Zellen nahe am Schattenbereich (Kern prüft das mit dreifach vergrößerten Kugeln)
      const bool sw = d < schatten_weite;
      if (sw != z.schatten && !(thema_ && thema_->astra)) {
        Material m;
        m.roughness = thema_ ? thema_->rauheit : 0.9f;
        m.cast_shadow = sw;
        r_->set_material(z.id_haupt, m);
        z.schatten = sw;
      }
    }
  }
  st_.revision = sh ^ (static_cast<uint64_t>(st_.uploads) << 40);
  // Noch nicht gebaute Zellen in Sichtweite (nächster Punkt der Zelle näher als die Grenze)
  st_.zellen_fehlend_sicht = 0;
  for (int ix = static_cast<int>(std::floor((eye.x - grenze) / kZelle)); ix <= static_cast<int>(std::floor((eye.x + grenze) / kZelle)); ++ix)
    for (int iy = static_cast<int>(std::floor((eye.y - grenze) / kZelle)); iy <= static_cast<int>(std::floor((eye.y + grenze) / kZelle)); ++iy) {
      const double dx = std::max({ix * kZelle - eye.x, 0.0, eye.x - (ix + 1) * kZelle});
      const double dy = std::max({iy * kZelle - eye.y, 0.0, eye.y - (iy + 1) * kZelle});
      if (std::hypot(dx, dy) >= grenze) continue;
      auto it = zellen_.find(schluessel(ix, iy));
      if (it == zellen_.end() || it->second.gen_fertig < 0) st_.zellen_fehlend_sicht++;
    }
  for (auto& [k, b] : bloecke_) {
    if (!b.da) continue;
    const float d = length(b.k.center - eye) - b.k.radius;
    const bool v = d < kw && f.sphere_visible(b.k);
    r_->set_visible(b.id, v);
    st_.kanten_sichtbar += v;
  }
}

bool Welt::bereit(double ex, double ey, double radius) const {
  std::lock_guard<std::mutex> l(mu_);
  for (int ix = static_cast<int>(std::floor((ex - radius) / kZelle)); ix <= static_cast<int>(std::floor((ex + radius) / kZelle)); ++ix)
    for (int iy = static_cast<int>(std::floor((ey - radius) / kZelle)); iy <= static_cast<int>(std::floor((ey + radius) / kZelle)); ++iy) {
      // nächster Punkt der Zelle (wie zellen_fehlend_sicht), nicht der Mittelpunkt
      const double dx = std::max({ix * kZelle - ex, 0.0, ex - (ix + 1) * kZelle});
      const double dy = std::max({iy * kZelle - ey, 0.0, ey - (iy + 1) * kZelle});
      if (std::hypot(dx, dy) >= radius) continue;
      auto it = zellen_.find(schluessel(ix, iy));
      if (it == zellen_.end() || it->second.gen_fertig != gen_) return false;
    }
  for (const auto& [k, b] : bloecke_) if (b.neu) return false;   // Kantenblöcke noch nicht zusammengesetzt
  return true;
}

WeltStat Welt::stat() const {
  std::lock_guard<std::mutex> l(mu_);
  WeltStat s = st_;
  for (auto& [k, t] : kacheln_) {
    s.kacheln++;
    s.kacheln_fehlend += t.zustand == 2;
    s.kacheln_wartend += t.zustand == 0;
  }
  s.gebaeude_osm = s.gebaeude_osm_standardhoehe = s.gebaeude_amtlich = 0;
  s.gpu_bytes = 0;
  for (auto& [k, z] : zellen_) {
    s.zellen++;
    s.zellen_wartend += z.gen_fertig != gen_;
    s.gpu_bytes += z.bytes;
    s.gebaeude_osm += z.n_osm;
    s.gebaeude_osm_standardhoehe += z.n_std;
    s.gebaeude_amtlich += z.n_amt;
  }
  return s;
}

}  // namespace p2
