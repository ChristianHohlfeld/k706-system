// v2.19 Streckenkarte: Kartendienst (siehe osmmap.h).
#include "osmmap.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <unordered_set>

namespace k706 {

// ---------------------------------------------------------------- Dekoder
static inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

bool mapDecode(const uint8_t* b, size_t n, MapTile& t, std::string* why) {
    auto fail = [&](const char* w) { if (why) *why = w; t.ll.clear(); t.start.clear(); t.id.clear(); t.flags.clear(); t.state = 2; return false; };
    t.ll.clear(); t.start.clear(); t.id.clear(); t.flags.clear();
    if (!b || n < 8) return fail("zu kurz");
    if (be32(b) != MAP_MAGIC) return fail("Kennung");
    int32_t count = (int32_t)be32(b + 4);
    if (count < 0 || (size_t)count > (n - 8) / 25) return fail("Anzahl");          // kleinster Weg: 9 + 2·8 Bytes
    size_t off = 8, pts = 0;
    // erster Durchlauf: nur pruefen und zaehlen (keine Allokation nach unbelegter Angabe)
    for (int32_t i = 0; i < count; i++) {
        if (n - off < 9) return fail("Rest");
        int16_t m = (int16_t)((uint16_t)b[off + 7] << 8 | b[off + 8]);
        if (m < 2 || m > 32000) return fail("Punktzahl");
        if ((n - off - 9) / 8 < (size_t)m) return fail("Rest");
        for (int j = 0; j < m; j++) {
            int32_t la = (int32_t)be32(b + off + 9 + 8 * j), lo = (int32_t)be32(b + off + 13 + 8 * j);
            if (la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000) return fail("Punkt");
        }
        off += 9 + 8 * (size_t)m; pts += (size_t)m;
    }
    if (off != n) return fail("Restbytes");
    t.ll.reserve(pts * 2); t.start.reserve(count + 1); t.id.reserve(count); t.flags.reserve(count);
    off = 8;
    for (int32_t i = 0; i < count; i++) {
        t.id.push_back(be32(b + off) & 0x7FFFFFFFu);
        t.flags.push_back(b[off + 6]);
        int m = (int16_t)((uint16_t)b[off + 7] << 8 | b[off + 8]);
        t.start.push_back((uint32_t)(t.ll.size() / 2));
        for (int j = 0; j < m; j++) { t.ll.push_back((int32_t)be32(b + off + 9 + 8 * j)); t.ll.push_back((int32_t)be32(b + off + 13 + 8 * j)); }
        off += 9 + 8 * (size_t)m;
    }
    t.start.push_back((uint32_t)(t.ll.size() / 2));
    t.state = 1;
    return true;
}

// ---------------------------------------------------------------- Vereinfachung (float)
void meshSimplify(const float* p, int n, float tol, std::vector<int>& out, const uint8_t* keepMask) {
    out.clear();
    if (n <= 0) return;
    if (n <= 2) { for (int i = 0; i < n; i++) out.push_back(i); return; }
    std::vector<uint8_t> keep(n, 0);
    keep[0] = keep[n - 1] = 1;
    if (keepMask) for (int i = 0; i < n; i++) if (keepMask[i]) keep[i] = 1;
    float t2 = tol * tol;
    std::vector<std::pair<int, int>> st;
    int prev = 0;
    for (int i = 1; i < n; i++) if (keep[i]) { if (i - prev > 1) st.push_back({prev, i}); prev = i; }
    while (!st.empty()) {
        auto q = st.back(); st.pop_back();
        float ax = p[2 * q.first], ay = p[2 * q.first + 1], dx = p[2 * q.second] - ax, dy = p[2 * q.second + 1] - ay;
        float l2 = dx * dx + dy * dy, best = -1; int bi = -1;
        for (int i = q.first + 1; i < q.second; i++) {
            float px = p[2 * i] - ax, py = p[2 * i + 1] - ay, d2;
            if (l2 <= 0) d2 = px * px + py * py;
            else { float u = std::max(0.f, std::min(1.f, (px * dx + py * dy) / l2)); float ex = px - u * dx, ey = py - u * dy; d2 = ex * ex + ey * ey; }
            if (d2 > best) { best = d2; bi = i; }
        }
        if (bi >= 0 && best > t2) { keep[bi] = 1; if (bi - q.first > 1) st.push_back({q.first, bi}); if (q.second - bi > 1) st.push_back({bi, q.second}); }
    }
    for (int i = 0; i < n; i++) if (keep[i]) out.push_back(i);
}

// ---------------------------------------------------------------- Dienst
MapService& MapService::get() { static MapService* s = new MapService(); return *s; }

void MapService::dropCache() { cache.clear(); lru.clear(); cbytes = 0; }

void MapService::setIndex(const std::string& r, int64_t stamp, const std::string& ds) {
    uint64_t ng;
    {
        std::lock_guard<std::mutex> g(imu);
        if (r == root && stamp == stampV && ds == stand) return;
        root = r; stampV = stamp; stand = ds;
        ng = ++igen;
    }
    // Cache sofort verwerfen, wenn kein Aufbau laeuft; sonst verwirft ihn der naechste Aufbau (cacheGen) – nie warten
    std::unique_lock<std::mutex> c(cmu, std::try_to_lock);
    if (c.owns_lock() && cacheGen != ng) { dropCache(); cacheGen = ng; }
}

bool MapService::hasIndex() { std::lock_guard<std::mutex> g(imu); return !root.empty(); }
std::string MapService::datenstand() { std::lock_guard<std::mutex> g(imu); return stand; }
size_t MapService::cacheBytes() { std::lock_guard<std::mutex> g(cmu); return cbytes; }
int MapService::cacheTiles() { std::lock_guard<std::mutex> g(cmu); return (int)cache.size(); }

uint64_t MapService::request(MapReq r) {
    std::lock_guard<std::mutex> g(mu);
    r.gen = ++genCounter;
    want = r.gen; wantA.store(want);
    pending = r; havePending = true;
    if (!started) { started = true; th = std::thread([this] { loop(); }); th.detach(); }
    cv.notify_one();
    return r.gen;
}

void MapService::cancel() {
    std::lock_guard<std::mutex> g(mu);
    havePending = false;
    want = ++genCounter;            // laufender Auftrag bricht ab bzw. wird nicht mehr veroeffentlicht
    wantA.store(want);
    result.reset(); seen.reset();   // seen gehoert dem Render-Thread (latest/cancel nur dort)
}

void MapService::trim() {
    std::lock_guard<std::mutex> g(mu);
    if (!started) return;
    trimPending = true;
    cv.notify_one();
}

std::shared_ptr<const MapMesh> MapService::latest() {
    std::unique_lock<std::mutex> g(mu, std::try_to_lock);
    if (g.owns_lock()) seen = result;
    return seen;
}

void MapService::loop() {
    for (;;) {
        MapReq r;
        {
            std::unique_lock<std::mutex> g(mu);
            cv.wait(g, [this] { return havePending || trimPending; });
            if (!havePending) {                                       // nur Freigabe: Cache leeren, kein Aufbau
                trimPending = false;
                g.unlock();
                std::lock_guard<std::mutex> c(cmu);
                dropCache();
                continue;
            }
            r = pending; havePending = false; trimPending = false;
        }
        std::shared_ptr<MapMesh> m = build(r);
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> g(mu);
            if (r.gen == want) { result = m; cb = onReady; }
        }
        if (cb) cb();
    }
}

