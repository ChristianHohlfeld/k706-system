// v2.19 Streckenkarte (Astra-Vorgabe Stufe 1, Abschnitt 7/8): lesender Kartendienst auf dem vorhandenen Limit-Index.
//  - Format wie ops/osm-speed-index.py / SpeedLimit.java: <root>/tiles/<iy>_<ix>.bin, iy = floor(lat/0,02), ix = floor(lon/0,02),
//    Big Endian, i32 0x4B374F31, i32 Anzahl, je Weg i32 ID (31 Bit), u8 vorwaerts, u8 rueckwaerts, u8 Flags, i16 n, n × (i32 latE6,
//    i32 lonE6). Laengen und Restbytes vor jeder Allokation geprueft, 2 <= n <= 32000, ungueltige Punkte -> Kachel beschaedigt.
//  - Eigener nachrangiger Worker, eigener LRU (hoechstens 24 Kacheln, Bytegrenze vor Stueckzahl), keine SpeedLimit-Caches,
//    nie der ganze Index im RAM, kein Verzeichnis-Scan. Neueste Anfrage gewinnt (Generation), veraltete werden verworfen.
//  - 2.19 Leistungspruefung: K1 Index-Metadaten unter eigenem kurzen Schloss (Zeichenpfad und Java warten nie auf Datei-
//    zugriffe), K4 Bytegrenze hart (Ueberzaehliges nur fuer den laufenden Auftrag), ueberholte Auftraege brechen zwischen
//    Kacheln/Wegbloecken ab, Cache und letztes Ergebnis werden beim Verlassen des Fahrtenbuchs freigegeben.
//  - Wege ueber Kachelnaehte per ID + Geometrie-Fingerabdruck zusammengefasst und auf echte Gleichheit geprueft.
//  - Darstellung nach Geometrie (keine Strassenklassen): fein / normal / lange Linie (>= 30 % der kurzen Ansichtsseite,
//    mit 1 px Trennung in Kartenfarbe); auf dem Worker ausgeduennt (1 px) und als Weltdreiecke vortrianguliert.
//  - Hoechstens 16 sichtbare Kacheln, sonst keine Strassen ("Nur GPS-Spur"), 24 000 Strassenecken (feine Linien zuerst weg).
// Keine Netzzugriffe, keine Positionen im Log.
#pragma once
#include <atomic>
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "tripgeo.h"

