// P2-Datenschicht: Vektorkacheln von OpenFreeMap (OpenMapTiles-Schema, wie SpawnCity: kern/games/spawncity/src/map_feed.h)
// mit dauerhaftem Kachel-Cache im App-Ordner. Ohne Netz kommt alles aus dem Cache; was dort fehlt, bleibt leer (keine
// Wartezeit, kein Absturz). Die URLs von OpenFreeMap sind versioniert und unveränderlich (Cache-Control max-age 10 Jahre),
// eine Kachel wird deshalb höchstens einmal geladen.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace p2 {

// Synchrones HTTP-GET (nur im Lade-Thread). Ergebnis: HTTP-Status, -1 = kein Netz / Fehler. `uebertragen`: Bytes über
// die Leitung (gzip), `body`: entpackter Inhalt.
struct Netz {
  virtual ~Netz() = default;
  virtual int get(const std::string& url, std::vector<uint8_t>& body, uint64_t& uebertragen) = 0;
};

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);   // gzip/zlib, sonst unverändert

struct KachelStat {
  uint32_t aus_cache = 0, aus_netz = 0, fehlend_offline = 0, fehler = 0;
  uint64_t bytes_netz = 0, bytes_cache = 0;
};

class Kachelcache {
 public:
  static constexpr const char* kTileJson = "https://tiles.openfreemap.org/planet";
  // root: Cache-Ordner (wird angelegt). netz: nullptr = offline.
  void init(const std::string& root, Netz* netz);
  // 0 = aus Cache, 1 = aus Netz, -1 = offline und nicht im Cache, -2 = Fehler (HTTP / ungültig)
  int lade(int z, int x, int y, std::vector<uint8_t>& mvt);
  // K706 2.22.1: gespeicherte Datei löschen (beschädigt); der nächste lade() holt die Kachel neu.
  void verwerfen(int z, int x, int y);
  // Startpaket (p2/bake/kachel_paket.py) in den Cache legen: nur fehlende Kacheln. Rückgabe: neu geschriebene.
  int saat(const uint8_t* pak, size_t n);
  KachelStat stat() const { std::lock_guard<std::mutex> l(mu_); return stat_; }
  const std::string& vorlage() const { return vorlage_; }
  bool online() const { return netz_ != nullptr; }

 private:
  bool vorlage_holen();
  std::string pfad(int z, int x, int y) const;
  std::string root_, vorlage_;
  Netz* netz_ = nullptr;
  bool vorlage_versucht_ = false;
  mutable std::mutex mu_;
  std::mutex lade_mu_;   // C: aktive und vorbereitete Welt teilen den Cache; Netz/Dateischreiben serialisieren
  KachelStat stat_;
};

bool datei_lesen(const std::string& p, std::vector<uint8_t>& out);
bool datei_schreiben(const std::string& p, const std::vector<uint8_t>& data);
void ordner_anlegen(const std::string& p);   // mkdir -p

}  // namespace p2
