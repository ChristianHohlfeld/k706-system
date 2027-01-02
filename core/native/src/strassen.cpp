// 2.22.2 Strassennetz fuer die Ortung. Siehe strassen.h.
#include "strassen.h"
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <thread>
#include <unordered_map>
#include "welt3d_app.h"

namespace k706 {
namespace {
constexpr double TOL = 1.0;                                       // m: Enden so nah beieinander (Kachelrand, Einmuendung) gehoeren zusammen
int64_t feld(double e, double n, double z) { return ((int64_t)std::floor(e / z) << 32) ^ (uint32_t)(int32_t)std::floor(n / z); }
struct Lot { double d, u; };                                       // Abstand und Anteil auf dem Abschnitt
Lot lot(const WegPunkt& a, const WegPunkt& b, double e, double n) {
    const double dx = b.e - a.e, dy = b.n - a.n, l2 = dx * dx + dy * dy;
    const double u = l2 > 0 ? std::max(0.0, std::min(1.0, ((e - a.e) * dx + (n - a.n) * dy) / l2)) : 0;
    return {std::hypot(a.e + dx * u - e, a.n + dy * u - n), u};
}
}  // namespace

std::shared_ptr<const Strassennetz> Strassennetz::baue(const std::vector<draufsicht::Linie>& linien, const LocalPlane& ebene) {
    auto net = std::make_shared<Strassennetz>();
    net->ebene = ebene;
    struct W { std::vector<WegPunkt> p; std::vector<int> kn; uint8_t klasse, ebene; int8_t einbahn; };
    std::vector<W> wege;
    for (const auto& l : linien) {
        W w; w.klasse = l.klasse; w.ebene = l.ebene; w.einbahn = l.einbahn;
        for (size_t i = 0; i + 1 < l.en.size(); i += 2) {
            const WegPunkt q{l.en[i], l.en[i + 1]};
            if (w.p.empty() || std::hypot(q.e - w.p.back().e, q.n - w.p.back().n) > .05) w.p.push_back(q);
        }
        if (w.p.size() >= 2) wege.push_back(std::move(w));
    }
    // 1. Einmuendungen: Ein Ende, das auf der Strecke einer anderen Strasse liegt, wird dort zur Ecke.
    std::unordered_map<int64_t, std::vector<std::pair<int, int>>> ab;   // Feld 32 m -> (Weg, Abschnitt)
    for (int i = 0; i < (int)wege.size(); i++) for (int j = 0; j + 1 < (int)wege[i].p.size(); j++) {
        const WegPunkt &a = wege[i].p[j], &b = wege[i].p[j + 1];
        for (int x = (int)std::floor((std::min(a.e, b.e) - TOL) / 32); x <= (int)std::floor((std::max(a.e, b.e) + TOL) / 32); x++)
            for (int y = (int)std::floor((std::min(a.n, b.n) - TOL) / 32); y <= (int)std::floor((std::max(a.n, b.n) + TOL) / 32); y++)
                ab[((int64_t)x << 32) ^ (uint32_t)y].push_back({i, j});
    }
    struct Neu { int weg, abschnitt; double u; WegPunkt p; };
    std::vector<Neu> neu;
    for (int i = 0; i < (int)wege.size(); i++) for (const WegPunkt& q : {wege[i].p.front(), wege[i].p.back()}) {
        auto f = ab.find(feld(q.e, q.n, 32));
        if (f == ab.end()) continue;
        for (const auto& [w, j] : f->second) {
            if (w == i) continue;
            const WegPunkt &a = wege[w].p[j], &b = wege[w].p[j + 1];
            const Lot l = lot(a, b, q.e, q.n);
            if (l.d <= TOL && std::hypot(a.e - q.e, a.n - q.n) > TOL && std::hypot(b.e - q.e, b.n - q.n) > TOL) neu.push_back({w, j, l.u, q});
        }
    }
    std::sort(neu.begin(), neu.end(), [](const Neu& a, const Neu& b) { return a.weg != b.weg ? a.weg < b.weg : a.abschnitt != b.abschnitt ? a.abschnitt > b.abschnitt : a.u > b.u; });
    for (const Neu& x : neu) wege[x.weg].p.insert(wege[x.weg].p.begin() + x.abschnitt + 1, x.p);
    // 2. Knoten: alle Enden und jede Ecke, die zwei Strassen gemeinsam haben. Ecken im Umkreis TOL um ein Ende fallen mit ihm zusammen.
    std::vector<WegPunkt> kp; std::unordered_map<int64_t, std::vector<int>> kf;
    auto suche = [&](const WegPunkt& q, double tol) {
        int best = -1; double bd = tol;
        for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) {
            auto f = kf.find(feld(q.e + dx * 2.0, q.n + dy * 2.0, 2));
            if (f != kf.end()) for (int k : f->second) { const double d = std::hypot(kp[k].e - q.e, kp[k].n - q.n); if (d <= bd) { bd = d; best = k; } }
        }
        return best;
    };
    auto lege = [&](const WegPunkt& q, double tol) { int k = suche(q, tol); if (k < 0) { k = (int)kp.size(); kp.push_back(q); kf[feld(q.e, q.n, 2)].push_back(k); } return k; };
    for (W& w : wege) { lege(w.p.front(), TOL); lege(w.p.back(), TOL); }
    std::unordered_map<int64_t, std::pair<int, int>> ecke;              // gemeinsame Ecken: gleiche Kachelkoordinate, gleiche Hoehenlage
    for (int i = 0; i < (int)wege.size(); i++) for (size_t j = 1; j + 1 < wege[i].p.size(); j++) {
        const WegPunkt& q = wege[i].p[j];
        auto [it, erst] = ecke.try_emplace(feld(q.e, q.n, .2) * 3 + wege[i].ebene, i, (int)j);
        if (!erst && it->second.first != i) lege(q, .3);
    }
    net->knoten.resize(kp.size());
    // 3. Kanten: Strassen an den Knoten geteilt.
    for (const W& w : wege) {
        int von = suche(w.p.front(), TOL); std::vector<WegPunkt> q{kp[von]};
        for (size_t j = 1; j < w.p.size(); j++) {
            const bool letzte = j + 1 == w.p.size();
            const int k = suche(w.p[j], letzte ? TOL : .3);
            q.push_back(k >= 0 ? kp[k] : w.p[j]);
            if (k < 0) continue;
            double len = 0; for (size_t i = 1; i < q.size(); i++) len += std::hypot(q[i].e - q[i - 1].e, q[i].n - q[i - 1].n);
            if (len > .05 && !(k == von && len < 2 * TOL)) {
                Kante kt; kt.a = von; kt.b = k; kt.ab = (uint32_t)net->punkte.size(); kt.zahl = (uint32_t)q.size(); kt.laenge = (float)len;
                kt.klasse = w.klasse; kt.ebene = w.ebene; kt.einbahn = w.einbahn;
                const int nr = (int)net->kanten.size();
                net->punkte.insert(net->punkte.end(), q.begin(), q.end()); net->kanten.push_back(kt);
                net->knoten[von].push_back({nr, true}); net->knoten[k].push_back({nr, false});
                for (uint32_t i = 0; i + 1 < kt.zahl; i++) {
                    const WegPunkt &a = net->punkte[kt.ab + i], &b = net->punkte[kt.ab + i + 1];
                    for (int x = (int)std::floor(std::min(a.e, b.e) / ZELLE); x <= (int)std::floor(std::max(a.e, b.e) / ZELLE); x++)
                        for (int y = (int)std::floor(std::min(a.n, b.n) / ZELLE); y <= (int)std::floor(std::max(a.n, b.n) / ZELLE); y++) net->raster[{x, y}].push_back({nr, i});
                }
            }
            von = k; q.assign(1, kp[k]);
        }
    }
    return net;
}

