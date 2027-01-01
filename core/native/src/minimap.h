// 2.21 Minimap im Fahr-Dashboard und Vollbildkarte (Astra „K706-Minimap-Claude.md“, 30.12.2026).
//  - Genau zwei Ansichten: Minimap in HOME (fest im Instrumentensatz) und die grosse Kartenansicht (Painter::MAP).
//    Ein einziger Umschalter verbindet beide; Mittelpunkt C und Massstab k bleiben beim Wechsel erhalten.
//  - Kamera: Bild(F) = P + D(w) · (F − C) / k (k in m je RP). 2.22.1 (Chris 01.01.2027: „Kartenorientierung stimmt nicht“,
//    „bleibt stehen“): Oben ist die Fahrtrichtung w, das Auto steht fest in P und zeigt nach oben. C und w folgen dem
//    angezeigten Standort und Kurs in jedem Bild; bis dahin stand C zwischen zwei Standorten und sprang dann nach (Norden oben).
//    Im Stand bleibt die letzte Fahrtrichtung, ganz ohne Kurs ist Norden oben. Wer die Karte von Hand verschiebt, behaelt
//    Ausschnitt und Drehung, bis die Karte zurueckfindet (RUECK_MS) oder zum Tipp auf „Auto“.
//    Ungenaue Fixe (> 50 m oder ohne Angabe) und der letzte bekannte Standort zaehlen als Rueckfall, solange kein genauer
//    frischer Fix da ist: „GPS fehlt“ steht nur, wenn es gar keinen Standort gibt.
//  - Strassen aus dem vorhandenen Offline-Index (MapService, gleiche Grenzen wie die Streckenkarte). Keine Route, keine Suche,
//    keine Namen – dafuer gibt es (noch) keine Daten. Nichts wird vorgetaeuscht.
//  - Standort nur im RAM (juengster Fix), keine Datei, kein Log, keine Uebermittlung.
#pragma once
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>
#include "gfx.h"
#include "mapstyle.h"
#include "osmmap.h"
#include "topmap.h"
#include "tripgeo.h"