namespace k706 {

constexpr double MAP_TILE_DEG = 0.02;
constexpr uint32_t MAP_MAGIC = 0x4B374F31u;
constexpr int MAP_VISIBLE_TILES = 16, MAP_LRU_TILES = 24, MAP_ROAD_VERTS = 24000;
constexpr int MAP_CELLS = 16;                         // Zellen je Achse des Ladebereichs (Sichtbarkeitsauswahl)
constexpr size_t MAP_CACHE_BYTES = 8u << 20;          // Kachel-Cache (Rest des 12-MiB-Budgets: Mesh, Uebergabe)

/** Dekodierte Kachel (Rohkoordinaten, unveraendert). */
struct MapTile {
    int iy = 0, ix = 0;
    int state = 0;                          // 0 = Datei fehlt, 1 = gelesen, 2 = beschaedigt
    std::vector<int32_t> ll;                // latE6, lonE6 paarweise
    std::vector<uint32_t> start;            // Wegbeginn (Paarindex), Groesse = Wege + 1
    std::vector<uint32_t> id;
    std::vector<uint8_t> flags;
    int ways() const { return start.empty() ? 0 : (int)start.size() - 1; }
    size_t bytes() const { return 96 + ll.size() * 4 + start.size() * 4 + id.size() * 4 + flags.size(); }
};

/** Zustandslose Dekodierung; false = beschaedigt (why = Grund ohne Positionen). */
bool mapDecode(const uint8_t* b, size_t n, MapTile& t, std::string* why = nullptr);
inline int mapTileIdx(double deg) { return (int)std::floor(deg / MAP_TILE_DEG); }

/** Anfrage: quadratischer Ladebereich um (cE, cN) mit halber Kante half; sichtbarer Bereich visHalf (Kachelgrenze 16). */
struct MapReq {
    uint64_t gen = 0;
    LocalPlane plane;
    double cE = 0, cN = 0, half = 500, visHalf = 400;
    double halfN = -1, visHalfN = -1;       // Nord-Sued-Ausdehnung (< 0 = wie half/visHalf, Quadrat)
    double s = 1.25;                        // m je Displaypixel (Linienbreiten, Ausduennung)
    double shortSideM = 430;                // kurze Ansichtsseite in m (lange Linien)
    bool density = false; double dE = 0, dN = 0;   // Strassendichte im 800 × 800 m Umfeld von (dE, dN)
};

// 2.21 (Astra Streckenkarte v2 §3): Zeichenreihenfolge = Klassenreihenfolge. Schatten unter allen kraeftigen Zuegen, dann
// fein, normal, Trennkante aller kraeftigen Zuege (Knoten zuerst konturiert), Kerne, zuletzt die obere Lichtlinie.
enum { MC_SHADOW = 0, MC_FINE, MC_NORMAL, MC_SEP, MC_STRONG, MC_LIGHT, MC_N };
/** Linienbreiten in Rasterpunkten (RP) je Klasse: Schatten 9, fein 1,55, normal 2,65, kraeftig 7,8 gesamt / 5,25 Kern, Licht 0,87. */
constexpr float MAP_W[MC_N] = {9.0f, 1.55f, 2.65f, 7.8f, 5.25f, 0.87f};
/** Querversatz im Bild (RP, +y nach unten): Schatten +1,3, Lichtlinie −1,62. */
constexpr float MAP_DY_SHADOW = 1.3f, MAP_DY_LIGHT = -1.62f;
/** Einstufung (Astra §3, S = kurze Ansichtsseite in m): fein < 0,06 S; Zone bis 0,30 S fein, darueber hoechstens normal;
 *  kraeftig ab 0,30 S nur, wenn der Weg laengs durchlaeuft (Luftlinie der Enden >= 0,18 S). Laenge = unbeschnittene Geometrie. */
int mapRoadClass(double lenM, double chordM, bool zone, double shortSideM);

struct MapMesh {
    uint64_t gen = 0, indexGen = 0;
    LocalPlane plane;
    double cE = 0, cN = 0, half = 0, halfN = 0, s = 1.25;
    std::vector<float> xy;                  // Welt (E, -N) in m, Dreiecksliste
    std::vector<uint8_t> cls;               // Klasse je Ecke (MC_*)
    int tiles = 0, present = 0, missing = 0, bad = 0;
    bool tooMany = false, noIndex = false, thinned = false, aborted = false;
    double density = -1; bool densityGood = false;
    int ways = 0, dupes = 0;
    double buildMs = 0;
    // Zellenordnung (Abschnitt 8: nur Sichtbares zeichnen): Dreiecke je Klasse und Zelle (Zeilen von MAP_CELLS × MAP_CELLS)
    // hintereinander; cell[(cls * N + j) * N + i] = erste Ecke, letzter Eintrag = Gesamtzahl. Lange Kanten sind auf
    // hoechstens eine halbe Zelle unterteilt, ein Dreieck liegt also hoechstens eine Zelle neben seinem Schwerpunkt.
    double gx0 = 0, gy0 = 0, gcw = 1, gch = 1;     // Weltursprung (E, −N) und Zellgroesse in m
    std::vector<uint32_t> cell;
    bool roads() const { return !xy.empty(); }
};

class MapService {
  public:
    static MapService& get();
    /** Index setzen (root leer = kein Index); geaenderter Stand -> Cache atomar verwerfen. */
    void setIndex(const std::string& root, int64_t stamp, const std::string& datenstand);
    bool hasIndex();                        // kurzes Metadaten-Schloss, nie hinter einem laufenden Aufbau
    std::string datenstand();
    uint64_t indexGen() const { return igen.load(); }
    /** Auftrag einreihen (ersetzt einen noch nicht begonnenen); Rueckgabe = Generation. */
    uint64_t request(MapReq r);
    /** Juengstes fertiges Ergebnis (ohne Blockieren; bei belegtem Schloss das zuletzt gesehene). */
    std::shared_ptr<const MapMesh> latest();
    /** Seite verlassen: offene Auftraege verwerfen, laufenden abbrechen, spaete Ergebnisse ignorieren. Nur Render-Thread. */
    void cancel();
    /** Fahrtenbuch verlassen: Kachel-Cache auf dem Worker freigeben (blockiert nie). */
    void trim();
    /** Aus dem Worker nach jedem veroeffentlichten Ergebnis (Renderer wecken); unter dem Auftragsschloss gesetzt/kopiert. */
    void setOnReady(std::function<void()> f) { std::lock_guard<std::mutex> g(mu); onReady = std::move(f); }
    /** Gleicher Aufbau synchron (Tests, Host-Bilder). */
    std::shared_ptr<MapMesh> build(const MapReq& r);
    size_t cacheBytes();
    int cacheTiles();
    int fileReads() const { return reads.load(); }
    int aborted() const { return aborts.load(); }
    /** Nur Tests: wird im Aufbau unter dem Cache-Schloss aufgerufen (Sperrfreiheit des Zeichenpfads pruefen). */
    std::function<void()> testInBuild;

