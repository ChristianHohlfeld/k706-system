// Gemeinsames Bild aus 3D-Fahrt und animiertem Dashboard (Nachtrag 2 zu P2), in reinem GLES 3.
//
// Das Dashboard hier ist ein STELLVERTRETER für die Last, kein Design: Astra entwirft die Cockpits. Es hat die
// typischen Bestandteile (Tachobogen aus Segmenten, Nadel, zwei Balken, Zahlen, Uhr, halbdurchsichtige Felder) und
// wird konsolenartig gebündelt: alle Formen in EINEM Draw (ein dynamischer Puffer), aller Text in einem zweiten.
//
// Energie: rahmen() zeichnet nur, was sich geändert hat.
//   * Nichts geändert (Fahrzeug steht, Dashboard gleich): kein Draw, kein Puffertausch.
//   * Nur das Dashboard geändert (Fahrzeug steht): die Fahrt kommt als Kopie aus dem Zwischenspeicher (ein Blit),
//     darüber das Dashboard. Die 3D-Welt wird dafür genau einmal in den Zwischenspeicher gezeichnet.
//   * Fahrt geändert: Welt direkt auf den Bildschirm (kein Umweg), darüber das Dashboard.
// Kachel-GPU (Mali): jede Zielfläche wird zu Beginn ganz gelöscht (kein Zurückladen alter Kacheln), die Tiefe des
// Zwischenspeichers wird nach dem Zeichnen verworfen (kein Zurückschreiben).
#pragma once
#include <cstdint>

namespace p2 {

struct Aufbau {
  bool dashboard = false;   // Dashboard-Stellvertreter zeichnen
  bool fenster = false;     // Fahrt in einem Fenster (sonst Fahrt als Hintergrund über die ganze Fläche)
  bool sparen = true;       // Stand-Erkennung + Zwischenspeicher (false = jedes Bild ganz neu, Zustand vor der Optimierung)
};

struct RahmenStat {
  enum Art { nichts = 0, kopie = 1, neu = 2 } art = nichts;   // was mit der Fahrt geschah
  bool praesentieren = false;        // Puffertausch nötig
  uint32_t draws_welt = 0, draws_dash = 0, draws_kopie = 0;
  double dreiecke_welt = 0, dreiecke_dash = 0;
  double welt_ms = 0, dash_ms = 0;   // CPU-Zeit im Aufruf (auf dem Host einschließlich llvmpipe-Zeichnen)
  double gpu_ms = -1;
};

bool cockpit_init();
void cockpit_stop();
// Ein Bild. kmh und uhr_s treiben das Dashboard (Nadel folgt kmh, Uhr zeigt Sekunden).
bool rahmen(const Aufbau& a, double kmh, double uhr_s, RahmenStat& out);
// Fenster der Fahrt in Pixeln (GL-Koordinaten, Ursprung unten links) für die Bildgröße w x h.
void fahrt_fenster(int w, int h, int v[4]);
// Zwischenspeicher verwerfen (Größe oder Look geändert).
void cockpit_ungueltig();

}  // namespace p2
