// P2-Welt: weltweites Nachladen der Umgebung wie in SpawnCity (OpenMapTiles-Vektorkacheln z14 über den Kachelcache,
// SpawnCitys extract unverändert), zerlegt in 200-m-Zellen um die Kamera. Ein Lade-Thread holt / dekodiert Kacheln
// und baut Zell-Meshes mit Kerns BuildingBuilder / RoadBuilder; der Render-Thread lädt fertige Zellen mit
// Zeitbudget hoch, entfernt ferne und schaltet die Sichtbarkeit (Sichtkegel + Nebelgrenze).
//
// Gegen Z-Fighting: jede Straßen-Farbklasse und jede Flächenart liegt auf einer eigenen Höhe (1,5-2 cm Abstand);
// innerhalb einer Ebene überlappt nur Gleichfarbiges. Straßen werden an Kachel- und Zellgrenzen geschnitten
// (keine doppelten Stücke aus dem Kachelpuffer). Gegen Aufpoppen: eine Zelle wird erst gezeichnet, wenn ihre
// Begrenzungskugel näher als die Nebelgrenze liegt (dort 99 % Nebel).
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "kern/gfx/renderer.h"
#include "kern/geo/mesh_data.h"
#include "kern/geo/roads.h"
#include "kern/scene/frustum.h"
#include "p2_daten.h"
#include "p2_thema.h"

namespace p2 {

// Leistungs-Optimierungen ohne Bildänderung (Nachtrag P2), je ein Bit. Standard: alle an. Auf dem Host setzt die
// Umgebungsvariable P2_OPT die Maske (0 = unoptimierte volle Optik als Referenz); die APK schaltet je Messabschnitt.
enum Optimierung : int {
  kOptFrueheTiefe = 1,    // Fragment: Kerns Alpha-discard (bei Astra nie wirksam) neutralisiert -> frühe Tiefe + FPK auf Mali
  kOptMediump = 2,        // Fragment: Astras Farbrechnung in mediump wie in Astras Referenzshader (Welt.frag)
  kOptVertexSchlank = 4,  // Vertex: Einheitsmodell, ohne Skinning-Zweig, ungenutzte Varyings (Normale, Farbe, Deckkraft) entfallen
  kOptReihenfolge = 8,    // Zellnetz von oben nach unten (Gebäude, Knoten, Straßen, Flächen, Boden) + Tiefentest LESS
  kOptVerdeckt = 16,      // verdeckte Wandteile (Brandwände zwischen anliegenden Gebäuden) werden nicht erzeugt
  kOptBodenHimmel = 32,   // ferner Boden im Himmels-Draw (gleiches 96-Eck wie der Zylinder, kamerafest in x/y): 1 Draw weniger
  kOptAlle = 0xFFFF,
};
int optimierung();
void optimierung_setzen(int bits);

// Amtliches Gebäudepaket (p2/bake/amtlich_paket.py): ersetzt innerhalb seiner Abdeckung die OSM-Gebäude.
struct Amtlich {
  std::vector<double> abdeckung;   // lon, lat (Polygon)
  struct G { uint32_t seed; float basis, hoehe; std::vector<std::vector<double>> ringe; };   // lon, lat
  std::vector<G> g;
  std::string name, lizenz;
  bool laden(const uint8_t* p, size_t n);
};

struct WeltStat {
  uint32_t kacheln = 0, kacheln_fehlend = 0, kacheln_wartend = 0;
  uint32_t zellen = 0, zellen_sichtbar = 0, kanten_sichtbar = 0, zellen_wartend = 0;
  uint32_t zellen_fehlend_sicht = 0;   // Zellen innerhalb der Sichtgrenze, die noch nie gebaut wurden (Aufpopp-Risiko)
  uint32_t gebaeude_osm = 0, gebaeude_osm_standardhoehe = 0, gebaeude_amtlich = 0;   // in gebauten Zellen
  uint32_t uploads = 0;
  double upload_ms_max = 0, upload_ms_summe = 0, bau_ms_summe = 0, bau_ms_max = 0;
  double dreiecke_sichtbar = 0;
  bool amtlich_sichtbar = false;
  uint64_t gpu_bytes = 0;
  uint64_t revision = 0;   // ändert sich, wenn sich das Gezeichnete ändern kann (Zelle hochgeladen, Sichtbarkeit anders)
};

class Welt {
 public:
  static constexpr double kZelle = 200;   // m
  Welt();
  ~Welt();
  bool start(kern::Renderer* r, Kachelcache* cache, double lon0, double lat0, const Amtlich* amtlich);
  void stop();
  // C: (Strang c, p2_fahrt) GL-Objekte gelten als freigegeben/verloren und der Lader soll enden: danach fasst stop()
  // den Renderer nicht mehr an (stop() darf dann in einem Hilfs-Thread auf den Lader warten). Nicht blockierend.
  void loslassen() { { std::lock_guard<std::mutex> l(mu_); r_ = nullptr; ende_ = true; } cv_.notify_all(); }
  // C: Netze dieser Welt sofort aus dem Renderer nehmen (GL-Thread), ohne auf den Lader zu warten. Danach
  // loslassen() und stop() im Hilfs-Thread. Für den Ursprungswechsel (p2_szene), nicht blockierend.
  void netze_freigeben();
  // C: Lader pausieren / fortsetzen (laufender Auftrag wird noch beendet). Nicht blockierend.
  void anhalten(bool an) { { std::lock_guard<std::mutex> l(mu_); pause_ = an; } cv_.notify_all(); }
  void thema(const Thema& t);   // neues Aussehen: alle Zellen neu bauen (die alten bleiben bis zum Ersatz sichtbar)
  // Je Bild: Bedarf anmelden, fertige Zellen hochladen (Budget in ms, mindestens eine), Fernes entfernen.
  void tick(double ex, double ey, double budget_ms);
  // Sichtbarkeit: im Kegel und vor der Sichtgrenze (Nebel). Kanten zusätzlich nur bis kanten_weite.
  // blick: Einheitsvektor der Blickrichtung. Bei Astra zählt wie beim Nebel die Blicktiefe (1/gl_FragCoord.w),
  // nicht der Abstand: geprüft wird die vorderste Tiefe der Kugel (SPEZ 2), sonst die nächste Entfernung.
  void sicht(const kern::Frustum& f, const kern::Vec3& eye, const kern::Vec3& blick, float grenze, float schatten_weite);
  // Alles im Umkreis gebaut und hochgeladen (für Startbild / Messbeginn)?
  bool bereit(double ex, double ey, double radius) const;
  WeltStat stat() const;
  const kern::GeoProjector& proj() const { return proj_; }
  bool online() const { return cache_ && cache_->online(); }

