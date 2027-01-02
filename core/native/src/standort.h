// Juengster Standort (Java-GPS-Rueckruf schreibt, Render-Thread liest). at = elapsedRealtime der Messung.
#pragma once
#include <cmath>
#include <cstdint>
namespace k706 {
struct HomePos { int64_t at = 0; double lat = NAN, lon = NAN; float kmh = -1, course = -1, acc = -1; uint64_t seq = 0; bool handy = false; float kursAcc = -1; float tempoAcc = -1; };   // handy: GPS des Handys im WLAN (2.22.2)
}  // namespace k706
