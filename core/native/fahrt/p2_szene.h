// P2-Szene: Kerns Renderer mit der nachladenden Welt (p2_welt), Theme-Profil (p2_thema), Boden, Route und
// Fahrerkamera auf einer Route (Rundkurs). Plattformunabhängig; braucht einen aktuellen GLES-3-Kontext.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "p2_daten.h"
#include "p2_thema.h"
#include "p2_welt.h"

namespace p2 {

enum Profil { kVoll = 0, kNurSchatten = 1, kOhneEffekte = 2 };
const char* profil_name(int p);
void profil_namen_astra(bool a);   // Profilnamen als Astra-Stufen ausgeben
int astra_stufe();   // aktive Astra-Leistungsstufe (nur bei Astra-Themes)

// Ein Ort: Ursprung (lon/lat) und Route in Metern dazu (x Ost, y Nord, Rundkurs).
struct Ort {
  std::string kurz, name, land, gebaeude_quelle;
  double lon = 0, lat = 0;
  std::vector<float> route;
  const Amtlich* amtlich = nullptr;
};

struct Bild {
  double kern_cpu_ms = 0, kern_cpu_stat = 0, gpu_ms = -1, welt_ms = 0;
  uint32_t draws = 0, shadow_draws = 0, visible = 0, culled = 0, shadow_res = 0;
  bool shadow_reused = false, ao = false;
  double triangles = 0;
  int bloom = 0;
};

bool start(int width, int height, int profil, const Thema& thema, Kachelcache* cache, const Ort& ort);
bool resize(int width, int height);
// Kamera auf der Route (Strecke in m, Tempo für den Blick voraus); lädt nach (Budget ms) und setzt die Sichtbarkeit.
void kamera(double strecke_m, double kmh, double budget_ms = 3);
// Tempo für Astras Tempo-Wert (uSpeed), wenn die Kamera frei gesetzt wird (p2_fahrt).
void tempo_setzen(double kmh);
// Freie Kamera (Prüfungen, Übersicht).
void kamera_frei(double ex, double ey, double ez, double tx, double ty, double tz, double budget_ms = 3);
bool zeichnen(Bild& out);
// Ziel für zeichnen(): Framebuffer (0 = Bildschirm) und Ausschnitt in Pixeln (vw = 0: ganze Fläche). Für die Fahrt
// in einem Fenster des Cockpits und für den Fahrt-Zwischenspeicher (p2_cockpit).
void ziel_setzen(uint32_t framebuffer, int vx, int vy, int vw, int vh);
// Energie: true, wenn sich seit dem letzten zeichnen() etwas geändert hat, das im Bild sichtbar sein kann (Kamera,
// Tempo-Wert des Looks, Stufe, Ziel, Größe, hochgeladene Zellen, Sichtbarkeit). Astras Look hat keine Zeitbasis:
// steht das Fahrzeug und ist nachgeladen, ändert sich das Bild nicht.
bool bild_noetig();
void bild_gemerkt();   // aktuellen Zustand als gezeichnet vermerken
int breite();
int hoehe();
// Warten, bis die Umgebung der aktuellen Kamera gebaut ist (für Startbilder / Prüfungen), max. ms.
bool warten_bereit(double max_ms);
void stop();
bool laeuft();
const Thema& thema();
double route_laenge();
void route_punkt(double s, double& x, double& y);
WeltStat welt_stat();
const Ort& ort();
// Prüfhaken: Sichtgrenze statt nebel_ende des Themes (< 0 = Theme).
void grenze_setzen(float m);
// Ort-Beschreibung (schluessel = wert: kurz, name, land, lon, lat, route, amtlich, gebaeude).
bool ort_lesen(const std::string& text, Ort& o, std::string& route_datei, std::string& amtlich_datei);

}  // namespace p2
