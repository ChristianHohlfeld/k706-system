// Schnittstelle p2_fahrt.h (Besitzer: Strang c). Die Kamera folgt exakt der übergebenen Lage (keine eigene
// Bewegungsquelle, keine Uhr), der Ursprung der lokalen Meter liegt auf einem festen Raster und wechselt ohne
// leere Welt (p2_szene), Stop/Freigabe/Abbruch blockieren nie auf den Lader.
#include "p2_fahrt.h"

#include <GLES3/gl3.h>

#include <atomic>
#include <cmath>
#include <ctime>
#include <memory>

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

// Was der Lade-Thread benutzt, lebt bis zu seinem Ende (auch nach fahrt_stop): Kachelcache und die Netz-Weiche.
struct Sitzung {
  struct Weiche : Netz {
    Netz* echt = nullptr;
    std::atomic<bool> zu{false};
    std::atomic<uint64_t> folge{0};
    void unterbrechen() { zu = true; ++folge; }
    int get(const std::string& url, std::vector<uint8_t>& body, uint64_t& n) override {
      const uint64_t f = folge.load();
      if (zu.load() || !echt) return -1;
      const int st = echt->get(url, body, n);
      return zu.load() || folge.load() != f ? -1 : st;   // nach einem Abbruch wird ein noch gelieferter Abruf nicht mehr ausgewertet
    }
  } weiche;
  Kachelcache cache;
};

FahrtStart g_s;
std::shared_ptr<Sitzung> g_sitz;
Thema g_thema;
bool g_thema_da = false, g_an = false, g_welt = false, g_look_neu = false, g_haelt = false, g_ungueltig = true, g_pause = false;
int g_w = 0, g_h = 0;
FahrtLage g_lage;
GLuint g_fbo = 0, g_tex = 0, g_tiefe = 0;
int g_fw = 0, g_fh = 0;
bool g_kopie = false;
FahrtFenster g_fenster;

void speicher_weg() {
  if (g_fbo) { glDeleteFramebuffers(1, &g_fbo); glDeleteTextures(1, &g_tex); glDeleteRenderbuffers(1, &g_tiefe); }
  g_fbo = g_tex = g_tiefe = 0;
  g_fw = g_fh = 0;
  g_kopie = false;
}

bool speicher(int w, int h) {
  if (g_fbo && g_fw == w && g_fh == h) return true;
  speicher_weg();
  g_fw = w; g_fh = h;
  glGenTextures(1, &g_tex);
  glBindTexture(GL_TEXTURE_2D, g_tex);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glBindTexture(GL_TEXTURE_2D, 0);
  glGenRenderbuffers(1, &g_tiefe);
  glBindRenderbuffer(GL_RENDERBUFFER, g_tiefe);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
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

// GL-Zustand des Aufrufers sichern und nach dem Zeichnen wiederherstellen (nur wenn wirklich gezeichnet wird).
struct GlZustand {
  GLint fb_draw, fb_read, vp[4], sc[4], prog, vao, abuf, akt, tex[12], rbo, blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a,
      beq_rgb, beq_a, tiefe_fn, cull_mode, front, unpack, unpack_row, unpack_rows, unpack_pixels;
  GLboolean cap[7], tiefe_maske, farb_maske[4];
  GLfloat clear[4], clear_tiefe, poff[2];
  static constexpr GLenum kCap[7] = {GL_BLEND, GL_DEPTH_TEST, GL_CULL_FACE, GL_SCISSOR_TEST, GL_POLYGON_OFFSET_FILL, GL_DITHER, GL_STENCIL_TEST};
  void sichern() {
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb_draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &fb_read);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_SCISSOR_BOX, sc);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &abuf);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &rbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &akt);
    for (int i = 0; i < 12; ++i) { glActiveTexture(GL_TEXTURE0 + i); glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex[i]); }
    glActiveTexture(static_cast<GLenum>(akt));
    for (int i = 0; i < 7; ++i) cap[i] = glIsEnabled(kCap[i]);
    glGetIntegerv(GL_BLEND_SRC_RGB, &blend_src_rgb); glGetIntegerv(GL_BLEND_DST_RGB, &blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blend_src_a); glGetIntegerv(GL_BLEND_DST_ALPHA, &blend_dst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &beq_rgb); glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &beq_a);
    glGetIntegerv(GL_DEPTH_FUNC, &tiefe_fn);
    glGetIntegerv(GL_CULL_FACE_MODE, &cull_mode);
    glGetIntegerv(GL_FRONT_FACE, &front);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &unpack_row);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS, &unpack_rows);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &unpack_pixels);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &tiefe_maske);
    glGetBooleanv(GL_COLOR_WRITEMASK, farb_maske);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE, &clear_tiefe);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &poff[0]);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS, &poff[1]);
  }
  void herstellen() const {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(fb_draw));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(fb_read));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glScissor(sc[0], sc[1], sc[2], sc[3]);
    glUseProgram(static_cast<GLuint>(prog));
    glBindVertexArray(static_cast<GLuint>(vao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(abuf));
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(rbo));
    for (int i = 0; i < 12; ++i) { glActiveTexture(GL_TEXTURE0 + i); glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex[i])); }
    glActiveTexture(static_cast<GLenum>(akt));
    for (int i = 0; i < 7; ++i) { if (cap[i]) glEnable(kCap[i]); else glDisable(kCap[i]); }
    glBlendFuncSeparate(blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a);
    glBlendEquationSeparate(beq_rgb, beq_a);
    glDepthFunc(tiefe_fn);
    glCullFace(cull_mode);
    glFrontFace(front);
    glPixelStorei(GL_UNPACK_ALIGNMENT, unpack);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, unpack_row);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, unpack_rows);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, unpack_pixels);
    glDepthMask(tiefe_maske);
    glColorMask(farb_maske[0], farb_maske[1], farb_maske[2], farb_maske[3]);
    glClearColor(clear[0], clear[1], clear[2], clear[3]);
    glClearDepthf(clear_tiefe);
    glPolygonOffset(poff[0], poff[1]);
  }
};

