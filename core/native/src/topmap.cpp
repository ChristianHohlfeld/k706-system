// 2.22 Draufsicht aus dem Kachel-Zwischenspeicher der 3D-Fahrt. Siehe topmap.h.
#include "topmap.h"
#include <algorithm>
#include <cmath>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "welt3d_app.h"

namespace k706 {

TopService& TopService::get() { static TopService* s = new TopService(); return *s; }

bool TopService::netzErlaubt() const {
    if (testNetzErlaubt) return testNetzErlaubt();
    if (testRoot) return (bool)testHolen;
    return welt3d_app::karte_netz_erlaubt();
}

TopService::Tile TopService::read(int z, int x, int y, double la0, double lo0, bool netz, draufsicht::Stand& st) {
    auto k = std::make_shared<draufsicht::Kachel>();
    const std::string root = testRoot ? testRoot() : welt3d_app::cache_ordner();
    static const draufsicht::Holen holen = [](const std::string& u, std::vector<uint8_t>& b, uint64_t& n) { return welt3d_app::karte_get(u, b, n); };
    readsA++;
    if (netz) abrufeA++;
#ifdef K706_FAHRT
    st = draufsicht::lesen(root, z, x, y, la0, lo0, GEO_R, !netz ? draufsicht::Holen() : testHolen ? testHolen : testRoot ? draufsicht::Holen() : holen, *k);
#else
    (void)root; (void)holen; (void)la0; (void)lo0; k->z = z; k->x = x; k->y = y; st = draufsicht::FEHLT;   // Bau ohne Engine (Cockpit-Bildtests): keine Draufsicht
#endif
    return k;
}

void TopService::evict() {
    size_t bytes = 0;
    for (auto& e : tiles) if (e.second.tile) bytes += e.second.tile->xy.size() * 4 + e.second.tile->art.size();
    while ((int)tiles.size() > MAX_TILES || bytes > MAX_BYTES) {
        auto old = tiles.end();
        // Kacheln der letzten beiden Ansichten bleiben (Karte und 3D-Fenster fragen im selben Bild nacheinander)
        for (auto it = tiles.begin(); it != tiles.end(); ++it)
            if (it->second.state != 0 && it->second.state != 3 && it->second.used + 2 <= tick && (old == tiles.end() || it->second.used < old->second.used)) old = it;
        if (old == tiles.end()) break;                                  // alles in den aktuellen Ansichten: behalten
        if (old->second.tile) bytes -= old->second.tile->xy.size() * 4 + old->second.tile->art.size();
        tiles.erase(old);
    }
}

void TopService::starte() {
    if (started) return;
    started = true;
    // Nachrangig (nice 10; bis 2.22.0 lief der eine Worker mit normaler Prioritaet): Rechnen des Kartenbilds, Lesen,
    // Dekodieren und Abrufen duerfen dem Zeichnen nie Rechenzeit streitig machen. Kommt ein Kartenbild dadurch spaeter,
    // steht solange das alte.
    auto leise = [] { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10); };
    std::thread([this, leise] { leise(); bildLoop(); }).detach();
    std::thread([this, leise] { leise(); plattenLoop(); }).detach();
    std::thread([this, leise] { leise(); netzLoop(); }).detach();
}

