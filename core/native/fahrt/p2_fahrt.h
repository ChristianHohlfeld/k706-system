// SCHNITTSTELLE der 3D-Fahrt für die K706-App (Release 2.21.0) und für Cockpits (Nachtrag 2 / Lauf 4 zu P2).
// Die App kennt NUR diese Datei. Alles dahinter (Kern-Renderer, Welt, Astra-Looks, Zwischenspeicher) ist Sache der Engine.
//
// Voraussetzungen des Aufrufers: ein GLES-3.0-Kontext ist aktuell; alle Aufrufe kommen vom Render-Thread.
// Die Fahrt zeichnet in den Framebuffer `fb` in das Rechteck des Fensters. Was außerhalb liegt, zeichnet der
// Aufrufer (das Cockpit) danach selbst. Nach fahrt_bild() ist der GL-Zustand wie davor (Framebuffer, Viewport,
// Scissor, Programm, VAO, Array-Puffer, Blend, Tiefe, Cull, Polygon-Offset, Farbmaske, Löschwerte, aktive Textur und
// die 2D-Texturen der Einheiten 0-11). Die Fahrt löscht ihr Rechteck zu Beginn jedes neuen Bildes selbst (Farbe und
// Tiefe; Kachel-GPUs laden nichts zurück).
//
// Lauf 5 (P3.2), additiv:
//  * Looks: "violett" | "vektor" | "flutlicht" (Alias "peilstation" -> "vektor"). Zielgrößen nach Astras
//    Profile.json: Violett/Flutlicht 640 x 360, Vektor 436 x 216; die Projektion bezieht sich auf das Ziel.
//  * fahrt_ziel_haelt(true): das Ziel gehört der App und behält seinen Inhalt. Bei unveränderter Welt gibt
//    fahrt_bild `nichts` zurück und fasst weder das Ziel noch GL-Zustand an (kein Zwischenspeicher, keine Kopie).
//  * EINZIGE Bewegungsquelle ist die übergebene FahrtLage: die Kamera steht exakt auf (lon, lat) und blickt waagerecht
//    in Richtung kurs_grad. Die Engine schreibt nichts fort, glättet nichts und kennt keine Uhr; kmh ändert das Bild
//    nicht. Gleiche Lage + gleicher Ladezustand = gleiches Bild (vorwärts, rückwärts, nach Neustart).
//  * fahrt_abbrechen(), fahrt_freigeben(), fahrt_stop() blockieren nie auf den Lade-Thread oder das Netz.
//
// Energie: fahrt_bild() zeichnet nur, wenn es nötig ist, und sagt dem Aufrufer, ob er den Puffer tauschen muss.
//   FahrtBild::nichts  – weder Fahrt noch Cockpit haben sich geändert: nichts gezeichnet, NICHT tauschen.
//   FahrtBild::kopie   – nur das Cockpit hat sich geändert: die Fahrt wurde als Kopie aus dem Zwischenspeicher gelegt.
//   FahrtBild::neu     – die Fahrt wurde neu gezeichnet.
// Bei kopie und neu zeichnet der Aufrufer sein Cockpit darüber und tauscht.
//
// Keine Positionen verlassen diese Schicht außer als Kachelabruf (z14, ~2,4 km) beim Kacheldienst.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace p2 {

struct Netz;   // p2_daten.h: synchrones HTTP-GET im Lade-Thread; nullptr = ohne Netz (nur Cache)

struct FahrtStart {
  // Liest eine Datei aus den App-Assets: "themes/astra-violett-nacht.theme", "astra/01-Violett-Nacht/Fassade.rgba" ...
  std::function<bool(const std::string& name, std::vector<uint8_t>& out)> asset;
  std::string cache_ordner;    // app-privater Ordner für Kartenkacheln (wird angelegt)
  Netz* netz = nullptr;        // nullptr = offline
  std::string strassen_paket;  // optional: Pfad zum Straßenpaket Deutschland (leer = Straßen aus den Kacheln)
};

enum class FahrtForm : int { voll = 0, rechteck = 1, rund = 2, roehre = 3 };

// Fenster der Fahrt in Pixeln des Ziel-Framebuffers, Ursprung unten links (GL).
// voll: ganze Fläche (x, y, w, h werden ignoriert). rechteck: x, y, w, h. rund: Kreis, der dem Rechteck einbeschrieben
// ist (bei w != h eine Ellipse). roehre: Rechteck mit Halbkreis-Enden (Stadionform), Radius = halbe kürzere Seite.
struct FahrtFenster {
  FahrtForm form = FahrtForm::voll;
  int x = 0, y = 0, w = 0, h = 0;
};

