// 2.22 Draufsicht fuer Minimap, Vollbildkarte und (2.22.1) das 3D-Fenster ohne Weltbild: Gebaeude, Strassen, Wasser und
// Gruen aus den Kartenkacheln des Dienstes der 3D-Fahrt (Zwischenspeicher files/fahrt3d/cache, siehe app-fahrt/draufsicht.h).
// Der Render-Thread wartet nie auf Datei oder Netz. Keine Positionen im Log, nichts wird geschrieben ausser dem
// Kachel-Zwischenspeicher der 3D-Fahrt.
//
// 2.22.1:
//  - Zoomstufen (M1): bis GROB_AB m je Rasterpunkt die feinen Kacheln mit Gebaeuden (z14), darueber grobe (z12, 16-fache
//    Flaeche je Kachel). Jeder Ausschnitt bis zum groessten Massstab passt damit in MAX_VIEW Kacheln; view() liefert nie
//    "zu gross". Solange Kacheln der gewuenschten Stufe fehlen, fuellen geladene Kacheln der anderen Stufe genau die Luecken.
//  - Drei getrennte Worker (M3): Kartenbild rechnen, Kacheln aus dem Zwischenspeicher lesen, Kacheln abrufen. Ein langsamer
//    Abruf haelt weder das Lesen noch das Kartenbild auf.
//  - Wiederholung mit Rueckzug (M3): In den Zwischenspeicher sieht die Karte fuer eine fehlende Kachel nur dann erneut
//    (fruehestens nach RETRY_MS), wenn dort etwas dazugekommen ist (die 3D-Fahrt laedt nach) oder ein Abruf faellig ist. Ein
//    gescheiterter Abruf wird erst nach NETZ_MS, 2x, 4x ... hoechstens NETZ_MAX_MS wiederholt, eine vom Dienst abgelehnte
//    oder beschaedigte Kachel nach FEHLER_MS ... FEHLER_MAX_MS. Ohne Anlass weckt eine fehlende Kachel kein Bild.
//  - Kartenbild in Streifen (H3): Der Worker ordnet die Ecken in waagrechte Streifen von hoechstens STREIFEN_DREIECKE
//    Dreiecken; der Zeichenpfad baut je Bild einen Streifen. Kein einzelnes Bild traegt den ganzen Neuaufbau.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <chrono>
#include <thread>
#include <unordered_map>
#include <vector>
#include "../app-fahrt/draufsicht.h"
#include "gfx.h"
#include "tripgeo.h"

