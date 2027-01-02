// messung.h – Selbstmessung im Release (2.21): die App misst im normalen Betrieb, die naechste Version nutzt es.
// Besitzer der Umsetzung (messung.cpp): Strang d. Cockpit (Strang e) und Renderer rufen nur auf.
// Gespeichert werden NUR Zaehler, Verteilungen und Geraetewerte – keine Positionen, keine Kachelnummern,
// keine Orts-/Strassennamen, keine genaue Uhrzeit. Kein glFinish, kein Ruecklesen: alle Aufrufe sind billig
// (ein paar Additionen) und duerfen in jedem Bild im GL-Thread kommen.
#pragma once
#include <cstdint>
#include <string>

namespace messung {

// --- Aufrufe des Cockpits (Strang e), GL-Thread ---------------------------------------------------------
// Cockpit-Variante, sobald sie feststeht oder wechselt: look 0 Violett, 1 Vektor, 2 Flutlicht,
// -1 = kein neues Cockpit (alte Seiten, Karte, Einstellungen ...). Wechsel schliesst den laufenden Abschnitt.
void variante(int look, bool dunkel);
// Einmal je gezeichnetem Cockpit-Bild, NACH dem Zeichnen: Draw Calls und Dreiecke des Cockpits allein
// (ohne Welt; die Welt meldet welt3d selbst), CPU-Zeit des Cockpit-Zeichnens in ms (< 0 = nicht gemessen).
void cockpit(int draws, int dreiecke, float cpu_ms);
// cpu_ms darf die im selben Bild verschachtelte Welt- und Kartenarbeit enthalten: was in diesem Bild ueber welt() und
// karte() gemeldet wurde, zieht cockpit() selbst ab (Cockpit-CPU = Rest, nie < 0).
// Minimap im Cockpit: CPU-Zeit ihres Aufrufs in ms (Ruhebild-Neuaufbau eingeschlossen), einmal je Bild VOR cockpit().
void karte(float cpu_ms);
// 2.22.1 (H3): Ein Streifen des Kartenbilds wurde in diesem Bild gebaut (Minimap, Vollbildkarte oder Karte im 3D-Fenster):
// seine Dreiecke und die CPU-Zeit des Baus im GL-Thread. So misst das Radio die Kosten des Neuaufbaus selbst.
void kartenbild(int dreiecke, float cpu_ms);

// --- Aufrufe von welt3d / Renderer (Strang d) -----------------------------------------------------------
// Ein Aufruf von fahrt_bild: art 0 nichts, 1 kopie, 2 neu. gpu_ms < 0 = Geraet liefert keine.
void welt(int art, int draws, double dreiecke, double cpu_ms, double gpu_ms);
// Zustand des Abschnitts: faehrt = Fahrzeug bewegt sich, welt_an = 3D-Fahrt wird gezeigt.
void zustand(bool faehrt, bool welt_an);
// Ein getauschtes Bild (eglSwapBuffers) zum Zeitpunkt now_ns (CLOCK_MONOTONIC); bild_ms = verstrichene Zeit des ganzen Bildes.
void bild(int64_t now_ns, float bild_ms);
// 2.22.5: Takt des laufenden Bildes (bildtakt.h): gemessene Displayrate, 1 = ein Bild je Displaytakt / 2 = je zweitem, gemessene Zeit
// bis zum Display in ms (< 0 = nicht gemessen). Verpasste Takte bei vollem Takt zaehlt bild() daraus.
void takt(float hz, int teiler, float verzug_ms);
// Datenverbrauch der Kartenkacheln seit Start (absolute Zaehler, die Messung bildet die Differenz).
void daten(uint64_t netz_bytes, uint32_t kacheln_netz, uint32_t kacheln_cache);
// Waermeschutz hat die 3D-Fahrt angehalten (jede Ausloesung einmal).
void schutz_ausgeloest();
// Geraetewerte, etwa alle 10 s von der Java-Seite (Thermalzonen, Akku, CPU-Frequenz). Nicht lesbar: temp_c = NAN,
// strom_ma / spannung_mv / freq_khz = INT32_MIN ("nicht verfuegbar" wird so gespeichert, nichts geschaetzt).
void geraet(float temp_c, float akku_temp_c, int32_t strom_ma, int32_t spannung_mv, int32_t freq_khz, int32_t freq_max_khz);
// Letzte bekannte Temperatur in Grad C (NAN = keine lesbar) – Grundlage des Waermeschutzes.
float temperatur();

// --- Speichern / Anzeigen --------------------------------------------------------------------------------
// Laufenden Abschnitt abschliessen und als eine JSON-Zeile liefern ("" = nichts Nennenswertes gemessen).
// app_version z. B. "2.21.0". Die Java-Seite haengt die Zeile an die Ringdatei an.
std::string abschluss(const char* app_version);
// Kurztext des laufenden Abschnitts fuer die Anzeige (mehrzeilig, deutsch).
std::string anzeige();
// Alles verwerfen (Tests, Kontextverlust zaehlt NICHT dazu).
void zuruecksetzen();
// App-GLES-/Cache-Adapter: fertige asynchrone GPU-Proben genau einmal, verworfene Intervalle getrennt.
void gpu_probe(double ms, bool verworfen);
void cache_bytes(uint64_t bytes);
void thermal_status(int status);
// Weltziel mit Mehrfachabtastung: ein Aufloesen (Blit) je neuem Weltbild, proben = Zahl der Proben.
void welt_resolve(int proben);

}  // namespace messung
