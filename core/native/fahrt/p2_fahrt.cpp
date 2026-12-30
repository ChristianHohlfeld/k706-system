// Grundfassung der Schnittstelle p2_fahrt.h (Besitzer: Strang c). Kamera folgt der Lage (kein Routen-Rundkurs),
// Neuaufbau der Welt bei > 8 km Abstand vom Ursprung (float32-Genauigkeit), Zwischenspeicher wie p2_cockpit.
#include "p2_fahrt.h"

#include <GLES3/gl3.h>

#include <cmath>
#include <ctime>

#include "kern/geo/roads.h"
#include "p2_cockpit.h"
#include "p2_daten.h"
#include "p2_szene.h"
#include "p2_thema.h"

namespace p2 {
namespace {

double jetzt_ms() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

FahrtStart g_s;
Kachelcache g_cache;
Thema g_thema;
bool g_thema_da = false, g_an = false, g_welt = false, g_look_neu = false;
int g_w = 0, g_h = 0;
kern::GeoProjector g_proj;
double g_lon0 = 0, g_lat0 = 0;
FahrtLage g_lage;
GLuint g_fbo = 0, g_tex = 0, g_tiefe = 0;
int g_fw = 0, g_fh = 0;
bool g_kopie = false;
FahrtFenster g_fenster;

bool speicher(int w, int h) {
  if (g_fbo && g_fw == w && g_fh == h) return true;
  if (g_fbo) { glDeleteFramebuffers(1, &g_fbo); glDeleteTextures(1, &g_tex); glDeleteRenderbuffers(1, &g_tiefe); }
  g_fw = w; g_fh = h; g_kopie = false;
  glGenTextures(1, &g_tex);
  glBindTexture(GL_TEXTURE_2D, g_tex);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glBindTexture(GL_TEXTURE_2D, 0);
  glGenRenderbuffers(1, &g_tiefe);
  glBindRenderbuffer(GL_RENDERBUFFER, g_tiefe);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
  glGenFramebuffers(1, &g_fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_tex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, g_tiefe);
  const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return ok;
}

void rechteck(const FahrtFenster& f, int v[4]) {
  if (f.form == FahrtForm::voll || f.w <= 0 || f.h <= 0) { v[0] = v[1] = v[2] = v[3] = 0; return; }
  v[0] = f.x; v[1] = f.y; v[2] = f.w; v[3] = f.h;
}

bool welt_starten(const FahrtLage& l) {
  Ort o;
  o.kurz = "fahrt"; o.name = ""; o.lon = l.lon; o.lat = l.lat;
  if (!start(g_w, g_h, kVoll, g_thema, &g_cache, o)) return false;
  g_lon0 = l.lon; g_lat0 = l.lat;
  g_proj.init(l.lon, l.lat);
  g_welt = true; g_kopie = false; g_look_neu = false;
  return true;
}

}  // namespace

bool fahrt_start(const FahrtStart& s, int w, int h) {
  fahrt_stop();
  g_s = s; g_w = w; g_h = h;
  g_cache.init(s.cache_ordner, s.netz);
  g_an = true;
  return true;
}

void fahrt_stop() {
  if (g_welt) stop();
  if (g_fbo) { glDeleteFramebuffers(1, &g_fbo); glDeleteTextures(1, &g_tex); glDeleteRenderbuffers(1, &g_tiefe); g_fbo = g_tex = g_tiefe = 0; }
  g_welt = g_an = g_kopie = false;
  g_lage = FahrtLage{};
}

bool fahrt_laeuft() { return g_an; }

bool fahrt_look(const char* look, bool dunkel) {
  if (!g_an || !g_s.asset) return false;
  const std::string name = std::string("themes/astra-") + look + (dunkel ? "-nacht" : "-tag") + ".theme";
  std::vector<uint8_t> b;
  if (!g_s.asset(name, b)) return false;
  Thema t;
  if (!thema_lesen(std::string(b.begin(), b.end()), t) || !thema_daten_laden(t, g_s.asset)) return false;
  g_thema = t; g_thema_da = true; g_look_neu = true; g_kopie = false;
  return true;
}

void fahrt_groesse(int w, int h) {
  if (w == g_w && h == g_h) return;
  g_w = w; g_h = h; g_kopie = false;
  if (g_welt) resize(w, h);
}

void fahrt_ungueltig() { g_kopie = false; }

std::vector<std::string> fahrt_quellen() {
  std::vector<std::string> q{"Karte: © OpenStreetMap-Mitwirkende, ODbL · © OpenMapTiles · OpenFreeMap"};
  if (g_welt && welt_stat().amtlich_sichtbar) q.push_back("Gebäude: © LGL BW, www.lgl-bw.de, dl-de/by-2-0, verändert (vereinfacht)");
  return q;
}

FahrtBild fahrt_bild(uint32_t fb, const FahrtFenster& f, const FahrtLage& lage, bool cockpit_geaendert, FahrtStat& out) {
  out = FahrtStat{};
  if (!g_an || !g_thema_da) return FahrtBild::nichts;
  const double t0 = jetzt_ms();
  if (lage.gueltig) g_lage = lage;
  if (!g_lage.gueltig) return FahrtBild::nichts;
  if (g_welt) {
    double x, y;
    g_proj.project(g_lage.lon, g_lage.lat, x, y);
    if (std::hypot(x, y) > 8000 || g_look_neu) { stop(); g_welt = false; }
  }
  if (!g_welt && !welt_starten(g_lage)) return FahrtBild::nichts;
  double x, y;
  g_proj.project(g_lage.lon, g_lage.lat, x, y);
  const double k = g_lage.kurs_grad * 0.017453292519943295, la = std::fmin(std::fmax(12.0 + g_lage.kmh * 0.18, 12.0), 35.0);
  tempo_setzen(g_lage.kmh);
  kamera_frei(x, y, 1.45, x + std::sin(k) * la, y + std::cos(k) * la, 1.15, 2);
  int v[4];
  rechteck(f, v);
  if (f.form != g_fenster.form || f.x != g_fenster.x || f.y != g_fenster.y || f.w != g_fenster.w || f.h != g_fenster.h) g_kopie = false;
  g_fenster = f;
  ziel_setzen(fb, v[0], v[1], v[2], v[3]);
  const bool welt_neu = bild_noetig();
  if (welt_neu) g_kopie = false;
  Bild b;
  if (!welt_neu && !cockpit_geaendert) {
    out.art = FahrtBild::nichts;
  } else if (welt_neu) {
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    if (!zeichnen(b)) return FahrtBild::nichts;
    out.art = FahrtBild::neu;
    out.draws = b.draws + b.shadow_draws;
  } else {
    if (!speicher(g_w, g_h)) return FahrtBild::nichts;
    if (!g_kopie) {
      glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
      glDisable(GL_SCISSOR_TEST);
      glClearColor(0, 0, 0, 1);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      ziel_setzen(g_fbo, v[0], v[1], v[2], v[3]);
      if (!zeichnen(b)) return FahrtBild::nichts;
      const GLenum weg[] = {GL_DEPTH_ATTACHMENT};
      glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
      glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, weg);
      ziel_setzen(fb, v[0], v[1], v[2], v[3]);
      bild_gemerkt();
      g_kopie = true;
      out.draws = b.draws + b.shadow_draws;
    }
    const int bx = v[2] > 0 ? v[0] : 0, by = v[2] > 0 ? v[1] : 0, bw = v[2] > 0 ? v[2] : g_w, bh = v[2] > 0 ? v[3] : g_h;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fb);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(bx, by, bx + bw, by + bh, bx, by, bx + bw, by + bh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    out.art = FahrtBild::kopie;
    out.draws += 1;
  }
  out.dreiecke = b.triangles;
  out.gpu_ms = b.gpu_ms;
  const WeltStat ws = welt_stat();
  const KachelStat ks = g_cache.stat();
  out.zellen_wartend = ws.zellen_fehlend_sicht;
  out.kacheln_fehlend = ws.kacheln_fehlend;
  out.netz_bytes = ks.bytes_netz;
  out.kacheln_netz = ks.aus_netz;
  out.kacheln_cache = ks.aus_cache;
  out.amtliche_gebaeude = ws.amtlich_sichtbar;
  out.cpu_ms = jetzt_ms() - t0;
  return out.art;
}

}  // namespace p2
