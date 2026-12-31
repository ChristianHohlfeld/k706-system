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
enum Art : uint8_t { WASSER = 0, GRUEN = 1, WEG = 2, STRASSE = 3, HAUPT = 4, HAUS = 5, KANTE = 6, ARTEN = 7 };
struct Kachel {
    int x = 0, y = 0;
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
constexpr int ZOOM = 14;
constexpr int ZELLEN = 32, FAECHER = ZELLEN * ZELLEN + 1;
void nummer(double lat, double lon, int& x, int& y);
/** Rechteck einer Kachel in der Ebene (Ost, -Nord), ohne Dateizugriff. */
void rechteck(int x, int y, double lat0, double lon0, double radius, float& l, float& t, float& r, float& b);
using Holen = std::function<int(const std::string& url, std::vector<uint8_t>& body, uint64_t& bytes)>;
/** @return false bei beschaedigter Kachel (out.da = false). radius: Erdradius der Ebene des Aufrufers. holen leer = nur Datei.
 *  Nie im GL-Thread aufrufen (Datei, ggf. Netz). Aufrufe sind untereinander serialisiert. */
bool lesen(const std::string& ordner, int x, int y, double lat0, double lon0, double radius, const Holen& holen, Kachel& out);
}  // namespace draufsicht
