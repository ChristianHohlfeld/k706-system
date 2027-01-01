// App-interne Versorgung; welt3d.h (Cockpit-Naht) bleibt unverändert.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace welt3d_app {
using Asset = std::function<bool(const std::string&,std::vector<uint8_t>&)>;
using Get = std::function<int(const std::string&,std::vector<uint8_t>&,uint64_t&)>;
void einrichten(const std::string& cache, Asset asset, Get get);
void aktiviert(bool an);
// 2.22: Die Karte (Draufsicht) nutzt denselben Zwischenspeicher und denselben Abruf wie die 3D-Fahrt. netz_get liefert -1,
// solange kein Abruf erlaubt ist (3D-Fahrt aus, Cockpit verborgen, Waermepause, Welt ruht). Threadsicher.
std::string cache_ordner();
int netz_get(const std::string& url, std::vector<uint8_t>& body, uint64_t& bytes);
// Keine neuen Abrufe nach Verbergen, Sperre oder Wärmepause; threadsicher.
bool netz_erlaubt();
// 2.22.1: Abrufe der Karte (Draufsicht in Minimap, Vollbild und 3D-Fenster). Erlaubt, solange die 3D-Fahrt eingeschaltet ist
// und eine Karte gerade gezeichnet wird – unabhaengig davon, ob die Welt arbeitet (Stand, Waermepause): Eine verschobene
// oder verkleinerte Karte und die Draufsicht im Fenster bekommen ihre Kacheln auch dann. karte_sichtbar() meldet der
// Zeichenpfad je Kartenbild; ohne weiteres Bild verfaellt die Erlaubnis nach KARTE_NETZ_MS, beim Verbergen sofort.
constexpr int64_t KARTE_NETZ_MS = 5000;
void karte_sichtbar(int64_t uptime_ms);
bool karte_netz_erlaubt();
int karte_get(const std::string& url, std::vector<uint8_t>& body, uint64_t& bytes);
bool ist_aktiviert();
// Cockpit ganz verborgen (App im Hintergrund), GL-Thread mit aktuellem Kontext: Netz aus, Lader anhalten und – sobald die
// Engine fahrt_freigeben() kennt – GL-Objekte und Zellnetze sofort freigeben. Blockiert nie.
void verborgen();
// Mehrfachabtastung des Weltziels je Look (0 Violett, 1 Vektor, 2 Flutlicht): 0 = aus, sonst Proben (Standard Vektor 4).
// Die Auflösung (ein Blit je neuem Bild) zählt die Selbstmessung als Draw und in world_resolves.
void msaa(int look, int proben);
// true, wenn diese Temperatur den Wärmeschutz umschalten würde (nur dann braucht es ein Bild).
bool waerme_wechsel(float temp_c);
// Nur Tests: ersetzt Uhr, CAN-Tempo und Standort-Fix durch eine eigene Quelle (virtuelle Zeit, wiederholbare Fahrten).
// Die gesamte Produktlogik (Fortschreibung zwischen den Fixen, Stand, 30-Hz-Grenze, Ladefenster) läuft unverändert darauf.
struct Eingang { int64_t now_ms = 0; bool can = false; float can_kmh = 0; int64_t fix_ms = 0; double lat = 0, lon = 0;
                 float kmh = -1, kurs = -1, acc = -1; uint64_t seq = 0; bool rueck = false; };
void test_quelle(std::function<bool(Eingang&)> quelle);
// Die Kamera setzt mit der naechsten Standortprobe genau dort neu auf (wie nach einer Pause). Tests nutzen das,
// um eine Lage ohne Vorgeschichte der Kamerafahrt anzufahren; die Welt selbst behaelt ihre Vorgeschichte.
void lage_neu();
// Nur Tests und Diagnose: die aktuelle Kameralage (false, solange es keine gibt).
bool lage(double& lat, double& lon, float& kurs);
// Nur Tests: bild() liefert diese GL-Textur als Weltbild (0 = aus) – fuer Cockpit-Bildtests ohne Engine.
void test_textur(unsigned gl_textur);
// GL-Kontext ist noch aktuell: geordnet freigeben. gl_verloren verwirft Namen ohne GL-Zugriff.
void beenden();
}