namespace k706 {

/** Juengster Standort (Java-GPS-Rueckruf schreibt, Render-Thread liest). at = elapsedRealtime des Fixes. */
struct HomePos { int64_t at = 0; double lat = NAN, lon = NAN; float kmh = -1, course = -1, acc = -1; uint64_t seq = 0; };
void homePosSet(int64_t fixAt, double lat, double lon, float kmh, float course, float acc);
HomePos homePos();
void homePosReset();                         // Tests

/** Kartenkamera. Einheiten: Bild in RP (1024er Raster), Welt in m der lokalen Ebene, Drehung w in Grad (0 = Norden oben). */
struct MiniCam {
    LocalPlane plane;
    double cE = 0, cN = 0, k = 2.0;          // Stadtstart 1,5 m je RP (Vorgabe)
    double w = 0, co = 1, si = 0;            // Richtung, die oben liegt (Grad von Nord im Uhrzeigersinn), und ihr Kosinus/Sinus
    bool set = false, user = false;
    bool frei = false;                       // 2.21.1: von Hand verschoben -> folgt dem Fahrzeug erst wieder nach dem Tipp auf „Auto“
    uint32_t rev = 1;
    static constexpr double KMIN = 0.4, KMAX = 16.0;          // m je RP (Stadt bis Ueberland); 2.22: 16 statt 32, die Karte bleibt lesbar
    // 2.22: Nach Pinch/Verschieben bleibt der gewaehlte Ausschnitt. In HOME findet die Karte RUECK_MS nach der letzten Geste
    // von selbst zum Auto zurueck und gleitet dabei GLEIT_MS; im Vollbild bleibt sie bis zum Tipp auf das Fadenkreuz/„Auto“.
    // 2.22.1: in der Fahrt findet sie auch dort zurueck (RUECK_FAHRT_MS), sonst bliebe sie stehen, waehrend das Auto wegfaehrt.
    static constexpr int64_t RUECK_MS = 8000, RUECK_FAHRT_MS = 20000, GLEIT_MS = 450;
    static constexpr double HAUS_K = 6.0;                     // Gebaeude bis zu diesem Massstab (darueber waeren sie kleiner als 1 Bildpunkt)
    int64_t handAt = 0;                      // uptime der letzten Geste
    bool gleitet = false; int64_t gleitT0 = 0; double gleitE = 0, gleitN = 0, gleitW = 0;
    void drehe(double grad) { if (grad == w) return; w = grad; co = std::cos(grad * M_PI / 180); si = std::sin(grad * M_PI / 180); rev++; }
    /** Bildweg (RP, y nach unten) -> Weltweg (Ost, Nord in m). */
    void weg(double dx, double dy, double& e, double& n) const { e = (dx * co - dy * si) * k; n = (-dx * si - dy * co) * k; }
    /** Welt -> Bild (RP) mit Projektionsmitte (px, py) in RP. */
    void toView(double e, double n, double px, double py, double& x, double& y) const { const double de = e - cE, dn = n - cN; x = px + (de * co - dn * si) / k; y = py - (de * si + dn * co) / k; }
    void toWorld(double x, double y, double px, double py, double& e, double& n) const { weg(x - px, y - py, e, n); e += cE; n += cN; }
    void center(double e, double n) { cE = e; cN = n; rev++; }
};

/** Pinch nach Vorgabe §3: A = C0 + (M0 − P)·k0; k = clamp(k0·d0/d); C = A − (M − P)·k. Masse in RP. */
struct MiniPinch {
    bool on = false;
    double aE = 0, aN = 0, k0 = 1, d0 = 1;
    void start(const MiniCam& c, double mx, double my, double d, double px, double py);
    bool move(MiniCam& c, double mx, double my, double d, double px, double py) const;   // false = ungueltiger Abstand (< 6 RP)
};

/** Rahmen einer Ansicht in 1280er Seitenpixeln (alle Masse der Vorgabe × 1,25). */
struct MiniFrame {
    int fam = 0; bool big = false;
    float l = 0, t = 0, r = 0, b = 0;        // umschliessendes Rechteck
    Path clip;                               // Kartenform
    float px = 0, py = 0;                    // Projektionsmitte P
    float tx = 0, ty = 0, tw = 0;            // Umschalter (Mitte, sichtbare Kante); Treffer 70 × 70
    float nx = 0, ny = 0, nr = 0;            // Nordmarke
    float oL = 0, oT = 0, oR = 0, oB = 0, osm = 0;   // Quellenzeile (deckendes Feld, Schriftgroesse)
    float mk = 0.68f;                        // Markermassstab
    float inset = 30;                        // Randabstand fuer die Fahrzeugmarke (Markenradius)
};
const MiniFrame& miniFrame(int fam, bool big);
/** 2.22: Palette und Formfamilie der Vollbildkarte aus dem Cockpit-Theme (siehe minimap.cpp). */
MapLook kartenLook(int fam, bool night);
int kartenStil(int fam);
bool miniInside(const MiniFrame& f, float x, float y);   // Punkt in der Kartenform (Seitenpixel)
/** Kleinster Winkel von a nach b (Grad, −180 … 180). */
inline double winkelWeg(double a, double b) { return std::remainder(b - a, 360.0); }
/** Umkreis des Rechtecks um (px, py): so weit reicht das Kartenfenster bei jeder Drehung. */
inline float umkreis(float l, float t, float r, float b, float px, float py) {
    return std::ceil((float)std::hypot(std::max(px - l, r - px), std::max(py - t, b - py)));
}

/** 2.22.1 Was ein Kartenbild zeigen soll: Kartenfenster und Kamera, Inhalt und Farben. */
struct KartenSicht {
    float l = 0, t = 0, r = 0, b = 0, px = 0, py = 0;    // Kartenfenster und Projektionsmitte (Seitenpixel)
    double cE = 0, cN = 0, k = 1, w = 0;                  // Kamera (k in m je RP, w = Richtung oben in Grad)
    float u = 0;                                          // Umkreis des Kartenfensters um die Projektionsmitte: reicht fuer jede Drehung
    bool ruht = false;                                    // Kamera steht und Norden ist oben: auf ganze Displaypixel legen
    float rand = 64;                                      // Verschieberand ringsum (Seitenpixel)
    uint32_t grund = 0;                                   // Grundfarbe des Bilds; 0 = durchsichtig (der Aufrufer zeichnet den Grund)
    uint32_t farbe[draufsicht::ARTEN] = {}; bool haeuser = true; int zoom = draufsicht::ZOOM;
    const std::vector<TopService::Tile>* kacheln = nullptr; const std::vector<TopRect>* luecken = nullptr;
    uint64_t key = 0;                                     // Inhalt (Kacheln, Stufe, Farben)
    uint64_t stil = 0;                                    // Farben und Ebene: gleiches stil = vorhandenes Bild laesst sich nachfuehren
    uint64_t ebene = 0;                                   // Theme und Ebene ohne Ansicht: kleine Karte und Vollbild koennen einander vertreten
    int kanal = 0;                                        // TopService-Kanal
    bool laedt = false;                                   // es werden noch Kacheln gelesen oder geholt
    bool sofort = false;                                  // ganzes Bild in einem Zug bauen (Tests, Host-Bilder)
};
/** 2.22.1 Kartenbild mit Verschieberand (Draufsicht aus Kacheln). Der Worker rechnet die Ecken; der Zeichenpfad baut daraus je
 *  Bild einen Streifen in das Zeichenziel und tauscht am Ende die Farbtextur mit der sichtbaren (H3: kein Bild traegt den
 *  ganzen Neuaufbau). Das sichtbare Bild wird der Kamera nachgefuehrt: verschoben, gedreht, bei anderem Massstab gestreckt.
 *  Es ist immer nach Norden gebaut und reicht fuer jede Drehung (Umkreis des Kartenfensters), Drehen kostet keinen Neuaufbau.
 *  Kleine Karte und Vollbildkarte haben je ein eigenes Bild, das beim Wechsel stehen bleibt (B1, B3: kein leerer Rahmen, kein
 *  Neubau beim erneuten Oeffnen). Hat eine Ansicht noch keines, vertritt es das Bild der anderen, und die fertigen Streifen
 *  erscheinen sofort darueber. Gibt es gar kein brauchbares Bild (Start, anderes Theme), entsteht es im selben Bild in einem
 *  Zeichenaufruf. */
struct KartenBild {
    TexRef ziel, vorn; bool da = false;                   // Zeichenziel (Aufbau) und sichtbares Bild
    double E = 0, N = 0, K = 0; uint64_t key = 0, stil = 0;   // Kamera und Inhalt des sichtbaren Bilds
    float tl = 0, tt = 0, tr = 0, tb = 0;                 // Rechteck des Bilds in Seitenpixeln (aktuelles Kartenfenster)
    float ol = 0, ot = 0, orr = 0, ob = 0;                // dasselbe gegen die Projektionsmitte (gilt auch in der anderen Ansicht)
    uint64_t ebene = 0; int kacheln = 0;                  // Theme und Ebene, Zahl der Kacheln des sichtbaren Bilds
    std::shared_ptr<const TopBild> bau; int bauStreifen = 0; uint64_t bauStil = 0;   // Bild im Aufbau
    uint64_t nr = 0, jobKey = 0; double jobE = 0, jobN = 0, jobK = 0;
    float dx = 0, dy = 0;                                 // Versatz des sichtbaren Bilds (Seitenpixel)
    double zE = 0, zN = 0; int64_t haltBis = 0;           // Kamera des letzten Aufrufs; bis dahin steht das Bild nach einem Sprung (B5)
    // Diagnose: fertige Bilder, gezeichnete Streifen, Ecken des letzten und des groessten Streifens, Zeiten des letzten Streifens
    int builds = 0, streifen = 0, ecken = 0, eckenMax = 0; float kopieMs = 0, glMs = 0;
    /** Nur das sichtbare Bild behalten: Zeichenziel (Mehrfachproben, Tiefe) und angefangener Aufbau gehen weg. */
    void sparen() { ziel.reset(); bau.reset(); bauStreifen = 0; jobKey = 0; if (!da) vorn.reset(); }
    void resetGl() { ziel.reset(); vorn.reset(); da = false; ebene = 0; kacheln = 0; bau.reset(); bauStreifen = 0; nr = 0; jobKey = 0; key = 0; stil = 0; dx = dy = 0; haltBis = 0; }
};

/** Zustand von Minimap und Vollbildkarte (nur Render-Thread). Eine Kamera, eine Kartendarstellung. */
struct MiniState {
    MiniCam cam;
    // Fahrzeug (angezeigte Lage interpoliert zwischen qualifizierten Fixen, nie ueber den juengsten hinaus)
    uint64_t seenSeq = 0; int64_t fixAt = 0;
    int64_t genauAt = 0;                                  // 2.21.1: Messzeit des letzten genauen Fixes (<= 50 m), 0 = noch keiner
    bool hasPos = false;
    double fromE = 0, fromN = 0, toE = 0, toN = 0; int64_t moveT0 = 0; float moveDur = 0, abstandVor = 0;
    // Kurs: dreht wie der Standort gleichmaessig zwischen zwei Fixen (courseFrom -> courseTarget in courseDur)
    float course = 0, courseFrom = 0, courseTarget = 0, courseDur = 0; bool courseOk = false; int64_t courseT = 0;
    float gegenKurs = -1;                                 // einzelner Kurs in Gegenrichtung: gilt erst mit dem naechsten
    bool sehneDa = false; double sehneE = 0, sehneN = 0;  // letzter Ort fuer den Kurs aus der Bewegung (Fixe ohne Kursangabe)
    // 2.22.1: Ein Fix braucht GLEIT_ANTEIL seines Abstands bis zur Anzeige. Mit 1,0 (bis 2.22.0: hoechstens 950 ms) stand die
    // Karte jede Sekunde, sobald der naechste Fix spaeter kam; so ueberbrueckt sie ueblichen Verzug ohne Halt und ohne Schaetzung.
    // 2.22.1: Erst ohne Fix seit ALT_MS gilt der Standort als alt (Ring, „Letzter Standort“, kein Kompass, Karte springt zum naechsten
    // Fix). Bis 2.22.0 waren es 3 s: Kamen Fixe alle 4 bis 5 s, schalteten Pfeil, Ring, Zeile und Kompass mit jedem Fix hin und her.
    static constexpr int64_t ALT_MS = 10000;
    bool alt(int64_t now) const { return now - fixAt > ALT_MS; }
    static constexpr float GLEIT_ANTEIL = 1.3f, KURS_RUHE = 2.f;   // Kurs: kleinere Aenderungen (Messrauschen) drehen nichts
    /** Angezeigte Lage des Autos: zwischen den Fixen interpoliert, nie ueber den juengsten hinaus. */
    void ort(int64_t jetzt, double& e, double& n) const {
        const double a = moveDur > 0 ? (double)(jetzt - moveT0) / moveDur : 1.0;
        if (a >= 1) { e = toE; n = toN; return; }
        e = fromE + (toE - fromE) * std::max(0.0, a); n = fromN + (toN - fromN) * std::max(0.0, a);
    }
    bool faehrt(int64_t jetzt) const { return hasPos && moveDur > 0 && jetzt < moveT0 + (int64_t)moveDur; }
    bool dreht(int64_t jetzt) const { return courseOk && courseDur > 0 && jetzt < courseT + (int64_t)courseDur; }
    float kmh = -1;
    // Strassen
    std::shared_ptr<const MapMesh> mesh; MapReq req; bool reqValid = false; uint64_t reqIndexGen = 0, genFloor = 0;
    int mapLv = 0;                                        // Notstufe (nur echte Ueberhitzung): 1 ohne feine, 2 ohne Strassen
    std::vector<uint32_t> argb; const MapMesh* argbFor = nullptr; uint32_t argbKey = 0;
    // Ruhebild (Karte ohne Fahrzeug) als Textur: Vollbild samt Rahmen und Bedienung; kleine Karte ohne Kacheln
    TexRef tex; uint64_t texKey = 0; float tl = 0, tt = 0, tr = 0, tb = 0;
    // 2.22 (Leistung): Das Ruhebild der kleinen Karte traegt ringsum RAND Seitenpixel mehr als das Kartenfenster. Faehrt die
    // Karte dem Auto nach, wird es nur verschoben; neu gebaut wird erst, wenn der Rand aufgebraucht ist.
    static constexpr float RAND = 64;
    double texE = 0, texN = 0, texK = 0; float texDx = 0, texDy = 0;
    TexRef grid; uint32_t gridKey = 0;
    int texBuilds = 0, meshReqs = 0;
    // 2.22 Draufsicht: Kacheln im Ausschnitt (Gebaeude, Strassen, Wasser, Gruen), Farben je Theme. 2.22.1: topZoom ist die
    // Stufe des Ausschnitts, topLuecken die Rechtecke der dort noch fehlenden Kacheln (Ersatz aus der anderen Stufe fuellt sie).
    std::vector<TopService::Tile> top; int topMissing = 0; int64_t stepNext = INT64_MAX;
    std::vector<TopRect> topLuecken; int topZoom = draufsicht::ZOOM; bool topLaedt = false;
    // Kartenbilder: kleine Karte und Vollbild. Der Worker rechnet die Ecken, der Zeichenpfad baut je Bild einen Streifen.
    KartenBild bild, gross;
    std::vector<GfxVertex> roh;                           // Arbeitsspeicher fuer direkt gezeichnete Ecken (Vollbild, Tests)
    // Gesten
    MiniPinch pinch; bool panning = false, panArmed = false; double panE = 0, panN = 0; float panX = 0, panY = 0;
    bool edgeShown = false, edgeLatched = false; float edgeX = 0, edgeY = 0;   // Randmarke „Auto“ (Seitenpixel)
    // Wechsel HOME <-> Vollbild (150 ms)
    int64_t switchT0 = 0; bool switchOpen = false; float switchFrom = 0;
    // 2.22.1 (M2): alles, was am verlorenen Bild haengt, geht mit – auch Auftrag und Bildnummer, sonst bliebe die Karte bei
    // unveraendertem Inhalt leer, bis sich etwas aendert.
    void resetGl() { tex.reset(); texKey = 0; grid.reset(); gridKey = 0; bild.resetGl(); gross.resetGl(); }
    /** Cockpit verborgen: Was zu sehen war, bleibt samt Ruhebild – das erste Bild nach dem Wiederanzeigen baut nichts neu.
     *  Nur das Bild der Vollbildkarte geht weg, wenn sie nicht offen war. Bestellte Bilder sind verworfen (TopService::ruhen). */
    void verborgen(bool vollbild) { if (!vollbild) gross.resetGl(); bild.jobKey = gross.jobKey = 0; }
    /** HOME verlassen (Einstellungen, Fahrtenbuch): nur das Bild der kleinen Karte bleibt fuer den Rueckweg. */
    void sparen() { tex.reset(); texKey = 0; gross.resetGl(); bild.sparen(); }
    bool topDa() const { return !top.empty(); }
};

}  // namespace k706
