#include "p2_thema.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace p2 {

namespace {
std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

bool farbe(const std::string& w, Farbe& c) {
  if (w.size() == 7 && w[0] == '#') {
    char* e = nullptr;
    const long v = std::strtol(w.c_str() + 1, &e, 16);
    if (*e) return false;
    c = {((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f};
    return true;
  }
  return false;
}

bool zahl(const std::string& w, float& f) {
  char* e = nullptr;
  f = std::strtof(w.c_str(), &e);
  return e != w.c_str() && *e == 0 && std::isfinite(f);
}

bool farben(const std::string& w, std::vector<Farbe>& out) {
  std::istringstream is(w);
  std::string t;
  std::vector<Farbe> v;
  while (is >> t) { Farbe c; if (!farbe(t, c)) return false; v.push_back(c); }
  if (v.empty()) return false;
  out = v;
  return true;
}
}  // namespace

const float* Thema::w(const char* name, size_t n) const {
  auto it = welt.find(name);
  return it != welt.end() && it->second.size() >= n ? it->second.data() : nullptr;
}

bool thema_daten_laden(Thema& t, const std::function<bool(const std::string&, std::vector<uint8_t>&)>& lesen, std::string* fehler) {
  if (!t.astra) return true;
  if (t.vektor) {   // Vektor: nur Grund- und Linienfarbe, keine Tabellen
    for (const char* n : {"Base", "Ink"})
      if (!t.w(n, 3)) { if (fehler) *fehler = std::string("welt.") + n + " fehlt"; return false; }
    return true;
  }
  if (const float* m = t.w("FassadeMass", 2)) { t.fassade_mass[0] = static_cast<int>(m[0]); t.fassade_mass[1] = static_cast<int>(m[1]); }
  if (const float* m = t.w("HimmelMass", 2)) { t.himmel_mass[0] = static_cast<int>(m[0]); t.himmel_mass[1] = static_cast<int>(m[1]); }
  struct Tab { int platz; const char* datei; const int* mass; };
  const Tab tab[2] = {{0, "Fassade.rgba", t.fassade_mass}, {2, "Himmel.rgba", t.himmel_mass}};
  for (const Tab& q : tab) {
    if (q.mass[0] < 1 || q.mass[1] < 1 || q.mass[0] > 4096 || q.mass[1] > 4096) { if (fehler) *fehler = "Tabellenmaß ungültig"; return false; }
    auto v = std::make_shared<std::vector<uint8_t>>();
    const std::string p = t.welt_daten + "/" + q.datei;
    if (!lesen(p, *v) || v->size() != static_cast<size_t>(q.mass[0]) * q.mass[1] * 4) {
      if (fehler) *fehler = "Tabelle fehlt oder falsche Größe: " + p;
      return false;
    }
    t.tabelle[q.platz] = v;
  }
  static const char* kNoetig[] = {"Fog", "Road", "Front", "Walk", "Curb", "Rim", "Edge", "Lamp", "Paint", "Glass", "Wall", "Wall2",
                                  "Green", "Water", "Lit", "Nebel", "Modul", "Sun"};
  for (const char* n : kNoetig)
    if (!t.welt.count(n)) { if (fehler) *fehler = std::string("welt.") + n + " fehlt"; return false; }
  return true;
}

kern::Vec3 linear(const Farbe& c) {
  auto l = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
  return {l(c.r), l(c.g), l(c.b)};
}

bool thema_lesen(const std::string& text, Thema& t, std::string* fehler) {
  std::istringstream in(text);
  std::string zeile, fe;
  int nr = 0;
  static const char* kStr[] = {"weg", "fussgaenger", "zufahrt", "neben", "sammel", "haupt", "autobahn"};
  static const char* kFl[] = {"wasser", "park", "wald", "wiese", "sand", "sport"};
  while (std::getline(in, zeile)) {
    ++nr;
    const std::string z = zeile;
    if (trim(z).rfind("#", 0) == 0) continue;   // nur ganze Kommentarzeilen (Farben beginnen selbst mit #)
    const size_t eq = z.find('=');
    if (eq == std::string::npos) { if (!trim(z).empty()) fe += "Zeile " + std::to_string(nr) + ": kein '='\n"; continue; }
    const std::string k = trim(z.substr(0, eq));
    std::string w = trim(z.substr(eq + 1));
    float f = 0;
    bool ok = true;
    auto F = [&](Farbe& dst) { ok = farbe(w, dst); };
    auto N = [&](float& dst) { ok = zahl(w, dst); };
    auto B = [&](bool& dst) { ok = zahl(w, f); dst = f != 0; };
    if (k == "name") t.name = w;
    else if (k == "quelle") t.quelle = w;
    else if (k == "himmel") { ok = w == "flach" || w == "physikalisch"; t.himmel_flach = w == "flach"; }
    else if (k == "himmel.nacht") N(t.himmel_nacht);
    else if (k == "himmel.wolken") B(t.himmel_wolken);
    else if (k == "hintergrund") F(t.hintergrund);
    else if (k == "nebel.farbe") F(t.nebel);
    else if (k == "nebel.ende") { N(t.nebel_ende); ok = ok && t.nebel_ende >= 80 && t.nebel_ende <= 2000; }
    else if (k == "nebel.sonne") N(t.nebel_sonne);
    else if (k == "nebel.horizont") N(t.nebel_horizont);
    else if (k == "sonne.richtung") {
      std::istringstream is(w);
      kern::Vec3 v;
      ok = static_cast<bool>(is >> v.x >> v.y >> v.z);
      if (ok) t.sonne_richtung = v;
    }
    else if (k == "sonne.farbe") F(t.sonne);
    else if (k == "sonne.staerke") N(t.sonne_staerke);
    else if (k == "licht.himmel") F(t.licht_himmel);
    else if (k == "licht.boden") F(t.licht_boden);
    else if (k == "umgebung") N(t.umgebung);
    else if (k == "umgebung.zenit") F(t.umgebung_zenit);
    else if (k == "umgebung.horizont") F(t.umgebung_horizont);
    else if (k == "umgebung.boden") F(t.umgebung_boden);
    else if (k == "belichtung") N(t.belichtung);
    else if (k == "farbkorrektur") B(t.farbkorrektur);
    else if (k == "schatten") N(t.schatten);
    else if (k == "boden") F(t.boden);
    else if (k == "strasse.markierung") B(t.markierung);
    else if (k == "strasse.markierung.farbe") F(t.markierung_farbe);
    else if (k == "strasse.breite") N(t.strasse_breite);
    else if (k == "gebaeude.wand") ok = farben(w, t.wand);
    else if (k == "gebaeude.dach") ok = farben(w, t.dach);
    else if (k == "gebaeude.rauheit") N(t.rauheit);
    else if (k == "kanten") { ok = w == "aus" || w == "dach" || w == "dach+ecken"; t.kanten = w == "aus" ? 0 : w == "dach" ? 1 : 2; }
    else if (k == "kanten.farbe") F(t.kanten_farbe);
    else if (k == "kanten.leuchten") N(t.kanten_leuchten);
    else if (k == "kanten.weite") N(t.kanten_weite);
    else if (k == "route") B(t.route);
    else if (k == "route.farbe") F(t.route_farbe);
    else if (k == "route.leuchten") N(t.route_leuchten);
    else if (k == "route.breite") N(t.route_breite);
    else if (k == "welt") { ok = w == "standard" || w == "astra"; t.astra = w == "astra"; }
    else if (k == "welt.daten") t.welt_daten = w;
    else if (k == "welt.art") { ok = w == "flaeche" || w == "vektor"; t.vektor = w == "vektor"; }
    else if (k == "kamera.hoehe") { N(t.kam_hoehe); ok = ok && t.kam_hoehe > 0.3f && t.kam_hoehe < 20; }
    else if (k == "kamera.brennweite") { N(t.kam_brennweite); ok = ok && t.kam_brennweite >= 0 && t.kam_brennweite < 10; }
    else if (k == "kamera.fluchtpunkt") { std::istringstream is(w); ok = static_cast<bool>(is >> t.kam_cx >> t.kam_cy); }
    else if (k.rfind("p3_", 0) == 0) {
      // Übergangsschlüssel aus Lauf 4 (Strang b): geduldet, Werte stehen jetzt unter welt.*
    }
    else if (k == "welt.stufe") { N(f); t.welt_stufe = static_cast<int>(f); ok = ok && f >= 0 && f <= 3; }
    else if (k.rfind("welt.", 0) == 0) {
      // Farbe #RRGGBB (Displaycode / 255, keine Gammakurve, wie Astra vorgibt) oder Zahlenliste
      std::vector<float> v;
      std::istringstream is(w);
      std::string tok;
      while (ok && is >> tok) {
        Farbe c;
        if (tok[0] == '#') { ok = farbe(tok, c); v.insert(v.end(), {c.r, c.g, c.b}); }
        else if (tok != "/") { float x; ok = zahl(tok, x); v.push_back(x); }
      }
      ok = ok && !v.empty();
      if (ok) t.welt[k.substr(5)] = v;
    }
    else if (k == "hud.text") F(t.hud_text);
    else if (k == "hud.text2") F(t.hud_text2);
    else if (k == "hud.grund") F(t.hud_grund);
    else if (k == "hud.akzent") F(t.hud_akzent);
    else if (k.rfind("strasse.", 0) == 0 || k.rfind("flaeche.", 0) == 0) {
      bool gefunden = false;
      for (int i = 0; i < static_cast<int>(Strassenklasse::anzahl); ++i)
        if (k == std::string("strasse.") + kStr[i]) { F(t.strasse[i]); gefunden = true; }
      for (int i = 0; i < static_cast<int>(Flaeche::anzahl); ++i)
        if (k == std::string("flaeche.") + kFl[i]) { F(t.flaeche[i]); gefunden = true; }
      if (!gefunden) { fe += "Zeile " + std::to_string(nr) + ": unbekannter Schlüssel " + k + "\n"; continue; }
    } else { fe += "Zeile " + std::to_string(nr) + ": unbekannter Schlüssel " + k + "\n"; continue; }
    if (!ok) fe += "Zeile " + std::to_string(nr) + ": ungültiger Wert für " + k + ": " + w + "\n";
  }
  if (fehler) *fehler = fe;
  return fe.empty();
}

}  // namespace p2