int TopService::view(const LocalPlane& plane, double l, double t, double r, double b, int zoom, int64_t now, std::vector<Tile>& out, Sicht* sicht) {
    out.clear();
    if (sicht) { sicht->zoom = zoom; sicht->laedt = false; sicht->naechst = INT64_MAX; sicht->luecken.clear(); }
#ifndef K706_FAHRT
    (void)l; (void)t; (void)r; (void)b; (void)now; (void)plane;
    return -1;                                                          // Bau ohne Engine: die Karte nutzt nur den Offline-Index
#else
    if (!plane.ok) return -1;
    zoom = std::max((int)draufsicht::ZOOM_GROB, std::min((int)draufsicht::ZOOM, zoom));
    double la0, lo0, la1, lo1;
    plane.toGeo(l, -t, la0, lo0); plane.toGeo(r, -b, la1, lo1);         // Nordwest- und Suedost-Ecke
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    auto bereich = [&](int z) {
        draufsicht::nummer(la0, lo0, z, x0, y0); draufsicht::nummer(la1, lo1, z, x1, y1);
        if (x1 < x0) std::swap(x0, x1);
        if (y1 < y0) std::swap(y0, y1);
        return (int64_t)(x1 - x0 + 1) * (y1 - y0 + 1);
    };
    if (bereich(zoom) > MAX_VIEW && zoom != draufsicht::ZOOM_GROB) { zoom = draufsicht::ZOOM_GROB; bereich(zoom); }
    for (int i = 0; (int64_t)(x1 - x0 + 1) * (y1 - y0 + 1) > MAX_VIEW; i++) {   // nie "zu gross": die Mitte des Ausschnitts zaehlt
        if (x1 - x0 >= y1 - y0) { if (i & 1) x0++; else x1--; } else { if (i & 1) y0++; else y1--; }
    }
    int missing = 0; bool wakeP = false, laedt = false; int64_t naechst = INT64_MAX;
    const bool darfNetz = netzErlaubt();
    std::vector<uint64_t> todo; std::vector<Tile> prim;
    {
        std::lock_guard<std::mutex> g(mu);
        if (!planeOk || lat0 != plane.lat0 || lon0 != plane.lon0) {     // andere Ebene: Koordinaten gelten nicht mehr
            tiles.clear(); platte.clear(); netz.clear(); lat0 = plane.lat0; lon0 = plane.lon0; planeOk = true; planeGen++;
        }
        tick++; nowA = now;
        const uint64_t cacheNr = draufsicht::cache_stand();
        auto plane_ = [&](Entry& e, uint64_t k) {                       // Blick in den Zwischenspeicher einreihen, wenn faellig
            // "laedt" heisst: erster Blick in den Zwischenspeicher oder ein Abruf steht an. Das wiederholte Nachsehen ohne
            // Abruf-Erlaubnis zaehlt nicht (M1: "werden geladen" nur, wenn wirklich etwas kommen kann).
            const bool abruf = darfNetz && now >= e.netAt;
            // Auch eine eingereihte Kachel nennt die naechste Nachschau: Scheitert das Lesen oder der Abruf, meldet sich der
            // Worker nicht – im Stand (kein Bild ohne Anlass) wuerde sonst nie wieder nachgesehen.
            if (e.state == 3) { laedt = true; naechst = std::min(naechst, std::max<int64_t>(250, e.diskAt - now)); return; }
            if (e.state == 0) { if (e.erst || abruf) laedt = true; naechst = std::min(naechst, std::max<int64_t>(250, e.diskAt - now)); return; }
            if (!e.neu && now < e.diskAt) { if (abruf || e.cacheNr != cacheNr) naechst = std::min(naechst, e.diskAt - now); return; }
            // Nachsehen lohnt nur, wenn im Zwischenspeicher etwas dazugekommen ist oder gleich abgerufen werden darf. Sonst
            // ruht die Kachel (kein Bild wird ihretwegen geweckt); ein spaeter faelliger Abruf meldet sich ueber netAt.
            if (!e.neu && !abruf && e.cacheNr == cacheNr) return;
            e.erst = e.neu; e.neu = false; e.state = 0; e.diskAt = now + RETRY_MS; e.cacheNr = cacheNr; naechst = std::min(naechst, RETRY_MS);
            if (e.erst || abruf) laedt = true;
            if (sync) todo.push_back(k); else { platte.push_back(k); wakeP = true; }
        };
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            const uint64_t k = key(zoom, x, y);
            Entry& e = tiles[k];
            e.z = zoom; e.x = x; e.y = y; e.used = tick; e.prim = tick;
            if (e.state == 1 && e.tile) { prim.push_back(e.tile); continue; }
            missing++;
            if (sicht) { TopRect q; draufsicht::rechteck(zoom, x, y, lat0, lon0, GEO_R, q.l, q.t, q.r, q.b); sicht->luecken.push_back(q); }
            plane_(e, k);
            if (e.state == 2 && darfNetz) { if (now >= e.netAt) laedt = true; else naechst = std::min(naechst, e.netAt - now); }
        }
        if (missing > 0) {
            // Ersatz, solange die Stufe unvollstaendig ist: (1) im groben Ausschnitt die feinen Kacheln rund um die Mitte aus
            // dem Zwischenspeicher (dort liegt, was die 3D-Fahrt geladen hat) – nie aus dem Netz; (2) alles, was von der
            // anderen Stufe schon im Speicher liegt und eine Luecke schneidet.
            if (zoom < draufsicht::ZOOM) {
                double la, lo; plane.toGeo((l + r) / 2, -(t + b) / 2, la, lo);
                int cx, cy; draufsicht::nummer(la, lo, draufsicht::ZOOM, cx, cy);
                for (int y = cy - 1; y <= cy + 1; y++) for (int x = cx - 1; x <= cx + 1; x++) {
                    const uint64_t k = key(draufsicht::ZOOM, x, y);
                    Entry& e = tiles[k];
                    e.z = draufsicht::ZOOM; e.x = x; e.y = y; e.used = tick;
                    if (e.state != 1) { const bool war = laedt; const int64_t n0 = naechst; plane_(e, k); laedt = war; naechst = n0; }
                }
            }
            std::vector<Tile> ersatz;
            for (auto& it : tiles) {
                Entry& e = it.second;
                if (e.state != 1 || !e.tile || e.z == zoom) continue;
                const draufsicht::Kachel& q = *e.tile;
                if (q.r < l || q.l > r || q.b < t || q.t > b) continue;
                bool trifft = false;
                if (sicht) { for (const TopRect& lu : sicht->luecken) if (!(q.r <= lu.l || q.l >= lu.r || q.b <= lu.t || q.t >= lu.b)) { trifft = true; break; } }
                else trifft = true;
                if (!trifft) continue;
                e.used = tick; ersatz.push_back(e.tile);
            }
            // feste Reihenfolge (die Hashtabelle hat keine): grob vor fein, dann nach Nummer
            std::sort(ersatz.begin(), ersatz.end(), [](const Tile& a, const Tile& c) { return a->z != c->z ? a->z < c->z : a->y != c->y ? a->y < c->y : a->x < c->x; });
            out = std::move(ersatz);
        }
        out.insert(out.end(), prim.begin(), prim.end());
        evict();
        if (wakeP) starte();
    }
    if (wakeP) cvPlatte.notify_one();
    for (uint64_t k : todo) {                                           // nur Tests/Host-Bilder: im Aufruf lesen
        int z, x, y; bool darf;
        { std::lock_guard<std::mutex> g(mu); Entry& e = tiles[k]; z = e.z; x = e.x; y = e.y; darf = darfNetz && e.prim == tick && now >= e.netAt; }
        draufsicht::Stand st; Tile kachel = read(z, x, y, plane.lat0, plane.lon0, false, st);
        if (st != draufsicht::DA && darf) { kachel = read(z, x, y, plane.lat0, plane.lon0, true, st); fertigGelesen(k, planeGen, kachel, st, true); }
        else fertigGelesen(k, planeGen, kachel, st, false);
        if (st == draufsicht::DA && z == zoom) {
            out.push_back(kachel); missing--;
            if (sicht) {
                TopRect q; draufsicht::rechteck(z, x, y, lat0, lon0, GEO_R, q.l, q.t, q.r, q.b);
                auto& lu = sicht->luecken;
                lu.erase(std::remove_if(lu.begin(), lu.end(), [&](const TopRect& o) { return o.l == q.l && o.t == q.t && o.r == q.r && o.b == q.b; }), lu.end());
            }
        } else if (st == draufsicht::DA && missing > 0) out.insert(out.begin(), kachel);   // Ersatz liegt unter den Kacheln der Stufe
    }
    if (sync) laedt = false;
    if (sicht) { sicht->zoom = zoom; sicht->laedt = laedt && missing > 0; sicht->naechst = missing > 0 ? naechst : INT64_MAX; }
    return missing;