// Fahrzeuglage. gueltig = false: keine Position bekannt (die Fahrt bleibt, wo sie war; ohne je eine Position zu
// haben, zeichnet sie nichts und meldet nichts).
struct FahrtLage {
  bool gueltig = false;
  double lon = 0, lat = 0;     // WGS84
  float kurs_grad = 0;         // Fahrtrichtung, 0 = Nord, im Uhrzeigersinn
  float kmh = 0;
};

enum class FahrtBild : int { nichts = 0, kopie = 1, neu = 2 };

// Zahlen für die Messung in der App (keine Positionen).
struct FahrtStat {
  FahrtBild art = FahrtBild::nichts;
  uint32_t draws = 0;            // Draw Calls der Fahrt in diesem Bild (Kopie = 1)
  double dreiecke = 0;
  double cpu_ms = 0;             // CPU-Zeit in fahrt_bild()
  double gpu_ms = -1;            // GPU-Zeit des letzten fertig gemessenen Bildes, < 0 = Gerät liefert keine
  uint32_t zellen_wartend = 0;   // noch nicht gebaute Zellen in Sichtweite
  uint32_t kacheln_fehlend = 0;  // Kacheln, die ohne Netz fehlen
  uint64_t netz_bytes = 0;       // seit Start über das Netz geladene Kartenbytes (komprimiert)
  uint32_t kacheln_netz = 0, kacheln_cache = 0;
  bool amtliche_gebaeude = false;   // im Bild: amtliche Gebäude (Quellenangabe LGL nötig)
  // Lauf 5, additiv:
  uint32_t zellen_offen = 0;       // Kacheln/Zellen, die noch geladen, gebaut oder hochgeladen werden (0 = Welt steht)
  uint32_t ursprung_wechsel = 0;   // Wechsel des lokalen Ursprungs seit dem Start der Welt (ohne Bildsprung)
};

// Einmal nach dem Anlegen des GL-Kontexts. w, h = Größe des Ziel-Framebuffers.
bool fahrt_start(const FahrtStart& s, int w, int h);
// Nach Verlust des GL-Kontexts oder beim Beenden. Danach ist fahrt_start wieder nötig. Blockiert nicht (der
// Lade-Thread läuft im Hintergrund aus). Mehrfaches fahrt_start / fahrt_stop ist erlaubt.
void fahrt_stop();
bool fahrt_laeuft();
// Look: "violett" | "vektor" | "flutlicht" ("peilstation" = Alias für "vektor"), dunkel = Nacht-Profil.
// false, wenn die Assets fehlen (der bisherige Look bleibt dann bestehen).
bool fahrt_look(const char* look, bool dunkel);
// Größe des Ziel-Framebuffers geändert.
void fahrt_groesse(int w, int h);
// Ein Bild. cockpit_geaendert: der Aufrufer wird in diesem Bild sein Cockpit anders zeichnen als im letzten.
// Rückgabe = out.art. Bei nichts: nicht tauschen.
FahrtBild fahrt_bild(uint32_t fb, const FahrtFenster& f, const FahrtLage& lage, bool cockpit_geaendert, FahrtStat& out);
// Sichtbare Quellenangaben, die das Cockpit zeigen muss (UTF-8, eine Zeile je Eintrag).
std::vector<std::string> fahrt_quellen();
// Alles verwerfen, was aus dem Zwischenspeicher käme (z. B. nach eigenem Zeichnen in den Ziel-Framebuffer).
// Mit fahrt_ziel_haelt(true): das nächste fahrt_bild zeichnet auf jeden Fall neu.
void fahrt_ungueltig();

// ---- Lauf 5, additiv ----
// true: `fb` gehört dem Aufrufer und behält seinen Inhalt zwischen den Bildern (eigenes FBO der App). Dann gibt es nur
// `neu` und `nichts`; cockpit_geaendert wird ignoriert. Standard false (Verhalten wie bisher: nichts/kopie/neu).
void fahrt_ziel_haelt(bool haelt);
// Nicht blockierend: keine neuen Netzabrufe (ein laufender Abruf wird nicht mehr ausgewertet, sobald er endet), der
// Lader hält nach dem laufenden Auftrag an. Das nächste fahrt_bild setzt fort. Für Pause / Cockpit verdeckt.
void fahrt_abbrechen();
// Nicht blockierend: gibt alle GL-Objekte und Zellnetze der Fahrt sofort frei (Pause, wenig Speicher). Look, Größe
// und letzte Lage bleiben; das nächste fahrt_bild baut die Welt neu auf. Bei verlorenem GL-Kontext stattdessen
// fahrt_stop() + fahrt_start() (alle GL-Namen sind dann ungültig).
void fahrt_freigeben();
// Zahl alter Lade-Threads, die nach fahrt_stop/fahrt_freigeben noch auslaufen (Tests; 0 = alles beendet).
int fahrt_lader_aktiv();

}  // namespace p2
