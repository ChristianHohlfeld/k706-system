// 2.22 Draufsicht aus dem Kachel-Zwischenspeicher der 3D-Fahrt. Siehe topmap.h.
#include "topmap.h"
#include <algorithm>
#include <cmath>
#include "welt3d_app.h"

namespace k706 {

TopService& TopService::get() { static TopService* s = new TopService(); return *s; }

TopService::Tile TopService::read(int x, int y, double la0, double lo0) {
    auto k = std::make_shared<draufsicht::Kachel>();
    const std::string root = testRoot ? testRoot() : welt3d_app::cache_ordner();
    static const draufsicht::Holen holen = [](const std::string& u, std::vector<uint8_t>& b, uint64_t& n) { return welt3d_app::netz_get(u, b, n); };
    readsA++;
#ifdef K706_FAHRT
    draufsicht::lesen(root, x, y, la0, lo0, GEO_R, testRoot ? draufsicht::Holen() : holen, *k);
#else
    (void)root; (void)holen; (void)la0; (void)lo0; k->x = x; k->y = y;   // Bau ohne Engine (Cockpit-Bildtests): keine Draufsicht
#endif
    return k;
}

void TopService::evict() {
    size_t bytes = 0;
    for (auto& e : tiles) if (e.second.tile) bytes += e.second.tile->xy.size() * 4 + e.second.tile->art.size();
    while ((int)tiles.size() > MAX_TILES || bytes > MAX_BYTES) {
        auto old = tiles.end();
        for (auto it = tiles.begin(); it != tiles.end(); ++it)
            if (it->second.state != 0 && it->second.used != tick && (old == tiles.end() || it->second.used < old->second.used)) old = it;
        if (old == tiles.end()) break;                                  // alles in der aktuellen Ansicht: behalten
        if (old->second.tile) bytes -= old->second.tile->xy.size() * 4 + old->second.tile->art.size();
        tiles.erase(old);
    }
}

int TopService::view(const LocalPlane& plane, double l, double t, double r, double b, int64_t now, std::vector<Tile>& out) {
    out.clear();
#ifndef K706_FAHRT
    (void)l; (void)t; (void)r; (void)b; (void)now; (void)plane;
    return -1;                                                          // Bau ohne Engine: die Karte nutzt nur den Offline-Index
#else
    if (!plane.ok) return -1;
    double la0, lo0, la1, lo1;
    plane.toGeo(l, -t, la0, lo0); plane.toGeo(r, -b, la1, lo1);         // Nordwest- und Suedost-Ecke
    int x0, y0, x1, y1;
    draufsicht::nummer(la0, lo0, x0, y0); draufsicht::nummer(la1, lo1, x1, y1);
    if (x1 < x0 || y1 < y0 || (int64_t)(x1 - x0 + 1) * (y1 - y0 + 1) > MAX_VIEW) return -1;
    int missing = 0; bool wake = false;
    std::vector<std::pair<int, int>> todo;
    {
        std::lock_guard<std::mutex> g(mu);
        if (!planeOk || lat0 != plane.lat0 || lon0 != plane.lon0) {     // andere Ebene: Koordinaten gelten nicht mehr
            tiles.clear(); queue.clear(); lat0 = plane.lat0; lon0 = plane.lon0; planeOk = true; planeGen++;
        }
        tick++;
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            Entry& e = tiles[key(x, y)];
            e.used = tick;
            if (e.state == 1 && e.tile) { out.push_back(e.tile); continue; }
            missing++;
            if (e.state == 2 && now < e.retryAt) continue;
            if (e.state == 2 || !e.retryAt) {                           // neu oder Wiederholung faellig
                e.state = 0; e.retryAt = now + RETRY_MS;
                if (sync) todo.push_back({x, y}); else { queue.push_back(key(x, y)); wake = true; }
            }
        }
        evict();
        if (wake && !started) { started = true; th = std::thread([this] { loop(); }); th.detach(); }
    }
    if (wake) cv.notify_one();
    for (auto& q : todo) {                                              // nur Tests/Host-Bilder
        Tile k = read(q.first, q.second, plane.lat0, plane.lon0);
        std::lock_guard<std::mutex> g(mu);
        Entry& e = tiles[key(q.first, q.second)];
        e.tile = k->da ? k : nullptr; e.state = k->da ? 1 : 2;
        if (k->da) { out.push_back(k); missing--; genA++; }
    }
    return missing;
#endif
}

void TopService::loop() {
    for (;;) {
        uint64_t k; double la, lo; uint64_t pg;
        {
            std::unique_lock<std::mutex> g(mu);
            cv.wait(g, [this] { return !queue.empty(); });
            k = queue.back(); queue.pop_back();                         // juengste Anfrage zuerst (aktuelle Ansicht)
            auto it = tiles.find(k);
            if (it == tiles.end() || it->second.state != 0) continue;
            la = lat0; lo = lon0; pg = planeGen;
        }
        Tile t = read((int)(k >> 32), (int)(uint32_t)k, la, lo);
        std::function<void()> ready;
        {
            std::lock_guard<std::mutex> g(mu);
            if (pg != planeGen) continue;
            auto it = tiles.find(k);
            if (it == tiles.end()) continue;
            it->second.tile = t->da ? t : nullptr; it->second.state = t->da ? 1 : 2;
            if (t->da) { genA++; ready = onReady; }
        }
        if (ready) ready();
    }
}

void TopService::trim() {
    std::lock_guard<std::mutex> g(mu);
    tiles.clear(); queue.clear();
}

}  // namespace k706