#endif
}

void TopService::fertigGelesen(uint64_t k, uint64_t pg, const Tile& t, draufsicht::Stand st, bool mitNetz) {
    std::function<void()> ready; bool weckNetz = false;
    {
        std::lock_guard<std::mutex> g(mu);
        if (pg != planeGen) return;
        auto it = tiles.find(k);
        if (it == tiles.end()) return;
        Entry& e = it->second;
        const int64_t now = nowA.load();
        if (st == draufsicht::DA) { e.tile = t; e.state = 1; e.fehl = 0; e.netAt = 0; genA++; ready = onReady; }
        else {
            e.tile = nullptr; e.state = 2;
            if (mitNetz || st == draufsicht::ABGELEHNT) {               // Rueckzug: jede weitere Pause doppelt so lang
                const bool abgelehnt = st == draufsicht::ABGELEHNT;
                const int64_t basis = abgelehnt ? FEHLER_MS : NETZ_MS, grenze = abgelehnt ? FEHLER_MAX_MS : NETZ_MAX_MS;
                e.netAt = now + std::min<int64_t>(grenze, basis << std::min(e.fehl, 10));
                if (abgelehnt) e.diskAt = e.netAt;                      // auch die Datei nicht staendig neu pruefen
                if (e.fehl < 30) e.fehl++;
            } else if (!sync && e.prim + 2 > tick && now >= e.netAt && netzErlaubt()) {
                // nicht im Zwischenspeicher, in der Ansicht gewuenscht, Abruf erlaubt und faellig: an den Abruf-Worker
                e.state = 3; netz.push_back(k); weckNetz = true;
            }
        }
    }
    if (weckNetz) cvNetz.notify_one();
    if (ready) ready();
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
    std::vector<uint8_t> maske;                                         // Ersatzkachel: Zellen, die in einer Luecke liegen
    for (int pass = 0; pass < 2; pass++) {
        if (pass && !a.haeuser) break;
        for (const Tile& t : kacheln) {
            if (!t) continue;
            const draufsicht::Kachel& q = *t;
            if (pass && q.z != draufsicht::ZOOM) continue;              // Gebaeude traegt nur die feinste Stufe
            if (q.r + 40 < a.l || q.l - 40 > a.r || q.b + 40 < a.t || q.t - 40 > a.b || q.zelle.size() != (size_t)draufsicht::ARTEN * NF + 1) continue;
            const double zw = (q.r - q.l) / NZ, zh = (q.b - q.t) / NZ;
            if (zw <= 0 || zh <= 0) continue;
            // eine Zelle Rand: ein Dreieck ist hoechstens eine Zelle gross und liegt in der Zelle seines Schwerpunkts
            auto zellen = [&](double l, double tp, double r, double b, int& i0, int& i1, int& j0, int& j1) {
                i0 = std::max(0, (int)std::floor((l - q.l) / zw) - 1); i1 = std::min(NZ - 1, (int)std::floor((r - q.l) / zw) + 1);
                j0 = std::max(0, (int)std::floor((tp - q.t) / zh) - 1); j1 = std::min(NZ - 1, (int)std::floor((b - q.t) / zh) + 1);
            };
            const int a0 = pass ? draufsicht::HAUS : 0, a1 = pass ? draufsicht::HAUS : draufsicht::HAUS - 1;
            if (q.z == a.zoom) {
                int i0, i1, j0, j1; zellen(a.l, a.t, a.r, a.b, i0, i1, j0, j1);
                for (int art = a0; art <= a1; art++) {
                    const uint32_t* z = &q.zelle[(size_t)art * NF];
                    for (int j = j0; j <= j1 && i0 <= i1; j++) haenge(q, z[j * NZ + i0], z[j * NZ + i1 + 1], farbe[art]);
                    haenge(q, z[NZ * NZ], z[NZ * NZ + 1], farbe[art]);      // grosse Dreiecke (Wasser, Gruen, lange Strassenstuecke)
                }
                continue;
            }
            // Ersatz aus einer anderen Stufe: nur die Zellen in den Luecken (nichts doppelt ueber vorhandenen Kacheln)
            maske.assign((size_t)NZ * NZ, 0); bool etwas = false;
            for (const TopRect& lu : a.luecken) {
                const double l = std::max<double>(lu.l, a.l), r = std::min<double>(lu.r, a.r), tp = std::max<double>(lu.t, a.t), b = std::min<double>(lu.b, a.b);
                if (l >= r || tp >= b || q.r <= l || q.l >= r || q.b <= tp || q.t >= b) continue;
                int i0, i1, j0, j1; zellen(l, tp, r, b, i0, i1, j0, j1);
                for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) maske[(size_t)j * NZ + i] = 1;
                etwas = true;
            }
            if (!etwas) continue;
            for (int art = a0; art <= a1; art++) {
                const uint32_t* z = &q.zelle[(size_t)art * NF];
                for (int j = 0; j < NZ; j++) for (int i = 0; i < NZ; i++) {
                    if (!maske[(size_t)j * NZ + i]) continue;
                    int e = i; while (e + 1 < NZ && maske[(size_t)j * NZ + e + 1]) e++;
                    haenge(q, z[j * NZ + i], z[j * NZ + e + 1], farbe[art]); i = e;
                }
                haenge(q, z[NZ * NZ], z[NZ * NZ + 1], farbe[art]);
            }
        }
    }
}

