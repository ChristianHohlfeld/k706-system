// 2.22: Draufsicht fuer Minimap und Vollbildkarte aus denselben Kartenkacheln wie die 3D-Fahrt (OpenMapTiles, z14).
// Liest den Zwischenspeicher der 3D-Fahrt (<ordner>/omt/14/<x>/<y>.mvt): Was die 3D-Welt geladen hat, zeigt die Karte von
// oben. Fehlt eine Kachel und gibt der Aufrufer einen Abruf mit, holt derselbe begrenzte Kachelcache (64 MiB, nur
// tiles.openfreemap.org) sie nach – der Abruf selbst entscheidet, ob Netz erlaubt ist (Schalter 3D-Fahrt, Pause, Waerme).
// Diese Datei kennt keine Engine-Typen (die App ist C++17).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace draufsicht {
// Art je Ecke, in Zeichenreihenfolge (unten zuerst).
enum Art : uint8_t { WASSER = 0, GRUEN = 1, WEG = 2, STRASSE = 3, HAUPT = 4, HAUS = 5, ARTEN = 6 };
struct Kachel {
    int z = 14, x = 0, y = 0;
    bool da = false;                 // false: Kachel liegt (noch) nicht im Zwischenspeicher
    std::vector<float> xy;           // Dreiecke: Ost, -Nord in m der lokalen Ebene (Ursprung lat0/lon0), je Ecke 2 Werte
    std::vector<uint8_t> art;        // je Ecke eine Art
    uint32_t start[ARTEN + 1] = {};  // erste Ecke je Art (art ist sortiert), start[ARTEN] = Eckenzahl
    // Sichtbarkeitsauswahl (Leistung: nie die ganze Kachel zeichnen): je Art ZELLEN x ZELLEN Zellen in Zeilen von Nord nach
    // Sued, danach ein Fach fuer Dreiecke, die groesser als eine Zelle sind (immer zeichnen). zelle[art * FAECHER + fach] =
    // erste Ecke des Fachs, das naechste Feld ist sein Ende; letzter Eintrag = Eckenzahl.
    std::vector<uint32_t> zelle;
    int haeuser = 0, wege = 0;
    float l = 0, t = 0, r = 0, b = 0;   // Rechteck der Kachel in derselben Ebene (Ost, -Nord)
};
// Zoomstufen (2.22.1): ZOOM ist die feinste (Gebaeude, dieselbe wie die 3D-Fahrt). Fuer weite Ausschnitte nimmt die Karte
// groebere Kacheln desselben Dienstes (weniger Kacheln, weniger Dreiecke, keine Gebaeude); Strassen sind dort breiter gebaut,
// damit sie im weiten Massstab sichtbar bleiben (breite()).
constexpr int ZOOM = 14, ZOOM_GROB = 12;
constexpr int ZELLEN = 32, FAECHER = ZELLEN * ZELLEN + 1;
/** Faktor der Strassenbreiten einer Stufe gegenueber ZOOM. */
constexpr float breite(int z) { return z >= 14 ? 1.f : z == 13 ? 1.7f : 2.7f; }
void nummer(double lat, double lon, int z, int& x, int& y);
/** Rechteck einer Kachel in der Ebene (Ost, -Nord), ohne Dateizugriff. */
void rechteck(int z, int x, int y, double lat0, double lon0, double radius, float& l, float& t, float& r, float& b);
using Holen = std::function<int(const std::string& url, std::vector<uint8_t>& body, uint64_t& bytes)>;
/** Ergebnis von lesen(): DA = Kachel gelesen; FEHLT = nicht im Zwischenspeicher (ohne Abruf gefragt); NETZ = Abruf kam nicht
 *  zustande (keine Verbindung, nicht erlaubt); ABGELEHNT = Dienst liefert die Kachel nicht oder sie ist beschaedigt. */
enum Stand : uint8_t { DA = 0, FEHLT = 1, NETZ = 2, ABGELEHNT = 3 };
/** radius: Erdradius der Ebene des Aufrufers. holen leer = nur Datei (nie Netz). Nie im GL-Thread aufrufen. Reine Dateizugriffe
 *  und Abrufe sind je fuer sich serialisiert; ein langsamer Abruf haelt das Lesen aus dem Zwischenspeicher nicht auf. */
Stand lesen(const std::string& ordner, int z, int x, int y, double lat0, double lon0, double radius, const Holen& holen, Kachel& out);
/** 2.22.2: Mittellinien der befahrbaren Strassen einer z14-Kachel fuer die Ortung (ortung.h), am Kachelrand abgeschnitten. */
struct Linie {
    std::vector<double> en;          // Ost, Nord in m der lokalen Ebene, je Ecke 2 Werte
    uint8_t klasse = 5;              // 0 Autobahn, 1 Schnellstrasse, 2-4 Haupt- und Nebenstrassen, 5 Ortsstrasse, 6 Zufahrt, 7 Feldweg
    int8_t einbahn = 0;              // 1 in Zeichenrichtung, -1 dagegen, 0 beide Richtungen
    uint8_t ebene = 0;               // 0 Boden, 1 Bruecke, 2 Tunnel
};
/** Nur aus dem Zwischenspeicher (nie Netz), nie im GL-Thread. FEHLT = Kachel liegt (noch) nicht dort. */
Stand strassen(const std::string& ordner, int x, int y, double lat0, double lon0, double radius, std::vector<Linie>& out);
/** Waechst mit jeder Datei, die dieser Prozess in einen Kachel-Zwischenspeicher fertig geschrieben hat (Welt-Lader und Karte).
 *  Unveraendert = eine eben noch fehlende Kachel fehlt weiterhin; erneutes Nachsehen waere vergeblich. */
uint64_t cache_stand();
/** 2.22.1 (B6): waechst, wenn eine Kachel, die ein Lader vergeblich geholt hat, durch einen anderen in den Zwischenspeicher kam. */
uint64_t nachgekommen();
}  // namespace draufsicht
