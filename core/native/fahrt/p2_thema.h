// Theme-Profil: die ganze Optik der Fahrt als Daten (kein Code-Zweig je Theme). Textdatei `schluessel = wert`,
// Farben als #RRGGBB (sRGB, wie die HOME-Paletten), Zahlen mit Punkt. Fehlende Schlüssel behalten den Standardwert.
// Liste aller Schlüssel: p2/assets/themes/LIESMICH.txt.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "kern/math/math.h"

namespace p2 {

struct Farbe { float r = 1, g = 1, b = 1; };   // sRGB 0..1

enum class Strassenklasse : int { weg = 0, fussgaenger, zufahrt, neben, sammel, haupt, autobahn, anzahl };
enum class Flaeche : int { wasser = 0, park, wald, wiese, sand, sport, anzahl };

struct Thema {
  std::string name = "Standard", quelle;
  // Himmel: flach = Hintergrundfarbe (billig, kein Himmelsdurchgang), physikalisch = Kerns Himmel (nacht 0..1, Wolken)
  bool himmel_flach = false;
  float himmel_nacht = 0;
  bool himmel_wolken = false;
  Farbe hintergrund{0.47f, 0.58f, 0.72f};
  // Nebel = Sichtgrenze: bei nebel_ende 99 % Nebel; dahinter wird nichts mehr gezeichnet (kein Aufpoppen)
  Farbe nebel{0.47f, 0.58f, 0.72f};
  float nebel_ende = 450, nebel_sonne = 0, nebel_horizont = 1;
  // Licht
  kern::Vec3 sonne_richtung{0.50f, -0.42f, 0.76f};
  Farbe sonne{1.0f, 0.88f, 0.75f};
  float sonne_staerke = 2.8f;
  Farbe licht_himmel{0.69f, 0.80f, 0.93f}, licht_boden{0.39f, 0.33f, 0.24f};
  Farbe umgebung_zenit{0.25f, 0.49f, 0.82f}, umgebung_horizont{0.76f, 0.84f, 0.93f}, umgebung_boden{0.36f, 0.39f, 0.32f};
  float umgebung = 0.9f, belichtung = 1, schatten = 1;
  bool farbkorrektur = true;
  // Boden, Flächen, Straßen
  Farbe boden{0.64f, 0.65f, 0.62f};
  Farbe flaeche[static_cast<int>(Flaeche::anzahl)] = {{0.35f, 0.47f, 0.58f}, {0.55f, 0.65f, 0.50f}, {0.45f, 0.56f, 0.42f},
                                                       {0.60f, 0.68f, 0.52f}, {0.80f, 0.76f, 0.64f}, {0.58f, 0.68f, 0.55f}};
  Farbe strasse[static_cast<int>(Strassenklasse::anzahl)] = {{0.75f, 0.73f, 0.68f}, {0.80f, 0.78f, 0.74f}, {0.52f, 0.52f, 0.54f},
                                                              {0.47f, 0.47f, 0.49f}, {0.44f, 0.44f, 0.46f}, {0.40f, 0.40f, 0.43f},
                                                              {0.38f, 0.38f, 0.41f}};
  bool markierung = false;
  Farbe markierung_farbe{0.92f, 0.92f, 0.88f};
  float strasse_breite = 1;   // Faktor auf SpawnCitys Breiten
  // Gebäude
  std::vector<Farbe> wand{{0.78f, 0.75f, 0.70f}}, dach{{0.55f, 0.53f, 0.52f}};
  float rauheit = 0.9f;
  // Kanten: 0 aus, 1 Dachkanten, 2 Dach + senkrechte Ecken
  int kanten = 0;
  Farbe kanten_farbe{1, 1, 1};
  float kanten_leuchten = 1, kanten_weite = 260;
  // Route (Fahrweg auf der Straße), Leuchten > 1 speist Bloom
  bool route = true;
  Farbe route_farbe{0.2f, 0.55f, 1.0f};
  float route_leuchten = 1, route_breite = 2.4f;
  // Weltshader: standard = Kerns PBR-Shader mit den Werten oben; astra = Astras Weltprofil (v5: P3.1 / P3.2) als
  // Kern-ShaderExtension. Dann gelten die welt.*-Werte (Profile.json world: Fog, Road, ... Lit; Nebel, Modul, Sun) und
  // bei welt.art = flaeche die Tabellen aus welt.daten (Fassade.rgba, Himmel.rgba; tabelle[0] und [2]).
  bool astra = false;
  std::string welt_daten;
  int welt_stufe = 3;                                  // Astras Leistungsstufe 0..3 (uQuality)
  std::map<std::string, std::vector<float>> welt;      // z. B. "Wall" -> {r,g,b}, "Fog" -> {Beginn, Ende}
  std::shared_ptr<const std::vector<uint8_t>> tabelle[3];   // geladen von thema_daten_laden
  // Lauf 5 (P3.2): Vektor = Drahtgitter nur aus Linien (Base/Ink, keine Tabellen). Kamera nach Astras Vorgabe:
  // Augenhöhe [m], Brennweite in Bildbreiten (0 = alte Kamera mit fov), Fluchtpunkt (x, y von links oben, Anteil).
  int fassade_mass[2] = {256, 256}, himmel_mass[2] = {1536, 384};   // Tabellenmaße (welt.FassadeMass / welt.HimmelMass)
  bool vektor = false;
  float kam_hoehe = 1.45f, kam_brennweite = 0, kam_cx = 0.5f, kam_cy = 0.5f;
  const float* w(const char* name, size_t n) const;    // welt-Wert mit mindestens n Zahlen, sonst nullptr
  // Anzeige (Overlay)
  Farbe hud_text{1, 1, 1}, hud_text2{0.8f, 0.8f, 0.8f}, hud_grund{0, 0, 0}, hud_akzent{1, 0.8f, 0.2f};
};

// Liest ein Profil aus Text. Unbekannte Schlüssel und kaputte Werte werden gemeldet (`fehler`), nicht geraten.
bool thema_lesen(const std::string& text, Thema& out, std::string* fehler = nullptr);
// Lädt die Tabellen eines Astra-Themes über `lesen` (Pfad relativ zu den Assets). Prüft die Bytezahlen.
bool thema_daten_laden(Thema& t, const std::function<bool(const std::string&, std::vector<uint8_t>&)>& lesen, std::string* fehler = nullptr);
kern::Vec3 linear(const Farbe& c);   // sRGB -> linear (Licht, Nebel bleibt sRGB)
inline kern::Vec3 srgb(const Farbe& c) { return {c.r, c.g, c.b}; }

}  // namespace p2