std::shared_ptr<TopBild> TopService::rechne(const TopAuftrag& a, const std::vector<Tile>& kacheln, uint64_t nr) {
    auto b = std::make_shared<TopBild>();
    b->nr = nr; b->key = a.key; b->cE = a.cE; b->cN = a.cN; b->k = a.k; b->kacheln = (int)kacheln.size();
    std::vector<GfxVertex> roh; baue(a, kacheln, roh);
    const int W = a.zielW, H = a.zielH, NB = STREIFEN_FAECHER;
    if (W <= 0 || H <= 0) { b->v = std::move(roh); b->ab = {0u, (uint32_t)b->v.size()}; b->y = {0, std::max(0, H)}; return b; }
    // Faecher gleicher Hoehe (ganze Zeilen); je Dreieck die Faecher, die es beruehrt (ein Bildpunkt Sicherheit)
    int kante[STREIFEN_FAECHER + 1]; for (int i = 0; i <= NB; i++) kante[i] = (int)((int64_t)i * H / NB);
    const size_t n = roh.size() / 3;
    // beginnt[f]: Dreiecke, deren oberstes Fach f ist; ragt[f]: Dreiecke, die von weiter oben in Fach f hineinreichen.
    // Ein Streifen aus den Faechern p..q hat damit genau ragt[p] + beginnt[p] + ... + beginnt[q] Dreiecke (jedes einmal gezaehlt).
    std::vector<uint8_t> lo(n), hi(n); uint32_t beginnt[STREIFEN_FAECHER] = {}, ragt[STREIFEN_FAECHER] = {};
    for (size_t i = 0; i < n; i++) {
        const GfxVertex* p = &roh[i * 3];
        const float y0 = std::min({p[0].y, p[1].y, p[2].y}) - 1, y1 = std::max({p[0].y, p[1].y, p[2].y}) + 1;
        const float x0 = std::min({p[0].x, p[1].x, p[2].x}), x1 = std::max({p[0].x, p[1].x, p[2].x});
        if (!(y1 >= 0 && y0 <= H && x1 >= 0 && x0 <= W)) { lo[i] = 255; hi[i] = 0; continue; }   // ausserhalb des Ziels (auch NaN): faellt weg
        int f0 = std::max(0, std::min(NB - 1, (int)(y0 * NB / H))), f1 = std::max(0, std::min(NB - 1, (int)(y1 * NB / H)));
        while (f0 > 0 && y0 < kante[f0]) f0--;
        while (f1 < NB - 1 && y1 >= kante[f1 + 1]) f1++;
        lo[i] = (uint8_t)f0; hi[i] = (uint8_t)f1;
        beginnt[f0]++;
        for (int f = f0 + 1; f <= f1; f++) ragt[f]++;
    }
    // Faecher zu Streifen fassen, bis a.dreiecke erreicht sind
    std::vector<int> grenze = {0}; uint32_t summe = 0; size_t gesamt = 0;
    for (int f = 0; f < NB; f++) {
        if (f > 0 && summe > 0 && summe + beginnt[f] > (uint32_t)std::max(1, a.dreiecke)) { grenze.push_back(f); gesamt += summe; summe = ragt[f]; }
        summe += beginnt[f];
    }
    grenze.push_back(NB); gesamt += summe;
    b->v.reserve(gesamt * 3); b->ab.push_back(0); b->y.push_back(0);
    for (size_t s = 0; s + 1 < grenze.size(); s++) {
        const int p = grenze[s], q = grenze[s + 1] - 1;
        for (size_t i = 0; i < n; i++) if (lo[i] <= q && hi[i] >= p) b->v.insert(b->v.end(), &roh[i * 3], &roh[i * 3] + 3);
        b->ab.push_back((uint32_t)b->v.size()); b->y.push_back(kante[q + 1]);
    }
    return b;
}

