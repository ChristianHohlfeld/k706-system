// P2-Szene, siehe p2_szene.h.
#include "p2_szene.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <cctype>

#include "kern/core/base.h"
#include "kern/gfx/renderer.h"
#include "kern/scene/frustum.h"
#include "p2_astra.h"

using namespace kern;

namespace p2 {
namespace {

Renderer g_r;
AstraWelt g_astra;
ShaderExtension* g_ext[1] = {&g_astra};
Welt g_welt;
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
  g_astra.kamera(c.eye);
  g_welt.tick(c.eye.x, c.eye.y, budget_ms);
  bool ok = false;
  const Mat4 view = Mat4::look_at(c.eye, c.target, c.up, ok);
  if (!ok || g_r.height() <= 0) return;
  const Frustum f = Frustum::from_matrix(projection_matrix(c, static_cast<f32>(g_r.width()) / g_r.height()) * view);
  // Eigenes Verwerfen mit engen Kugeln (Kerns instanced_bounds verdreifacht den Radius, siehe P1) plus Nebelgrenze.
  Vec3 blick = c.target - c.eye;
  blick = blick * (1.f / std::max(length(blick), 1e-6f));
  g_welt.sicht(f, c.eye, blick, grenze(), 110 + 40);   // Schattenweite 110 m (wie SpawnCity) + Schattenlänge
}

Camera grundkamera() {
  Camera c;
  c.fov = 0.8145f;   // vertikal; 75° horizontal bei 16:9 (wie P1)
  c.near = 1.0f;     // P1: 0,4 m. Die Straße beginnt im Bild erst 3,3 m vor dem Auge: 1 m kostet nichts und
                     // verbessert die Tiefenauflösung um den Faktor 2,5
  c.far = grenze() * 1.04f + 10;   // knapp hinter der Sichtgrenze: dort ist alles schon im Nebel
  if (g_thema.astra) c.far = std::max(c.far, himmel_radius() + 10);   // Himmelszylinder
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
WeltStat welt_stat() { return g_welt.stat(); }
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
  i32 stufe, opt, w, h, ziel[5];
  uint64_t rev;
  bool gueltig;
};
Zustand g_letzter{};
u32 g_ziel_fb = 0;
int g_ziel_v[4] = {0, 0, 0, 0};
Zustand zustand() {
  Zustand z{};
  const Camera& c = g_cam;
  const f32 cam[11] = {c.eye.x, c.eye.y, c.eye.z, c.target.x, c.target.y, c.target.z, c.fov, c.near, c.far, g_grenze, 0};
  std::memcpy(z.cam, cam, sizeof cam);
  z.tempo = g_astra.tempo_wert();
  z.stufe = g_astra.stufe();
  z.opt = optimierung();
  z.w = g_r.width(); z.h = g_r.height();
  z.ziel[0] = static_cast<i32>(g_ziel_fb);
  for (int i = 0; i < 4; ++i) z.ziel[1 + i] = g_ziel_v[i];
  z.rev = g_welt.stat().revision;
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
  if (!g_welt.start(&g_r, cache, ort.lon, ort.lat, ort.amtlich)) return false;
  g_welt.thema(th);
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
    if (g_welt.bereit(g_cam.eye.x, g_cam.eye.y, grenze() + 100)) { kamera_setzen(g_cam, 50); return true; }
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
  if (g_running) {
    g_welt.stop();
    g_astra.freigeben();
    g_r.shutdown();
  }
  g_running = false;
}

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