void Strassennetz::nahe(double e, double n, double r, std::vector<Treffer>& out) const {
    out.clear();
    for (int x = (int)std::floor((e - r) / ZELLE); x <= (int)std::floor((e + r) / ZELLE); x++)
        for (int y = (int)std::floor((n - r) / ZELLE); y <= (int)std::floor((n + r) / ZELLE); y++) {
            auto f = raster.find({x, y});
            if (f == raster.end()) continue;
            for (const auto& [k, i] : f->second) {
                const WegPunkt &a = punkte[kanten[k].ab + i], &b = punkte[kanten[k].ab + i + 1];
                const Lot l = lot(a, b, e, n);
                if (l.d > r) continue;
                auto t = std::find_if(out.begin(), out.end(), [k = k](const Treffer& o) { return o.kante == k; });
                if (t == out.end()) { out.push_back({}); t = out.end() - 1; t->kante = k; }
                if (l.d >= t->abstand) continue;
                t->abstand = l.d; t->kurs = (float)(std::atan2(b.e - a.e, b.n - a.n) * 180 / M_PI);
                t->s = l.u * std::hypot(b.e - a.e, b.n - a.n);
                for (uint32_t j = 0; j < i; j++) t->s += std::hypot(punkte[kanten[k].ab + j + 1].e - punkte[kanten[k].ab + j].e, punkte[kanten[k].ab + j + 1].n - punkte[kanten[k].ab + j].n);
            }
        }
}