uint64_t TopService::bild(int kn, const TopAuftrag& a, const std::vector<Tile>& kacheln) {
    kn = std::max(0, std::min(KANAELE - 1, kn));
    uint64_t nr;
    {
        std::lock_guard<std::mutex> g(mu);
        Kanal& K = kanal[kn];
        K.auftrag = a; K.kacheln = kacheln; K.offen = true; nr = K.nr = ++bildNr;
        starte();
    }
    cvBild.notify_one();
    return nr;
}

std::shared_ptr<const TopBild> TopService::fertig(int kn) {
    kn = std::max(0, std::min(KANAELE - 1, kn));
    std::lock_guard<std::mutex> g(mu); return kanal[kn].fertig;
}

void TopService::bildLoop() {
    for (;;) {
        std::unique_lock<std::mutex> g(mu);
        cvBild.wait(g, [this] { for (const Kanal& K : kanal) if (K.offen) return true; return false; });
        int kn = 0; for (int i = 0; i < KANAELE; i++) if (kanal[i].offen) { kn = i; break; }
        Kanal& K = kanal[kn];
        TopAuftrag a = K.auftrag; std::vector<Tile> ks; ks.swap(K.kacheln); const uint64_t nr = K.nr; K.offen = false; arbeit++;
        g.unlock();
        if (const int ms = testWarte) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        std::shared_ptr<const TopBild> b = rechne(a, ks, nr);
        ks.clear();
        std::function<void()> ready;
        { std::lock_guard<std::mutex> g2(mu); if (!K.fertig || K.fertig->nr < nr) K.fertig = b; ready = onReady; arbeit--; }
        cvRuhe.notify_all();
        if (ready) ready();
    }
}

