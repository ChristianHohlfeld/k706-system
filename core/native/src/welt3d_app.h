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
// Keine neuen Abrufe nach Verbergen, Sperre oder Wärmepause; threadsicher.
bool netz_erlaubt();
bool ist_aktiviert();
// GL-Kontext ist noch aktuell: geordnet freigeben. gl_verloren verwirft Namen ohne GL-Zugriff.
void beenden();
}