bool welt_starten(const FahrtLage& l) {
  Ort o;
  o.kurz = "fahrt"; o.name = "";
  o.lon = l.lon; o.lat = l.lat;
  o.strassen_paket = g_s.strassen_paket;
  if (!fahrt_welt_start(g_w, g_h, g_thema, &g_sitz->cache, o, g_sitz)) return false;
  g_welt = true; g_kopie = false; g_look_neu = false; g_ungueltig = true;
  return true;
}

void welt_weg() {
  if (g_welt) stop_sofort(g_sitz);
  g_welt = false;
  g_kopie = false;
  g_ungueltig = true;
}

}  // namespace

bool fahrt_start(const FahrtStart& s, int w, int h) {
  fahrt_stop();
  if (w < 1 || h < 1) return false;
  g_s = s; g_w = w; g_h = h;
  g_sitz = std::make_shared<Sitzung>();
  g_sitz->weiche.echt = s.netz;
  g_sitz->cache.init(s.cache_ordner, s.netz ? &g_sitz->weiche : nullptr);
  g_an = true;
  g_pause = false;
  g_ungueltig = true;
  return true;
}

void fahrt_stop() {
  if (g_sitz) g_sitz->weiche.unterbrechen();   // der alte Lader endet nach dem laufenden Auftrag, ohne weiteren Abruf
  welt_weg();
  speicher_weg();
  g_sitz.reset();   // lebt weiter, solange der alte Lader läuft (stop_sofort hält eine Referenz)
  g_an = g_thema_da = g_look_neu = false;
  g_lage = FahrtLage{};
  g_fenster = FahrtFenster{};
}

bool fahrt_laeuft() { return g_an; }

bool fahrt_look(const char* look, bool dunkel) {
  if (!g_an || !g_s.asset || !look) return false;
  std::string l = look;
  if (l == "peilstation") l = "vektor";   // P3.2: Vektor ersetzt Peilstation (Slot 1)
  if (l != "violett" && l != "vektor" && l != "flutlicht") return false;
  const std::string name = "themes/astra-" + l + (dunkel ? "-nacht" : "-tag") + ".theme";
  std::vector<uint8_t> b;
  if (!g_s.asset(name, b)) return false;
  Thema t;
  if (!thema_lesen(std::string(b.begin(), b.end()), t) || !thema_daten_laden(t, g_s.asset)) return false;
  g_thema = t; g_thema_da = true; g_look_neu = true; g_kopie = false; g_ungueltig = true;
  return true;
}

void fahrt_groesse(int w, int h) {
  if (w < 1 || h < 1 || (w == g_w && h == g_h)) return;
  g_w = w; g_h = h; g_kopie = false; g_ungueltig = true;
  if (g_welt) resize(w, h);
}

void fahrt_ungueltig() { g_kopie = false; g_ungueltig = true; }
void fahrt_ziel_haelt(bool haelt) { if (haelt != g_haelt) { g_haelt = haelt; g_ungueltig = true; g_kopie = false; } }

void fahrt_abbrechen() {
  if (!g_an) return;
  g_pause = true;
  if (g_sitz) g_sitz->weiche.unterbrechen();
  if (g_welt) lader_anhalten(true);
}

void fahrt_freigeben() {
  if (!g_an) return;
  fahrt_abbrechen();
  welt_weg();
  speicher_weg();
}

int fahrt_lader_aktiv() { return alte_lader(); }

