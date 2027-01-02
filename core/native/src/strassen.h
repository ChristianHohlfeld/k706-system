// 2.22.2 Strassennetz fuer die Ortung (ortung.h): Mittellinien der befahrbaren Strassen rund um das Auto, aus denselben Kacheln,
// aus denen die 3D-Fahrt und die Karte ihre Strassen zeichnen. Nur aus dem Zwischenspeicher, kein eigener Abruf; Lesen und
// Verknuepfen laeuft auf einem nachrangigen Worker. Reine Geometrie, keine Namen, nichts wird gespeichert oder gemeldet.
#pragma once
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "../app-fahrt/draufsicht.h"
#include "tripgeo.h"

namespace k706 {

struct WegPunkt { double e = 0, n = 0; };

/** Kanten zwischen Knoten (Kreuzungen, Enden). Ebene wie die Linien, aus denen es gebaut ist. */
class Strassennetz {
  public:
    struct Kante { int a = 0, b = 0; uint32_t ab = 0, zahl = 0; float laenge = 0; uint8_t klasse = 5, ebene = 0; int8_t einbahn = 0; };
    struct Abgang { int kante; bool vor; };                       // vor: Kante in Zeichenrichtung verlassen
    struct Treffer { int kante = -1; double s = 0, abstand = 1e9; float kurs = 0; };   // s ab Kantenanfang, kurs in Zeichenrichtung (Grad)
    LocalPlane ebene;
    std::vector<WegPunkt> punkte;
    std::vector<Kante> kanten;
    std::vector<std::vector<Abgang>> knoten;
    static std::shared_ptr<const Strassennetz> baue(const std::vector<draufsicht::Linie>& linien, const LocalPlane& ebene);
    /** Je Kante der naechste Punkt, hoechstens r entfernt. */
    void nahe(double e, double n, double r, std::vector<Treffer>& out) const;
    bool leer() const { return kanten.empty(); }

  private:
    static constexpr double ZELLE = 64;
    std::map<std::pair<int, int>, std::vector<std::pair<int, uint32_t>>> raster;   // Zelle -> (Kante, Abschnitt)
};

/** Haelt das Netz um das Auto bereit. Nur Render-Thread ruft; gearbeitet wird auf dem Worker. */
class StrassenDienst {
  public:
    static StrassenDienst& get();
    /** Netz um (lat, lon) in dieser Ebene; nullptr, solange keines da ist. Stoesst Nachladen an, blockiert nie. */
    std::shared_ptr<const Strassennetz> um(const LocalPlane& ebene, double lat, double lon, int64_t now);
    void setOnReady(std::function<void()> f) { std::lock_guard<std::mutex> g(mu); fertigRuf = std::move(f); }
    /** Tests: im Aufruf laden; eigener Cache-Ordner. */
    bool sync = false;
    std::function<std::string()> testOrdner;
    std::function<std::shared_ptr<const Strassennetz>(const LocalPlane&)> testNetz;   // fertiges Netz statt Kacheln
    void leeren();
    static constexpr double UMKREIS = 600;                        // m: so weit muss das Netz um das Auto reichen
    static constexpr int64_t NACHSEHEN_MS = 1000;                 // fehlende Kachel: nur, wenn im Zwischenspeicher etwas dazukam

  private:
    struct Auftrag { LocalPlane ebene; int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };
    struct Kachel { bool da = false; std::vector<draufsicht::Linie> linien; };
    void lauf(); void arbeite(const Auftrag& a);
    std::mutex mu; std::condition_variable cv; bool laeuft = false, offen = false, tut = false;
    Auftrag auftrag, letzter; bool hatLetzten = false; int64_t wieder = 0; uint64_t cacheNr = 0;
    std::shared_ptr<const Strassennetz> netz; bool vollstaendig = false;
    std::map<std::pair<int, int>, Kachel> kacheln; LocalPlane kachelEbene;   // nur Worker
    std::function<void()> fertigRuf;
};

}  // namespace k706
