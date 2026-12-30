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
    float theta = 0;                        // Kartenkurs (Grad, Nord im Uhrzeigersinn); Nordnadel = -theta
    double s = 1.25;                        // m je Displaypixel
    float anchorY = 0.64f;                  // Ankerhoehe als Anteil der Weltflaeche
    bool hasPos = false, arrow = false;     // Pfeil nur bei gesichertem Kurs
    float markerDeg = 0;                    // Pfeilwinkel relativ zur Karte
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
    /** Neue Kamera direkt aufsetzen (Oeffnen, Wiederempfang): Position, Winkel und Zielmassstab ohne Animation. */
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
    bool holding = false, standing = true, rotating = false, zoomInit = false;
    double wantPend = 1.25; int64_t wantSince = 0;
    float anchorFrom = 0.5f, anchorTo = 0.5f; int64_t anchorT0 = 0;
};

/**
 * Abschnitt 8 "Abstieg bei Last" (nur Render-Thread). Gezaehlt werden nur aktive Live-Bilder der Karte (Archiv und
 * Stillstand zeichnen nicht dauernd). Fenster 120 Bilder; zwei Fenster in Folge mit p95 > 0,75 ms -> eine Stufe tiefer.
 * Thermik (PowerManager-Status) setzt eine Mindeststufe (2 -> 1, 3 -> 2, >= 4 -> 3), unbekannt zaehlt nicht.
 * Zuruecknehmen erst nach 30 s Reserve (p95 <= 0,5 ms in jedem Fenster), danach hoechstens eine Stufe je 10 s.
 *   0 voll · 1 ohne Schmuck/Blenden, 15 Hz · 2 ohne feine Strassen, Nordansicht (ruhig auslaufend), 10 Hz ·
 *   3 nur massstaebliche GPS-Spur, Bild je Fix.
 */
struct MapLoad {
    static const int WINDOW = 120;
    static constexpr float P95_US = 750.f, RESERVE_US = 500.f;
    static const int64_t RESERVE_MS = 30000, STEP_MS = 10000;
    int level = 0, over = 0, thermal = 0;
    int64_t reserveSince = 0, changedAt = 0;
    std::vector<float> win;
    /** Aktive Bildzeit der Karte in µs. */
    void frame(float us, int64_t now);
    /** Wirksame Stufe (Last- und Thermikstufe). */
    int eff() const;
    /** Bildabstand fuer bewegte Live-Bilder (ms). */
    int frameMs() const { int e = eff(); return e >= 3 ? 1000 : e == 2 ? 100 : e == 1 ? 66 : 50; }
};

/** Douglas-Peucker auf [a, b) (Toleranz in m); behaelt Endpunkte und Farbwechsel. Ergebnis: Indizes. */
void geoSimplify(const std::vector<GeoPt>& p, int a, int b, float tol, std::vector<int>& out);

}  // namespace k706
