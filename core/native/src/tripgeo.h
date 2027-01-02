// v2.19 Streckenkarte (Astra-Vorgabe "Die Fahrt auf der Karte", Stufe 1): reine Geometrie ohne GL und ohne Dateien.
//  - Lokale Ebene (Abschnitt 5): E = R·cos(φ0)·Δλ, N = R·Δφ, R = 6 371 008,8 m, Laenge am Datumswechsel ueber den kuerzesten
//    Weg; doppelte Genauigkeit bis zum Abzug des Ursprungs, danach Meter als float. Gleiche Instanz fuer Spur und Strassen.
//  - Trennen und zaehlen: nur gueltige Positionen, verbinden bei 0 < Δt <= 3000 ms ohne ungueltigen Zwischensatz,
//    Unterbrechung oder Fortsetzung und ohne unplausiblen Sprung (d > 100 m/s·Δt + 30 m); isolierte Ausreisser fallen aus
//    der Huelle, die Spur wird dennoch getrennt. GPS-Laenge = Summe der Grosskreisabstaende verbundener Paare.
//  - Befund: regulaer, kurz, Teilspur, Einzelpunkt, nur Endpunkte; Archiv-Zoom und Listenminiatur nach Abschnitt 5.
//  - Live-Kamera: Anker 50 %/64 %, Nachfuehrung ueber 0,95 × Median der Fixabstaende, Drehung (Totband 3°, τ 280 ms,
//    hoechstens 32°/s), Zoomstufen mit Hysterese und 4-s-Bestaetigung, Halten bei fehlendem Fix.
// Alles ist reine Rechnung (Host-Unittests in unit.cpp, nur synthetische Meterwerte).
#pragma once
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace k706 {

constexpr double GEO_R = 6371008.8;

struct LocalPlane {
    double lat0 = 0, lon0 = 0, cos0 = 1;
    bool ok = false;
    void set(double lat, double lon) { lat0 = lat; lon0 = lon; cos0 = std::cos(lat * M_PI / 180.0); ok = true; }
    /** Laengendifferenz auf (-180, 180] gefaltet (Datumswechsel). */
    static double dlon(double a, double b) { double d = a - b; while (d > 180) d -= 360; while (d <= -180) d += 360; return d; }
    void toLocal(double lat, double lon, float& E, float& N) const {
        double e = GEO_R * cos0 * dlon(lon, lon0) * M_PI / 180.0, n = GEO_R * (lat - lat0) * M_PI / 180.0;
        E = (float)e; N = (float)n;
    }
    void toLocal(double lat, double lon, double& E, double& N) const { E = GEO_R * cos0 * dlon(lon, lon0) * M_PI / 180.0; N = GEO_R * (lat - lat0) * M_PI / 180.0; }
    void toGeo(double E, double N, double& lat, double& lon) const {
        lat = lat0 + N / GEO_R * 180.0 / M_PI;
        lon = lon0 + (cos0 > 1e-9 ? E / (GEO_R * cos0) * 180.0 / M_PI : 0);
        if (lon > 180) lon -= 360; else if (lon <= -180) lon += 360;
    }
};

/** Kameraformel (Abschnitt 5.3): lokale Differenz zum Kamerapunkt -> Bildpunkt; theta in Grad, s in m/px. */
inline void geoScreen(double dE, double dN, double thetaDeg, double s, double ax, double ay, double& x, double& y) {
    double t = thetaDeg * M_PI / 180.0, c = std::cos(t), si = std::sin(t);
    x = ax + (dE * c - dN * si) / s;
    y = ay - (dE * si + dN * c) / s;
}

/** Grosskreisabstand (Haversine) in m. */
double geoDist(double lat1, double lon1, double lat2, double lon2);

/** Eingangsmessung (Archiv aus Java oder Live-Ring). flags: GI_BREAK = Unterbrechung/Fortsetzung/ungueltige Zeile davor. */
enum { GI_BREAK = 1, GI_RESUME = 2, GI_CONT = 4 };   // GI_CONT: ausgeduennte lange Archive – lueckenlos zum vorigen Punkt (Java prueft 3 s)
struct GeoIn { int32_t ms; double lat, lon; float kmh, course, acc; uint8_t flags; };

/** Ein gezeichneter Punkt der Spur (lokale Meter). */
struct GeoPt { float e, n, kmh, course; int32_t ms; };

/** Abschnittsweise Spur einer Fahrt. */
struct GeoTrack {
    std::vector<GeoPt> pts;                 // alle beibehaltenen Punkte, abschnittsweise
    std::vector<int> segStart;              // Beginn je Abschnitt (aufsteigend), Ende = naechster Beginn bzw. pts.size()
    int suppressed = 0;                     // als Ausreisser verworfene Punkte (nicht in Huelle und Spur)
    int dupes = 0;                          // gleicher Zeitstempel oder deckungsgleiche Wiederholung (zusammengefasst)
    int fixes = 0;                          // gueltige Messungen mit eigener Fixzeit (vor dem Zusammenfassen)
    double gpsLenM = 0;                     // Summe der Grosskreisabstaende verbundener Paare
    float minE = 0, maxE = 0, minN = 0, maxN = 0;   // Huelle (nur bei pts nicht leer)
    int32_t firstMs = -1, lastMs = -1;
    bool resume = false;                    // Fortsetzung / Unterbrechung in den Daten
    int segments() const { return (int)segStart.size(); }
    int segEnd(int s) const { return s + 1 < (int)segStart.size() ? segStart[s + 1] : (int)pts.size(); }
    float spanE() const { return pts.empty() ? 0 : maxE - minE; }
    float spanN() const { return pts.empty() ? 0 : maxN - minN; }
};

/** Plausibilitaetsgrenze fuer einen Sprung (konservative Anzeigegrenze). */
inline bool geoJump(double dM, int64_t dtMs) { return dM > 100.0 * (double)std::max<int64_t>(0, dtMs) / 1000.0 + 30.0; }

/**
 * Spur aus Messungen (zeitlich geordnet, nur gueltige Positionen; GI_BREAK markiert ungueltige Zwischensaetze,
 * Unterbrechungen und Fortsetzungen). Projektion ueber plane.
 */
GeoTrack geoBuild(const std::vector<GeoIn>& in, const LocalPlane& plane);

/** Mitte der gueltigen Positionen (Ursprung der lokalen Ebene); false ohne Position. */
bool geoCenter(const std::vector<GeoIn>& in, double& lat, double& lon);

/** Befund der Spur fuer Zoom und Kurzinfo. */
enum GeoKind { GK_NONE = 0, GK_REGULAR, GK_SHORT, GK_PARTIAL, GK_SINGLE, GK_ENDPOINTS };
struct GeoInfo {
    GeoKind kind = GK_NONE;
    bool partial = false, discrepancy = false, roundTrip = false, missingStart = false, missingEnd = false;
    int gaps = 0;                           // innere Unterbrechungen (Anfang/Ende nicht doppelt)
    double gpsLenM = 0;
    std::string label;                      // "GPS-Teilspur · 620 m", "Kurze GPS-Spur · 80 m", "2 GPS-Lücken · 8,4 km erfasst" ...
};
/**
 * durMs < 0 = unbekannt; totalKm < 0 = keine unabhaengige Gesamtstrecke; live = laufende Fahrt (nur verstrichene Zeit);
 * damaged = Teilarchiv; endpointsOnly = nur bestaetigte Endpunkte aus der Zusammenfassung.
 */
GeoInfo geoClassify(const GeoTrack& t, int64_t durMs, double totalKm, bool live, bool damaged, bool endpointsOnly);

/** Laengen-/Entfernungstext mit Dezimalkomma: "80 m", "620 m", "8,4 km", "32 km". */
std::string geoLen(double m);

// ---------------------------------------------------------------- Tempolegende
/** Stufe 0..3 (0–29, 30–59, 60–99, 100+), 4 = ohne Wert (NaN/negativ). */
int geoSpeedBucket(float kmh);
uint32_t geoSpeedColor(int bucket, bool night);
/** 2.21: aktive Legendenzelle = Klasse des angezeigten ganzzahligen GPS-Tempos; -1 ohne gueltiges Tempo (nie "ohne Wert"). */
int geoLegendActive(float gpsKmh);

// ---------------------------------------------------------------- Massstab
/** Groesster Wert aus 1, 2, 5 × 10^n m mit hoechstens maxPx Laenge bei mPerPx; Laenge in px und Text ("100 m", "2 km"). */
struct GeoBar { double meters = 0; float px = 0; std::string text; };
GeoBar geoScaleBar(double mPerPx, float maxPx);

// ---------------------------------------------------------------- Archiv-Kamera (Norden oben)
/** Freihalteflaeche im Kartenbild (Displaypixel, relativ zur Kartenflaeche). */
struct GeoRect { float l, t, r, b; };
struct GeoView { double cE = 0, cN = 0, s = 1.25; bool ok = false; };
/**
 * Archiv-Ausschnitt fuer W × H Displaypixel: Fit auf die Huelle aller Abschnitte (hoechstens 76 % W / 72 % H, seitlich 32,
 * oben/unten 48 px frei), Mindestmassstab je Befund, danach Verdraengung gegen belegte Flaechen (+12 px).
 */
GeoView geoArchiveView(const GeoTrack& t, const GeoInfo& info, float W, float H, const std::vector<GeoRect>& occupied);
/** Listenminiatur: m/px fuer eine Kante w × h (Displaypixel) und Huelle ext (m), partial = Teilspur. */
double geoThumbScale(double spanE, double spanN, float w, float h, bool partial);

// ---------------------------------------------------------------- Live-Kamera
struct LiveFix { int64_t at; float e, n, kmh, course, courseAcc, acc; };
class LiveCam {
  public:
    // Ergebnis je Bild
    double camE = 0, camN = 0;              // Kamerapunkt (= angezeigte Position)
    // v2.19 Nachtrag (Vorgabe Chris): Die Karte ist immer nach Norden ausgerichtet und dreht sich in keinem Zustand;
    // nur der Pfeil dreht sich ("Minimap von oben"). theta bleibt deshalb fest 0, der Anker sitzt mittig.
    float theta = 0;                        // Kartenkurs: immer Norden oben, wird nie gesetzt (Nordnadel = -theta = 0)
    double s = 1.25;                        // m je Displaypixel
    float anchorY = 0.5f;                   // Ankerhoehe als Anteil der Weltflaeche (Fahrzeug mittig)
    bool hasPos = false, arrow = false;     // Pfeil nur bei gesichertem Kurs
    float markerDeg = 0;                    // Pfeilwinkel auf dem Bild = geglaetteter Kurs (Nord im Uhrzeigersinn)
    bool moving = false;                    // laeuft eine Nachfuehrung/Drehung/Zoom (naechstes Bild noetig)
    double density = 1;                     // Gegend-Faktor (0,85 / 1 / 1,25)
    bool calm = false;                      // "Bewegung reduzieren": Norden oben, keine Animation

    void reset();
    /** Neuer gueltiger Fix (Zeit in ms, monoton). */
    void fix(const LiveFix& f);
    /** Kein frischer Fix: Ansicht halten (Pfeil -> Ring). */
    void lost() { arrow = false; holding = true; }
    /** Strassendichte (km/km²) im 800 × 800 m Umfeld, good = gut belegt ohne Leseluecke. */
    void densityEval(double kmPerKm2, bool good, int64_t now, double e, double n);
    /** Neue Kamera direkt aufsetzen (Oeffnen, Wiederempfang): Position, Pfeilwinkel und Zielmassstab ohne Animation. */
    void settle(int64_t now);
    /** Fortschreiben bis now (ms). */
    void step(int64_t now);
    /** Zielstufe aus robustem Tempo (Test). */
    static double levelFor(double kmh, double cur);

  private:
    std::vector<LiveFix> hist;              // letzte Fixe (hoechstens 8)
    double fromE = 0, fromN = 0, toE = 0, toN = 0; int64_t moveT0 = 0, moveDur = 0;
    double ancE = 0, ancN = 0;              // Stillstandspuffer
    float thetaTarget = 0; bool thetaSet = false; int movingFixes = 0; int64_t lastStep = 0;
    double sTarget = 1.25, sFrom = 1.25, sTo = 1.25, reqLevel = 1.25; int64_t reqSince = 0, zoomT0 = 0;
    int64_t densAt = 0; double densE = 0, densN = 0, densCand = 1; int densAgree = 0;
    bool holding = false, standing = true, turning = false, zoomInit = false;
    double wantPend = 1.25; int64_t wantSince = 0;
};

/**
 * Notstufe der Karte (nur Render-Thread). v2.19-Nachtrag (Vorgabe Chris: volle Optik, volle Effekte, kein Ruckeln, keine
 * Hitze): Es gibt keinen Abbau nach Zeichenzeit und nie weniger Effekte oder Bilder/s. Nur wenn Android das Geraet als
 * ernst ueberhitzt meldet (PowerManager.THERMAL_STATUS_SEVERE = 3, das System drosselt dann ohnehin), entfallen die
 * feinen Strassen; ab CRITICAL (4) zeigt die Karte nur die massstaebliche GPS-Spur ohne Kachelauftraege.
 * Unbekannter Status (-1) und 0..2 = volle Karte.
 */
struct MapLoad {
    int thermal = 0;
    int eff() const { return thermal >= 4 ? 2 : thermal == 3 ? 1 : 0; }
};

/** Douglas-Peucker auf [a, b) (Toleranz in m); behaelt Endpunkte und Farbwechsel. Ergebnis: Indizes. */
void geoSimplify(const std::vector<GeoPt>& p, int a, int b, float tol, std::vector<int>& out);
/** 2.21: Klasse der Originalkante i -> i+1 aus dem Mittel zweier gueltiger Tempi (fehlt eins: 4 = ohne Wert). */
int geoEdgeClass(const std::vector<GeoPt>& p, int i);
/**
 * 2.21 (Pflichtkorrektur Astra §4): Klasse je verkuerzter Kante keep[q] -> keep[q+1] = Klasse der ersten Originalkante an
 * keep[q] (nie ein neues Mittel der Endpunkte). Tragen uebersprungene Kanten eine andere Klasse, wird an der Wechselstelle
 * geteilt (keep erhaelt dann zusaetzliche Indizes). cls hat keep.size() - 1 Eintraege.
 */
void geoKeptClasses(const std::vector<GeoPt>& p, std::vector<int>& keep, std::vector<int>& cls);

}  // namespace k706
