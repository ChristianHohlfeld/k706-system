// P2-Szene, siehe p2_szene.h.
#include "p2_szene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <atomic>
#include <memory>

#include "kern/core/base.h"
#include "kern/gfx/renderer.h"
#include "kern/scene/frustum.h"
#include "p2_astra.h"

using namespace kern;

namespace p2 {
namespace {

// Kompiliert mit dem bisherigen Welt-Stand und mit Strang Bs additivem Paket-Lader.
// Das Paket ist optional: fehlt es, bleiben die Kachelstraßen erhalten.
template<class W> auto paket_setzen(W& w, const std::string& p, int) -> decltype(w.strassen_paket(p)) {
  if (!w.strassen_paket(p)) log(LogLevel::warn, "P2: optionales Strassenpaket nicht verfuegbar; Kachelstrassen");
  return true;
}
template<class W> bool paket_setzen(W&, const std::string& p, long) { return true; }

Renderer g_r;
AstraWelt g_astra;
ShaderExtension* g_ext[1] = {&g_astra};
std::unique_ptr<Welt> g_welt = std::make_unique<Welt>();
std::unique_ptr<Welt> g_neben;        // bereitgestellte Welt des Nachbar-Ursprungs (nur p2_fahrt), unsichtbar
f64 g_lon0 = 0, g_lat0 = 0, g_neben_lon = 0, g_neben_lat = 0;   // Ursprünge der aktiven / bereitgestellten Welt
bool g_fahrt = false;                 // Welt über fahrt_welt_start gestartet (Raster-Ursprung, Ursprungswechsel)
Kachelcache* g_cache_zeiger = nullptr;
std::shared_ptr<void> g_halter;
u32 g_wechsel = 0;                    // Zahl der Ursprungswechsel seit Start (geht in den Bildzustand ein)
std::atomic<int> g_alte_lader{0};
bool g_ursprung_offen = false;       // Kamera steht in einer anderen Rasterzelle als die aktive Welt   // noch laufende Lader abgegebener Welten (stop_sofort)
u32 g_ziel_fb = 0;
int g_ziel_v[4] = {0, 0, 0, 0};
Thema g_thema;
Ort g_ort;
bool g_running = false;
float g_grenze = -1;
u32 g_boden = 0, g_route = 0, g_himmel = 0;
std::vector<f32> g_rx, g_ry, g_rs;
f64 g_len = 0;
Camera g_cam;

// Sichtgrenze: Nebelende; bei Astra + 12 m Vorlauf (SPEZ 2: "Für den Wechselpuffer 12 m vorladen")
float grenze() { return g_grenze > 0 ? g_grenze : g_thema.nebel_ende + (g_thema.astra ? 12.f : 0.f); }

void licht_setzen() {
  const Thema& t = g_thema;
  Lighting l;
  l.sun_direction = t.sonne_richtung;
  const Vec3 s = linear(t.sonne);
  l.sun_color = {s.x * t.sonne_staerke, s.y * t.sonne_staerke, s.z * t.sonne_staerke};
  l.sky_color = linear(t.licht_himmel);
  l.ground_color = linear(t.licht_boden);
  l.fog_color = srgb(t.nebel);   // Nebel wird nach der Tonabbildung gemischt: sRGB wie die Palette
  // 99 % Nebel an der Sichtgrenze: 1 - exp(-(d*g)^2) = 0,99  =>  d = sqrt(ln 100) / g = 2,146 / g
  l.fog_density = 2.146f / t.nebel_ende;   // fest am Theme (die Prüfung verschiebt nur die Sichtgrenze)
  l.exposure = t.belichtung;
  l.env_intensity = t.umgebung;
  l.env_zenith = linear(t.umgebung_zenit);
  l.env_horizon = linear(t.umgebung_horizont);
  l.env_ground = linear(t.umgebung_boden);
  l.fog_horizon = t.nebel_horizont;
  l.fog_sun_scatter = t.nebel_sonne;
  g_r.set_lighting(l);
  SkyState sky;
  sky.sun = t.sonne_richtung;
  sky.night = t.himmel_nacht;
  sky.clouds = t.himmel_wolken;
  g_r.set_sky(sky);
}

// Muster-Anker (feste Welt): Raster und Korn hängen an GLOBALEN Koordinaten, nicht am Ursprung der lokalen Meter.
// Musterkoordinate X = lon * kRad * R * cos(Band), Y = lat * kRad * R, je modulo 24 m (gemeinsames Vielfaches der
// Perioden 2, 3 und 8 m). Band = Breitengrad gerundet auf ganze Grad: innerhalb eines Bandes ist das Muster eine
// feste Funktion von lon/lat, egal wo der lokale Ursprung liegt (Neustart, Ursprungswechsel, Fahrtrichtung).
// Der Maßstab in x weicht dadurch um höchstens tan(lat) * 0,5° (~1 %) von echten Metern ab (3-m-Raster: 3,03 m).
void anker_setzen(f64 lon0, f64 lat0) {
  constexpr f64 kP = 24.0, kR = GeoProjector::kRad * GeoProjector::kEarthRadius;
  const f64 c0 = std::max(0.01, std::cos(lat0 * GeoProjector::kRad));
  const f64 cb = std::max(0.01, std::cos(std::round(lat0) * GeoProjector::kRad));
  const f64 ox = std::fmod(std::fmod(lon0 * kR * cb, kP) + kP, kP), oy = std::fmod(std::fmod(lat0 * kR, kP) + kP, kP);
  g_astra.anker(static_cast<f32>(cb / c0), 1.f, static_cast<f32>(ox), static_cast<f32>(oy));
}

// Astras Himmel (SPEZ 1, uKind 0): 96 Segmente, Naht dupliziert, V -1..2, U = Azimut / 2pi + 0,5 (Weltazimut fest).
// Radius = Sichtgrenze + 4 m statt 80 m: ohne Z = W im Kern-Vertexhaken liegt der Zylinder hinter allem Sichtbaren;
// die Abbildung (Höhe / Radius) ist maßstabsfrei. Positionen relativ, der Vertexhaken addiert die Kamera.
// Als Blend-Mesh gezeichnet: Kern zeichnet es nach allem Opaken, verdeckte Himmelspixel fallen im Tiefentest weg.
// Radius: auch in der Bildecke (41,4° zur Blickachse bei 16:9) liegt der Zylinder hinter der Sichtgrenze (Blicktiefe).
f32 himmel_radius() { return (g_thema.nebel_ende + 16) * 1.35f; }

bool himmel_bauen() {
  if (g_himmel) { g_r.remove(g_himmel); g_himmel = 0; }
  const f32 R = himmel_radius();
  std::vector<f32> pos, nrm, uv, info;
  std::vector<u32> idx;
  constexpr int kN = 96;
  for (int i = 0; i <= kN; ++i) {
    const f32 u = static_cast<f32>(i) / kN, a = (u - 0.5f) * 6.2831853f;
    for (f32 v : {-1.f, 2.f}) {
      pos.insert(pos.end(), {R * std::sin(a), R * std::cos(a), R * (v * 0.96f - 0.12f)});
      nrm.insert(nrm.end(), {0, 0, 1});
      uv.insert(uv.end(), {u, v});
      info.insert(info.end(), {0, 0, 0, static_cast<f32>(kHimmel)});
    }
  }
  for (u32 i = 0; i < kN; ++i) {
    const u32 a = i * 2, b = a + 2;
    idx.insert(idx.end(), {a, b, b + 1, a, b + 1, a + 1});
  }
  if (optimierung() & kOptBodenHimmel) {
    // Ferner Boden (uKind 5, z = -2 cm) im selben Draw, NACH dem Himmel: genau das 96-Eck des Zylinders, also dieselbe
    // Fläche, die vorher im Tiefentest vor dem Zylinder lag. Der Blend-Durchgang schreibt keine Tiefe; die Reihenfolge
    // im Netz (erst Himmel, dann Boden) ersetzt das. Alpha ist 1 -> gleiche Farbe wie deckend gezeichnet.
    const u32 base = static_cast<u32>(pos.size() / 3);
    for (int i = 0; i < kN; ++i) {
      const f32 a = (static_cast<f32>(i) / kN - 0.5f) * 6.2831853f;
      pos.insert(pos.end(), {R * std::sin(a), R * std::cos(a), -0.02f});
      nrm.insert(nrm.end(), {0, 0, 1});
      uv.insert(uv.end(), {0, 0});
      info.insert(info.end(), {0, 0, 1, static_cast<f32>(kBoden)});
    }
    for (u32 i = 1; i + 1 < kN; ++i) idx.insert(idx.end(), {base, base + i + 1, base + i});
  }
  MeshInput m;
  m.positions = {pos.data(), pos.size()};
  m.normals = {nrm.data(), nrm.size()};
  m.uvs = {uv.data(), uv.size()};
  m.indices = {idx.data(), idx.size()};
  m.extension[0] = {info.data(), info.size()};
  m.material.unlit = true;
  m.material.double_sided = true;
  m.material.alpha = AlphaMode::blend;
  m.material.cast_shadow = false;
  m.material.frustum_culled = false;
  m.pick_bvh = false;
  g_himmel = g_r.allocate_id();
  return g_r.upsert(g_himmel, m);
}

bool boden_und_route() {
  const f32 e = 30000, z = 0;
  const f32 boden[] = {-e, -e, z, e, -e, z, e, e, z, -e, -e, z, e, e, z, -e, e, z};
  const f32 up[] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
  MeshInput g;
  g.positions = {boden, 18};
  g.normals = {up, 18};
  // Astra: Boden uKind 5 (2 cm unter den Zellböden, nur jenseits geladener Zellen sichtbar) und Himmelszylinder
  f32 ginfo[24];
  for (int i = 0; i < 6; ++i) { ginfo[i * 4] = 0; ginfo[i * 4 + 1] = 0; ginfo[i * 4 + 2] = 0; ginfo[i * 4 + 3] = kBoden; }
  f32 boden_a[18];
  if (g_thema.astra && g_thema.vektor) {
    // Vektor: kein Himmelsnetz und kein ferner Boden - der Hintergrund ist die Grundfarbe (Löschfarbe), Linien
    // laufen vor der Sichtgrenze auf null aus.
    if (g_boden) { g_r.remove(g_boden); g_boden = 0; }
    if (g_himmel) { g_r.remove(g_himmel); g_himmel = 0; }
    return true;
  }
  if (g_thema.astra) {
    for (int i = 0; i < 18; ++i) boden_a[i] = (i % 3 == 2) ? -0.02f : boden[i];
    g.positions = {boden_a, 18};
    g.extension[0] = {ginfo, 24};
    g.material.unlit = true;
    if (!himmel_bauen()) return false;
    if (optimierung() & kOptBodenHimmel) {   // Boden steckt im Himmels-Draw
      if (g_boden) { g_r.remove(g_boden); g_boden = 0; }
      return true;   // (Route ist in Astra-Looks aus)
    }
  }
  g.material.color = {linear(g_thema.boden).x, linear(g_thema.boden).y, linear(g_thema.boden).z, 1};
  g.material.roughness = g_thema.rauheit;
  g.material.cast_shadow = false;
  g.material.frustum_culled = false;
  g.pick_bvh = false;
  if (!g_boden) g_boden = g_r.allocate_id();
  if (!g_r.upsert(g_boden, g)) return false;
  // Route: ein Band über allen Straßenebenen (0,31 m), unbeleuchtet in der Routenfarbe (Leuchten > 1 speist Bloom)
  if (g_route) { g_r.remove(g_route); g_route = 0; }
  if (!g_thema.route || g_rx.size() < 2) return true;
  std::vector<f32> pos, col;
  const f32 h = g_thema.route_breite / 2, rz = 0.31f;
  const Farbe& c = g_thema.route_farbe;
  const size_t n = g_rx.size();
  for (size_t i = 0; i < n; ++i) {
    const size_t j = (i + 1) % n;
    const f32 dx = g_rx[j] - g_rx[i], dy = g_ry[j] - g_ry[i], l = std::hypot(dx, dy);
    if (l < 1e-3f) continue;
    const f32 nx = -dy / l * h, ny = dx / l * h;
    const f32 q[6][2] = {{g_rx[i] - nx, g_ry[i] - ny}, {g_rx[j] - nx, g_ry[j] - ny}, {g_rx[j] + nx, g_ry[j] + ny},
                         {g_rx[i] - nx, g_ry[i] - ny}, {g_rx[j] + nx, g_ry[j] + ny}, {g_rx[i] + nx, g_ry[i] + ny}};
    for (auto& p : q) { pos.insert(pos.end(), {p[0], p[1], rz}); col.insert(col.end(), {c.r, c.g, c.b}); }
  }
  std::vector<f32> nrm(pos.size());
  for (size_t i = 0; i < nrm.size(); i += 3) { nrm[i] = 0; nrm[i + 1] = 0; nrm[i + 2] = 1; }
  MeshInput r;
  r.positions = {pos.data(), pos.size()};
  r.normals = {nrm.data(), nrm.size()};
  r.colors = {col.data(), col.size()};
  r.material.unlit = true;
  r.material.cast_shadow = false;
  r.material.frustum_culled = false;
  const f32 L = g_thema.route_leuchten;
  r.material.color = {L, L, L, 1};
  r.pick_bvh = false;
  g_route = g_r.allocate_id();
  return g_r.upsert(g_route, r);
}

void kamera_setzen(const Camera& c, double budget_ms) {
  g_cam = c;
  g_r.set_camera(c);
  g_welt->tick(c.eye.x, c.eye.y, budget_ms);
  bool ok = false;
  const Mat4 view = Mat4::look_at(c.eye, c.target, c.up, ok);
  if (!ok || g_r.height() <= 0) return;
  const Mat4 projektion = projection_matrix(c, static_cast<f32>(g_r.width()) / g_r.height());
  g_astra.kamera(c.eye, projektion.m[14]);
  const Frustum f = Frustum::from_matrix(projektion * view);
  // Eigenes Verwerfen mit engen Kugeln (Kerns instanced_bounds verdreifacht den Radius, siehe P1) plus Nebelgrenze.
  Vec3 blick = c.target - c.eye;
  blick = blick * (1.f / std::max(length(blick), 1e-6f));
  g_welt->sicht(f, c.eye, blick, grenze(), 110 + 40);   // Schattenweite 110 m (wie SpawnCity) + Schattenlänge
}

Camera grundkamera() {
  Camera c;
  c.fov = 0.8145f;   // vertikal; 75° horizontal bei 16:9 (wie P1)
  c.near = g_thema.vektor ? 0.42f : 1.0f;     // P1: 0,4 m. Die Straße beginnt im Bild erst 3,3 m vor dem Auge: 1 m kostet nichts und
                     // verbessert die Tiefenauflösung um den Faktor 2,5
  c.far = grenze() * 1.04f + 10;   // knapp hinter der Sichtgrenze: dort ist alles schon im Nebel
  if (g_thema.vektor) c.far = 190.f;
  if (g_thema.astra && !g_thema.vektor) c.far = std::max(c.far, himmel_radius() + 10);   // Himmelszylinder
  if (g_thema.kam_brennweite > 0) {
    // Astras Kamera (P3.1 §5 / P3.2 Mesh.vert): u = cx + f x/y, v = cy + f (h - z)/y, f in Bildbreiten, auf das
    // Seitenverhältnis des Ziels bezogen. Als feste Projektion (Fluchtpunkt außerhalb der Bildmitte).
    const f32 w = static_cast<f32>(g_ziel_v[2] > 0 ? g_ziel_v[2] : g_r.width()), h = static_cast<f32>(g_ziel_v[2] > 0 ? g_ziel_v[3] : g_r.height());
    const f32 a = 2 * g_thema.kam_brennweite, nf = 1.0f / (c.near - c.far);
    Mat4 m;
    std::memset(m.m, 0, sizeof m.m);
    m.m[0] = a; m.m[5] = a * w / std::max(h, 1.f);
    m.m[8] = -(2 * g_thema.kam_cx - 1); m.m[9] = -(1 - 2 * g_thema.kam_cy);
    m.m[10] = (c.far + c.near) * nf; m.m[11] = -1; m.m[14] = 2 * c.far * c.near * nf;
    c.has_projection = true;
    c.projection = m;
    c.fov = 2 * std::atan(1.0f / m.m[5]);   // nur für Kern-Teile, die fov lesen
  }
  return c;
}

}  // namespace

bool g_astra_namen = false;
void profil_namen_astra(bool a) { g_astra_namen = a; }
// Bei Astra-Looks bedeuten die drei Profile Astras Leistungsstufen 3 / 1 / 0 (SPEZ 5).
const char* profil_name(int p) {
  if (g_astra_namen) return p == kVoll ? "astra-stufe3" : p == kNurSchatten ? "astra-stufe1" : "astra-stufe0";
  return p == kVoll ? "voll" : p == kNurSchatten ? "nur-schatten" : "ohne-effekte";
}
bool laeuft() { return g_running; }
int astra_stufe() { return g_astra.stufe(); }
const Thema& thema() { return g_thema; }
double route_laenge() { return g_len; }
WeltStat welt_stat() { return g_welt->stat(); }
const Ort& ort() { return g_ort; }
void grenze_setzen(float m) { g_grenze = m; }

void route_punkt(f64 s, f64& x, f64& y) {
  if (g_rx.size() < 2) { x = y = 0; return; }
  s = std::fmod(s, g_len);
  if (s < 0) s += g_len;
  const size_t n = g_rs.size();
  size_t i = static_cast<size_t>(std::upper_bound(g_rs.begin(), g_rs.end(), static_cast<f32>(s)) - g_rs.begin());
  i = i == 0 ? 0 : i - 1;
  const size_t j = (i + 1) % n;
  const f64 seg = (j == 0 ? g_len : g_rs[j]) - g_rs[i];
  const f64 f = seg > 1e-6 ? (s - g_rs[i]) / seg : 0;
  x = g_rx[i] + (g_rx[j] - g_rx[i]) * f;
  y = g_ry[i] + (g_ry[j] - g_ry[i]) * f;
}

namespace {
struct Zustand {
  f32 cam[11];
  f32 tempo;
  i32 stufe, opt, w, h, ziel[5], wechsel;
  uint64_t rev;
  bool gueltig;
};
Zustand g_letzter{};
Zustand zustand() {
  Zustand z{};
  const Camera& c = g_cam;
  const f32 cam[11] = {c.eye.x, c.eye.y, c.eye.z, c.target.x, c.target.y, c.target.z, c.fov, c.near, c.far, g_grenze, 0};
  std::memcpy(z.cam, cam, sizeof cam);
  z.tempo = 0;   // Lauf 5: das Bild hängt nicht mehr am Tempo (feste Welt; P3.1 kennt keinen Tempo-Anteil der Welt)
  z.stufe = g_astra.stufe();
  z.opt = optimierung();
  z.w = g_r.width(); z.h = g_r.height();
  z.ziel[0] = static_cast<i32>(g_ziel_fb);
  for (int i = 0; i < 4; ++i) z.ziel[1 + i] = g_ziel_v[i];
  z.wechsel = static_cast<i32>(g_wechsel);
  z.rev = g_welt->stat().revision;
  z.gueltig = true;
  return z;
}
}  // namespace

bool start(int w, int h, int profil, const Thema& th, Kachelcache* cache, const Ort& ort) {
  stop();
  g_thema = th;
  g_ort = ort;
  g_rx.clear(); g_ry.clear(); g_rs.clear(); g_len = 0;
  for (size_t i = 0; i + 1 < ort.route.size(); i += 2) {
    if (!g_rx.empty() && std::hypot(ort.route[i] - g_rx.back(), ort.route[i + 1] - g_ry.back()) < 0.01f) continue;
    if (!g_rx.empty()) g_len += std::hypot(ort.route[i] - g_rx.back(), ort.route[i + 1] - g_ry.back());
    g_rs.push_back(static_cast<f32>(g_len));
    g_rx.push_back(ort.route[i]);
    g_ry.push_back(ort.route[i + 1]);
  }
  if (g_rx.size() >= 2) g_len += std::hypot(g_rx[0] - g_rx.back(), g_ry[0] - g_ry.back());
  RendererOptions o;
  o.width = w;
  o.height = h;
  o.shadows = profil != kOhneEffekte && th.schatten > 0;
  o.bloom.enabled = profil == kVoll;
  o.bloom.forced = profil == kVoll;
  o.ao.enabled = profil == kVoll;
  o.ao.adaptive = false;
  o.grade = th.farbkorrektur;
  if (th.astra) {
    // SPEZ 1: kein Kern-Schatten, kein Bloom, keine AO, keine Farbkorrektur. Profile -> Astras Stufen 3 / 1 / 0.
    o.shadows = false;
    o.bloom.enabled = o.bloom.forced = false;
    o.ao.enabled = false;
    o.grade = false;
  }
  g_astra.art(th.astra && th.vektor);   // Programmvariante steht vor dem Bau des Programms fest
  if (!(th.astra ? g_r.init(o, {g_ext, 1}) : g_r.init(o))) { log(LogLevel::error, "P2: renderer init: %s", last_error()); return false; }
  if (th.astra) {
    if (!g_astra.profil(th)) { log(LogLevel::error, "P2: Astra-Profil: %s", last_error()); return false; }
    g_astra.stufe(profil == kVoll ? th.welt_stufe : profil == kNurSchatten ? 1 : 0);
  }
  g_boden = g_route = g_himmel = 0;
  g_letzter = Zustand{};
  g_ziel_fb = 0; g_ziel_v[2] = 0;
  licht_setzen();
  g_r.set_shadow_distance(110);
  if (!boden_und_route()) { log(LogLevel::error, "P2: Boden/Route: %s", last_error()); return false; }
  if (!g_welt) g_welt = std::make_unique<Welt>();
  if (!paket_setzen(*g_welt, ort.strassen_paket, 0)) { g_astra.freigeben(); g_r.shutdown(); return false; }
  if (!g_welt->start(&g_r, cache, ort.lon, ort.lat, ort.amtlich)) return false;
  g_welt->thema(th);
  g_lon0 = ort.lon; g_lat0 = ort.lat;
  g_cache_zeiger = cache;
  g_fahrt = false;
  g_wechsel = 0;
  anker_setzen(ort.lon, ort.lat);
  g_running = true;
  return true;
}

bool resize(int w, int h) { return g_running && g_r.resize(w, h); }

void kamera(f64 s, f64 kmh, double budget_ms) {
  f64 ex, ey;
  route_punkt(s, ex, ey);
  const f64 la = std::clamp(12.0 + kmh * 0.18, 12.0, 35.0);   // Blick voraus wie P1
  f64 tx = 0, ty = 0;
  for (f64 k : {0.6, 0.8, 1.0, 1.2, 1.4}) {
    f64 x, y;
    route_punkt(s + la * k, x, y);
    tx += x / 5;
    ty += y / 5;
  }
  Camera c = grundkamera();
  g_astra.tempo(static_cast<float>(kmh));
  c.eye = {static_cast<f32>(ex), static_cast<f32>(ey), 1.45f};
  c.target = {static_cast<f32>(tx), static_cast<f32>(ty), 1.15f};
  if (g_thema.kam_brennweite > 0) c.eye.z = c.target.z = g_thema.kam_hoehe;   // Astra: waagerechte Kamera
  kamera_setzen(c, budget_ms);
}

void kamera_fahrer(double ex, double ey, double tx, double ty, double budget_ms) {
  Camera c = grundkamera();
  const f32 h = g_thema.kam_brennweite > 0 ? g_thema.kam_hoehe : 1.45f;
  c.eye = {static_cast<f32>(ex), static_cast<f32>(ey), h};
  c.target = {static_cast<f32>(tx), static_cast<f32>(ty), g_thema.kam_brennweite > 0 ? h : 1.15f};
  kamera_setzen(c, budget_ms);
}

void tempo_setzen(double kmh) { g_astra.tempo(static_cast<float>(kmh)); }

void kamera_frei(double ex, double ey, double ez, double tx, double ty, double tz, double budget_ms) {
  Camera c = grundkamera();
  c.eye = {static_cast<f32>(ex), static_cast<f32>(ey), static_cast<f32>(ez)};
  c.target = {static_cast<f32>(tx), static_cast<f32>(ty), static_cast<f32>(tz)};
  if (ez > 50) { c.far = static_cast<f32>(ez) + grenze() * 2; }
  kamera_setzen(c, budget_ms);
}

bool warten_bereit(double max_ms) {
  const f64 t0 = now_ms();
  while (now_ms() - t0 < max_ms) {
    kamera_setzen(g_cam, 50);
    if (g_welt->bereit(g_cam.eye.x, g_cam.eye.y, grenze() + 100)) { kamera_setzen(g_cam, 50); return true; }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return false;
}


void ziel_setzen(uint32_t fb, int vx, int vy, int vw, int vh) { g_ziel_fb = fb; g_ziel_v[0] = vx; g_ziel_v[1] = vy; g_ziel_v[2] = vw; g_ziel_v[3] = vh; }
int breite() { return g_r.width(); }
int hoehe() { return g_r.height(); }
void bild_gemerkt() { if (g_running) g_letzter = zustand(); }
bool bild_noetig() {
  if (!g_running) return false;
  const Zustand z = zustand();
  return !g_letzter.gueltig || std::memcmp(&z, &g_letzter, sizeof z) != 0;
}

bool zeichnen(Bild& b) {
  if (!g_running) return false;
  g_letzter = zustand();
  RenderParams p;
  if (g_ziel_fb) p.framebuffer = g_ziel_fb;
  if (g_ziel_v[2] > 0) { p.has_viewport = true; p.viewport = {g_ziel_v[0], g_ziel_v[1], g_ziel_v[2], g_ziel_v[3]}; }
  p.sky = !g_thema.himmel_flach && !g_thema.astra;
  p.clear_color = {g_thema.hintergrund.r, g_thema.hintergrund.g, g_thema.hintergrund.b, 1};
  if (std::getenv("P2_ZAEHLEN")) p.clear_color = {0, 0, 0, 1};   // Prüfstand: Fragmentzählung
  if (g_ziel_v[2] > 0) g_astra.ziel(g_ziel_v[0], g_ziel_v[1], g_ziel_v[2], g_ziel_v[3]);
  else g_astra.ziel(0, 0, g_r.width(), g_r.height());
  RenderStats s;
  const f64 t0 = now_ms();
  const bool ok = g_r.render(p, s);
  b.kern_cpu_ms = now_ms() - t0;
  b.kern_cpu_stat = s.cpu_ms;
  b.gpu_ms = s.gpu_ms;
  b.draws = s.draw_calls;
  b.shadow_draws = s.shadow_draw_calls;
  b.shadow_res = s.shadow_resolution;
  b.shadow_reused = s.shadow_reused;
  b.visible = s.visible_meshes;
  b.culled = s.culled_meshes;
  b.triangles = s.triangles;
  b.ao = s.ao;
  b.bloom = static_cast<int>(s.bloom);
  return ok;
}

void stop() {
  if (g_neben) { g_neben->stop(); g_neben.reset(); }
  if (g_running) {
    g_welt->stop();
    g_astra.freigeben();
    g_r.shutdown();
  }
  g_running = false;
}

// Ohne Warten auf den Lade-Thread (der in einem HTTP-Abruf hängen kann): die Welt gibt den Renderer los, der
// Renderer gibt alle GL-Objekte sofort frei; ein Hilfs-Thread wartet das Ende des Laders ab und räumt die Welt weg.
// `halter` hält am Leben, was der Lader noch benutzt (Kachelcache, Netz-Weiche).
namespace {
// Welt ohne Warten abgeben: der Lader endet nach dem laufenden Auftrag, ein Hilfs-Thread räumt auf.
void welt_abgeben(std::unique_ptr<Welt>& w, std::shared_ptr<void> halter, bool netze) {
  if (!w) return;
  if (netze) w->netze_freigeben();   // einzelne Welt aus dem weiterlaufenden Renderer nehmen
  w->loslassen();
  std::shared_ptr<Welt> alt(std::move(w));
  ++g_alte_lader;
  std::thread([alt, halter]() mutable { alt->stop(); alt.reset(); halter.reset(); --g_alte_lader; }).detach();
}

// ---- Fester Ursprung (feste Welt) ----
// Der Ursprung der lokalen Meter ist eine REINE FUNKTION der Position: die Mitte der Rasterzelle (Zeile über die
// Breite, Spalte im Maßstab der Zeilenmitte), in der die Kamera steht. Kein Bezug auf den Startpunkt, keine Hysterese:
// dieselbe Lage ergibt immer denselben Ursprung und damit dieselben float-Koordinaten (vorwärts, rückwärts, nach
// Neustart). Nahe einer Rastergrenze wird die Welt des Nachbar-Ursprungs unsichtbar bereitgestellt und beim
// Überfahren der Grenze in EINEM Bild getauscht (Pose, Geometrie, Muster-Anker gemeinsam); beide Welten bleiben, bis
// die Grenze wieder fern ist (Pendeln an der Grenze kostet keinen Neuaufbau). Ist die Welt der neuen Zelle beim
// Überfahren noch nicht fertig (Diagonalsprung, kalter Zwischenspeicher), läuft die alte weiter, bis sie es ist.
constexpr f64 kRm = GeoProjector::kRad * GeoProjector::kEarthRadius;
f64 raster_m() {
  static const f64 r = [] { const char* e = std::getenv("P2_RASTER_M"); const f64 v = e ? std::atof(e) : 0; return v >= 500 ? v : 8000.0; }();
  return r;
}
f64 rand_m() { return std::min(400.0, raster_m() * 0.2); }
void raster_ursprung(f64 lon, f64 lat, f64& lon0, f64& lat0) {
  const f64 R = raster_m();
  lat0 = std::clamp((std::floor(lat * kRm / R) + 0.5) * R / kRm, -84.9, 84.9);
  const f64 c = std::max(0.01, std::cos(lat0 * GeoProjector::kRad));
  lon0 = (std::floor(lon * kRm * c / R) + 0.5) * R / (kRm * c);
}
// Abstand [m] zur nächsten Rastergrenze und der Ursprung der Zelle dahinter.
f64 nachbar(f64 lon, f64 lat, f64& nlon, f64& nlat) {
  const f64 R = raster_m();
  f64 lon0, lat0;
  raster_ursprung(lon, lat, lon0, lat0);
  const f64 c = std::max(0.01, std::cos(lat0 * GeoProjector::kRad));
  const f64 v = lat * kRm / R - std::floor(lat * kRm / R), u = lon * kRm * c / R - std::floor(lon * kRm * c / R);
  const f64 d[4] = {(1 - v) * R, v * R, (1 - u) * R, u * R};   // Nord, Süd, Ost, West
  int k = 0;
  for (int i = 1; i < 4; ++i) if (d[i] < d[k]) k = i;
  const f64 s = d[k] + 1.0;
  const f64 plat = lat + (k == 0 ? s : k == 1 ? -s : 0) / kRm, plon = lon + (k == 2 ? s : k == 3 ? -s : 0) / (kRm * c);
  raster_ursprung(plon, plat, nlon, nlat);
  return d[k];
}
void neben_abgeben() { welt_abgeben(g_neben, g_halter, true); }
bool neben_sichern(f64 lon0, f64 lat0) {
  if (g_neben && g_neben_lon == lon0 && g_neben_lat == lat0) return true;
  neben_abgeben();
  g_neben = std::make_unique<Welt>();
  if (!paket_setzen(*g_neben, g_ort.strassen_paket, 0)) { g_neben.reset(); return false; }
  if (!g_neben->start(&g_r, g_cache_zeiger, lon0, lat0, nullptr)) { g_neben.reset(); return false; }
  g_neben->thema(g_thema);
  g_neben_lon = lon0; g_neben_lat = lat0;
  return true;
}
}  // namespace

void stop_sofort(std::shared_ptr<void> halter) {
  if (g_neben) welt_abgeben(g_neben, halter, true);
  if (g_running) {
    std::unique_ptr<Welt> alt = std::move(g_welt);
    g_welt = std::make_unique<Welt>();
    g_astra.freigeben();
    // Netze und Schattenfeld-Texturen der Welt jetzt freigeben (GL-Thread), dann loslassen: danach fasst die Welt
    // den Renderer nicht mehr an, auch wenn ihr Lader erst später endet.
    welt_abgeben(alt, halter, true);
    g_r.shutdown();
  }
  g_running = false;
  g_fahrt = false;
  g_halter.reset();
}

bool fahrt_welt_start(int w, int h, const Thema& thema, Kachelcache* cache, const Ort& ort, std::shared_ptr<void> halter) {
  Ort o = ort;
  raster_ursprung(ort.lon, ort.lat, o.lon, o.lat);
  o.amtlich = nullptr;
  if (!start(w, h, kVoll, thema, cache, o)) return false;
  g_fahrt = true;
  g_halter = std::move(halter);
  return true;
}

void fahrt_kamera(double lon, double lat, double kurs_grad, double budget_ms) {
  if (!g_running) return;
  if (g_fahrt) {
    f64 slon, slat;
    raster_ursprung(lon, lat, slon, slat);
    g_ursprung_offen = slon != g_lon0 || slat != g_lat0;
    if (g_ursprung_offen) {
      // Die Kamera steht in einer anderen Rasterzelle: deren Welt bereitstellen und tauschen, sobald sie steht.
      if (neben_sichern(slon, slat)) {
        f64 x, y;
        g_neben->proj().project(lon, lat, x, y);
        g_neben->tick(x, y, budget_ms);
        if (g_neben->bereit(x, y, grenze() + 100)) {
          // Atomarer Tausch in diesem Bild: alte Welt unsichtbar, neue aktiv, Muster-Anker und Pose im neuen Ursprung.
          Frustum leer{};
          g_welt->sicht(leer, {0, 0, 0}, {0, 1, 0}, -1e30f, 0);
          std::swap(g_welt, g_neben);
          std::swap(g_lon0, g_neben_lon);
          std::swap(g_lat0, g_neben_lat);
          anker_setzen(g_lon0, g_lat0);
          ++g_wechsel;
          g_ursprung_offen = false;
        }
      }
    } else {
      f64 nlon, nlat;
      const f64 d = nachbar(lon, lat, nlon, nlat);
      if (d < rand_m()) {
        if (neben_sichern(nlon, nlat)) {
          f64 x, y;
          g_neben->proj().project(lon, lat, x, y);
          g_neben->tick(x, y, budget_ms);
        }
      } else if (g_neben && d > rand_m() * 1.5) {
        neben_abgeben();
      }
    }
  }
  f64 x, y;
  g_welt->proj().project(lon, lat, x, y);
  const f64 k = kurs_grad * GeoProjector::kRad;
  kamera_fahrer(x, y, x + std::sin(k) * 10.0, y + std::cos(k) * 10.0, budget_ms);
}
u32 ursprung_wechsel() { return g_wechsel; }
u32 welt_offen() {
  if (!g_running) return 0;
  const WeltStat a = g_welt->stat();
  u32 n = a.zellen_wartend + a.kacheln_wartend + (g_ursprung_offen ? 1u : 0u);
  if (g_neben) { const WeltStat b = g_neben->stat(); n += b.zellen_wartend + b.kacheln_wartend; }
  return n;
}
int alte_lader() { return g_alte_lader.load(); }
void lader_anhalten(bool an) { if (g_welt) g_welt->anhalten(an); if (g_neben) g_neben->anhalten(an); }

bool ort_lesen(const std::string& text, Ort& o, std::string& route, std::string& amtlich) {
  size_t a = 0;
  while (a < text.size()) {
    size_t b = text.find('\n', a);
    if (b == std::string::npos) b = text.size();
    const std::string z = text.substr(a, b - a);
    a = b + 1;
    const size_t eq = z.find('=');
    if (z.empty() || z[0] == '#' || eq == std::string::npos) continue;
    auto trim = [](std::string v) { while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
                                    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.front()))) v.erase(v.begin()); return v; };
    const std::string k = trim(z.substr(0, eq)), w = trim(z.substr(eq + 1));
    if (k == "kurz") o.kurz = w; else if (k == "name") o.name = w; else if (k == "land") o.land = w;
    else if (k == "gebaeude") o.gebaeude_quelle = w; else if (k == "lon") o.lon = std::atof(w.c_str());
    else if (k == "lat") o.lat = std::atof(w.c_str()); else if (k == "route") route = w; else if (k == "amtlich") amtlich = w;
  }
  return o.lon != 0 || o.lat != 0;
}

}  // namespace p2