void TopService::plattenLoop() {
    for (;;) {
        uint64_t k; double la, lo; uint64_t pg; int z, x, y;
        {
            std::unique_lock<std::mutex> g(mu);
            cvPlatte.wait(g, [this] { return !platte.empty(); });
            k = platte.back(); platte.pop_back();                       // juengste Anfrage zuerst (aktuelle Ansicht)
            auto it = tiles.find(k);
            if (it == tiles.end() || it->second.state != 0) continue;
            la = lat0; lo = lon0; pg = planeGen; z = it->second.z; x = it->second.x; y = it->second.y; arbeit++;
        }
        if (const int ms = testWarte) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        draufsicht::Stand st; Tile t = read(z, x, y, la, lo, false, st);
        fertigGelesen(k, pg, t, st, false);
        { std::lock_guard<std::mutex> g(mu); arbeit--; }
        cvRuhe.notify_all();
    }
}

void TopService::netzLoop() {
    for (;;) {
        uint64_t k; double la, lo; uint64_t pg; int z, x, y;
        {
            std::unique_lock<std::mutex> g(mu);
            cvNetz.wait(g, [this] { return !netz.empty(); });
            k = netz.back(); netz.pop_back();
            auto it = tiles.find(k);
            if (it == tiles.end() || it->second.state != 3) continue;
            la = lat0; lo = lon0; pg = planeGen; z = it->second.z; x = it->second.x; y = it->second.y; arbeit++;
        }
        draufsicht::Stand st; Tile t = read(z, x, y, la, lo, true, st);
        fertigGelesen(k, pg, t, st, true);
        { std::lock_guard<std::mutex> g(mu); arbeit--; }
        cvRuhe.notify_all();
    }
}

void TopService::ruhe() {
    std::unique_lock<std::mutex> g(mu);
    cvRuhe.wait(g, [this] {
        if (arbeit > 0 || !platte.empty() || !netz.empty()) return false;
        for (const Kanal& K : kanal) if (K.offen) return false;
        return true;
    });
}

void TopService::ruhen() {
    std::lock_guard<std::mutex> g(mu);
    for (auto it = tiles.begin(); it != tiles.end();) {
        if (it->second.state == 1 && it->second.tile && it->second.used + 2 > tick) ++it; else it = tiles.erase(it);
    }
    platte.clear(); netz.clear(); planeGen++;
    for (Kanal& K : kanal) { K.offen = false; K.kacheln.clear(); K.fertig.reset(); }
}

void TopService::trim() {
    std::lock_guard<std::mutex> g(mu);
    tiles.clear(); platte.clear(); netz.clear(); planeGen++;
    for (Kanal& K : kanal) { K.offen = false; K.kacheln.clear(); K.fertig.reset(); }
}

}  // namespace k706