std::shared_ptr<const MapTile> MapService::tile(int iy, int ix, const std::string& rt, uint64_t ig, const std::vector<uint64_t>& keep) {
    uint64_t key = (uint64_t)(uint32_t)iy << 32 | (uint32_t)ix;
    auto it = cache.find(key);
    if (it != cache.end()) { lru.splice(lru.end(), lru, it->second.second); return it->second.first; }
    auto t = std::make_shared<MapTile>();
    t->iy = iy; t->ix = ix;
    char name[64]; snprintf(name, sizeof name, "/tiles/%d_%d.bin", iy, ix);
    std::string path = rt + name;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) t->state = errno == ENOENT ? 0 : 2;
    else {
        reads++;
        std::vector<uint8_t> buf;
        if (fseek(f, 0, SEEK_END) == 0) {
            long sz = ftell(f);
            if (sz >= 0 && sz <= (4L << 20)) {
                buf.resize((size_t)sz);
                fseek(f, 0, SEEK_SET);
                if (sz > 0 && fread(buf.data(), 1, (size_t)sz, f) != (size_t)sz) buf.clear();
                mapDecode(buf.data(), buf.size(), *t);
            } else t->state = 2;
        } else t->state = 2;
        fclose(f);
    }
    // Bytegrenze vor Stueckzahl; laufende Anfrage (keep) nie verdraengen. Passt die Kachel danach nicht, gilt sie nur fuer
    // diesen Auftrag (kein Ueberschreiten der Grenze, keine sichtbare Strasse fehlt).
    size_t add = t->bytes();
    auto evictable = [&](uint64_t k) { return std::find(keep.begin(), keep.end(), k) == keep.end(); };
    for (auto li = lru.begin(); li != lru.end() && (cbytes + add > MAP_CACHE_BYTES || (int)cache.size() >= MAP_LRU_TILES);) {
        if (!evictable(*li)) { ++li; continue; }
        auto ci = cache.find(*li);
        cbytes -= ci->second.first->bytes();
        cache.erase(ci);
        li = lru.erase(li);
    }
    if (ig == igen.load() && cbytes + add <= MAP_CACHE_BYTES && (int)cache.size() < MAP_LRU_TILES) {
        lru.push_back(key);
        cache[key] = {t, std::prev(lru.end())};
        cbytes += add;
    }
    return t;
}