// ================================================================== Dienst
StrassenDienst& StrassenDienst::get() { static StrassenDienst* d = new StrassenDienst; return *d; }   // nie abgebaut: der Worker laeuft bis zum Prozessende

void StrassenDienst::leeren() {
    std::unique_lock<std::mutex> g(mu);
    cv.wait(g, [&] { return !tut; });
    offen = false; hatLetzten = false; netz.reset(); vollstaendig = false; wieder = 0; cacheNr = 0; kacheln.clear();
}

std::shared_ptr<const Strassennetz> StrassenDienst::um(const LocalPlane& ebene, double lat, double lon, int64_t now) {
    if (testNetz) return testNetz(ebene);
#ifndef K706_FAHRT
    (void)ebene; (void)lat; (void)lon; (void)now;
    return nullptr;
#else
    const double dLat = UMKREIS / GEO_R * 180 / M_PI, dLon = dLat / std::max(.1, std::cos(lat * M_PI / 180));
    Auftrag a; a.ebene = ebene;
    draufsicht::nummer(lat + dLat, lon - dLon, draufsicht::ZOOM, a.x0, a.y0); draufsicht::nummer(lat - dLat, lon + dLon, draufsicht::ZOOM, a.x1, a.y1);
    if (a.x1 < a.x0 || a.y1 < a.y0 || (a.x1 - a.x0 + 1) * (a.y1 - a.y0 + 1) > 16) return nullptr;
    std::unique_lock<std::mutex> g(mu);
    const bool gleich = hatLetzten && letzter.x0 == a.x0 && letzter.y0 == a.y0 && letzter.x1 == a.x1 && letzter.y1 == a.y1 && letzter.ebene.lat0 == ebene.lat0 && letzter.ebene.lon0 == ebene.lon0;
    const uint64_t nr = draufsicht::cache_stand();
    if (!gleich || (!vollstaendig && !offen && !tut && now >= wieder && nr != cacheNr)) {
        auftrag = letzter = a; hatLetzten = offen = true; wieder = now + NACHSEHEN_MS; cacheNr = nr;
        if (sync) { offen = false; g.unlock(); arbeite(a); g.lock(); }
        else {
            if (!laeuft) { laeuft = true; std::thread([this] { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10); lauf(); }).detach(); }
            cv.notify_all();
        }
    }
    return netz && netz->ebene.lat0 == ebene.lat0 && netz->ebene.lon0 == ebene.lon0 ? netz : nullptr;
#endif
}

void StrassenDienst::lauf() {
    std::unique_lock<std::mutex> g(mu);
    for (;;) {
        cv.wait(g, [&] { return offen; });
        const Auftrag a = auftrag; offen = false; tut = true;
        g.unlock(); arbeite(a); g.lock();
        tut = false; cv.notify_all();
        auto f = fertigRuf; if (f) { g.unlock(); f(); g.lock(); }
    }
}

void StrassenDienst::arbeite(const Auftrag& a) {
#ifdef K706_FAHRT
    if (kachelEbene.lat0 != a.ebene.lat0 || kachelEbene.lon0 != a.ebene.lon0) { kacheln.clear(); kachelEbene = a.ebene; }
    for (auto it = kacheln.begin(); it != kacheln.end();) it = it->first.first < a.x0 - 1 || it->first.first > a.x1 + 1 || it->first.second < a.y0 - 1 || it->first.second > a.y1 + 1 ? kacheln.erase(it) : std::next(it);
    const std::string ordner = testOrdner ? testOrdner() : welt3d_app::cache_ordner();
    std::vector<draufsicht::Linie> alle; bool voll = true;
    for (int y = a.y0; y <= a.y1; y++) for (int x = a.x0; x <= a.x1; x++) {
        Kachel& k = kacheln[{x, y}];
        if (!k.da) k.da = draufsicht::strassen(ordner, x, y, a.ebene.lat0, a.ebene.lon0, GEO_R, k.linien) == draufsicht::DA;
        if (!k.da) { voll = false; continue; }
        alle.insert(alle.end(), k.linien.begin(), k.linien.end());
    }
    auto n = Strassennetz::baue(alle, a.ebene);
    std::lock_guard<std::mutex> g(mu);
    netz = n->leer() ? nullptr : n; vollstaendig = voll;
#else
    (void)a;
#endif
}

}  // namespace k706
