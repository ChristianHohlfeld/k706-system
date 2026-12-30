// v2.19 Streckenkarte (Astra-Vorgabe Stufe 1): Fahrtgeometrie, Live-Ring und gemeinsamer Kartenrenderer fuer
// Uebersicht, Grossansicht und Liste. Zeichnen in Displaypixeln (1024 × 576, der Aufrufer skaliert einmal um 1,25).
// Reihenfolge (Abschnitt 7): deckende Kartenflaeche, Strassen, Spurkontur, Tempolinie, Lueckenenden, Start/Ende bzw.
// Fahrzeug, danach feste Beschriftung im Bildschirmraum. Welt nur ueber save/clip/Transform/restore.
#include "tripmap.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include "k706.h"
#include "painter.h"
#include "flow.h"
#include "mapstyle.h"

namespace k706 {

// ================================================================== Geometriepakete
std::shared_ptr<TripGeo> tripGeoMake(int req, const std::string& id, int flags, int64_t durMs, double totalKm,
                                     const std::vector<GeoIn>& in, const LocalPlane* keepPlane) {
    auto g = std::make_shared<TripGeo>();
    g->req = req; g->id = id; g->flags = flags; g->durMs = durMs; g->totalKm = totalKm;
    if ((flags & TG_GPSOFF) && !(flags & TG_ENDPOINTS)) return g;           // Aufzeichnung ohne GPS: keine Punkte verwenden
    double la, lo;
    if (keepPlane && keepPlane->ok) {
        g->plane = *keepPlane;
        // weit vom Ursprung (> 40 km): beide Schichten zusammen neu bezogen (Painter erkennt den neuen Ursprung)
        for (auto it = in.rbegin(); it != in.rend(); ++it) {
            if (!std::isfinite(it->lat)) continue;
            if (geoDist(it->lat, it->lon, keepPlane->lat0, keepPlane->lon0) > 40000) g->plane.ok = false;
            break;
        }
    }
    if (!g->plane.ok && geoCenter(in, la, lo)) g->plane.set(la, lo);
    if (!g->plane.ok) return g;
    g->track = geoBuild(in, g->plane);
    g->info = geoClassify(g->track, durMs, (flags & TG_LIVE) ? -1 : totalKm, (flags & TG_LIVE) != 0, (flags & TG_DAMAGED) != 0,
                          (flags & TG_ENDPOINTS) != 0);
    return g;
}

TripLive& TripLive::get() { static TripLive* l = new TripLive(); return *l; }

int TripLive::ringSize() { std::lock_guard<std::mutex> g(mu); return (int)ring.size(); }

int TripLive::openSize() { std::lock_guard<std::mutex> g(mu); return (int)all.size(); }

void TripLive::close() {
    std::lock_guard<std::mutex> g(mu);
    if (openId.empty() && all.capacity() == 0) return;                   // 1 Hz ohne offene Fahrt: nichts zu tun
    openId.clear(); all.clear(); all.shrink_to_fit();
}

std::shared_ptr<TripGeo> TripLive::rebuild() {
    auto g = tripGeoMake(openReq, openId, openFlags, openDur, -1, all, &plane);
    if (g->plane.ok) plane = g->plane;
    g->fixAt = lastFixAt; g->gpsKmh = lastKmh; g->seq = ++seq;
    return g;
}

std::shared_ptr<TripGeo> TripLive::open(int req, const std::string& id, int flags, int64_t durMs, double totalKm, std::vector<GeoIn> in) {
    std::lock_guard<std::mutex> g(mu);
    if (!(flags & TG_LIVE)) {
        openId.clear(); all.clear();
        auto r = tripGeoMake(req, id, flags, durMs, totalKm, in);
        r->seq = ++seq;
        return r;
    }
    openId = id; openReq = req; openFlags = flags; openDur = durMs; plane = LocalPlane();
    all = std::move(in);
    int32_t last = INT32_MIN;
    for (const GeoIn& p : all) last = std::max(last, p.ms);
    if (id == ringId) {                                                   // Live-Anhang jenseits der Uebergabemarke, je Punkt einmal
        bool first = true;
        for (const GeoIn& p : ring) if (p.ms > last) {
            GeoIn q = p;
            if (first && !all.empty() && (q.flags & GI_BREAK) == 0 && q.ms - last > 3000) q.flags |= GI_BREAK;
            all.push_back(q); last = q.ms; first = false;
        }
    } else { lastFixAt = 0; lastKmh = NAN; }
    if (!all.empty()) openDur = std::max<int64_t>(openDur, all.back().ms);
    return rebuild();
}

std::shared_ptr<TripGeo> TripLive::fix(const std::string& id, const GeoIn& f, int64_t fixAt, bool gpsOn, bool build) {
    std::lock_guard<std::mutex> g(mu);
    if (id != ringId) { ring.clear(); ringId = id; lastFixAt = 0; lastKmh = NAN; }
    if (!gpsOn) {                                                         // GPS-Abschaltung: Puffer sofort verwerfen
        ring.clear(); lastFixAt = 0; lastKmh = NAN;
        if (id == openId) { all.clear(); openFlags |= TG_GPSOFF; return build ? rebuild() : nullptr; }
        return nullptr;
    }
    if (!ring.empty() && f.ms <= ring.back().ms) return nullptr;          // gleiche Fixzeit nicht erneut als Bewegung werten
    ring.push_back(f);
    if (ring.size() > 180) ring.pop_front();
    bool fresh = std::isfinite(f.lat);
    if (fresh) { lastFixAt = fixAt; lastKmh = f.kmh; } else lastKmh = NAN;
    if (id != openId) return nullptr;
    openFlags &= ~TG_GPSOFF;
    if (all.empty() || f.ms > all.back().ms) all.push_back(f);
    openDur = std::max<int64_t>(openDur, f.ms);
    return build ? rebuild() : nullptr;                                   // verdeckt: kein Aufbau, kein Bild (K2)
}

std::shared_ptr<TripMapState::Thumb> tripThumbParse(const std::string& s) {
    auto t = std::make_shared<TripMapState::Thumb>();
    size_t a = 0;
    if (s.size() > 1 && s[0] == 'm') {
        size_t e = s.find(';');
        t->ext = (float)strtod(s.c_str() + 1, nullptr);
        if (e != std::string::npos && e + 2 < s.size() && s[e + 1] == 'p') { t->partial = s[e + 2] == '1'; size_t e2 = s.find(';', e + 1); a = e2 == std::string::npos ? s.size() : e2 + 1; }
        else a = e == std::string::npos ? s.size() : e + 1;
    }
    std::vector<float> cur;
    const char* p = s.c_str() + a; const char* end = s.c_str() + s.size();
    while (p < end) {
        if (*p == '|') { if (!cur.empty()) t->segs.push_back(cur); cur.clear(); p++; continue; }
        if (*p == ' ') { p++; continue; }
        char* q; float x = strtof(p, &q);
        if (q == p || *q != ',') { p++; continue; }
        float y = strtof(q + 1, &q);
        cur.push_back(x); cur.push_back(y);
        p = q;
    }
    if (!cur.empty()) t->segs.push_back(cur);
    return t;
}

// ================================================================== Farben je Familie
namespace {
struct Look { uint32_t map, fine, normal, strong, outline, legend, frame, plate, ink, sub, neutral; };
Look look(int fam, bool night, uint32_t key) {
    if (fam == FAM_MAXIM) return night ? Look{0xFF281422, 0xFF502C43, 0xFF825069, 0xFFAC6878, 0xFF190817, 0xFF200C1A, 0xFF6E3A55, 0xEB190817, 0xFFFFFFF9, 0xFFEBCEDC, 0xFFC0C9D7}
                                       : Look{0xFFFFF7EF, 0xFFEADAD7, 0xFFD8BAB8, 0xFFBD969A, 0xFFFFFDF7, 0xFFFFFDF7, 0xFFC9A2A6, 0xF2FFFDF7, 0xFF430E26, 0xFF723047, 0xFF525D6A};
    if (fam == FAM_NITRO) return night ? Look{0xFF201B54, 0xFF3E367C, 0xFF6157A2, 0xFF8072BF, 0xFF0A0C35, 0xFF15113F, 0xFF0A0C35, 0xEB0A0C35, 0xFFFFFEFF, 0xFFD8DEFF, 0xFFC0C9D7}
                                       : Look{0xFFF3F6FF, 0xFFD6DDF3, 0xFFB8C6E4, 0xFF94A7D1, 0xFFFFFFFF, 0xFFFFFFFF, key, 0xF2FFFFFF, 0xFF101545, 0xFF35497B, 0xFF525D6A};
    return night ? Look{0xFF112029, 0xFF324652, 0xFF536773, 0xFF687D85, 0xFF071018, 0xFF0C1419, 0xFF2A3A44, 0xEB071018, 0xFFF6FAFC, 0xFFA7B4BF, 0xFFC0C9D7}
                 : Look{0xFFF3F7F6, 0xFFD6DFDD, 0xFFBCCBC9, 0xFF9AAEAA, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFC3CECE, 0xF2FFFFFF, 0xFF10171A, 0xFF42515D, 0xFF525D6A};
}
uint32_t Al(uint32_t c, float a) { return (c & 0x00FFFFFFu) | ((uint32_t)std::max(0, std::min(255, (int)std::lround(((c >> 24) & 0xFF) * a))) << 24); }
const char* const DASH = "\xE2\x80\x94";
const char* const OSM = "\xC2\xA9 OpenStreetMap contributors";
/** Kartenform: Apex Radius 14, Maxim zwei gegenueberliegende Ecken 15 px, Nitro vier Ecken 14 px abgeschraegt. */
Path mapShape(int fam, float w, float h) {
    Path p;
    if (fam == FAM_MAXIM) { const float k = 15; p.moveTo(k, 0); p.lineTo(w, 0); p.lineTo(w, h - k); p.lineTo(w - k, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else if (fam == FAM_NITRO) { const float k = 14; p.moveTo(k, 0); p.lineTo(w - k, 0); p.lineTo(w, k); p.lineTo(w, h - k); p.lineTo(w - k, h); p.lineTo(k, h); p.lineTo(0, h - k); p.lineTo(0, k); p.close(); }
    else p.addRoundRect(0, 0, w, h, 14, 14);
    return p;
}
/** Nur obere bzw. untere Haelfte der Blockform (Karte oben, Legende unten getrennt). */
Path mapTop(int fam, float w, float h) {
    Path p;
    if (fam == FAM_MAXIM) { const float k = 15; p.moveTo(k, 0); p.lineTo(w, 0); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else if (fam == FAM_NITRO) { const float k = 14; p.moveTo(k, 0); p.lineTo(w - k, 0); p.lineTo(w, k); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, k); p.close(); }
    else { p.moveTo(14, 0); p.lineTo(w - 14, 0); p.quadTo(w, 0, w, 14); p.lineTo(w, h); p.lineTo(0, h); p.lineTo(0, 14); p.quadTo(0, 0, 14, 0); p.close(); }
    return p;
}
std::string lostText(int64_t ms) {
    int64_t s = std::max<int64_t>(0, ms / 1000);
    char b[64];
    if (s < 60) snprintf(b, sizeof b, "GPS-Signal fehlt \xC2\xB7 %lld s", (long long)s);
    else snprintf(b, sizeof b, "GPS-Signal fehlt \xC2\xB7 %lld min", (long long)(s / 60));
    return b;
}
float ease(float u) { u = std::max(0.f, std::min(1.f, u)); return 1 - (1 - u) * (1 - u) * (1 - u); }
}  // namespace

// ================================================================== Painter: Pakete annehmen
void Painter::tripGeoIn(std::shared_ptr<const TripGeo> g) {
    if (!g || g->id != tripId || g->req != tripReq) return;                // fremde Fahrt / veraltete Anfrage
    if (tmap.geo && tmap.geo->id == g->id && g->seq <= tmap.geoSeq && tmap.geo->req == g->req) return;
    tmap.geo = g; tmap.geoSeq = g->seq;
    if (!(g->flags & TG_LIVE) || !g->plane.ok) return;
    // Live-Kamera: neuer Ursprung -> Kamera neu aufsetzen; neue Punkte einspeisen
    bool fresh = tmap.camId != g->id || g->plane.lat0 != tmap.camLat0 || g->plane.lon0 != tmap.camLon0;
    if (fresh) { tmap.cam = LiveCam(); tmap.camId = g->id; tmap.camLastMs = -1; tmap.camLat0 = g->plane.lat0; tmap.camLon0 = g->plane.lon0; }
    tmap.cam.calm = prefs.flowCalm != 0;
    const auto& P = g->track.pts;
    int from = 0;
    while (from < (int)P.size() && P[from].ms <= tmap.camLastMs) from++;
    if (from >= (int)P.size()) return;
    if (tmap.camLastMs >= 0 && (int)P.size() - from > 3) {                // Nachholpaket (Karte war verdeckt, K2): wie beim Oeffnen
        tmap.cam = LiveCam(); tmap.cam.calm = prefs.flowCalm != 0; tmap.camLastMs = -1; from = 0;
    }
    bool init = tmap.camLastMs < 0;
    if (init) from = std::max(0, (int)P.size() - 6);
    int n = (int)P.size() - from;
    bool moved = false;
    for (int i = from; i < (int)P.size(); i++) {
        int64_t at = init ? nowU - (int64_t)(P.size() - 1 - i) * 1000 : nowU;
        // neuer Abschnitt nach bestaetigter Luecke: Kamera direkt aufsetzen, keine Fahrt durch unbekanntes Gebiet
        bool segStart = std::find(g->track.segStart.begin(), g->track.segStart.end(), i) != g->track.segStart.end();
        if (segStart && !init && tmap.camLastMs >= 0) { tmap.cam.fix({at, P[i].e, P[i].n, P[i].kmh, P[i].course, -1, -1}); tmap.cam.settle(at); tmap.reacquireAt = nowU; }
        else tmap.cam.fix({at, P[i].e, P[i].n, P[i].kmh, P[i].course, -1, -1});
        moved |= P[i].kmh >= 6;
    }
    (void)n;
    if (init) { tmap.cam.settle(nowU); tmap.reacquireAt = nowU; }
    else if (moved) tmap.moveFixAt = nowU;
    if (tmap.wasLost && !init) tmap.reacquireAt = nowU;
    tmap.wasLost = false;
    tmap.camLastMs = P.back().ms;
}

// ================================================================== Karte zeichnen
bool Painter::tripMap(Canvas& c, const MapBox& B) {
    auto tc0 = std::chrono::steady_clock::now();
    const TripGeo* G = tmap.geo && tmap.geo->id == tripId && tmap.geo->req == tripReq ? tmap.geo.get() : nullptr;
    const bool night = t.night;
    const Look L = look(fam, night, P3.key);
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    const float W = B.w, H = B.h - B.legend;
    const bool live = G && (G->flags & TG_LIVE);
    const bool hasPts = G && !G->track.pts.empty();
    const bool calm = prefs.flowCalm != 0;
    tmap.load.thermal = flowGovernor().thermal;
    const int lv = tmap.load.eff();                                       // Notstufe nur bei echter Ueberhitzung (0..2)
    const bool plain = calm;                                              // Schmuck und Gesten immer voll (ausser "Bewegung reduzieren")
    bool fast = false;                                                    // kurzer Uebergang laeuft (Geste, Blende): 30 Bilder/s
    uint32_t acc = fam == FAM_APEX && !night ? 0xFF136736 : fam == FAM_MAXIM ? (night ? 0xFFFF5973 : 0xFFAF0033) : fam == FAM_NITRO ? (night ? 0xFF52F6FF : 0xFF0044B8) : P3.a;
    if (fam == FAM_APEX && night) acc = P3.a;
    const uint32_t warnY = night ? 0xFFFFD467 : 0xFF8A4600;
    bool anim = false;
    int64_t lostMs = live && hasPts && G->fixAt > 0 ? nowU - G->fixAt : -1;
    // K2: Karte eben wieder sichtbar und das Paket stammt von vorher -> erst das naechste Paket abwarten (kein falsches "GPS fehlt")
    bool stale = live && hasPts && G->fixAt > 0 && G->fixAt < tmap.shownAt && nowU - tmap.shownAt < 2500;
    bool lost = live && hasPts && !stale && (G->fixAt == 0 || lostMs >= 2000);
    if (live && lost) tmap.wasLost = true;
    const float ppd = k * 1.25f * hs;                                     // echte Bildpunkte je Displaypixel

    // ---------------------------------------------------------------- Kamera
    // Vorgabe (v2.19-Nachtrag): Die Karte dreht sich in keinem Theme und keinem Zustand – Norden immer oben, nur der Pfeil
    // dreht. Der Kartenwinkel ist deshalb eine Konstante (jede Zuweisung waere ein Uebersetzungsfehler).
    constexpr double theta = 0;
    double cE = 0, cN = 0, s = 1.6; float ax = W / 2, ay = H / 2;
    bool cam = false;
    if (hasPts && live) {
        tmap.cam.calm = calm;
        if (lost) tmap.cam.lost();
        tmap.cam.step(nowU);
        cE = tmap.cam.camE; cN = tmap.cam.camN; s = tmap.cam.s * ppd;
        ay = H * tmap.cam.anchorY;
        anim |= tmap.cam.moving;
        cam = true;
    } else if (hasPts) {
        if (tmap.viewFor != G || std::fabs(tmap.viewW - W) > 0.5f || std::fabs(tmap.viewH - H) > 0.5f) {
            std::vector<GeoRect> occ = {{W - 72, 9, W - 8, 73}, {14, H - 40, 190, H - 14}};
            if (fam == FAM_MAXIM) { occ.push_back({0, 18, 300, 62}); occ.push_back({W - 125, 16, W - 77, 64}); }
            else { occ.push_back({16, 18, 60, 62}); occ.push_back({70, 18, 340, 62}); }
            occ.push_back({W - 290, H - 40, W - 14, H - 14});
            tmap.view = geoArchiveView(G->track, G->info, W, H, occ);
            tmap.viewFor = G; tmap.viewW = W; tmap.viewH = H;
        }
        cE = tmap.view.cE; cN = tmap.view.cN; s = tmap.view.s;
        cam = tmap.view.ok;
    }

    // ---------------------------------------------------------------- Strassen anfordern / uebernehmen
    MapService& MS = MapService::get();
    bool roads = false, gridOnly = false, patchy = false;
    if (cam && lv >= 2) gridOnly = true;                                  // Notstufe 2 (kritisch heiss): nur GPS-Spur, keine Kachelauftraege
    else if (cam && G->plane.ok) {
        // Nordkarte ohne Drehung: sichtbare Halbachsen vom Anker aus (kein Drehvorrat noetig -> weniger Kacheln und Ecken)
        double visE = std::max(ax, W - ax) * s, visN = std::max(ay, H - ay) * s;
        double ext = std::max(visE, visN);
        auto covers = [&](const MapReq& r) {
            double hN = r.halfN < 0 ? r.half : r.halfN;
            return r.plane.lat0 == G->plane.lat0 && r.plane.lon0 == G->plane.lon0 && std::fabs(cE - r.cE) + visE <= r.half && std::fabs(cN - r.cN) + visN <= hN &&
                   s / r.s > 0.85 && s / r.s < 1.18;
        };
        if (!tmap.reqValid || !covers(tmap.req) || tmap.reqIndexGen != MS.indexGen()) {
            MapReq r; r.plane = G->plane; r.cE = cE; r.cN = cN; r.s = s;
            double mg = live ? std::max(250.0, 0.35 * ext) : 0.06 * std::max(visE, visN);
            r.half = visE + mg; r.halfN = visN + mg; r.visHalf = visE; r.visHalfN = visN;
            r.shortSideM = std::min(W, H) * s;
            if (live) { r.density = true; r.dE = tmap.cam.camE; r.dN = tmap.cam.camN; }
            r.gen = MS.request(r);
            tmap.cacheHeld = true;
            tmap.req = r; tmap.reqValid = true; tmap.reqIndexGen = MS.indexGen();
        }
        auto m = MS.latest();
        if (m && m->plane.ok && m->plane.lat0 == G->plane.lat0 && m->plane.lon0 == G->plane.lon0 && m->indexGen == MS.indexGen()) {
            if (m != tmap.mesh) {
                if (!tmap.mesh && m->roads()) tmap.meshShownAt = nowU;
                tmap.mesh = m;
                if (live && m->density >= 0) tmap.cam.densityEval(m->density, m->densityGood, nowU, m->cE, m->cN);
            }
        } else if (m && !(m->plane.lat0 == G->plane.lat0 && m->plane.lon0 == G->plane.lon0)) tmap.mesh.reset();
        if (tmap.mesh && tmap.mesh->plane.lat0 == G->plane.lat0 && tmap.mesh->plane.lon0 == G->plane.lon0) {
            const MapMesh& M = *tmap.mesh;
            roads = M.roads();
            gridOnly = !roads && (M.tooMany || M.noIndex || M.present == 0);
            patchy = roads && (M.missing + M.bad) > 0;
        } else gridOnly = !MS.hasIndex();
    }
    // Strassenfarben (gleiche Geometrie fuer Hell/Dunkel), einmalige ruhige Blende hoechstens 160 ms
    float fade = roads ? (plain ? 1.f : std::min(1.f, (nowU - tmap.meshShownAt) / 160.f)) : 1.f;
    if (fade < 1) { anim = true; fast = true; }
    if (roads) {
        uint32_t key = (uint32_t)fam * 7919u + (night ? 1u : 0u) + (uint32_t)(fade * 255) * 31u;
        if (tmap.argbFor != tmap.mesh.get() || tmap.argbKey != key) {
            uint32_t col[MC_N];
            mapRoadColors(mapLook(fam, night), col);
            const MapMesh& M = *tmap.mesh;
            tmap.roadArgb.resize(M.cls.size());
            for (size_t i = 0; i < M.cls.size(); i++) {
                uint32_t cc = col[M.cls[i] < MC_N ? M.cls[i] : 0];
                if (fade < 1) cc = (cc & 0x00FFFFFFu) | ((uint32_t)(255 * fade) << 24);
                tmap.roadArgb[i] = cc;
            }
            tmap.argbFor = tmap.mesh.get(); tmap.argbKey = key;
        }
    }

    // ---------------------------------------------------------------- Spur (Welt), nur bei Aenderung neu
    const float trW = B.big ? 8.5f : live ? 8.f : 7.f;
    if (cam) {
        // K3: Auswahlquadrat um die Kamera mit Vorrat (wie der Strassenauftrag). Neu trianguliert wird nur bei neuem Paket
        // (1 Hz), Tag/Nacht, Breite, Massstab ±7 % oder wenn der sichtbare Ausschnitt (Nordkarte: Halbachsen vE/vN) den Vorrat
        // in Ost ODER Nord verlaesst – nicht mehr bei jeder Kamerabewegung.
        const double vE = std::max(ax, W - ax) * s, vN = std::max(ay, H - ay) * s;
        double half = live ? std::max(vE, vN) + std::max(250.0, 0.35 * std::max(vE, vN)) : 1e12;
        bool rebuild = tmap.trackFor != G || tmap.trackNight != night || tmap.trackW != trW || s / tmap.trackS < 0.93 || s / tmap.trackS > 1.07 ||
                       (live && (std::fabs(cE - tmap.trackCE) + vE > tmap.trackHalf || std::fabs(cN - tmap.trackCN) + vN > tmap.trackHalf));
        if (rebuild) {
            tmap.olXY.clear(); tmap.trXY.clear(); tmap.olC.clear(); tmap.trC.clear();
            const GeoTrack& T = G->track;
            std::vector<int> keep; std::vector<float> pts; std::vector<uint32_t> ec, oc;
            for (int sg = 0; sg < T.segments(); sg++) {
                int a = T.segStart[sg], b = T.segEnd(sg);
                if (live && sg == T.segments() - 1) b = std::max(a + 1, b - 1);      // letzte Kante laeuft live mit
                // nur Punkte im Ladebereich (live), sonst alles
                int i = a;
                while (i < b) {
                    if (live) while (i < b && (std::fabs(T.pts[i].e - cE) > half || std::fabs(T.pts[i].n - cN) > half)) i++;
                    if (i >= b) break;
                    int j = i;
                    if (live) while (j < b && std::fabs(T.pts[j].e - cE) <= half && std::fabs(T.pts[j].n - cN) <= half) j++;
                    else j = b;
                    int i0 = std::max(a, i - 1), j0 = std::min(b, j + 1);
                    geoSimplify(T.pts, i0, j0, (float)(0.5 * s), keep);
                    pts.clear(); ec.clear(); oc.clear();
                    for (size_t q = 0; q < keep.size(); q++) { pts.push_back(T.pts[keep[q]].e); pts.push_back(-T.pts[keep[q]].n); }
                    for (size_t q = 0; q + 1 < keep.size(); q++) {
                        const GeoPt& p0 = T.pts[keep[q]]; const GeoPt& p1 = T.pts[keep[q + 1]];
                        float v = std::isnan(p0.kmh) || std::isnan(p1.kmh) ? NAN : (p0.kmh + p1.kmh) / 2;
                        ec.push_back(geoSpeedColor(geoSpeedBucket(v), night)); oc.push_back(L.outline);
                    }
                    if (oc.empty()) { oc.push_back(L.outline); ec.push_back(geoSpeedColor(geoSpeedBucket(T.pts[keep[0]].kmh), night)); }
                    meshStroke<uint32_t>(pts.data(), (int)keep.size(), (float)((trW + 5) / 2 * s), true, oc.data(), tmap.olXY, tmap.olC);
                    meshStroke<uint32_t>(pts.data(), (int)keep.size(), (float)(trW / 2 * s), true, ec.data(), tmap.trXY, tmap.trC);
                    i = j;
                }
            }
            tmap.trackBuilds++;
            tmap.trackFor = G; tmap.trackNight = night; tmap.trackW = trW; tmap.trackS = s; tmap.trackCE = cE; tmap.trackCN = cN; tmap.trackHalf = half;
        }
    }

    // ---------------------------------------------------------------- Flaeche
    c.save();
    c.translate(B.x, B.y);
    Path block = mapShape(fam, W, B.h), top = mapTop(fam, W, H);
    c.drawPath(block, Paint(L.legend));
    c.drawPath(top, Paint(L.map));
    c.save();
    c.clipPath(top);
    auto toScreen = [&](double e, double n, float& x, float& y) { double X, Y; geoScreen(e - cE, n - cN, theta, s, ax, ay, X, Y); x = (float)X; y = (float)Y; };
    GeoBar bar = geoScaleBar(s, 105);
    // Raster: Warten auf GPS (neutral, ohne Bezug) bzw. nur GPS-Spur (Massstababstand, dreht mit)
    bool waiting = live && !hasPts && !(G && (G->flags & TG_GPSOFF));
    if (waiting || (cam && gridOnly)) {
        double step = waiting ? 40 : bar.meters > 0 ? bar.meters : 100;
        double sp = waiting ? 1 : s;
        int n = (int)std::ceil(std::hypot(W, H) / (step / sp) / 2) + 1;
        std::vector<float> g; std::vector<uint32_t> gc;
        float hw = (float)(0.5 * sp);
        double gE = waiting ? 0 : std::floor(cE / step) * step, gN = waiting ? 0 : std::floor(cN / step) * step;
        for (int i = -n; i <= n; i++) {
            float x = (float)(gE + i * step), y = (float)(-(gN + i * step)), L0 = (float)(n * step);
            float a1[4] = {x, (float)(-gN) - L0, x, (float)(-gN) + L0}, a2[4] = {(float)gE - L0, y, (float)gE + L0, y};
            uint32_t col = Al(L.fine, night ? 0.75f : 0.9f);
            meshStroke<uint32_t>(a1, 2, hw, false, &col, g, gc); meshStroke<uint32_t>(a2, 2, hw, false, &col, g, gc);
        }
        c.save();
        if (waiting) { c.translate(W / 2, H / 2); }
        else { c.translate(ax, ay); c.rotate((float)-theta); c.scale((float)(1 / s), (float)(1 / s)); c.translate((float)-cE, (float)cN); }
        c.drawTriangles(g.data(), gc.data(), (int)gc.size());
        c.restore();
    }
    if (cam) {
        c.save();
        c.translate(ax, ay); c.rotate((float)-theta); c.scale((float)(1 / s), (float)(1 / s)); c.translate((float)-cE, (float)cN);
        if (roads) {
            // nur Zellen im sichtbaren Ausschnitt (invers transformierte Ecken der Kartenflaeche + eine Zelle Rand)
            const MapMesh& M = *tmap.mesh;
            const int NC = MAP_CELLS * MAP_CELLS;
            if (M.cell.size() == (size_t)MC_N * NC + 1 && M.cell.back() == tmap.roadArgb.size()) {
                double th = theta * M_PI / 180, co = std::cos(th), si = std::sin(th);
                double x0 = 1e18, x1 = -1e18, y0 = 1e18, y1 = -1e18;
                for (int q = 0; q < 4; q++) {
                    double dx = (q & 1 ? W : 0) - ax, dy = (q & 2 ? H : 0) - ay;
                    double X = cE + s * (co * dx - si * dy), Y = -cN + s * (si * dx + co * dy);
                    x0 = std::min(x0, X); x1 = std::max(x1, X); y0 = std::min(y0, Y); y1 = std::max(y1, Y);
                }
                int i0 = std::max(0, (int)std::floor((x0 - M.gx0) / M.gcw) - 1), i1 = std::min(MAP_CELLS - 1, (int)std::floor((x1 - M.gx0) / M.gcw) + 1);
                int j0 = std::max(0, (int)std::floor((y0 - M.gy0) / M.gch) - 1), j1 = std::min(MAP_CELLS - 1, (int)std::floor((y1 - M.gy0) / M.gch) + 1);
                // Notstufe 1 (ernst heiss): ohne feine Strassen
                for (int cl = 0; cl < MC_N && i0 <= i1; cl++) for (int j = j0; j <= j1; j++) {
                    if (cl == MC_FINE && lv >= 1) break;
                    size_t b0 = M.cell[(size_t)cl * NC + j * MAP_CELLS + i0];
                    size_t b1 = M.cell[(size_t)cl * NC + j * MAP_CELLS + i1 + 1];      // Zeilenende = Anfang der naechsten Zelle
                    if (b1 > b0) c.drawTriangles(&M.xy[b0 * 2], &tmap.roadArgb[b0], (int)(b1 - b0));
                }
            } else c.drawTriangles(M.xy.data(), tmap.roadArgb.data(), (int)tmap.roadArgb.size());
        }
        c.drawTriangles(tmap.olXY.data(), tmap.olC.data(), (int)tmap.olC.size());
        c.drawTriangles(tmap.trXY.data(), tmap.trC.data(), (int)tmap.trC.size());
        // beweglicher Endabschnitt: vorletzter Punkt bis zur angezeigten Position (keine Bewegung ueber den juengsten Fix hinaus)
        const GeoTrack& T = G->track;
        if (live && T.pts.size() >= 2 && T.segments() > 0 && T.segEnd(T.segments() - 1) - T.segStart.back() >= 2) {
            const GeoPt& p0 = T.pts[T.pts.size() - 2]; const GeoPt& p1 = T.pts.back();
            float seg[4] = {p0.e, -p0.n, (float)tmap.cam.camE, (float)-tmap.cam.camN};
            float v = std::isnan(p0.kmh) || std::isnan(p1.kmh) ? NAN : (p0.kmh + p1.kmh) / 2;
            uint32_t ec = geoSpeedColor(geoSpeedBucket(v), night), oc = L.outline;
            tmap.tipXY.clear(); tmap.tipOl.clear(); tmap.tipC.clear(); tmap.tipOC.clear();
            meshStroke<uint32_t>(seg, 2, (float)((trW + 5) / 2 * s), true, &oc, tmap.tipOl, tmap.tipOC);
            meshStroke<uint32_t>(seg, 2, (float)(trW / 2 * s), true, &ec, tmap.tipXY, tmap.tipC);
            c.drawTriangles(tmap.tipOl.data(), tmap.tipOC.data(), (int)tmap.tipOC.size());
            c.drawTriangles(tmap.tipXY.data(), tmap.tipC.data(), (int)tmap.tipC.size());
        }
        c.restore();
        // Lueckenenden: offener Ring r 5, neutrale Kontur 2 px
        for (int sg = 1; sg < T.segments(); sg++) {
            for (int idx : {T.segStart[sg] - 1, T.segStart[sg]}) {
                float x, y; toScreen(T.pts[idx].e, T.pts[idx].n, x, y);
                if (x < -10 || y < -10 || x > W + 10 || y > H + 10) continue;
                ring(c, x, y, 5, L.outline, 4); ring(c, x, y, 5, L.neutral, 2);
            }
        }
        // Start / Ende (Archiv) bzw. Fahrzeug (live)
        const uint32_t white = 0xFFFFFFFF, dark = night ? L.outline : 0xFF1B2228;
        uint32_t dotC = fam == FAM_MAXIM ? 0xFFFFD467 : fam == FAM_NITRO ? (night ? 0xFF52F6FF : 0xFF0044B8) : acc;
        uint32_t sqC = fam == FAM_MAXIM ? 0xFFFF5973 : fam == FAM_NITRO ? 0xFFFFC52A : acc;
        auto ringMark = [&](float x, float y, float r) { circle(c, x, y, r, dark); ring(c, x, y, r - 4.5f, white, 3); circle(c, x, y, r - 8.5f, dotC); };
        auto squareMark = [&](float x, float y) { c.drawRect(x - 12, y - 12, x + 12, y + 12, Paint(dark)); c.drawRect(x - 9, y - 9, x + 9, y + 9, Paint(white)); c.drawRect(x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, Paint(sqC)); };
        if (!live) {
            float fx, fy, lx, ly;
            toScreen(T.pts.front().e, T.pts.front().n, fx, fy); toScreen(T.pts.back().e, T.pts.back().n, lx, ly);
            bool same = std::hypot(fx - lx, fy - ly) < 8;
            if (G->info.kind == GK_SINGLE) ringMark(fx, fy, 12.5f);
            else if (same) { circle(c, fx, fy, 18, dark); ring(c, fx, fy, 15.5f, white, 3); squareMark(lx, ly); }   // Rundfahrt: Ring um Quadrat
            else { ringMark(fx, fy, 12.5f); squareMark(lx, ly); }
        } else {
            float x = ax, y = ay;
            if (lost) {                                                       // offener gelber Standortring statt Keil
                ring(c, x, y, 15, dark, 7); ring(c, x, y, 15, warnY, 3.5f);
            } else {
                bool arrow = tmap.cam.arrow && !std::isnan(tmap.cam.markerDeg);
                float md = tmap.cam.markerDeg;                                   // Nordkarte: Pfeilwinkel = (geglaetteter) Kurs
                auto wedge = [&](float sc) { Path w; w.moveTo(0, -22 * sc); w.lineTo(16 * sc, 16 * sc); w.lineTo(0, 7 * sc); w.lineTo(-16 * sc, 16 * sc); w.close(); return w; };
                if (fam == FAM_APEX) {
                    if (!plain) circle(c, x, y, 41, Al(acc, 0.08f));
                    ring(c, x, y, 32, Al(acc, 0.55f), 1.2f);
                    float u = plain ? 1.f : ease((nowU - tmap.moveFixAt) / 160.f);
                    if (u < 1) { anim = true; fast = true; }
                    float rn = 36 - 4 * u;
                    for (int q = 0; q < 4; q++) {
                        float an = (float)(q * M_PI / 2), co = std::cos(an), si = std::sin(an);
                        float r0 = q % 2 ? rn : 32.f;                            // zwei Kerben laufen bei neuem bewegten Fix ein
                        ln(c, x + co * (r0 + 1), y + si * (r0 + 1), x + co * (r0 + 7), y + si * (r0 + 7), acc, 2, CAP_BUTT);
                    }
                    circle(c, x, y, 25, dark);
                    if (arrow) { c.save(); c.translate(x, y); c.rotate(md); c.drawPath(wedge(0.78f), Paint(acc)); c.restore(); }
                    else circle(c, x, y, 8, acc);
                } else if (fam == FAM_MAXIM) {
                    Path rh; rh.moveTo(x, y - 27); rh.lineTo(x + 24, y); rh.lineTo(x, y + 27); rh.lineTo(x - 24, y); rh.close();
                    c.drawPath(rh, Paint(dark));
                    ln(c, x - 31, y, x - 25, y, white, 2.2f, CAP_BUTT); ln(c, x + 25, y, x + 31, y, white, 2.2f, CAP_BUTT);
                    if (arrow) { c.save(); c.translate(x, y); c.rotate(md); c.drawPath(wedge(0.62f), Paint(0xFFFF7F72)); c.restore(); }
                    else circle(c, x, y, 8, 0xFFFF7F72);
                } else {
                    uint32_t cy = night ? 0xFF52F6FF : 0xFF0A8FC0;
                    if (arrow) {
                        c.save(); c.translate(x, y); c.rotate(md);
                        Path w = wedge(1.f);
                        c.drawPath(w, Paint::strokeP(0xFF0A0C35, 6, CAP_ROUND, JOIN_ROUND)); c.drawPath(w, Paint(cy));
                        c.restore();
                    } else { circle(c, x, y, 12, 0xFF0A0C35); circle(c, x, y, 9, cy); }
                }
            }
        }
    }
    c.restore();   // Clip

    // ---------------------------------------------------------------- Leerzustaende
    auto center = [&](const std::string& a, const std::string& b2) {
        float cy = H / 2;
        if (!a.empty()) { float w = std::max(measure(c, a, FB, 20), b2.empty() ? 0.f : measure(c, b2, FI, 16)) + 48;
            rrect(c, W / 2 - w / 2, cy - 64, W / 2 + w / 2, cy + (b2.empty() ? 30 : 50), 14, L.plate);
            tripNoGps(c, W / 2, cy - 30, 34, L.sub);
            text(c, a, W / 2, cy + 18, FB, 20, L.ink, AL_CENTER);
            if (!b2.empty()) text(c, b2, W / 2, cy + 40, FI, 16, L.sub, AL_CENTER); }
    };
    bool chart = false;
    if (!G) {}
    else if (waiting) center("Warte auf GPS", "");
    else if ((G->flags & TG_GPSOFF) && !hasPts) center("GPS-Aufzeichnung aus", "");
    else if (!hasPts) {
        const TripSeries* sp = nullptr;
        for (const auto& se : trip.P) if (se.key == "kmh" || se.key == "gpsKmh") { sp = &se; break; }
        bool vals = false;
        if (sp) for (float v : sp->mx) if (!std::isnan(v)) { vals = true; break; }
        if (vals) {                                                         // kleine Zeitreihe "Tempo über Zeit" mit echten Luecken
            chart = true;
            float l = 40, r = W - 40, tp = 70, b = H - 50;
            text(c, "Tempo \xC3\xBC" "ber Zeit", l, 44, FB, 17, L.ink, AL_LEFT);
            text(c, sp->maxText, r, 44, FI, 15, L.sub, AL_RIGHT);
            ln(c, l, b, r, b, L.fine, 1.2f, CAP_BUTT);
            int n = (int)sp->mx.size();
            Path pa; bool open = false;
            for (int i = 0; i < n; i++) {
                float v = sp->mx[i];
                if (std::isnan(v)) { if (open) { c.drawPath(pa, Paint::strokeP(acc, 2.5f, CAP_ROUND, JOIN_ROUND)); pa.reset(); open = false; } continue; }
                float x = l + (r - l) * (i + 0.5f) / n, y = b - (b - tp) * std::max(0.f, std::min(1.f, (v - sp->lo) / std::max(1e-3f, sp->hi - sp->lo)));
                if (!open) { pa.moveTo(x, y); open = true; } else pa.lineTo(x, y);
            }
            if (open) c.drawPath(pa, Paint::strokeP(acc, 2.5f, CAP_ROUND, JOIN_ROUND));
            char tb[32]; int64_t m = sp->dur / 60000;
            snprintf(tb, sizeof tb, "%lld:%02lld", (long long)(m / 60), (long long)(m % 60));
            text(c, "0:00", l, b + 22, FI, 15, L.sub, AL_LEFT); text(c, tb, r, b + 22, FI, 15, L.sub, AL_RIGHT);
            text(c, "Keine GPS-Punkte erfasst", W / 2, b + 22, FI, 15, L.sub, AL_CENTER);
        } else center("Keine GPS-Punkte erfasst", "");
    }

    // ---------------------------------------------------------------- feste Beschriftung
    if (cam) {
        // Nordanzeige r = 26 bei (W−40, 41): Kerben alle 15°, farbige Nadel geografisch nach Norden, N aufrecht
        float kx = W - 40, ky = 41;
        circle(c, kx, ky, 26, L.plate);
        ring(c, kx, ky, 26, Al(L.sub, 0.6f), 1.2f);
        for (int i = 0; i < 24; i++) {
            float an = (float)((i * 15 - theta - 90) * M_PI / 180), co = std::cos(an), si = std::sin(an);
            float r0 = i % 6 == 0 ? 19.f : 21.5f;
            ln(c, kx + co * r0, ky + si * r0, kx + co * 24, ky + si * 24, Al(L.sub, i % 6 == 0 ? 0.95f : 0.55f), 1.1f, CAP_BUTT);
        }
        c.save(); c.translate(kx, ky); c.rotate((float)-theta);
        Path nd; nd.moveTo(0, -19); nd.lineTo(4.5f, -9); nd.lineTo(-4.5f, -9); nd.close();
        c.drawPath(nd, Paint(fam == FAM_MAXIM ? 0xFFFF5973 : acc));
        c.restore();
        text(c, "N", kx, ky + 6, FB, 15, L.ink, AL_CENTER);
        // Massstab links unten, 26 px Platte, Laenge = Meter / aktuelle Meter pro Pixel (auch waehrend des Zooms)
        if (bar.px > 0) {
            float tw = measure(c, bar.text, FB, 15), pw = bar.px + tw + 36;
            rrect(c, 14, H - 40, 14 + pw, H - 14, 7, L.plate);
            float bx0 = 26, by0 = H - 22;
            ln(c, bx0, by0, bx0 + bar.px, by0, L.ink, 2, CAP_BUTT);
            ln(c, bx0, by0 - 6, bx0, by0 + 1, L.ink, 2, CAP_BUTT); ln(c, bx0 + bar.px, by0 - 6, bx0 + bar.px, by0 + 1, L.ink, 2, CAP_BUTT);
            text(c, bar.text, bx0 + bar.px + 12, H - 21.5f, FB, 15, L.ink, AL_LEFT);
        }
        // Kartennachweis rechts unten (nur bei sichtbarer OSM-Geometrie), eigene vorrangige Trefferflaeche
        if (roads) {
            float tw = measure(c, OSM, FI, 14), pw = std::max(244.f, tw + 26);
            rrect(c, W - 14 - pw, H - 40, W - 14, H - 14, 7, L.plate);
            text(c, OSM, W - 14 - pw / 2, H - 22, FI, 14, L.ink, AL_CENTER);
        }
    }
    // Ansicht wechseln (Ecksymbol 42 px): Apex/Nitro (38,40), Maxim (W−101,40); vier Ecken nach aussen bzw. innen
    float tx = fam == FAM_MAXIM ? W - 101 : 38, ty = 40;
    {
        bool pr = pressed == (int)hits.size() + 1;
        (void)pr;
        rrect(c, tx - 21, ty - 21, tx + 21, ty + 21, fam == FAM_APEX ? 9.f : 4.f, L.plate);
        float o = 12, k2 = 7, d = B.big ? -1.f : 1.f;
        for (int q = 0; q < 4; q++) {
            float sx = q & 1 ? 1.f : -1.f, sy = q & 2 ? 1.f : -1.f;
            float px = tx + sx * (B.big ? 4.f : o), py = ty + sy * (B.big ? 4.f : o);
            ln(c, px, py, px - sx * k2 * d, py, L.ink, 2.4f, CAP_ROUND);
            ln(c, px, py, px, py - sy * k2 * d, L.ink, 2.4f, CAP_ROUND);
        }
    }
    // Kurzinfo / GPS-Status
    {
        std::string a, b2; bool warn = false;
        const std::string dauer = [&] { for (const auto& e : trip.O) if (e.k == "Dauer") return e.v; return std::string(DASH); }();
        if (G && hasPts) {
            if (live) {
                if (lost) { a = lostText(G->fixAt ? lostMs : 0); warn = true; }
                else if (B.big || fam != FAM_APEX) { char b[32]; if (std::isnan(G->gpsKmh)) a = std::string(DASH) + " km/h"; else { snprintf(b, sizeof b, "%d km/h", (int)std::lround(G->gpsKmh)); a = b; } }
            } else if (G->info.kind == GK_REGULAR && !G->info.discrepancy && B.big) a = (trip.kBig.empty() ? DASH : trip.kBig) + " \xC2\xB7 " + dauer;
            else a = G->info.label;
            if (!live && G->info.kind == GK_PARTIAL && B.big) b2 = "Gesamt " + (trip.kBig.empty() ? std::string(DASH) : trip.kBig);
            else if (!live && G->info.discrepancy && B.big) b2 = "Gesamt " + (trip.kBig.empty() ? std::string(DASH) : trip.kBig);
            std::string mapNote = gridOnly ? "Nur GPS-Spur" : patchy ? "Stra\xC3\x9F" "ennetz l\xC3\xBC" "ckenhaft" : (G->flags & TG_DAMAGED) ? "Teilarchiv" : "";
            if (!mapNote.empty()) b2 = b2.empty() ? mapNote : b2 + " \xC2\xB7 " + mapNote;
            // Grossansicht im Archiv: Uhrzeiten der Spur (nicht zwangslaeufig Fahrtbeginn/-ende), nie Koordinaten
            if (!live && B.big && trip.rFirst.size() >= 5 && trip.rLast.size() >= 5) {
                std::string f5 = trip.rFirst.substr(0, 5), l5 = trip.rLast.substr(0, 5);
                std::string tl = f5 == l5 ? "GPS-Punkt " + f5 : "Erster GPS-Punkt " + f5 + " \xC2\xB7 Letzter GPS-Punkt " + l5;
                b2 = b2.empty() ? tl : b2 + " \xC2\xB7 " + tl;
            }
        }
        if (fam == FAM_APEX && live && hasPts) {                         // ruhiger GPS-Status rechts vor dem Kompass
            std::string st = lost ? a : "GPS";
            float tw = measure(c, st, FB, 15), r = W - 76, l = r - tw - (lost ? 26 : 44);
            rrect(c, l, 22, r, 60, 8, L.plate);
            if (!lost) for (int q = 0; q < 3; q++) c.drawRect(l + 13 + q * 5.f, 47 - 4.f * (q + 1), l + 16 + q * 5.f, 47, Paint(acc));
            text(c, st, r - 12, 47, FB, 15, lost ? warnY : acc, AL_RIGHT);
            a = B.big ? (std::isnan(G->gpsKmh) ? std::string(DASH) : std::to_string((int)std::lround(G->gpsKmh))) + " km/h \xC2\xB7 " + (trip.kBig.empty() ? DASH : trip.kBig) : "";
            if (lost) a = B.big ? std::string(DASH) + " km/h" : "";
        }
        if (a.empty() && !b2.empty()) { a = b2; b2.clear(); }            // Kartengrundlage auch ohne Kurzinfo nennen ("Nur GPS-Spur")
        if (!a.empty()) {
            float x0 = fam == FAM_MAXIM ? 10.f : 72.f, h2 = b2.empty() ? 40.f : 58.f;
            const Face& KF = fam == FAM_APEX ? FB : BI;
            float ks = fam == FAM_APEX ? 17.f : 21.f;
            float tw = std::max(measure(c, a, KF, ks), b2.empty() ? 0.f : measure(c, b2, FI, 14));
            float maxW = (fam == FAM_MAXIM ? W - 140 : W - 160) - x0;
            if (tw > maxW) tw = maxW;
            uint32_t ink = warn ? warnY : L.ink;
            if (fam == FAM_MAXIM) {
                // burgunderrotes Statusband mit Korallkante; Randmarke laeuft beim ersten Fix/Wiederempfang 8 px ein
                Path band; float r = x0 + tw + 36;
                band.moveTo(x0 + 8, 18); band.lineTo(r + 10, 18); band.lineTo(r, 18 + h2); band.lineTo(x0, 18 + h2); band.close();
                c.drawPath(band, Paint(night ? 0xFF3A0D24 : 0xFF5E1431));
                Path edge; edge.moveTo(x0 + 8, 18); edge.lineTo(x0 + 14, 18); edge.lineTo(x0 + 6, 18 + h2); edge.lineTo(x0, 18 + h2); edge.close();
                c.drawPath(edge, Paint(0xFFFF7F72));
                float u = plain || !live ? 1.f : ease((nowU - tmap.reacquireAt) / 140.f);
                if (u < 1) { anim = true; fast = true; }
                ln(c, 20 - 8 * (1 - u), -1.5f, 126 - 8 * (1 - u), -1.5f, 0xFFFF7F72, 3, CAP_BUTT);
                text(c, cut(c, a, maxW, BI, ks), x0 + 24, 18 + 28, BI, ks, warn ? 0xFFFFD467 : 0xFFFFFFF9, AL_LEFT);
                if (!b2.empty()) text(c, cut(c, b2, maxW, FI, 14), x0 + 24, 18 + 48, FI, 14, 0xFFEBCEDC, AL_LEFT);
            } else if (fam == FAM_NITRO) {
                Path pl; float r = x0 + tw + 64;
                pl.moveTo(x0 + 10, 18); pl.lineTo(r + 8, 18); pl.lineTo(r - 4, 18 + h2); pl.lineTo(x0, 18 + h2); pl.close();
                c.drawPath(pl, Paint(night ? 0xFF3B2F9E : 0xFF5A2BD9));
                c.drawPath(pl, Paint::strokeP(0xFF0A0C35, 2.5f, CAP_ROUND, JOIN_ROUND));
                // gelber Blitz neben der Kurzinfo; Kerbe in 180 ms um 6 px in die Lasche
                float u = plain || !live ? 1.f : ease((nowU - tmap.reacquireAt) / 180.f);
                if (u < 1) { anim = true; fast = true; }
                ico3(c, x0 + 24 - 6 * (1 - u), 18 + h2 / 2 - (b2.empty() ? 0 : 9), 11, 22, 0xFFFFCE45, 1.2f);
                text(c, cut(c, a, maxW, BI, ks), x0 + 44, 18 + 28, BI, ks, warn ? 0xFFFFD467 : 0xFFFFFFFF, AL_LEFT);
                if (!b2.empty()) text(c, cut(c, b2, maxW, FI, 14), x0 + 44, 18 + 48, FI, 14, 0xFFD8DEFF, AL_LEFT);
            } else {
                rrect(c, x0, 19, x0 + tw + 28, 19 + h2, 8, L.plate);
                text(c, cut(c, a, maxW, FB, ks), x0 + 14, 19 + 26, FB, ks, ink, AL_LEFT);
                if (!b2.empty()) text(c, cut(c, b2, maxW, FI, 14), x0 + 14, 19 + 46, FI, 14, L.sub, AL_LEFT);
            }
        }
    }
    // Rahmen und Trennlinie zur Legende
    c.drawPath(block, Paint::strokeP(L.frame, fam == FAM_NITRO ? 4.f : fam == FAM_MAXIM ? 1.6f : 1.4f, CAP_BUTT, JOIN_MITER));
    if (B.legend > 0) ln(c, 0, H, W, H, Al(L.frame, 0.9f), 1.2f, CAP_BUTT);

    // ---------------------------------------------------------------- Tempolegende (entfaellt ohne Spur)
    if (B.legend > 0 && hasPts && !chart) {
        static const char* const LB[5] = {"0\xE2\x80\x93" "29", "30\xE2\x80\x93" "59", "60\xE2\x80\x93" "99", "100+", "ohne Wert"};
        float ly = H + B.legend / 2 + 5.5f, sw = B.big ? 32.f : 17.f, sh = B.big ? 7.f : 6.f, fs = B.big ? 17.f : 15.f;
        std::string title = B.big ? "Tempo \xC2\xB7 km/h" : "km/h";
        text(c, title, 18, ly, FB, fs, L.sub, AL_LEFT);
        float x = 18 + measure(c, title, FB, fs) + (B.big ? 30.f : 22.f), wi[5], sum = 0;
        for (int i = 0; i < 5; i++) { wi[i] = sw + 10 + measure(c, LB[i], i == 4 ? FI : FB, fs); sum += wi[i]; }
        float gap = std::max(12.f, (W - 18 - x - sum) / 4);
        if (!B.big) gap = std::min(gap, 26.f);
        for (int i = 0; i < 5; i++) {
            float yc = ly - fs * 0.36f;
            c.drawRoundRect(x, yc - sh / 2, x + sw, yc + sh / 2, sh / 2, sh / 2, Paint(geoSpeedColor(i, night)));
            text(c, LB[i], x + sw + 10, ly, i == 4 ? FI : FB, fs, i == 4 ? L.sub : L.ink, AL_LEFT);
            x += wi[i] + gap;
        }
    }
    c.restore();

    // ---------------------------------------------------------------- Trefferflaechen (Seitenkoordinaten in Displaypixeln)
    if (G) {
        hitD(B.x, B.y, B.x + W, B.y + H, [this] { tripBig = !tripBig; tmap.bigT0 = uptime(); });
        hitD(B.x + tx - 26, B.y + ty - 26, B.x + tx + 26, B.y + ty + 26, [this] { tripBig = !tripBig; tmap.bigT0 = uptime(); });
        if (roads && cam) {
            float tw = std::max(244.f, measure(c, OSM, FI, 14) + 26);
            hitD(B.x + W - 14 - tw, B.y + H - 50, B.x + W - 4, B.y + H - 4, [this] { tmap.sources = true; });
        }
    }
    float us = std::chrono::duration<float, std::micro>(std::chrono::steady_clock::now() - tc0).count();
    if (tmap.costUs.size() < 512) tmap.costUs.push_back(us); else { tmap.costUs[tmap.costI] = us; tmap.costI = (tmap.costI + 1) % 512; }
    tmap.fast = fast;
    if (live && hasPts && !lost && tmap.cam.moving) anim = true;
    return anim;
}

// ================================================================== Datenquellen der Karte (lokal, keine Verbindung)
void Painter::tripMapSources(Canvas& c) {
    const FamPal& p = P3;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    float B = tripB();
    rrect(c, 60, 110, 80 + B - 20, 590, 18, (p.panel & 0x00FFFFFFu) | 0xF5000000u);
    bool pr = pressed == (int)hits.size();
    if (pr) rrect(c, 66, 116, 330, 186, 12, t.pressed);
    ln(c, 108, 151, 94, 137, p.ink, 3); ln(c, 94, 137, 108, 123, p.ink, 3);
    text(c, "Kartendaten", 126, 160, FB, 28, p.ink, AL_LEFT);
    hit(66, 116, 330, 186, [this] { tmap.sources = false; });
    std::string ds = MapService::get().datenstand();
    const std::pair<const char*, std::string> rows[] = {
        {"Quelle", "\xC2\xA9 OpenStreetMap contributors"},
        {"Lizenz", "Open Database License (ODbL) 1.0"},
        {"Datenstand", ds.empty() ? std::string(DASH) : ds},
        {"Urheberrecht", "https://www.openstreetmap.org/copyright"},
        {"Lizenztext", "https://opendatacommons.org/licenses/odbl/1-0/"},
        {"Verwendung", "Stra\xC3\x9F" "ennetz aus dem lokalen Index auf dem Ger\xC3\xA4t, ohne Netzverbindung"},
    };
    float y = 226;
    for (const auto& r : rows) {
        text(c, r.first, 96, y, FI, 20, p.sub, AL_LEFT);
        text(c, cut(c, r.second, B - 270, FB, 21), 290, y, FB, 21, p.ink, AL_LEFT);
        y += 54;
    }
}

}  // namespace k706