namespace {
struct WayRef { const MapTile* t; int w; };
uint64_t wayHash(const MapTile& t, int w) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = t.start[w] * 2; i < t.start[w + 1] * 2; i++) { h ^= (uint32_t)t.ll[i]; h *= 1099511628211ull; }
    return h;
}
bool sameWay(const WayRef& a, const WayRef& b) {
    uint32_t na = a.t->start[a.w + 1] - a.t->start[a.w], nb = b.t->start[b.w + 1] - b.t->start[b.w];
    if (na != nb || a.t->id[a.w] != b.t->id[b.w]) return false;
    return std::memcmp(&a.t->ll[a.t->start[a.w] * 2], &b.t->ll[b.t->start[b.w] * 2], na * 8) == 0;
}
}  // namespace

std::shared_ptr<MapMesh> MapService::build(const MapReq& r) {
    auto t0 = std::chrono::steady_clock::now();
    auto m = std::make_shared<MapMesh>();
    m->gen = r.gen; m->plane = r.plane; m->cE = r.cE; m->cN = r.cN; m->half = r.half; m->halfN = r.halfN < 0 ? r.half : r.halfN; m->s = r.s;
    std::string rootS;
    { std::lock_guard<std::mutex> g(imu); rootS = root; m->indexGen = igen.load(); }
    if (rootS.empty() || !r.plane.ok) { m->noIndex = true; return m; }
    // ueberholt (neuere Anfrage oder Seite verlassen): zwischen Kacheln und Wegbloecken abbrechen; synchron (gen 0) nie
    auto stale = [&] { if (r.gen == 0 || r.gen == wantA.load(std::memory_order_relaxed)) return false; aborts++; m->aborted = true; return true; };
    if (stale()) return m;
    std::lock_guard<std::mutex> g(cmu);
    if (cacheGen != m->indexGen) { dropCache(); cacheGen = m->indexGen; }
    if (testInBuild) testInBuild();
    // Kachelbereich: invers transformierte Ecken, exakte Raender beidseitig
    auto range = [&](double half, double halfN, int& y0, int& y1, int& x0, int& x1) {
        double la0 = 1e9, la1 = -1e9, lo0 = 1e9, lo1 = -1e9;
        for (int i = 0; i < 4; i++) {
            double la, lo; r.plane.toGeo(r.cE + (i & 1 ? half : -half), r.cN + (i & 2 ? halfN : -halfN), la, lo);
            double d = LocalPlane::dlon(lo, r.plane.lon0);
            la0 = std::min(la0, la); la1 = std::max(la1, la); lo0 = std::min(lo0, d); lo1 = std::max(lo1, d);
        }
        const double eps = 1e-9;
        y0 = mapTileIdx(la0 - eps); y1 = mapTileIdx(la1 + eps);
        x0 = mapTileIdx(r.plane.lon0 + lo0 - eps); x1 = mapTileIdx(r.plane.lon0 + lo1 + eps);
    };
    int vy0, vy1, vx0, vx1, y0, y1, x0, x1;
    range(r.visHalf, r.visHalfN < 0 ? r.visHalf : r.visHalfN, vy0, vy1, vx0, vx1);
    long vis = (long)(vy1 - vy0 + 1) * (vx1 - vx0 + 1);
    if (vis > MAP_VISIBLE_TILES || vis <= 0) { m->tooMany = true; m->tiles = (int)std::min<long>(vis, 1 << 30); return m; }
    range(r.half, m->halfN, y0, y1, x0, x1);
    if ((long)(y1 - y0 + 1) * (x1 - x0 + 1) > MAP_LRU_TILES) { y0 = vy0; y1 = vy1; x0 = vx0; x1 = vx1; }
    std::vector<uint64_t> keep;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) keep.push_back((uint64_t)(uint32_t)y << 32 | (uint32_t)x);
    std::vector<std::shared_ptr<const MapTile>> tiles;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        if (stale()) return m;
        auto t = tile(y, x, rootS, m->indexGen, keep);
        tiles.push_back(t);
        m->tiles++;
        if (t->state == 1) m->present++; else if (t->state == 0) m->missing++; else m->bad++;
    }
    // Wege einmal: Gruppen je ID + Fingerabdruck, echte Gleichheit geprueft
    std::unordered_map<uint64_t, std::vector<WayRef>> seenW;
    std::vector<WayRef> ways;
    for (auto& tp : tiles) {
        const MapTile& t = *tp;
        if (t.state != 1) continue;
        for (int w = 0; w < t.ways(); w++) {
            WayRef ref{&t, w};
            uint64_t k = wayHash(t, w) ^ ((uint64_t)t.id[w] << 20);
            auto& grp = seenW[k];
            bool dup = false;
            for (const WayRef& o : grp) if (sameWay(o, ref)) { dup = true; break; }
            if (dup) { m->dupes++; continue; }
            grp.push_back(ref);
            ways.push_back(ref);
        }
    }
    m->ways = (int)ways.size();
    // Dichte: deduplizierte Strassenlaenge im 800 × 800 m Umfeld (Mittelpunkt der Kante im Feld)
    double densLen = 0;
    bool densOk = r.density;
    if (r.density) {
        int dy0, dy1, dx0, dx1;
        double la0 = 1e9, la1 = -1e9, lo0 = 1e9, lo1 = -1e9;
        for (int i = 0; i < 4; i++) {
            double la, lo; r.plane.toGeo(r.dE + (i & 1 ? 400 : -400), r.dN + (i & 2 ? 400 : -400), la, lo);
            double d = LocalPlane::dlon(lo, r.plane.lon0);
            la0 = std::min(la0, la); la1 = std::max(la1, la); lo0 = std::min(lo0, d); lo1 = std::max(lo1, d);
        }
        dy0 = mapTileIdx(la0); dy1 = mapTileIdx(la1); dx0 = mapTileIdx(r.plane.lon0 + lo0); dx1 = mapTileIdx(r.plane.lon0 + lo1);
        for (int y = dy0; y <= dy1; y++) for (int x = dx0; x <= dx1; x++) {
            bool found = false;
            for (auto& tp : tiles) if (tp->iy == y && tp->ix == x) { found = true; if (tp->state != 1) densOk = false; }
            if (!found) densOk = false;
        }
    }
    // Projektion, Klasse nach Geometrie, Ausschnitt, Ausduennung, Dreiecke
    std::vector<float> xy[MC_N]; std::vector<uint8_t> tg[MC_N];
    std::vector<float> P, run; std::vector<int> keepI; std::vector<uint8_t> tagRun;
    const float l0 = (float)(r.cE - r.half - 30), l1 = (float)(r.cE + r.half + 30), n0 = (float)(r.cN - m->halfN - 30), n1 = (float)(r.cN + m->halfN + 30);
    const float tol = (float)(1.0 * r.s);
    m->gx0 = r.cE - r.half; m->gy0 = -(r.cN + m->halfN);
    m->gcw = std::max(1.0, 2 * r.half / MAP_CELLS); m->gch = std::max(1.0, 2 * m->halfN / MAP_CELLS);
    const float segMax = (float)(0.5 * std::min(m->gcw, m->gch));
    size_t wn = 0;
    for (const WayRef& w : ways) {
        if ((++wn & 255) == 0 && stale()) return m;
        const MapTile& t = *w.t;
        uint32_t a = t.start[w.w], b = t.start[w.w + 1];
        P.resize((b - a) * 2);
        double len = 0;
        for (uint32_t i = a; i < b; i++) {
            float E, N; r.plane.toLocal(t.ll[2 * i] / 1e6, t.ll[2 * i + 1] / 1e6, E, N);
            P[2 * (i - a)] = E; P[2 * (i - a) + 1] = N;
            if (i > a) {
                float dx = E - P[2 * (i - a - 1)], dy = N - P[2 * (i - a - 1) + 1], sl = std::sqrt(dx * dx + dy * dy);
                len += sl;
                if (r.density) {
                    float mx = (E + P[2 * (i - a - 1)]) / 2, my = (N + P[2 * (i - a - 1) + 1]) / 2;
                    if (std::fabs(mx - r.dE) <= 400 && std::fabs(my - r.dN) <= 400) densLen += sl;
                }
            }
        }
        double chord = b - a >= 2 ? std::hypot(P[2 * (b - a - 1)] - P[0], P[2 * (b - a - 1) + 1] - P[1]) : 0;
        int cls = mapRoadClass(len, chord, (t.flags[w.w] & 1) != 0, r.shortSideM);
        int n = (int)(b - a);
        // zusammenhaengende Laeufe im Ladebereich
        int i = 0;
        while (i < n - 1) {
            auto inside = [&](int k) {
                float ax = P[2 * k], ay = P[2 * k + 1], bx = P[2 * k + 2], by = P[2 * k + 3];
                return std::max(ax, bx) >= l0 && std::min(ax, bx) <= l1 && std::max(ay, by) >= n0 && std::min(ay, by) <= n1;
            };
            while (i < n - 1 && !inside(i)) i++;
            if (i >= n - 1) break;
            int j = i;
            while (j < n - 1 && inside(j)) j++;
            // Punkte i..j
            run.clear();
            for (int k = i; k <= j; k++) { run.push_back(P[2 * k]); run.push_back(-P[2 * k + 1]); }
            meshSimplify(run.data(), j - i + 1, tol, keepI);
            std::vector<float> sp; sp.reserve(keepI.size() * 2);
            for (size_t q = 0; q < keepI.size(); q++) {
                float x = run[2 * keepI[q]], y = run[2 * keepI[q] + 1];
                if (q > 0) {                                                // lange Kanten unterteilen (Zellenauswahl)
                    float px = sp[sp.size() - 2], py = sp.back(), d = std::hypot(x - px, y - py);
                    int parts = std::min(64, (int)std::ceil(d / segMax));
                    for (int u = 1; u < parts; u++) { sp.push_back(px + (x - px) * u / parts); sp.push_back(py + (y - py) * u / parts); }
                }
                sp.push_back(x); sp.push_back(y);
            }
            int np = (int)sp.size() / 2;
            tagRun.assign(std::max(1, np - 1), (uint8_t)cls);
            if (cls == MC_STRONG) {
                std::vector<uint8_t> sepTag(tagRun.size(), (uint8_t)MC_SEP);
                meshStroke<uint8_t>(sp.data(), np, (float)(MAP_W[MC_SEP] * 0.5 * r.s), true, sepTag.data(), xy[MC_SEP], tg[MC_SEP]);
                meshStroke<uint8_t>(sp.data(), np, (float)(MAP_W[MC_STRONG] * 0.5 * r.s), true, tagRun.data(), xy[MC_STRONG], tg[MC_STRONG]);
                // 2.21: weicher Schatten (y +1,3 RP) und obere Lichtlinie (y −1,62 RP) – Versatz in Weltmetern (y = −N, Bild nach unten)
                for (int pass = 0; pass < 2; pass++) {
                    const int cl = pass ? MC_LIGHT : MC_SHADOW;
                    const float dy = (float)((pass ? MAP_DY_LIGHT : MAP_DY_SHADOW) * r.s);
                    std::vector<float> off(sp);
                    for (size_t q = 1; q < off.size(); q += 2) off[q] += dy;
                    std::vector<uint8_t> tagX(tagRun.size(), (uint8_t)cl);
                    meshStroke<uint8_t>(off.data(), np, (float)(MAP_W[cl] * 0.5 * r.s), !pass, tagX.data(), xy[cl], tg[cl]);
                }
            } else meshStroke<uint8_t>(sp.data(), np, (float)(MAP_W[cls] * 0.5 * r.s), false, tagRun.data(), xy[cls], tg[cls]);
            i = j;
        }
    }
    if (r.density) { m->density = densLen / 1000.0 / 0.64; m->densityGood = densOk && m->present > 0; }
    if (stale()) return m;
    // Budget (bisherige Zaehlweise: Strassenecken fein..Kern, ohne Schatten/Lichtlinie): feine Linien zuerst zuruecknehmen,
    // dann normale. Schatten und Lichtlinie gehoeren zu den kraeftigen Zuegen und entfallen mit ihnen.
    auto verts = [&](int from) { size_t v = 0; for (int c = from; c <= MC_STRONG; c++) v += tg[c].size(); return v; };
    int from = MC_FINE;
    if (verts(MC_FINE) > (size_t)MAP_ROAD_VERTS) { from = MC_NORMAL; m->thinned = true; }
    if (verts(from) > (size_t)MAP_ROAD_VERTS) { from = MC_SEP; m->thinned = true; }
    size_t total = 0;
    for (int c = from; c < MC_N; c++) total += tg[c].size();
    total += tg[MC_SHADOW].size();
    const size_t cap = (size_t)MAP_ROAD_VERTS + tg[MC_SHADOW].size() + tg[MC_LIGHT].size();
    m->xy.reserve(std::min(total, cap) * 2); m->cls.reserve(std::min(total, cap));
    // je Klasse (Zeichenreihenfolge fein -> lang) nach Zelle des Dreiecksschwerpunkts sortiert (Zaehlsortierung)
    const int NC = MAP_CELLS * MAP_CELLS;
    m->cell.assign((size_t)MC_N * NC + 1, 0);
    std::vector<int> cid; std::vector<uint32_t> cnt(NC);
    size_t used = 0;
    bool strongCut = false;
    for (int c = 0; c < MC_N; c++) {
        const bool deco = c == MC_SHADOW || c == MC_LIGHT;
        size_t nv = c < from && !deco ? 0 : tg[c].size();
        if (!deco && used + nv > (size_t)MAP_ROAD_VERTS) { nv = ((size_t)MAP_ROAD_VERTS - used) / 3 * 3; m->thinned = true; if (c >= MC_SEP) strongCut = true; }
        if (deco && strongCut) nv = 0;                                  // gekuerzte kraeftige Zuege: keine Deko ohne Strasse
        if (c == MC_SHADOW && verts(from) > (size_t)MAP_ROAD_VERTS && from >= MC_SEP) nv = 0;
        int nt = (int)(nv / 3);
        cid.assign(nt, 0); std::fill(cnt.begin(), cnt.end(), 0);
        for (int k = 0; k < nt; k++) {
            const float* v = &xy[c][6 * k];
            float cx = (v[0] + v[2] + v[4]) / 3, cy = (v[1] + v[3] + v[5]) / 3;
            int i = std::clamp((int)std::floor((cx - m->gx0) / m->gcw), 0, MAP_CELLS - 1);
            int j = std::clamp((int)std::floor((cy - m->gy0) / m->gch), 0, MAP_CELLS - 1);
            cid[k] = j * MAP_CELLS + i; cnt[cid[k]]++;
        }
        size_t base = m->cls.size();
        std::vector<uint32_t> at(NC);
        uint32_t acc = 0;
        for (int q = 0; q < NC; q++) { m->cell[(size_t)c * NC + q] = (uint32_t)(base + acc); at[q] = acc; acc += cnt[q] * 3; }
        m->xy.resize((base + nv) * 2); m->cls.resize(base + nv, (uint8_t)c);
        for (int k = 0; k < nt; k++) {
            size_t o = base + at[cid[k]]; at[cid[k]] += 3;
            std::memcpy(&m->xy[o * 2], &xy[c][6 * k], 6 * sizeof(float));
            m->cls[o] = tg[c][3 * k]; m->cls[o + 1] = tg[c][3 * k + 1]; m->cls[o + 2] = tg[c][3 * k + 2];
        }
        if (!deco) used += nv;
    }
    m->cell[(size_t)MC_N * NC] = (uint32_t)m->cls.size();
    m->buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return m;
}

int mapRoadClass(double lenM, double chordM, bool zone, double shortSideM) {
    const double S = shortSideM > 1 ? shortSideM : 1;
    if (!(lenM >= 0.06 * S)) return MC_FINE;
    if (zone) return lenM <= 0.30 * S ? MC_FINE : MC_NORMAL;
    if (lenM >= 0.30 * S && chordM >= 0.18 * S) return MC_STRONG;
    return MC_NORMAL;
}

}  // namespace k706
