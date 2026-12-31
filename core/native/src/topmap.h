// 2.22 Draufsicht fuer Minimap und Vollbildkarte: Gebaeude, Strassen, Wasser und Gruen aus denselben Kartenkacheln wie
// die 3D-Fahrt (Zwischenspeicher files/fahrt3d/cache, siehe app-fahrt/draufsicht.h). Eigener nachrangiger Worker; der
// Render-Thread wartet nie auf Datei oder Netz. Fehlende Kacheln werden nachgefragt, sobald ein Abruf erlaubt ist.
// Keine Positionen im Log, nichts wird geschrieben ausser dem Kachel-Zwischenspeicher der 3D-Fahrt.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include "../app-fahrt/draufsicht.h"
#include "tripgeo.h"

namespace k706 {

class TopService {
  public:
    using Tile = std::shared_ptr<const draufsicht::Kachel>;
    static constexpr int MAX_VIEW = 24, MAX_TILES = 40;        // Kacheln je Ansicht / im Speicher
    static constexpr size_t MAX_BYTES = 20u << 20;
    static constexpr int64_t RETRY_MS = 4000;                  // fehlende Kachel erneut pruefen (die 3D-Fahrt laedt nach)
    static TopService& get();
    /** Vorhandene Kacheln, die das Rechteck (Ost, -Nord in m der Ebene) schneiden. Fehlende werden eingereiht.
     *  @return Anzahl der noch fehlenden Kacheln, -1 = Ausschnitt zu gross (nichts eingereiht). Nur Render-Thread. */
    int view(const LocalPlane& plane, double l, double t, double r, double b, int64_t now, std::vector<Tile>& out);
    /** Waechst mit jeder fertig gelesenen Kachel (Ruhebild neu bauen). */
    uint64_t gen() const { return genA.load(); }
    void setOnReady(std::function<void()> f) { std::lock_guard<std::mutex> g(mu); onReady = std::move(f); }
    /** Speicher freigeben (Cockpit verborgen). */
    void trim();
    /** Tests/Host-Bilder: Kacheln im Aufruf lesen statt auf dem Worker. */
    bool sync = false;
    /** Tests: Cache-Ordner und Abruf ersetzen (sonst welt3d_app). */
    std::function<std::string()> testRoot;
    int reads() const { return readsA.load(); }

  private:
    TopService() = default;
    struct Entry { Tile tile; int state = 0; int64_t retryAt = 0; uint64_t used = 0; };   // 0 eingereiht, 1 gelesen, 2 fehlt
    void loop();
    Tile read(int x, int y, double lat0, double lon0);
    void evict();                                              // unter mu
    static uint64_t key(int x, int y) { return ((uint64_t)(uint32_t)x << 32) | (uint32_t)y; }
    std::mutex mu;
    std::condition_variable cv;
    std::thread th;
    bool started = false;
    double lat0 = 0, lon0 = 0; bool planeOk = false; uint64_t planeGen = 0;
    std::unordered_map<uint64_t, Entry> tiles;
    std::deque<uint64_t> queue;
    std::function<void()> onReady;
    uint64_t tick = 0;
    std::atomic<uint64_t> genA{1};
    std::atomic<int> readsA{0};
};

}  // namespace k706