std::vector<std::string> fahrt_quellen() {
  std::vector<std::string> q{"Karte: © OpenStreetMap-Mitwirkende, ODbL · © OpenMapTiles · OpenFreeMap"};
  if (g_welt && welt_stat().amtlich_sichtbar) q.push_back("Gebäude: © LGL BW, www.lgl-bw.de, dl-de/by-2-0, verändert (vereinfacht)");
  return q;
}

FahrtBild fahrt_bild(uint32_t fb, const FahrtFenster& f, const FahrtLage& lage, bool cockpit_geaendert, FahrtStat& out) {
  out = FahrtStat{};
  if (!g_an || !g_thema_da || !g_sitz) return FahrtBild::nichts;
  const double t0 = jetzt_ms();
  if (lage.gueltig && std::isfinite(lage.lon) && std::isfinite(lage.lat) && std::fabs(lage.lat) <= 85 && std::fabs(lage.lon) <= 180) {
    g_lage = lage;
    if (!std::isfinite(g_lage.kurs_grad)) g_lage.kurs_grad = 0;
  }
  if (!g_lage.gueltig) return FahrtBild::nichts;
  // Auch Initialisierung, Zell-Uploads und Ursprungswechsel verändern GL-Zustand.
  // Der Wächter umfasst deshalb den gesamten Aufruf, nicht nur den Draw.
  struct AufrufZustand : GlZustand {
    AufrufZustand() {
      sichern();
      glDisable(GL_DITHER); glDisable(GL_STENCIL_TEST);
      glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
      glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
      glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    }
    ~AufrufZustand() { herstellen(); }
  } aufruf_zustand;
  if (g_pause) {   // nach fahrt_abbrechen: der erste Bildwunsch setzt fort
    g_pause = false;
    g_sitz->weiche.zu = false;
    if (g_welt) lader_anhalten(false);
  }
  if (g_welt && g_look_neu) welt_weg();
  if (!g_welt && !welt_starten(g_lage)) return FahrtBild::nichts;
  int v[4];
  rechteck(f, v);
  if (f.form != g_fenster.form || f.x != g_fenster.x || f.y != g_fenster.y || f.w != g_fenster.w || f.h != g_fenster.h) { g_kopie = false; g_ungueltig = true; }
  g_fenster = f;
  ziel_setzen(fb, v[0], v[1], v[2], v[3]);
  // Einzige Bewegungsquelle: die Lage. Auge exakt auf (lon, lat), Blick waagerecht in Kursrichtung.
  fahrt_kamera(g_lage.lon, g_lage.lat, g_lage.kurs_grad, 2);
  const bool welt_neu = bild_noetig() || g_ungueltig;
  if (welt_neu) g_kopie = false;
  Bild b;
  if (g_haelt) {
    // Das Ziel gehört der App und hält seinen Inhalt: unverändert -> nichts anfassen.
    if (!welt_neu) {
      out.art = FahrtBild::nichts;
    } else {
      GlZustand gz;
      gz.sichern();
      glBindFramebuffer(GL_FRAMEBUFFER, fb);
      const bool ok = zeichnen(b);
      gz.herstellen();
      if (!ok) return FahrtBild::nichts;
      g_ungueltig = false;
      out.art = FahrtBild::neu;
      out.draws = b.draws + b.shadow_draws;
    }
  } else if (!welt_neu && !cockpit_geaendert) {
    out.art = FahrtBild::nichts;
  } else if (welt_neu) {
    GlZustand gz;
    gz.sichern();
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    const bool ok = zeichnen(b);
    gz.herstellen();
    if (!ok) return FahrtBild::nichts;
    g_ungueltig = false;
    out.art = FahrtBild::neu;
    out.draws = b.draws + b.shadow_draws;
  } else {
    GlZustand gz;
    gz.sichern();
    if (!speicher(g_w, g_h)) { gz.herstellen(); return FahrtBild::nichts; }
    if (!g_kopie) {
      ziel_setzen(g_fbo, v[0], v[1], v[2], v[3]);
      glBindFramebuffer(GL_FRAMEBUFFER, g_fbo);
      if (!zeichnen(b)) { gz.herstellen(); return FahrtBild::nichts; }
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
    gz.herstellen();
    out.art = FahrtBild::kopie;
    out.draws += 1;
  }
  out.dreiecke = b.triangles;
  out.gpu_ms = b.gpu_ms;
  const WeltStat ws = welt_stat();
  const KachelStat ks = g_sitz->cache.stat();
  out.zellen_wartend = ws.zellen_fehlend_sicht;
  out.kacheln_fehlend = ws.kacheln_fehlend;
  out.netz_bytes = ks.bytes_netz;
  out.kacheln_netz = ks.aus_netz;
  out.kacheln_cache = ks.aus_cache;
  out.amtliche_gebaeude = ws.amtlich_sichtbar;
  out.zellen_offen = welt_offen();
  out.ursprung_wechsel = ursprung_wechsel();
  out.cpu_ms = jetzt_ms() - t0;
  return out.art;
}

}  // namespace p2