namespace k706 {

/** Rechteck in der Ebene (Ost, -Nord in m). */
struct TopRect { float l = 0, t = 0, r = 0, b = 0; };

/** Auftrag fuer ein Kartenbild: Weltrechteck (Ost, -Nord in m der Ebene) und Abbildung Ziel = (ox + Ost * sx, oy + Sued * sx). */
struct TopAuftrag {
    uint64_t key = 0;                          // Inhalt (Theme, Kachelstand …), vom Aufrufer; das Ergebnis traegt ihn zurueck
    double cE = 0, cN = 0, k = 1;              // Kamera des Auftrags (das Ergebnis traegt sie zurueck)
    double l = 0, t = 0, r = 0, b = 0;         // sichtbares Weltrechteck
    double sx = 1, ox = 0, oy = 0;
    uint32_t farbe[draufsicht::ARTEN] = {};    // ARGB je Art
    bool haeuser = true;
    int zoom = draufsicht::ZOOM;               // Stufe des Ausschnitts; Kacheln anderer Stufen sind Ersatz und fuellen nur die Luecken
    std::vector<TopRect> luecken;              // Rechtecke der (noch) fehlenden Kacheln dieser Stufe
    int zielW = 0, zielH = 0;                  // Zielgroesse in Bildpunkten (fuer die Streifen; 0 = ein Streifen)
    int dreiecke = 2500;                       // Dreiecke je Streifen (TopService::STREIFEN_DREIECKE, _ERST oder EIN_STREIFEN)
};
/** Fertige Ecken eines Kartenbilds: Zielkoordinaten, Farbe vormultipliziert (Canvas::drawRaw), nach Streifen geordnet.
 *  Streifen i: Ecken ab[i] bis ab[i+1], Zeilen y[i] bis y[i+1] (von oben). Ein Dreieck ueber eine Streifengrenze steht in
 *  beiden Streifen; gezeichnet wird je Streifen mit dessen Zeilen als Ausschnitt. */
struct TopBild {
    uint64_t nr = 0, key = 0; double cE = 0, cN = 0, k = 1; std::vector<GfxVertex> v; int kacheln = 0;
    std::vector<uint32_t> ab; std::vector<int> y;
    int streifen() const { return ab.empty() ? 0 : (int)ab.size() - 1; }
};

class TopService {
  public:
    using Tile = std::shared_ptr<const draufsicht::Kachel>;
    // Kacheln je Ansicht / im Speicher. 40 statt 24: Die Vollbildkarte braucht bei 6 m je Rasterpunkt in 48 Grad Breite 24
    // feine Kacheln, in 60 Grad 40 (die Kacheln werden polwaerts schmaler) – die Gebaeudestufe gilt so bis dorthin.
    static constexpr int MAX_VIEW = 40, MAX_TILES = 72;
    static constexpr size_t MAX_BYTES = 20u << 20;
    static constexpr int KANAELE = 3;                          // Kartenbilder: 0 kleine Karte, 1 3D-Fenster, 2 Vollbildkarte
    static constexpr double GROB_AB = 6.0;                     // m je Rasterpunkt: darueber grobe Kacheln (= MiniCam::HAUS_K)
    static constexpr int64_t RETRY_MS = 4000;                  // fehlende Kachel fruehestens dann erneut im Zwischenspeicher suchen
    static constexpr int64_t NETZ_MS = 4000, NETZ_MAX_MS = 64000;          // Abruf kam nicht zustande: Pause, verdoppelt je Fehlversuch
    static constexpr int64_t FEHLER_MS = 30000, FEHLER_MAX_MS = 1920000;   // Dienst lehnt ab / Kachel beschaedigt
    // Streifen: Das Bild ist in STREIFEN_FAECHER Faecher gleicher Hoehe geteilt; aufeinanderfolgende Faecher bilden einen
    // Streifen, solange STREIFEN_DREIECKE nicht ueberschritten sind (ein einzelnes volleres Fach bleibt ein Streifen).
    // Deckt das vorhandene Bild den Rahmen nicht (erstes Oeffnen der Vollbildkarte, Hinauszoomen), sind die Streifen groesser:
    // Die Luecke ist nach wenigen Bildern zu, und jedes Bild traegt weiter nur einen Teil des Aufbaus.
    static constexpr int STREIFEN_DREIECKE = 2500, STREIFEN_ERST = 7500, EIN_STREIFEN = 1 << 30, STREIFEN_FAECHER = 96;
    static TopService& get();
    static int zoomFuer(double k) { return k <= GROB_AB ? draufsicht::ZOOM : draufsicht::ZOOM_GROB; }
    /** Kacheln der Stufe zoom, die das Rechteck (Ost, -Nord in m der Ebene) schneiden; fehlende werden eingereiht.
     *  Passt das Rechteck in dieser Stufe nicht in MAX_VIEW Kacheln (nur in sehr hohen Breiten), gilt die grobe Stufe und
     *  noetigenfalls die Mitte des Rechtecks – nie "nichts". out: zuerst Ersatz (andere Stufe, nur fuer die Luecken), dann
     *  die Kacheln der Stufe. @return Anzahl der noch fehlenden Kacheln, -1 = keine Ebene. Nur Render-Thread. */
    struct Sicht { int zoom = draufsicht::ZOOM; bool laedt = false; int64_t naechst = INT64_MAX; std::vector<TopRect> luecken; };
    int view(const LocalPlane& plane, double l, double t, double r, double b, int zoom, int64_t now, std::vector<Tile>& out, Sicht* sicht = nullptr);
    /** Ecken eines Kartenbilds aus den Kacheln rechnen: nur die Zellen im Rechteck, in Zeichenreihenfolge (Flaechen und
     *  Strassen aller Kacheln, dann die Gebaeude). Reine Rechnung, von jedem Thread aus. */
    static void baue(const TopAuftrag& a, const std::vector<Tile>& kacheln, std::vector<GfxVertex>& out);
    /** Ganzes Kartenbild samt Streifenordnung (was der Worker tut). Reine Rechnung. */
    static std::shared_ptr<TopBild> rechne(const TopAuftrag& a, const std::vector<Tile>& kacheln, uint64_t nr);
    /** Bildauftrag an den Worker (ersetzt einen noch nicht begonnenen desselben Kanals). @return Auftragsnummer. Nur Render-Thread. */
    uint64_t bild(int kanal, const TopAuftrag& a, const std::vector<Tile>& kacheln);
    /** Juengstes fertiges Bild des Kanals (nie blockierend). */
    std::shared_ptr<const TopBild> fertig(int kanal);
    /** Waechst mit jeder fertig gelesenen Kachel (Ruhebild neu bauen). */
    uint64_t gen() const { return genA.load(); }
    void setOnReady(std::function<void()> f) { std::lock_guard<std::mutex> g(mu); onReady = std::move(f); }
    /** Speicher ganz freigeben. */
    void trim();
    /** Cockpit verborgen: Auftraege fallen weg, es bleiben nur die gelesenen Kacheln der letzten Ansichten (kleine Karte oder
     *  Vollbild, 3D-Fenster). Das erste Bild nach dem Wiederanzeigen hat damit Kacheln, auch in einem anderen Design. */
    void ruhen();
    /** Tests/Host-Bilder: Kacheln im Aufruf lesen statt auf dem Worker. */
    bool sync = false;
    /** Tests: Cache-Ordner ersetzen (sonst welt3d_app); dann wird nie abgerufen – ausser testHolen ist gesetzt. */
    std::function<std::string()> testRoot;
    draufsicht::Holen testHolen;
    std::function<bool()> testNetzErlaubt;
    int reads() const { return readsA.load(); }
    int abrufe() const { return abrufeA.load(); }              // Leseversuche mit Abruf (Tests: Rueckzug)
    /** Tests: wartet, bis kein Auftrag mehr eingereiht oder in Arbeit ist. */
    void ruhe();
    /** Tests: so viele ms braucht der Worker zusaetzlich je Kartenbild und je gelesener Kachel (langsames Geraet). */
    std::atomic<int> testWarte{0};
    /** testWarte > 0: so viele ms je Auftrag; < 0: Die Worker stehen, bis der Test sie freigibt (feste Reihenfolge auf jedem Rechner). */
    void testHalt() const {
        if (const int ms = testWarte; ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        while (testWarte < 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

  private:
    TopService() = default;
    // state: 0 eingereiht (Zwischenspeicher), 1 gelesen, 2 fehlt, 3 eingereiht (Abruf)
    struct Entry { Tile tile; int state = 2; int64_t diskAt = 0, netAt = 0; int fehl = 0; uint64_t used = 0, prim = 0; int z = 0, x = 0, y = 0; bool neu = true, erst = false; uint64_t cacheNr = 0; };
    void bildLoop(); void plattenLoop(); void netzLoop();
    void starte();                                             // unter mu
    Tile read(int z, int x, int y, double lat0, double lon0, bool netz, draufsicht::Stand& st);
    bool netzErlaubt() const;
    void fertigGelesen(uint64_t k, uint64_t pg, const Tile& t, draufsicht::Stand st, bool mitNetz);
    void evict();                                              // unter mu
    static uint64_t key(int z, int x, int y) { return ((uint64_t)(uint32_t)z << 56) ^ ((uint64_t)(uint32_t)x << 28) ^ (uint32_t)y; }
    std::mutex mu;
    std::condition_variable cvBild, cvPlatte, cvNetz, cvRuhe;
    bool started = false;
    int arbeit = 0;                                            // laufende Worker-Auftraege (ruhe())
    double lat0 = 0, lon0 = 0; bool planeOk = false; uint64_t planeGen = 0;
    std::unordered_map<uint64_t, Entry> tiles;
    std::deque<uint64_t> platte, netz;
    struct Kanal { bool offen = false; TopAuftrag auftrag; std::vector<Tile> kacheln; uint64_t nr = 0; std::shared_ptr<const TopBild> fertig; };
    Kanal kanal[KANAELE];
    uint64_t bildNr = 0;
    std::function<void()> onReady;
    uint64_t tick = 0;
    std::atomic<int64_t> nowA{0};
    std::atomic<uint64_t> genA{1};
    std::atomic<int> readsA{0}, abrufeA{0};
};

}  // namespace k706