  private:
    MapService() = default;
    void loop();
    std::shared_ptr<const MapTile> tile(int iy, int ix, const std::string& root, uint64_t ig, const std::vector<uint64_t>& keep);
    std::mutex mu;                          // Auftrag/Ergebnis (kurz)
    std::condition_variable cv;
    std::thread th;
    bool started = false, havePending = false;
    MapReq pending;
    uint64_t want = 0;
    bool trimPending = false;
    std::shared_ptr<const MapMesh> result, seen;
    std::function<void()> onReady;
    std::atomic<uint64_t> wantA{0};         // Spiegel von want: laufender Aufbau prueft ihn ohne Schloss (Abbruch)
    std::mutex imu;                         // Index-Metadaten (kurz, nie ueber Dateizugriffe gehalten)
    std::string root, stand; int64_t stampV = 0;
    std::mutex cmu;                         // Kachel-Cache (Worker/synchroner Aufbau; setIndex nur per try_lock)
    uint64_t cacheGen = 0;                  // Indexgeneration des Cache-Inhalts (abweichend -> beim naechsten Aufbau verwerfen)
    void dropCache();                       // unter cmu
    std::atomic<uint64_t> igen{1}, genCounter{0};
    std::atomic<int> reads{0}, aborts{0};
    std::list<uint64_t> lru;
    std::unordered_map<uint64_t, std::pair<std::shared_ptr<const MapTile>, std::list<uint64_t>::iterator>> cache;
    size_t cbytes = 0;
};

// ---------------------------------------------------------------- Linien zu Dreiecken (Welt- oder Bildkoordinaten)
/** Douglas-Peucker auf float-Paaren [0, n); Ergebnis: behaltene Indizes (Endpunkte immer). keepMask optional (1 = Pflichtpunkt). */
void meshSimplify(const float* p, int n, float tol, std::vector<int>& out, const uint8_t* keepMask = nullptr);
/**
 * Polylinie p (x,y-Paare, n Punkte) mit halber Breite hw als Dreiecke anhaengen. Je Kante ein Viereck; round = runde
 * Verbindungen (Faecher auf der Aussenseite) und runde Enden. tag je Kante (n-1 Eintraege, Verbindung = einlaufende Kante).
 */
template <class T>
void meshStroke(const float* p, int n, float hw, bool round, const T* edgeTag, std::vector<float>& xy, std::vector<T>& tags) {
    auto push = [&](float x, float y, T t) { xy.push_back(x); xy.push_back(y); tags.push_back(t); };
    auto fan = [&](float cx, float cy, float a0, float sweep, int steps, T t) {
        float pa = a0;
        for (int i = 1; i <= steps; i++) {
            float a = a0 + sweep * i / steps;
            push(cx, cy, t); push(cx + hw * std::cos(pa), cy + hw * std::sin(pa), t); push(cx + hw * std::cos(a), cy + hw * std::sin(a), t);
            pa = a;
        }
    };
    if (n < 1) return;
    if (n == 1) { if (round) fan(p[0], p[1], 0, (float)(2 * M_PI), 8, edgeTag ? edgeTag[0] : T()); return; }
    int first = -1, last = -1; float pdx = 0, pdy = 0;
    for (int i = 0; i + 1 < n; i++) {
        float ax = p[2 * i], ay = p[2 * i + 1], bx = p[2 * i + 2], by = p[2 * i + 3];
        float dx = bx - ax, dy = by - ay, l = std::sqrt(dx * dx + dy * dy);
        if (l < 1e-4f) continue;
        dx /= l; dy /= l;
        float nx = -dy * hw, ny = dx * hw;
        T t = edgeTag[i];
        push(ax + nx, ay + ny, t); push(ax - nx, ay - ny, t); push(bx + nx, by + ny, t);
        push(bx + nx, by + ny, t); push(ax - nx, ay - ny, t); push(bx - nx, by - ny, t);
        if (round) {
            if (first < 0) fan(ax, ay, std::atan2(dy, dx) + (float)(M_PI / 2), (float)M_PI, 4, t);       // Anfang
            else {
                float cr = pdx * dy - pdy * dx, dt = pdx * dx + pdy * dy, turn = std::atan2(cr, dt);
                if (std::fabs(turn) > 0.08f) {
                    float ox = cr > 0 ? pdy : -pdy, oy = cr > 0 ? -pdx : pdx;          // Aussenseite der einlaufenden Kante
                    fan(ax, ay, std::atan2(oy, ox), turn, std::max(1, (int)std::ceil(std::fabs(turn) / 0.6f)), edgeTag[last]);
                }
            }
        }
        if (first < 0) first = i;
        last = i; pdx = dx; pdy = dy;
    }
    if (round && last >= 0) fan(p[2 * last + 2], p[2 * last + 3], std::atan2(pdy, pdx) - (float)(M_PI / 2), (float)M_PI, 4, edgeTag[last]);
    if (round && first < 0) fan(p[0], p[1], 0, (float)(2 * M_PI), 8, edgeTag[0]);   // alle Punkte deckungsgleich
}

}  // namespace k706
