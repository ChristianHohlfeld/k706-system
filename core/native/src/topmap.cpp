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

void TopService::baue(const TopAuftrag& a, const std::vector<Tile>& kacheln, std::vector<GfxVertex>& out) {
    out.clear();
    const int NZ = draufsicht::ZELLEN, NF = draufsicht::FAECHER;
    uint32_t farbe[draufsicht::ARTEN];
    for (int i = 0; i < draufsicht::ARTEN; i++) farbe[i] = premul(a.farbe[i]);
    const double sx = a.sx, ox = a.ox, oy = a.oy;
    auto haenge = [&](const draufsicht::Kachel& q, uint32_t b0, uint32_t b1, uint32_t col) {
        if (b1 <= b0 || (size_t)b1 * 2 > q.xy.size()) return;
        const size_t at = out.size(); out.resize(at + (b1 - b0));
        GfxVertex* d = &out[at]; const float* p = &q.xy[(size_t)b0 * 2];
        for (uint32_t i = b0; i < b1; i++, d++, p += 2) { d->x = (float)(ox + p[0] * sx); d->y = (float)(oy + p[1] * sx); d->u = 0; d->v = 0; d->c = col; }
    };
    for (int pass = 0; pass < 2; pass++) {
        if (pass && !a.haeuser) break;
        for (const Tile& t : kacheln) {
            if (!t) continue;
            const draufsicht::Kachel& q = *t;
            if (q.r + 40 < a.l || q.l - 40 > a.r || q.b + 40 < a.t || q.t - 40 > a.b || q.zelle.size() != (size_t)draufsicht::ARTEN * NF + 1) continue;
            const double zw = (q.r - q.l) / NZ, zh = (q.b - q.t) / NZ;
            if (zw <= 0 || zh <= 0) continue;
            // eine Zelle Rand: ein Dreieck ist hoechstens eine Zelle gross und liegt in der Zelle seines Schwerpunkts
            const int i0 = std::max(0, (int)std::floor((a.l - q.l) / zw) - 1), i1 = std::min(NZ - 1, (int)std::floor((a.r - q.l) / zw) + 1);
            const int j0 = std::max(0, (int)std::floor((a.t - q.t) / zh) - 1), j1 = std::min(NZ - 1, (int)std::floor((a.b - q.t) / zh) + 1);
            // Gebaeude: Flaeche oder (Vektor, nah) nur der Umriss – nie beides, das haelt ein Bild mit Neuaufbau im Dreiecksbudget
            const int a0 = pass ? (a.kanten ? draufsicht::KANTE : draufsicht::HAUS) : 0, a1 = pass ? a0 : draufsicht::HAUS - 1;
            for (int art = a0; art <= a1; art++) {
                const uint32_t* z = &q.zelle[(size_t)art * NF];
                for (int j = j0; j <= j1 && i0 <= i1; j++) haenge(q, z[j * NZ + i0], z[j * NZ + i1 + 1], farbe[art]);
                haenge(q, z[NZ * NZ], z[NZ * NZ + 1], farbe[art]);          // grosse Dreiecke (Wasser, Gruen, lange Strassenstuecke)
            }
        }
    }
}

uint64_t TopService::bild(const TopAuftrag& a, const std::vector<Tile>& kacheln) {
    uint64_t nr;
    {
        std::lock_guard<std::mutex> g(mu);
        bildAuftrag = a; bildKacheln = kacheln; bildOffen = true; nr = ++bildNr;
        if (!started) { started = true; th = std::thread([this] { loop(); }); th.detach(); }
    }
    cv.notify_one();
    return nr;
}

std::shared_ptr<const TopBild> TopService::fertig() { std::lock_guard<std::mutex> g(mu); return bildFertig; }

void TopService::loop() {
    for (;;) {
        uint64_t k; double la, lo; uint64_t pg;
        {
            std::unique_lock<std::mutex> g(mu);
            cv.wait(g, [this] { return !queue.empty() || bildOffen; });
            if (bildOffen) {                                            // Kartenbild zuerst: reine Rechnung, haelt die Anzeige aktuell
                TopAuftrag a = bildAuftrag; std::vector<Tile> ks; ks.swap(bildKacheln); const uint64_t nr = bildNr; bildOffen = false;
                g.unlock();
                auto b = std::make_shared<TopBild>();
                b->nr = nr; b->key = a.key; b->cE = a.cE; b->cN = a.cN; b->k = a.k; b->kacheln = (int)ks.size();
                baue(a, ks, b->v);
                std::function<void()> ready;
                { std::lock_guard<std::mutex> g2(mu); if (!bildFertig || bildFertig->nr < nr) bildFertig = b; ready = onReady; }
                if (ready) ready();
                continue;
            }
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
    tiles.clear(); queue.clear(); bildOffen = false; bildKacheln.clear(); bildFertig.reset();
}

}  // namespace k706