 private:
  struct KachelDaten;
  struct Kachel { int x = 0, y = 0, zustand = 0; double r[4] = {}, fehlt_seit = 0; bool war_fehlend = false; std::shared_ptr<const KachelDaten> d; };   // 0 wartet, 1 da, 2 fehlt
  struct Zelle {
    int ix = 0, iy = 0, gen_angefragt = -1, gen_fertig = -1;
    uint32_t id_haupt = 0, dreiecke = 0;
    kern::Sphere k_haupt;
    bool haupt = false, amtlich = false, schatten = true;
    kern::MeshData kanten;   // Kantenlinien (CPU), gezeichnet im Block (2x2 Zellen, ein Draw Call)
    uint64_t bytes = 0;
    uint32_t n_osm = 0, n_std = 0, n_amt = 0;
    uint32_t feld = 0;   // Astra-Schattenfeld (GL-Textur) oder 0
  };
  struct Block { int bx = 0, by = 0; uint32_t id = 0; bool da = false, neu = false; kern::Sphere k; };
  void block_bauen(Block& b);
  std::unordered_map<uint64_t, Block> bloecke_;
  std::shared_ptr<const Thema> thema_upload_;
  struct Auftrag { int art; int a, b, gen; double x, y; };   // art 0 Kachel (a,b = x,y), 1 Zelle (a,b = ix,iy)
  struct Ergebnis;

  void arbeiter();
  void kachel_laden(int x, int y);
  void zelle_bauen(int ix, int iy, int gen, Ergebnis& e);
  void zelle_bauen_astra(int ix, int iy, Ergebnis& e, const Thema& T, const std::vector<std::shared_ptr<const KachelDaten>>& ks);
  void schattenfeld(int ix, int iy, Ergebnis& e, const Thema& T);
  static uint64_t schluessel(int a, int b) { return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32) | static_cast<uint32_t>(b); }
  void kachel_rechteck(int x, int y, double r[4]) const;

  kern::Renderer* r_ = nullptr;
  Kachelcache* cache_ = nullptr;
  kern::GeoProjector proj_;
  std::vector<double> amt_abdeckung_;   // lokal x, y
  struct AmtG { uint32_t seed; float basis, hoehe; double cx, cy; std::vector<std::vector<kern::Vec2>> ringe; uint8_t stufe = 0; };
  std::vector<AmtG> amt_;
  std::unordered_map<uint64_t, std::vector<uint32_t>> amt_zellen_;

  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::unordered_map<uint64_t, Kachel> kacheln_;
  std::unordered_map<uint64_t, Zelle> zellen_;
  std::vector<Auftrag> auftraege_;
  std::vector<std::unique_ptr<Ergebnis>> fertig_;
  std::shared_ptr<const Thema> thema_;
  int gen_ = 0;
  std::atomic<double> ax_{0}, ay_{0};
  std::atomic<bool> ende_{false};
  bool pause_ = false;   // C: siehe anhalten()
  std::thread thread_;
  WeltStat st_;
};

bool punkt_in_polygon(double x, double y, const std::vector<double>& xy);

}  // namespace p2
