// P1: echte Innenstadt-Szene (vorgerechnete Kacheln aus szene.bin) mit Kerns Renderer, Fahrerkamera auf einer
// echten Straßenroute (route.f32). Plattformunabhängig; braucht einen aktuellen GLES-3-Kontext.
#pragma once
#include <cstddef>
#include <cstdint>

namespace p1 {

enum Profil { kVoll = 0, kNurSchatten = 1, kOhneEffekte = 2 };
const char* profil_name(int p);

struct SzeneInfo {
  uint32_t meshes = 0, vertices = 0, indices = 0, gebaeude_meshes = 0, strassen_meshes = 0, kacheln = 0;
  double route_m = 0;
  uint64_t gpu_bytes = 0;    // Vertex- und Indexpuffer, wie hochgeladen (Schätzung aus den Strömen)
  double upload_ms = 0;      // letztes Hochladen aller Kacheln (CPU)
};

struct Bild {
  double kern_cpu_ms = 0;    // Dauer von Renderer::render (CPU-Seite)
  double kern_cpu_stat = 0;  // RenderStats::cpu_ms
  double gpu_ms = -1;        // RenderStats::gpu_ms (Timer-Query, < 0 = nicht verfügbar)
  uint32_t draws = 0, shadow_draws = 0, visible = 0, culled = 0, shadow_res = 0;
  bool shadow_reused = false;
  double triangles = 0;
  bool ao = false;
  int bloom = 0;
};

// Daten (Zeiger müssen gültig bleiben, solange die Szene läuft).
bool laden(const uint8_t* szene, size_t szene_len, const uint8_t* route, size_t route_len);
const SzeneInfo& info();
// Renderer mit Profil starten und alle Kacheln hochladen.
bool start(int width, int height, int profil);
bool resize(int width, int height);
// Kamera: Strecke entlang der Route in Metern (Rundkurs), Tempo für den Blick voraus.
void kamera(double strecke_m, double kmh);
bool zeichnen(Bild& out);
void stop();
bool laeuft();
// Nur für die P2-Vergleichsprüfung: Fernebene (< 0 = Standard 400 m) und Blickdrehung (rad). Standard: aus.
void test_haken(float far, double dreh);

}  // namespace p1
