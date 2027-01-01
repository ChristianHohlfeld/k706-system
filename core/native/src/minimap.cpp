// 2.21 Minimap (HOME) und Vollbildkarte (Painter::MAP) nach Astra „K706-Minimap-Claude.md“. Siehe minimap.h.
#include "minimap.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include "k706.h"
#include "messung.h"
#include "painter.h"
#include "welt3d_app.h"

namespace k706 {

// ================================================================== Standort (nur RAM)
namespace {
std::mutex posMu;
HomePos posV;
uint64_t posSeq = 0;
const char* const OSM_TXT = "\xC2\xA9 OpenStreetMap contributors";
float sat(float x) { return std::max(0.f, std::min(1.f, x)); }
}  // namespace

void homePosSet(int64_t fixAt, double lat, double lon, float kmh, float course, float acc) {
    if (!std::isfinite(lat) || !std::isfinite(lon) || std::fabs(lat) > 90 || std::fabs(lon) > 180) return;
    std::lock_guard<std::mutex> g(posMu);
    if (fixAt <= posV.at) return;                                    // je Fix einmal
    posV.at = fixAt; posV.lat = lat; posV.lon = lon; posV.kmh = kmh; posV.course = course; posV.acc = acc; posV.seq = ++posSeq;
}
HomePos homePos() { std::lock_guard<std::mutex> g(posMu); return posV; }
void homePosReset() { std::lock_guard<std::mutex> g(posMu); posV = HomePos(); }

// ================================================================== Kamera
void MiniPinch::start(const MiniCam& c, double mx, double my, double d, double px, double py) {
    on = true; k0 = c.k; d0 = std::max(6.0, d);
    c.toWorld(mx, my, px, py, aE, aN);
}

bool MiniPinch::move(MiniCam& c, double mx, double my, double d, double px, double py) const {
    if (!on || !std::isfinite(d) || d < 6 || !std::isfinite(mx) || !std::isfinite(my)) return false;
    double k = std::max(MiniCam::KMIN, std::min(MiniCam::KMAX, k0 * d0 / d));
    double e, n; c.k = k; c.weg(mx - px, my - py, e, n); c.cE = aE - e; c.cN = aN - n;
    c.user = true; c.rev++;
    return true;
}

// ================================================================== 2.22: Vollbildkarte im Stil des Cockpit-Themes
// Bis 2.21.1 trug die Vollbildkarte die Farben der frueheren Familien (Violett-Neon z. B. Petrol mit lindgruenem Pfeil).
// Jetzt kommt die Palette aus dem Cockpit-Theme; Form von Rahmen, Taste und Fahrzeugmarke kommt von der Familie, deren
// Akzent zum Theme passt (Violett: Cyan, Vektor: Gruen, Flutlicht: Rot).
int kartenStil(int fam) { return fam == 0 ? FAM_NITRO : fam == 1 ? FAM_APEX : FAM_MAXIM; }
MapLook kartenLook(int fam, bool night) {
    const AstraColors& C = astraColors(fam, night);
    MapLook L{}; L.night = night;
    const uint32_t bg = fam == 0 ? (night ? 0xFF1C1049u : 0xFFEDE8FFu) : fam == 1 ? C.surface : (night ? C.surface : 0xFFECF4FBu);
    L.bg = bg; L.land = C.map; L.land2 = mapMix(C.map, C.minor, 0.16f);
    L.fine = mapMix(C.map, C.minor, 0.6f); L.mid = C.minor; L.main = C.major;
    L.sep = mapMix(C.map, 0xFF000000u, night ? 0.45f : 0.25f); L.rim = L.sep;
    L.ac = C.accent; L.hi = C.accent; L.route = C.accent;
    L.ink = night ? 0xFFFFFFFFu : C.ink; L.sub = mapMix(L.ink, bg, 0.36f);
    L.plate = mapMix(bg, C.map, 0.5f); L.line = mapMix(C.minor, bg, 0.3f); L.control = mapMix(bg, L.ink, night ? 0.12f : 0.06f);
    return L;
}

// ================================================================== Rahmen je Theme (Vorgabe in RP, hier × 1,25)
static MiniFrame makeMiniFrame(int fam, bool big) {
    MiniFrame f; f.fam = fam; f.big = big;
    const float S = 1.25f;
    auto R = [&](float x, float y, float w, float h) { f.l = x * S; f.t = y * S; f.r = (x + w) * S; f.b = (y + h) * S; };
    auto P = [&](float x, float y) { f.px = x * S; f.py = y * S; };
    auto T = [&](float x, float y, float w) { f.tx = x * S; f.ty = y * S; f.tw = w * S; };
    auto O = [&](float r, float b, float w, float h, float fs) { f.oR = r * S; f.oB = b * S; f.oL = (r - w) * S; f.oT = (b - h) * S; f.osm = fs * S; };
    if (!big) {
        const auto& a=astraLayout(fam);
        R(a.map.x,a.map.y,a.map.w,a.map.h);
        P(a.map.x+a.map.w*.5f,a.map.y+a.map.h*.56f);
        T(a.expandX,a.expandY,38);
        // Nordzeichen der Platte (Mitte und Halbmesser an allen sechs Platten gemessen, Seitenpixel): dreht mit der Karte
        f.nx=fam==0?1003.f:fam==1?1003.5f:1002.5f;f.ny=fam==0?116.f:fam==1?116.5f:115.25f;f.nr=fam==1?21.f:18.5f;
        f.clip.addRect(f.l,f.t,f.r,f.b);   // 2.22: rechteckiges Kartenfenster in allen drei Themes
        f.inset=40*S;f.mk=.68f;
    } else {
        f.mk = 0.94f;
        T(43, 33, kartenStil(fam) == FAM_APEX ? 42.f : 44.f);
        if (kartenStil(fam) == FAM_MAXIM) {
            R(24, 80, 552, 464);
            const float k = 16 * S;
            f.clip.moveTo(f.l + k, f.t); f.clip.lineTo(f.r, f.t); f.clip.lineTo(f.r, f.b - k); f.clip.lineTo(f.r - k, f.b); f.clip.lineTo(f.l, f.b); f.clip.lineTo(f.l, f.t + k); f.clip.close();
        } else if (kartenStil(fam) == FAM_NITRO) {
            R(28, 78, 624, 392);
            const float k = 16 * S;
            f.clip.moveTo(f.l + k, f.t); f.clip.lineTo(f.r - k, f.t); f.clip.lineTo(f.r, f.t + k); f.clip.lineTo(f.r, f.b - k);
            f.clip.lineTo(f.r - k, f.b); f.clip.lineTo(f.l + k, f.b); f.clip.lineTo(f.l, f.b - k); f.clip.lineTo(f.l, f.t + k); f.clip.close();
        } else {
            R(32, 84, 640, 388);
            f.clip.addRoundRect(f.l, f.t, f.r, f.b, 14 * S, 14 * S);
        }
        f.px = (f.l + f.r) / 2; f.py = (f.t + f.b) / 2;
        f.nx = f.l + 54 * S; f.ny = f.t + 53 * S; f.nr = 38 * S;          // Windrose links oben
        float r = f.r / S - 14, b = f.b / S - 12;
        O(r, b, 244, 27, 14.25f);
        f.inset = 32 * S;
    }
    return f;
}

const MiniFrame& miniFrame(int fam, bool big) {
    static const MiniFrame frames[3][2] = {{makeMiniFrame(0,false),makeMiniFrame(0,true)},
        {makeMiniFrame(1,false),makeMiniFrame(1,true)}, {makeMiniFrame(2,false),makeMiniFrame(2,true)}};
    return frames[clampv(fam,0,2)][big?1:0];
}

bool miniInside(const MiniFrame& f, float x, float y) {
    if (x < f.l || x > f.r || y < f.t || y > f.b) return false;
    return true;
}

// ================================================================== Painter: Zustand, Strassen, Ruhebild
/** Standort uebernehmen (je neuem Fix einmal), Ebene/Kamera beim ersten Standort setzen, Karte dem Fahrzeug nachfuehren. */
void Painter::miniStep(bool live) {
    MiniState& M = mini;
    HomePos p = live ? homePos() : HomePos();
    if (live && p.seq != 0 && p.seq != M.seenSeq) {
        M.seenSeq = p.seq;
        // 2.21.1: Ein ungenauer Fix (> 50 m oder ohne Angabe) bewegt nichts, solange genaue kommen. Gibt es noch keinen
        // genauen oder ist der letzte mehr als 3 s aelter, zaehlt er als Rueckfall (letzter bekannter Standort, andere Quelle).
        const bool genau = std::isfinite(p.lat) && p.acc >= 0 && p.acc <= 50;
        const bool ok = std::isfinite(p.lat) && (genau || !M.genauAt || p.at - M.genauAt > 3000);
        if (genau) M.genauAt = std::max(M.genauAt, p.at);
        if (ok) {
            if (!M.cam.plane.ok || geoDist(p.lat, p.lon, M.cam.plane.lat0, M.cam.plane.lon0) > 40000) {
                LocalPlane np; np.set(std::round(p.lat * 100) / 100, std::round(p.lon * 100) / 100);   // Ursprung im 0,01°-Raster
                if (M.cam.plane.ok && M.cam.set) {                     // Kamera geografisch mitnehmen (kein Sprung)
                    double la, lo; M.cam.plane.toGeo(M.cam.cE, M.cam.cN, la, lo);
                    float e, n; np.toLocal(la, lo, e, n); M.cam.cE = e; M.cam.cN = n;
                }
                if (M.hasPos) { double la, lo; M.cam.plane.toGeo(M.toE, M.toN, la, lo); float e, n; np.toLocal(la, lo, e, n); M.toE = e; M.toN = n;
                    M.cam.plane.toGeo(M.fromE, M.fromN, la, lo); np.toLocal(la, lo, e, n); M.fromE = e; M.fromN = n; M.sehneDa = false; }
                M.cam.plane = np; M.cam.rev++; M.reqValid = false; M.mesh.reset();
            }
            float e, n; M.cam.plane.toLocal(p.lat, p.lon, e, n);
            const bool erster = !M.cam.set;
            if (erster) { M.cam.center(e, n); M.cam.set = true; }      // erster Standort setzt C
            const bool stand = p.kmh >= 0 && p.kmh < 3;
            const double d = std::hypot(e - M.toE, n - M.toN);
            const float abstand = (float)std::max<int64_t>(0, std::min(MiniState::ALT_MS, p.at - M.fixAt));
            // Kommen die Fixe regelmaessig seltener als je Sekunde, dauert die Bewegung entsprechend laenger; ein einzelner Ausfall zaehlt nicht
            const float laengstens = std::max(1500.f, std::min(abstand, M.abstandVor) * MiniState::GLEIT_ANTEIL); M.abstandVor = abstand;
            if (!M.hasPos || M.alt(nowE)) {                  // erster Fix / Wiederempfang: keine Linie ueber die Luecke
                M.fromE = M.toE = e; M.fromN = M.toN = n; M.moveDur = 0; M.hasPos = true; M.sehneDa = false;
            } else if (!(stand && d < std::max(5.0, (double)p.acc))) {  // Zittern im Stand puffern
                double e0, n0; M.ort(nowE, e0, n0);
                M.fromE = e0; M.fromN = n0; M.toE = e; M.toN = n; M.moveT0 = nowE;
                M.moveDur = miniSync ? 0.f : clampv(abstand * MiniState::GLEIT_ANTEIL, 150.f, laengstens);
            }
            M.fixAt = p.at; M.kmh = p.kmh;
            // Kurs: nur aus echter Fahrt. Im Stand und beim Rueckwaertsfahren (Signal des Fahrzeugs) bleibt der letzte; beim Start
            // gilt der gemerkte Kurs. Meldet die Quelle keinen, ergibt ihn die Bewegung zwischen zwei Fixen (mindestens 10 m).
            float kurs = -1;
            if (p.course >= 0 && p.course <= 360 && (p.kmh >= 5 || (p.kmh < 0 && !M.courseOk))) kurs = p.course;
            else if (p.course < 0 && !stand && M.sehneDa && std::hypot(e - M.sehneE, n - M.sehneN) >= std::max(10.0, (double)p.acc))
                kurs = (float)std::fmod(std::atan2(e - M.sehneE, n - M.sehneN) * 180 / M_PI + 360, 360);
            if (kurs >= 0 || stand || !M.sehneDa) { M.sehneE = e; M.sehneN = n; M.sehneDa = true; }
            if (kurs >= 0 && M.courseOk && p.kmh < 25 && (hasPreviewDrive ? previewDrive : drive().view(nowE)).reverse == DS_ON) kurs = -1;
            if (kurs >= 0 && M.courseOk && p.kmh < 15 && std::fabs(winkelWeg(M.courseTarget, kurs)) > 120 &&
                !(M.gegenKurs >= 0 && std::fabs(winkelWeg(M.gegenKurs, kurs)) < 60)) { M.gegenKurs = kurs; kurs = -1; }
            else if (kurs >= 0) M.gegenKurs = -1;
            if (kurs >= 0 && (miniSync || (erster && !M.courseOk))) { M.course = M.courseFrom = M.courseTarget = kurs; M.courseDur = 0; M.courseOk = true; }
            else if (kurs >= 0 && (!M.courseOk || std::fabs(winkelWeg(M.courseTarget, kurs)) >= MiniState::KURS_RUHE)) {
                M.courseFrom = M.courseOk ? M.course : (float)M.cam.w; M.courseTarget = kurs; M.courseT = nowE; M.courseOk = true;
                M.courseDur = clampv(abstand * MiniState::GLEIT_ANTEIL, 300.f, laengstens);
            }
        }
    }
    if (M.courseOk) {                                                  // kuerzester Winkelweg, gleichmaessig wie der Standort
        const float u = M.courseDur > 0 ? sat((nowE - M.courseT) / M.courseDur) : 1.f;
        M.course = u >= 1 ? M.courseTarget : (float)std::fmod(M.courseFrom + winkelWeg(M.courseFrom, M.courseTarget) * u + 720, 360);
    }
    // 2.22: Nach einer Geste in HOME findet die Karte von selbst zum Auto zurueck (weich, ohne Sprung). Im Vollbild bleibt der
    // gewaehlte Ausschnitt bis zum Tipp auf das Fadenkreuz oder die Randmarke „Auto“; 2.22.1: in der Fahrt hoechstens RUECK_FAHRT_MS.
    M.stepNext = INT64_MAX;
    double zE = M.toE, zN = M.toN; M.ort(nowE, zE, zN);
    const bool gross = mode == MAP && M.kmh >= 5 && !M.alt(nowE);
    if (live && M.cam.frei && (mode == HOME || gross) && !mapSwitching && !M.pinch.on && !M.panning && M.hasPos) {
        const int64_t rest = M.cam.handAt + (gross ? MiniCam::RUECK_FAHRT_MS : MiniCam::RUECK_MS) - nowU;
        if (rest <= 0) { M.cam.frei = false; M.cam.gleitet = true; M.cam.gleitT0 = nowU; M.cam.gleitE = M.cam.cE; M.cam.gleitN = M.cam.cN; M.cam.gleitW = M.cam.w; }
        else M.stepNext = rest + 1;
    }
    if (M.cam.gleitet) {
        if (!M.hasPos || M.pinch.on || M.panning) M.cam.gleitet = false;
        else {
            const float u = sat((nowU - M.cam.gleitT0) / (float)MiniCam::GLEIT_MS), e = u * u * (3 - 2 * u);
            M.cam.center(M.cam.gleitE + (zE - M.cam.gleitE) * e, M.cam.gleitN + (zN - M.cam.gleitN) * e);
            if (M.courseOk) M.cam.drehe(std::fmod(M.cam.gleitW + winkelWeg(M.cam.gleitW, M.course) * e + 720, 360));
            if (u >= 1) { M.cam.gleitet = false; M.edgeLatched = false; } else M.stepNext = 16;
        }
    }
    // Die Karte faehrt und dreht in jedem Bild mit (nicht waehrend einer Geste, nicht nach dem Verschieben von Hand).
    if (live && M.hasPos && !M.cam.frei && !M.cam.gleitet && !M.pinch.on && !M.panning) {
        if (zE != M.cam.cE || zN != M.cam.cN) M.cam.center(zE, zN);
        if (M.courseOk) M.cam.drehe(M.course);
    }
}

/** Strassen fuer den aktuellen Ausschnitt anfordern/uebernehmen (nur der Bildschirm-Painter oder synchron in Tests). */
void Painter::miniRoads(const MiniFrame& f, bool live) {
    MiniState& M = mini;
    if (!M.cam.set || !M.cam.plane.ok) return;
    MapService& MS = MapService::get();
    const double k = M.cam.k;
    // 2.22.1: Umkreis statt Fenster, damit das Netz fuer jede Drehung reicht (kleine Karte samt Verschieberand)
    const double cE = M.cam.cE, cN = M.cam.cN;
    const double hE = (umkreis(f.l, f.t, f.r, f.b, f.px, f.py) + (f.big ? 0 : MiniState::RAND)) / 1.25 * k, hN = hE;
    auto covers = [&](const MapReq& r) {
        double rN = r.halfN < 0 ? r.half : r.halfN;
        return r.plane.lat0 == M.cam.plane.lat0 && r.plane.lon0 == M.cam.plane.lon0 && std::fabs(cE - r.cE) + hE <= r.half &&
               std::fabs(cN - r.cN) + hN <= rN && k / r.s > 0.85 && k / r.s < 1.18;
    };
    if (live && (!M.reqValid || !covers(M.req) || M.reqIndexGen != MS.indexGen())) {
        MapReq r; r.plane = M.cam.plane; r.cE = cE; r.cN = cN; r.s = k;   // m je RP: Linienbreiten in RP wie die Vorgabe
        const double mg = 0.15 * std::max(hE, hN) + 40;
        r.half = hE + mg; r.halfN = hN + mg; r.visHalf = hE; r.visHalfN = hN;
        r.shortSideM = std::min(f.r - f.l, f.b - f.t) / 1.25 * k;
        M.meshReqs++;
        const bool fresh = !M.reqValid;
        if (miniSync) { auto m = MS.build(r); m->indexGen = MS.indexGen(); M.mesh = m; }
        else r.gen = MS.request(r);
        if (fresh) M.genFloor = miniSync ? 0 : r.gen;                     // aeltere Ergebnisse (z. B. Fahrtenbuch) nie uebernehmen
        M.req = r; M.reqValid = true; M.reqIndexGen = MS.indexGen();
    }
    if (!miniSync && live) {
        auto m = MS.latest();
        if (m && m->plane.ok && m->plane.lat0 == M.cam.plane.lat0 && m->plane.lon0 == M.cam.plane.lon0 && m->indexGen == MS.indexGen() &&
            m->gen >= M.genFloor && m->gen <= M.req.gen && (!M.mesh || m->gen > M.mesh->gen))
            M.mesh = m;
    }
    if (M.mesh && !(M.mesh->plane.lat0 == M.cam.plane.lat0 && M.mesh->plane.lon0 == M.cam.plane.lon0)) M.mesh.reset();
    if (M.mesh) {
        uint32_t key = (uint32_t)fam * 7919u + (t.night ? 1u : 0u)+(f.big?2u:0u);
        if (M.argbFor != M.mesh.get() || M.argbKey != key) {
            uint32_t col[MC_N]; mapRoadColors(kartenLook(fam, t.night), col);
            if(!f.big){const auto& ac=astraColors(fam,t.night);
                col[MC_SHADOW]=col[MC_SEP]=ac.map;
                col[MC_FINE]=col[MC_NORMAL]=mapAlpha(ac.minor,.83f);
                col[MC_STRONG]=col[MC_LIGHT]=ac.major;
            }
            M.argb.resize(M.mesh->cls.size());
            for (size_t i = 0; i < M.mesh->cls.size(); i++) M.argb[i] = col[M.mesh->cls[i] < MC_N ? M.mesh->cls[i] : MC_FINE];
            M.argbFor = M.mesh.get(); M.argbKey = key;
        }
    }
}

// ================================================================== 2.22 Draufsicht: Gebaeude von oben
/** Farben je Art (draufsicht::Art) im Stil des Themes: Wasser, Gruen, Weg, Strasse, Hauptstrasse, Haus. */
static const uint32_t* topColors(int fam, bool night, bool big, uint32_t* own) {
    if (big) {   // Vollbildkarte: aus der Palette ihrer Seite (mapLook), damit Gebaeude und Navi-Rahmen zusammenpassen
        const MapLook L = kartenLook(fam, night);
        own[draufsicht::WASSER] = mapMix(L.land, 0xFF2A5CA8, 0.45f); own[draufsicht::GRUEN] = mapMix(L.land, 0xFF2E7D4F, 0.30f);
        own[draufsicht::WEG] = L.fine; own[draufsicht::STRASSE] = L.mid; own[draufsicht::HAUPT] = L.main;
        own[draufsicht::HAUS] = mapMix(L.land2, L.mid, 0.55f);
        return own;
    }
    static const uint32_t C[3][2][draufsicht::ARTEN] = {
        {{0xFF263B89, 0xFF24426F, 0xFF3A2F73, 0xFF6458A7, 0xFFC2AEFF, 0xFF5939AB}, {0xFF7CC9DE, 0xFFBFDFCB, 0xFFDDD5F3, 0xFFB7ABDD, 0xFF62558E, 0xFFC9B8F5}},
        {{0xFF0D3A4A, 0xFF0E3323, 0xFF1B4A39, 0xFF26634C, 0xFF79C49C, 0xFF1B5C43}, {0xFFB5D9E6, 0xFFC5E3CF, 0xFFB7D3C3, 0xFF83B098, 0xFF2E7052, 0xFFF2F9F4}},
        {{0xFF0B3A66, 0xFF0D3340, 0xFF17324D, 0xFF2B5270, 0xFFA4D9EE, 0xFF1A3964}, {0xFFA9CFE8, 0xFFC4E0CF, 0xFFC5D3E0, 0xFF94ADBF, 0xFF476988, 0xFFB9C9D9}}};
    return C[clampv(fam, 0, 2)][night ? 0 : 1];
}

/** Kacheln fuer den Ausschnitt holen (vorhandene sofort, fehlende liest bzw. holt ein Worker). Die Stufe folgt dem Massstab. */
void Painter::miniTop(const MiniFrame& f, bool live) {
    MiniState& M = mini;
    if (!live || !M.cam.set || !M.cam.plane.ok) return;
    const double k = M.cam.k / 1.25;                                   // m je Seitenpixel
    const double h = (umkreis(f.l, f.t, f.r, f.b, f.px, f.py) + MiniState::RAND + 8) * k + 30;   // jede Drehung samt Verschieberand
    const double wl = M.cam.cE - h, wr = M.cam.cE + h, wt = -M.cam.cN - h, wb = -M.cam.cN + h;
    TopService& T = TopService::get();
    T.sync = miniSync;
    welt3d_app::karte_sichtbar(uptime());                              // Abrufe nur, solange die Karte wirklich gezeichnet wird
    TopService::Sicht si;
    M.topMissing = T.view(M.cam.plane, wl, wt, wr, wb, TopService::zoomFuer(M.cam.k), nowU, M.top, &si);
    M.topZoom = si.zoom; M.topLaedt = si.laedt; M.topLuecken.swap(si.luecken);
    // Fehlt noch etwas, schaut die Karte zur naechsten faelligen Wiederholung wieder nach (der Worker meldet sich selbst,
    // sobald eine Kachel da ist). Bis 2.22.0 weckte das jede Sekunde ein Bild, auch wenn nichts zu holen war.
    if (M.topMissing > 0 && !miniSync && si.naechst != INT64_MAX) M.stepNext = std::min<int64_t>(M.stepNext, std::max<int64_t>(250, si.naechst + 20));
}

/** Auftrag fuer das Kartenbild: Farben des Themes, Gebaeude (als Flaeche) nur im Stadtmassstab. */
void Painter::miniAuftrag(TopAuftrag& a, bool big) const {
    uint32_t own[draufsicht::ARTEN]; const uint32_t* col = topColors(fam, t.night, big, own);
    for (int i = 0; i < draufsicht::ARTEN; i++) a.farbe[i] = col[i];
    a.cE = mini.cam.cE; a.cN = mini.cam.cN; a.k = mini.cam.k;
    a.haeuser = mini.cam.k <= MiniCam::HAUS_K; a.zoom = mini.topZoom; a.luecken = mini.topLuecken;
}

/** Draufsicht direkt zeichnen (Offscreen-Bilder ohne Kartenbild): nur die Zellen im Ausschnitt, Ecken in einem Zug gerechnet
 *  und als fertige Ecken angehaengt (keine Canvas-Rechnung je Ecke). */
void Painter::miniTopDraw(Canvas& c, const MiniFrame& f) {
    MiniState& M = mini;
    if (M.top.empty()) return;
    const double s = M.cam.k / 1.25;                                   // m je Seitenpixel
    TopAuftrag a; miniAuftrag(a, f.big);
    const double h = umkreis(f.l, f.t, f.r, f.b, f.px, f.py) * s;
    a.l = M.cam.cE - h; a.r = M.cam.cE + h; a.t = -M.cam.cN - h; a.b = -M.cam.cN + h;
    // Welt -> Ziel aus der aktuellen Canvas-Lage: Seitenpixel -> Zielpixel ist eine Streckung mit Versatz (keine Drehung)
    float x0, y0, x1, y1; c.mapPoint(f.px, f.py, x0, y0); c.mapPoint(f.px + 1, f.py + 1, x1, y1);
    a.sx = (double)(x1 - x0) / s; a.ox = x0 - M.cam.cE * a.sx; a.oy = y0 + M.cam.cN * a.sx;
    TopService::baue(a, M.top, M.roh);
    if (M.cam.w != 0) {                                                // Fahrtrichtung oben: um die Projektionsmitte drehen
        const float co = (float)M.cam.co, si = (float)M.cam.si;
        for (GfxVertex& v : M.roh) { const float dx = v.x - x0, dy = v.y - y0; v.x = x0 + dx * co + dy * si; v.y = y0 - dx * si + dy * co; }
    }
    c.drawRaw(M.roh.data(), (int)M.roh.size());
}

/** Sicht des Kartenbilds fuer Minimap (mit deckendem Grund) oder Vollbild (durchsichtig ueber Grund und Raster). */
void Painter::miniSicht(KartenSicht& s, const MiniFrame& f) {
    const MiniState& M = mini;
    s.l = f.l; s.t = f.t; s.r = f.r; s.b = f.b; s.px = f.px; s.py = f.py;
    s.cE = M.cam.cE; s.cN = M.cam.cN; s.k = M.cam.k; s.w = M.cam.w; s.rand = MiniState::RAND;
    s.u = umkreis(f.l, f.t, f.r, f.b, f.px, f.py); s.ruht = s.w == 0 && !M.faehrt(nowE) && !M.cam.gleitet;
    s.grund = f.big ? 0u : astraColors(fam, t.night).map;
    uint32_t own[draufsicht::ARTEN]; const uint32_t* col = topColors(fam, t.night, f.big, own);
    for (int i = 0; i < draufsicht::ARTEN; i++) s.farbe[i] = col[i];
    s.haeuser = M.cam.k <= MiniCam::HAUS_K; s.zoom = M.topZoom; s.kacheln = &M.top; s.luecken = &M.topLuecken;
    s.kanal = f.big ? 2 : 0; s.sofort = miniSync; s.laedt = M.topMissing > 0 && M.topLaedt;
    uint64_t la, lo; memcpy(&la, &M.cam.plane.lat0, 8); memcpy(&lo, &M.cam.plane.lon0, 8);
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix((uint64_t)fam); mix(t.night ? 1 : 0); mix(la); mix(lo);
    s.ebene = h; mix(f.big ? 1 : 0);
    s.stil = h;
    mix(s.haeuser ? 1 : 0); mix((uint64_t)s.zoom); mix((uint64_t)M.top.size()); mix((uint64_t)M.topLuecken.size());
    for (auto& q : M.top) mix((uint64_t)(uintptr_t)q.get());
    s.key = h;
}

/** Lage des sichtbaren Bilds auf der Seite (l, t, r, b) fuer die Kamera der Sicht, vor der Drehung um die Projektionsmitte. */
bool Painter::kartenRechteck(const KartenBild& B, const KartenSicht& s, float ks, float out[4]) {
    if (!B.da || !B.vorn || !(B.K > 0)) return false;
    const double q = B.K / s.k; double dx = (B.E - s.cE) / s.k * 1.25, dy = -(B.N - s.cN) / s.k * 1.25;
    // Nur die stehende Karte liegt auf ganzen Displaypixeln (scharf). In der Fahrt gleitet sie stufenlos: bei 30 km/h sind es
    // rund 5 Bildpunkte je Sekunde, gerundet waere das ein Ruck alle 0,2 s.
    if (q == 1 && s.ruht) { dx = std::round(dx * ks) / ks; dy = std::round(dy * ks) / ks; }
    out[0] = (float)(s.px + dx + B.ol * q); out[1] = (float)(s.py + dy + B.ot * q); out[2] = (float)(s.px + dx + B.orr * q); out[3] = (float)(s.py + dy + B.ob * q);
    return true;
}

float Painter::kartenDeckt(const KartenBild* B, const KartenSicht& s) const {
    float q[4];
    if (!B || B->ebene != s.ebene || !kartenRechteck(*B, s, k * hs, q)) return 0;
    // Kartenfenster in die nach Norden liegende Bildebene drehen und am Bild abschneiden; Flaeche des Rests / Fensterflaeche
    const double co = std::cos(s.w * M_PI / 180), si = std::sin(s.w * M_PI / 180);
    double a[12][2], b[12][2]; int n = 4;
    const float ex[4] = {s.l, s.r, s.r, s.l}, ey[4] = {s.t, s.t, s.b, s.b};
    for (int i = 0; i < 4; i++) { const double dx = ex[i] - s.px, dy = ey[i] - s.py; a[i][0] = s.px + dx * co - dy * si; a[i][1] = s.py + dx * si + dy * co; }
    for (int kante = 0; kante < 4 && n > 0; kante++) {
        const int ax = kante & 1; const double grenze = q[kante]; const double vz = kante < 2 ? 1 : -1; int m = 0;
        for (int i = 0; i < n; i++) {
            const double *p = a[i], *r = a[(i + 1) % n], dp = (p[ax] - grenze) * vz, dr = (r[ax] - grenze) * vz;
            if (dp >= 0) { b[m][0] = p[0]; b[m][1] = p[1]; m++; }
            if ((dp >= 0) != (dr >= 0)) { const double t = dp / (dp - dr); b[m][0] = p[0] + (r[0] - p[0]) * t; b[m][1] = p[1] + (r[1] - p[1]) * t; m++; }
        }
        n = m; std::copy(&b[0][0], &b[0][0] + 2 * n, &a[0][0]);
    }
    double flaeche = 0;
    for (int i = 0; i < n; i++) { const double *p = a[i], *r = a[(i + 1) % n]; flaeche += p[0] * r[1] - r[0] * p[1]; }
    return (float)std::min(1.0, std::fabs(flaeche) / 2 / ((double)(s.r - s.l) * (s.b - s.t)));
}

/** B5: Nach einem Sprung (Wiederanzeigen an einem anderen Ort, Tunnelende) fehlt am neuen Ort oft noch die Kachel unter der
 *  Bildmitte. Bis sie gelesen ist, steht das letzte fertige Kartenbild an seinem alten Ort – laengstens KARTE_HALT_MS, danach gilt
 *  wieder der neue Ort. Beim Fahren, Schieben und Zoomen ohne Sprung aendert sich nichts.
 *  @return true: s zeigt jetzt die Kamera des alten Bilds, kartenSchritt entfaellt. */
bool Painter::kartenHalt(KartenBild& B, KartenSicht& s, int64_t& next) {
    const double weg = std::hypot(s.cE - B.zE, s.cN - B.zN) / s.k * 1.25;
    B.zE = s.cE; B.zN = s.cN;
    bool mitte = false;
    for (auto& q : *s.kacheln) if (q->l <= s.cE && s.cE <= q->r && q->t <= -s.cN && -s.cN <= q->b) { mitte = true; break; }
    if (mitte || !B.da || s.sofort || kartenDeckt(&B, s) >= KARTE_GENUG) { B.haltBis = 0; return false; }
    if (!B.haltBis) {
        if (B.ebene == s.ebene && weg < std::min(s.r - s.l, s.b - s.t) / 2) return false;   // kein Sprung
        B.haltBis = nowU + KARTE_HALT_MS;
    }
    if (nowU >= B.haltBis) { B.haltBis = 0; B.da = false; return false; }
    s.cE = B.E; s.cN = B.N; s.k = B.K; s.ebene = B.ebene;
    next = std::min(next, B.haltBis - nowU + 1);
    return true;
}

/** Kartenbild fortschreiben (ohne zu zeichnen): fertige Ecken des Workers uebernehmen, einen Streifen bauen, bei Bedarf das
 *  naechste Bild bestellen. @return Frist bis zum naechsten Streifen (ms) oder INT64_MAX. */
int64_t Painter::kartenSchritt(KartenBild& B, const KartenSicht& s, const KartenBild* ersatz) {
    TopService& T = TopService::get();
    int64_t next = INT64_MAX;
    const float R = s.rand, m = 6 + R, ks = k * hs, X = ox + hox * k, Y = oy + (hoy - ly0) * k;
    const int px0 = (int)std::floor((s.px - s.u - m) * ks + X), py0 = (int)std::floor((s.py - s.u - m) * ks + Y);
    const int px1 = (int)std::ceil((s.px + s.u + m) * ks + X), py1 = (int)std::ceil((s.py + s.u + m) * ks + Y), w = px1 - px0, h = py1 - py0;
    B.dx = B.dy = 0;
    if (w <= 0 || h <= 0 || !s.kacheln) return next;
    const uint64_t lage = ((uint64_t)(uint32_t)px0 << 20) ^ ((uint64_t)(uint32_t)py0 << 34) ^ ((uint64_t)(uint32_t)w << 46) ^ ((uint64_t)(uint32_t)h << 8) ^ ((uint64_t)F.gen << 58) ^ s.grund;
    const uint64_t full = s.key ^ lage, stil = s.stil ^ lage ^ 0x5bd1e995u;
    B.tl = (px0 - X) / ks; B.tt = (py0 - Y) / ks; B.tr = (px1 - X) / ks; B.tb = (py1 - Y) / ks;
    B.ol = B.tl - s.px; B.ot = B.tt - s.py; B.orr = B.tr - s.px; B.ob = B.tb - s.py;
    const double sm = s.k / 1.25;                                       // m je Seitenpixel
    auto auftrag = [&] {
        TopAuftrag a; a.key = full; a.cE = s.cE; a.cN = s.cN; a.k = s.k; a.haeuser = s.haeuser; a.zoom = s.zoom;
        for (int i = 0; i < draufsicht::ARTEN; i++) a.farbe[i] = s.farbe[i];
        if (s.luecken) a.luecken = *s.luecken;
        a.l = s.cE + (B.tl - s.px) * sm; a.r = s.cE + (B.tr - s.px) * sm; a.t = -s.cN + (B.tt - s.py) * sm; a.b = -s.cN + (B.tb - s.py) * sm;
        a.sx = ks / sm; a.ox = (X - px0) + (double)ks * s.px - s.cE * a.sx; a.oy = (Y - py0) + (double)ks * s.py + s.cN * a.sx;
        a.zielW = w; a.zielH = h;
        return a;
    };
    // Zeichenziel und sichtbare Textur (gleiche Groesse); eine andere Groesse verwirft beide
    const Texture* vorhanden = B.ziel ? B.ziel.get() : B.vorn.get();
    if (vorhanden && (vorhanden->w != w || vorhanden->h != h)) B.resetGl();
    if (B.da && B.stil != stil) { B.da = false; }                       // andere Farben/Ebene/Lage: das alte Bild taugt nicht mehr
    if (B.bau && B.bauStil != stil) { B.bau.reset(); B.bauStreifen = 0; }
    auto ziel = [&] {
        if (!B.ziel) B.ziel = g.makeTarget(w, h, std::min(4, g.maxSamples));
        if (B.ziel && !B.vorn) B.vorn = g.makeTwin(*B.ziel);
        if (!B.ziel || !B.vorn) { B.resetGl(); return false; }
        return true;
    };
    // Streifen [von, bis) des Bilds in das Zeichenziel; am Ende tauscht die fertige Farbtextur mit der sichtbaren
    auto baue = [&](const TopBild& b, int von, int bis) {
        timespec z0{}, z1{}, z2{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &z0);
        const bool ms = B.ziel->samples > 1;
        int ecken = 0;
        {
            Canvas q(g, w, h, B.ziel.get());
            q.begin();
            if (ms || von == 0) q.clear(s.grund);                       // der MSAA-Puffer haelt nichts zwischen den Bildern; ohne MSAA bleibt die Textur
            for (int i = von; i < bis; i++) {
                q.save(); q.clipRect(0, (float)b.y[i], (float)w, (float)b.y[i + 1]);
                q.drawRaw(&b.v[b.ab[i]], (int)(b.ab[i + 1] - b.ab[i])); ecken += (int)(b.ab[i + 1] - b.ab[i]);
                q.restore();
            }
            if (ms) q.resolveRows(b.y[von], b.y[bis]);                  // nur diese Zeilen aufloesen, die frueheren Streifen bleiben
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &z1);
            q.end();                                                    // Puffer hochladen, zeichnen, Mehrfachproben aufloesen (GL)
        }
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &z2);
        B.kopieMs = (float)((z1.tv_sec - z0.tv_sec) * 1e3 + (z1.tv_nsec - z0.tv_nsec) / 1e6); B.glMs = (float)((z2.tv_sec - z1.tv_sec) * 1e3 + (z2.tv_nsec - z1.tv_nsec) / 1e6);
        B.ecken = ecken; B.eckenMax = std::max(B.eckenMax, ecken); B.streifen += bis - von;
        messung::kartenbild(ecken / 3, B.kopieMs + B.glMs);             // Selbstmessung auf dem Radio (H3)
    };
    auto fertig = [&](const TopBild& b) {
        g.tausche(B.ziel.get(), B.vorn.get());
        B.da = true; B.key = b.key; B.stil = B.bauStil; B.ebene = s.ebene; B.kacheln = b.kacheln; B.E = b.cE; B.N = b.cN; B.K = b.k; B.builds++;
        B.bau.reset(); B.bauStreifen = 0;
    };
    auto versatz = [&](double& dx, double& dy) { dx = (B.E - s.cE) / s.k * 1.25; dy = -(B.N - s.cN) / s.k * 1.25; };
    auto passt = [&](double grenze) {
        if (!(B.da && B.key == full && B.K == s.k)) return false;
        double dx, dy; versatz(dx, dy); return std::fabs(dx) <= grenze && std::fabs(dy) <= grenze;
    };
    if (s.kacheln->empty()) return next;                                // (noch) keine Kacheln: das vorhandene Bild bleibt stehen
    if (s.sofort) {                                                     // Tests/Host-Bilder: im Aufruf rechnen, in einem Zug bauen
        if (!passt(R - 2) && ziel()) {
            auto b = TopService::rechne(auftrag(), *s.kacheln, B.nr + 1);
            B.nr = b->nr; B.bauStil = stil; baue(*b, 0, b->streifen()); fertig(*b);
        }
    } else {
        // B1: Ohne brauchbares Bild (Start, anderes Theme, weit weg vom alten Ausschnitt) und ohne Vertretung durch die andere
        // Ansicht wird nicht auf den Worker gewartet: Das Bild entsteht jetzt, als ein Streifen in einem Zeichenaufruf.
        const bool eigen = kartenDeckt(&B, s) >= KARTE_GENUG, leer = !eigen && kartenDeckt(ersatz, s) < KARTE_GENUG;
        if (!B.bau) {
            std::shared_ptr<const TopBild> b = T.fertig(s.kanal);
            if (b && b->key == full && b->nr > B.nr && b->streifen() > 0) {
                B.nr = b->nr;
                const bool fern = b->k == s.k && std::hypot(s.cE - b->cE, s.cN - b->cN) / s.k * 1.25 > R;
                if (!leer && !fern && !passt(R / 2)) { B.bau = b; B.bauStreifen = 0; B.bauStil = stil; }   // sonst ueberholt
            }
        }
        if (leer && !(B.bau && B.bauStreifen == 0 && B.bau->streifen() == 1)) {
            TopAuftrag a = auftrag(); a.dreiecke = TopService::EIN_STREIFEN;
            B.bau = TopService::rechne(a, *s.kacheln, B.nr); B.bauStreifen = 0; B.bauStil = stil;
            B.jobKey = full; B.jobK = s.k; B.jobE = s.cE; B.jobN = s.cN;   // dieser Auftrag ist damit erledigt
        }
        if (B.bau && ziel()) {
            // Ein Streifen je Bild: So lange wird das sichtbare Bild nachgefuehrt. Zwei, wenn beim ersten Oeffnen der groesste
            // Teil des Rahmens schon sichtbar ist (das Bild der kleinen Karte reicht dann nicht mehr bis zum Rand).
            const bool eilig = !eigen && (!mapSwitching || uptime() - mini.switchT0 > MAP_SWITCH_MS / 3);
            const int n = B.bau->streifen(), von = B.bauStreifen, bis = std::min(n, von + (eilig ? 2 : 1));
            baue(*B.bau, von, bis); B.bauStreifen = bis;
            if (bis >= n) { const std::shared_ptr<const TopBild> b = B.bau; fertig(*b); } else next = 16;
        }
        // Naechstes Bild bestellen, sobald der halbe Rand verbraucht ist oder Inhalt/Massstab nicht mehr stimmen – aber nicht
        // erneut fuer (fast) dieselbe Lage, solange der Auftrag unterwegs ist.
        // Solange noch Kacheln kommen, ersetzt ein Bild mit weniger Kacheln kein volleres (Rueckkehr nach dem Freigeben des Speichers).
        const bool voller = s.laedt && eigen && B.kacheln > (int)s.kacheln->size() && B.K == s.k;
        if (!voller && !passt(R / 2) && (B.jobKey != full || B.jobK != s.k || std::hypot(s.cE - B.jobE, s.cN - B.jobN) / s.k * 1.25 > R / 4)) {
            TopAuftrag a = auftrag(); if (kartenDeckt(&B, s) < 0.98f) a.dreiecke = TopService::STREIFEN_ERST;   // Luecken am Rand schnell schliessen
            T.bild(s.kanal, a, *s.kacheln); B.jobKey = full; B.jobK = s.k; B.jobE = s.cE; B.jobN = s.cN;
        }
    }
    return next;
}

/** Sichtbares Kartenbild zeichnen: der Kamera nachgefuehrt (verschoben, gedreht, bei anderem Massstab gestreckt). Taugt es (noch) nicht,
 *  steht das Bild der anderen Ansicht da, und die fertigen Streifen des neuen Bilds liegen schon darueber. Wo nichts reicht,
 *  steht der Grund. Der Aufrufer setzt den Ausschnitt (mit Grundfarbe immer als clipRect des Kartenfensters). */
void Painter::kartenZeichne(Canvas& c, KartenBild& B, const KartenSicht& s, const KartenBild* ersatz) {
    const float ks = k * hs;
    B.dx = B.dy = 0;
    const float eigen = kartenDeckt(&B, s);
    const float fremd = eigen < KARTE_FAST ? kartenDeckt(ersatz, s) : 0;
    const bool tausch = eigen < KARTE_VERTRETEN && fremd > (eigen < KARTE_GENUG ? eigen : eigen + 0.3f);
    const bool unter = !tausch && fremd > eigen + 0.01f;                // fuellt nur, was das eigene Bild am Rand offen laesst
    const KartenBild& A = tausch ? *ersatz : B;
    float q[4] = {0, 0, 0, 0}, qu[4];
    const bool da = kartenRechteck(A, s, ks, q);
    if (s.grund && (tausch || !da || kartenDeckt(&A, s) < 0.99999f)) c.fillClip(s.grund);
    c.save();
    if (s.w != 0) { c.translate(s.px, s.py); c.rotate((float)-s.w); c.translate(-s.px, -s.py); }
    if (unter && kartenRechteck(*ersatz, s, ks, qu)) c.drawTextureRegion(ersatz->vorn.get(), 0, 0, (float)ersatz->vorn->w, (float)ersatz->vorn->h, qu[0], qu[1], qu[2], qu[3], 1);
    float ab = -1e9f;                                                   // darueber liegen schon fertige Streifen des neuen Bilds
    if (eigen < KARTE_GENUG && B.bau && B.bauStreifen > 0 && B.ziel && B.bau->k == s.k) {
        const double dx = (B.bau->cE - s.cE) / s.k * 1.25, dy = -(B.bau->cN - s.cN) / s.k * 1.25;
        const int y = B.bau->y[B.bauStreifen];
        const float l = (float)(s.px + (s.ruht ? std::round(dx * ks) / ks : dx) + B.ol), t_ = (float)(s.py + (s.ruht ? std::round(dy * ks) / ks : dy) + B.ot);
        ab = t_ + y / ks;
        c.drawTextureRegion(B.ziel.get(), 0, 0, (float)B.ziel->w, (float)y, l, t_, l + B.ziel->w / ks, ab, 1);
    }
    if (da && q[3] > ab) {
        const Texture* x = A.vorn.get();
        const float o = std::max(q[1], ab), von = (o - q[1]) / (q[3] - q[1]) * x->h;
        c.drawTextureRegion(x, 0, von, (float)x->w, (float)x->h, q[0], o, q[2], q[3], 1);
        if (&A == &B) { B.dx = q[0] - B.tl; B.dy = q[1] - B.tt; if (B.K != s.k) { B.dx = (float)((B.E - s.cE) / s.k * 1.25); B.dy = (float)(-(B.N - s.cN) / s.k * 1.25); } }
    }
    c.restore();
}

/** Kartenstatus (ehrlich, ohne Vortaeuschung): leer = Strassen sichtbar. Seit 2.22 nur noch Diagnose (Tests, Bericht):
 *  Die Karte zeigt keinen Hinweistext mehr, sondern immer den Ausschnitt am aktuellen oder letzten bekannten Standort. */
std::string Painter::miniStatus(bool demo) {
    if (demo) return "";
    const MiniState& M = mini;
    if (!M.cam.set) return "GPS fehlt";
    if (M.topDa()) return "";                                          // 2.22: Kacheln der 3D-Fahrt im Ausschnitt
    if (!MapService::get().hasIndex()) return "Keine Kartendaten";
    if (!M.mesh) return "";
    if (M.mesh->tooMany) return "Ausschnitt zu gro\xC3\x9F f\xC3\xBCr das Stra\xC3\x9F" "ennetz";
    if (M.mesh->noIndex || M.mesh->present == 0) return "Keine Kartendaten hier";
    return "";
}

/** Strassen in Weltkoordinaten zeichnen (nur sichtbare Zellen). Die kleine Karte entsteht nach Norden und wird als Bild gedreht. */
void Painter::miniRoadsDraw(Canvas& c, const MiniFrame& f) {
    const MiniState& M = mini;
    if (!M.mesh || !M.mesh->roads() || M.argbFor != M.mesh.get()) return;
    const MapMesh& m = *M.mesh;
    const double s = M.cam.k / 1.25;                                   // m je Seitenpixel
    c.save();
    c.translate(f.px, f.py); if (f.big) c.rotate((float)-M.cam.w);
    c.scale((float)(1 / s), (float)(1 / s)); c.translate((float)-M.cam.cE, (float)M.cam.cN);
    const int NC = MAP_CELLS * MAP_CELLS;
    if (m.cell.size() == (size_t)MC_N * NC + 1 && m.cell.back() == M.argb.size()) {
        const double h = umkreis(f.l, f.t, f.r, f.b, f.px, f.py) * s;
        const double x0 = M.cam.cE - h, x1 = M.cam.cE + h, y0 = -M.cam.cN - h, y1 = -M.cam.cN + h;
        int i0 = std::max(0, (int)std::floor((x0 - m.gx0) / m.gcw) - 1), i1 = std::min(MAP_CELLS - 1, (int)std::floor((x1 - m.gx0) / m.gcw) + 1);
        int j0 = std::max(0, (int)std::floor((y0 - m.gy0) / m.gch) - 1), j1 = std::min(MAP_CELLS - 1, (int)std::floor((y1 - m.gy0) / m.gch) + 1);
        const int lv = mapLoadLevel();
        for (int cl = 0; cl < MC_N && i0 <= i1; cl++) {
            if (cl == MC_FINE && lv >= 1) continue;                        // Notstufe 1 (ernst heiss): ohne feine Strassen
            for (int j = j0; j <= j1; j++) {
                size_t b0 = m.cell[(size_t)cl * NC + j * MAP_CELLS + i0], b1 = m.cell[(size_t)cl * NC + j * MAP_CELLS + i1 + 1];
                if (b1 > b0) c.drawTriangles(&m.xy[b0 * 2], &M.argb[b0], (int)(b1 - b0));
            }
        }
    } else c.drawTriangles(m.xy.data(), M.argb.data(), (int)M.argb.size());
    c.restore();
}

int Painter::mapLoadLevel() const { return 0; } // P3.2: no silent street/detail removal

/** Karteninhalt ohne Fahrzeug. Kleine Karte: Grund und Strassen nach Norden (Ruhebild, der Aufrufer dreht). Vollbild: Grund,
 *  Raster und Karte fertig gedreht, im Rechteck des Rahmens (die Ecken schliesst miniEcken). */
void Painter::miniPaint(Canvas& c, const MiniFrame& f, bool demo) {
    const MapLook L = kartenLook(fam, t.night);
    const MiniState& M = mini;
    const std::string st = miniStatus(demo);
    // 2.22: Die Draufsicht aus den Kacheln der 3D-Fahrt hat Vorrang (Gebaeude, Strassen, Wasser, Gruen). Der Offline-Index
    // zeichnet seine Strassen nur, solange keine Kachel im Ausschnitt liegt. Nie ein Hinweistext in der Karte.
    const bool top = (M.topDa() || miniKs) && !demo;
    const bool roads = M.mesh && M.mesh->roads() && !top && !demo && M.mapLv < 2 && (st.empty() || !f.big);
    if(!f.big) {
        const auto& p=astraColors(fam,t.night);
        c.save();c.clipPath(f.clip);
        c.drawRect(f.l,f.t,f.r,f.b,Paint(p.map));
        if(top) miniTopDraw(c,f);                     // nur Offscreen-Bilder; am Bildschirm zeichnet miniView das Kartenbild
        else if(roads) miniRoadsDraw(c,f);
        else {
            for(float x=f.l+30;x<f.r;x+=50)c.drawLine(x,f.t,x,f.b,Paint::strokeP(mapAlpha(p.minor,.4f),1));
            for(float y=f.t+30;y<f.b;y+=50)c.drawLine(f.l,y,f.r,y,Paint::strokeP(mapAlpha(p.minor,.4f),1));
        }
        c.restore();return;
    }
    c.save();
    c.clipRect(f.l, f.t, f.r, f.b);
    mapGround(c, L, f.l, f.t, f.r, f.b, f.px, f.py);
    if (M.grid) {                                                      // Raster mit Weltbezug, Teilung 1/2/5 × 10^n m
        double stepM = 80 * M.cam.k, p10 = std::pow(10.0, std::floor(std::log10(stepM))), q = stepM / p10;
        double nice = (q < 1.5 ? 1 : q < 3.5 ? 2 : q < 7.5 ? 5 : 10) * p10;
        float step = (float)(nice / M.cam.k * 1.25);
        float gx = (float)(f.px - M.cam.cE / M.cam.k * 1.25), gy = (float)(f.py + M.cam.cN / M.cam.k * 1.25);
        const float u = umkreis(f.l, f.t, f.r, f.b, f.px, f.py);
        c.save(); c.translate(f.px, f.py); c.rotate((float)-M.cam.w); c.translate(-f.px, -f.py);
        mapGrid(c, M.grid.get(), f.px - u, f.py - u, f.px + u, f.py + u, step, gx, gy, 1);
        c.restore();
    }
    if (top && miniKs) kartenZeichne(c, mini.gross, *miniKs, &mini.bild);   // 2.22.1: Kartenbild vom Worker (verschoben/gestreckt)
    else if (top) miniTopDraw(c, f);
    else if (roads) miniRoadsDraw(c, f);
    c.restore();
}

/** Ecken des Vollbildrahmens ausserhalb der Kartenform mit dem Verlauf der Seite schliessen (ein Stapel Dreiecke statt eines
 *  Stencil-Durchgangs je Bild; die Rahmenlinie liegt darueber). Waehrend des Kartenwechsels bleibt die Flaeche ein Rechteck. */
void Painter::miniEcken(Canvas& c, const MiniFrame& f) {
    const MapLook L = kartenLook(fam, t.night); const uint32_t unten = mapMix(L.bg, L.land, 0.35f);
    std::vector<float> xy; std::vector<uint32_t> col;
    auto tri = [&](float x0, float y0, float x1, float y1, float x2, float y2) {
        const float p[6] = {x0, y0, x1, y1, x2, y2};
        for (int i = 0; i < 3; i++) { xy.push_back(p[i * 2]); xy.push_back(p[i * 2 + 1]); col.push_back(mapMix(L.bg, unten, sat(p[i * 2 + 1] / 720.f))); }
    };
    const float a = 1;                                                  // ein Bildpunkt ueber den Rand hinaus: dort liegt die Seite ohnehin
    auto ecke = [&](bool rechts, bool ab, float r, bool rund) {
        const float x = rechts ? f.r : f.l, y = ab ? f.b : f.t, sx = rechts ? -1.f : 1.f, sy = ab ? -1.f : 1.f, ax = x - sx * a, ay = y - sy * a;
        const int n = rund ? 8 : 1; float px = x + sx * r, py = y;
        tri(ax, ay, px, ay, px, py); 
        for (int i = 1; i <= n; i++) {
            const float w = (float)(i * M_PI / 2 / n), qx = rund ? x + sx * r * (1 - std::sin(w)) : x, qy = rund ? y + sy * r * (1 - std::cos(w)) : y + sy * r;
            tri(ax, ay, px, py, qx, qy); px = qx; py = qy;
        }
        tri(ax, ay, px, py, ax, py);
    };
    const float S = 1.25f;
    if (kartenStil(fam) == FAM_MAXIM) { ecke(false, false, 16 * S, false); ecke(true, true, 16 * S, false); }
    else for (int i = 0; i < 4; i++) ecke(i & 1, i & 2, (kartenStil(fam) == FAM_NITRO ? 16 : 14) * S, kartenStil(fam) != FAM_NITRO);
    c.drawTriangles(xy.data(), col.data(), (int)col.size());
}

/** Rahmen und Bedienung der Vollbildkarte (Ruhebild: aendert sich nur mit Theme, Massstab und Quelle, nicht mit der Lage). */
void Painter::miniRahmen(Canvas& c, const MiniFrame& f, bool demo) {
    const MapLook L = kartenLook(fam, t.night);
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B];
    const MiniState& M = mini;
    const bool top = M.topDa() && !demo, roads = M.mesh && M.mesh->roads() && !top && !demo && M.mapLv < 2 && miniStatus(demo).empty();
    // ---- Rahmen je Theme. 2.22.1 (B3): erst alle Flaechen und Linien (ein Stapel), dann alle Texte (ein zweiter); halb
    // durchsichtige Ringe und die Nadel bestehen aus Dreiecken ohne Ueberlappung und brauchen keinen Stencil-Durchgang.
    const float S = 1.25f;
    if (kartenStil(fam) == FAM_APEX) {
        c.drawPath(f.clip, Paint::strokeP(L.line, 1.8f * S, CAP_BUTT, JOIN_ROUND));
        c.drawRect(f.l + 22 * S, f.t - 1.2f * S, f.l + 182 * S, f.t + 1.6f * S, Paint(L.ac));   // aktive Oberkante
    } else if (kartenStil(fam) == FAM_MAXIM) {
        c.drawPath(f.clip, Paint::strokeP(L.line, 1.7f * S, CAP_BUTT, JOIN_MITER));
        c.drawRect(f.l + 16 * S, f.t - 1.2f * S, f.l + 136 * S, f.t + 2.4f * S, Paint(0xFFFF4A63));
    } else {
        c.drawPath(f.clip, Paint::strokeP(L.sep, 4 * S, CAP_BUTT, JOIN_MITER));
        ln(c, f.l + 16 * S, f.t + 1.2f * S, f.r - 16 * S, f.t + 1.2f * S, L.line, 2.25f * S, CAP_BUTT);
    }
    // ---- Windrose wie Navi V3: Scheibe und Ring; was sich mit der Karte dreht, zeichnet miniRose
    circle(c, f.nx, f.ny, f.nr, L.plate);
    {
        constexpr int N = 96; const float r0 = f.nr - 0.7f, r1 = f.nr + 0.7f;
        float xy[N * 12]; uint32_t col[N * 6]; const uint32_t rc = mapAlpha(L.sub, 0.6f);
        for (int i = 0; i < N; i++) {
            const float a0 = (float)(i * 2 * M_PI / N), a1 = (float)((i + 1) * 2 * M_PI / N), c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            const float q[12] = {f.nx + c0 * r0, f.ny + s0 * r0, f.nx + c0 * r1, f.ny + s0 * r1, f.nx + c1 * r1, f.ny + s1 * r1,
                                 f.nx + c0 * r0, f.ny + s0 * r0, f.nx + c1 * r1, f.ny + s1 * r1, f.nx + c1 * r0, f.ny + s1 * r0};
            std::copy(q, q + 12, &xy[i * 12]); std::fill(&col[i * 6], &col[i * 6] + 6, rc);
        }
        c.drawTriangles(xy, col, N * 6);
    }
    // ---- Quellenzeile (nur bei sichtbarer OSM-Geometrie; ungekuerzt)
    const bool quelle = roads || top;
    const float qw = quelle ? std::max(f.oR - f.oL, measure(c, OSM_TXT, FI, f.osm) + 16) : 0;
    if (quelle) rrect(c, f.oR - qw, f.oT, f.oR, f.oB, 6, mapAlpha(L.plate, 0.92f));
    // ---- Navi: Fadenkreuz, ± und Massstab
    float bx = f.r - 44 * S, by = f.t + 44 * S, bs = 27 * S;
    rrect(c, bx - bs, by - bs, bx + bs, by + bs, 12, L.control);
    ring(c, bx, by, 11 * S, L.ink, 2.2f); circle(c, bx, by, 3 * S, L.ink);
    for (int q = 0; q < 4; q++) { float an = (float)(q * M_PI / 2); ln(c, bx + std::cos(an) * 14 * S, by + std::sin(an) * 14 * S, bx + std::cos(an) * 19 * S, by + std::sin(an) * 19 * S, L.ink, 2.2f, CAP_BUTT); }
    float zx = f.r - 44 * S, zy0 = f.b - 152 * S, zy1 = f.b - 48 * S;
    rrect(c, zx - bs, zy0, zx + bs, zy1, 12, L.control);
    ln(c, zx - 12 * S, zy0 + 26 * S, zx + 12 * S, zy0 + 26 * S, L.ink, 2.6f, CAP_ROUND); ln(c, zx, zy0 + 14 * S, zx, zy0 + 38 * S, L.ink, 2.6f, CAP_ROUND);
    ln(c, zx - 18 * S, (zy0 + zy1) / 2, zx + 18 * S, (zy0 + zy1) / 2, mapAlpha(L.sub, 0.5f), 1.2f, CAP_BUTT);
    ln(c, zx - 12 * S, zy1 - 26 * S, zx + 12 * S, zy1 - 26 * S, L.ink, 2.6f, CAP_ROUND);
    const GeoBar bar = geoScaleBar(M.cam.k / 1.25, 118 * S);
    const bool masse = bar.px > 0 && M.cam.set;
    const float mx = f.l + 24 * S, my = f.b - 21 * S;
    if (masse) {
        float tw = measure(c, bar.text, FB, 15 * S), x0 = f.l + 12 * S, y1 = f.b - 12 * S;
        rrect(c, x0, y1 - 27 * S, x0 + bar.px + tw + 34 * S, y1, 6, mapAlpha(L.plate, 0.92f));
        ln(c, mx, my, mx + bar.px, my, L.ink, 2, CAP_BUTT);
        ln(c, mx, my - 7, mx, my + 1, L.ink, 2, CAP_BUTT); ln(c, mx + bar.px, my - 7, mx + bar.px, my + 1, L.ink, 2, CAP_BUTT);
    }
    // ---- Texte
    if (quelle) text(c, OSM_TXT, f.oR - qw / 2, f.oB - (f.oB - f.oT) * 0.28f, FI, f.osm, L.ink, AL_CENTER);
    if (masse) text(c, bar.text, mx + bar.px + 10 * S, f.b - 20 * S, FB, 15 * S, L.ink, AL_LEFT);
}

/** Windrose der Vollbildkarte: Striche und Nadel drehen mit der Karte (ein Stapel), die Buchstaben bleiben aufrecht (ein zweiter). */
void Painter::miniRose(Canvas& c, const MiniFrame& f) {
    const MapLook L = kartenLook(fam, t.night); const Face& FB = F.face[F_INTER_B];
    const double w = mini.cam.w;
    c.save(); c.translate(f.nx, f.ny); c.rotate((float)-w);
    float xy[24 * 12 + 12]; uint32_t col[24 * 6 + 6]; int n = 0;
    for (int i = 0; i < 24; i++) {
        const float an = (float)((i * 15 - 90) * M_PI / 180), co = std::cos(an), si = std::sin(an), r0 = i % 6 == 0 ? f.nr - 11 : f.nr - 6, r1 = f.nr - 3, h = 0.6f;
        const float q[12] = {co * r0 - si * h, si * r0 + co * h, co * r1 - si * h, si * r1 + co * h, co * r1 + si * h, si * r1 - co * h,
                             co * r0 - si * h, si * r0 + co * h, co * r1 + si * h, si * r1 - co * h, co * r0 + si * h, si * r0 - co * h};
        std::copy(q, q + 12, &xy[n * 2]); std::fill(&col[n], &col[n] + 6, mapAlpha(L.sub, i % 6 == 0 ? 0.9f : 0.5f)); n += 6;
    }
    const float nadel[12] = {0, -11, 7, 8, 0, 4, 0, -11, 0, 4, -7, 8};
    std::copy(nadel, nadel + 12, &xy[n * 2]); std::fill(&col[n], &col[n] + 6, kartenStil(fam) == FAM_MAXIM ? 0xFFFF4A63 : L.ac); n += 6;
    c.drawTriangles(xy, col, n);
    c.restore();
    const char* const D[4] = {"N", "O", "S", "W"};
    for (int i = 0; i < 4; i++) {
        const float an = (float)((i * 90 - 90 - w) * M_PI / 180), rr = f.nr - 22;
        text(c, D[i], f.nx + std::cos(an) * rr, f.ny + std::sin(an) * rr + 6, FB, i == 0 ? 19.f : 15.f, i == 0 ? L.ink : L.sub, AL_CENTER);
    }
}

void Painter::miniToggleIcon(Canvas& c, float x, float y, float w, bool inward) {
    const MapLook L = kartenLook(fam, t.night);
    const float S = 1.25f, h = w / 2;
    uint32_t plate, ink, edge = 0;
    if (kartenStil(fam) == FAM_MAXIM) { plate = 0xFFD81F45; ink = 0xFFFFFFFF; }
    else if (kartenStil(fam) == FAM_NITRO) { plate = 0xFFFFD43A; ink = 0xFF120F3E; edge = 0xFF120F3E; }
    else { plate = L.control; ink = L.ink; edge = L.ac; }
    if (kartenStil(fam) == FAM_MAXIM) {
        Path p; p.moveTo(x - h, y - h); p.lineTo(x + h, y - h); p.lineTo(x + h, y + h - 7 * S); p.lineTo(x + h - 7 * S, y + h); p.lineTo(x - h, y + h); p.close();
        c.drawPath(p, Paint(plate));
    } else if (kartenStil(fam) == FAM_NITRO) {
        c.drawRoundRect(x - h, y - h, x + h, y + h, 6, 6, Paint(plate));
        c.drawRoundRect(x - h, y - h, x + h, y + h, 6, 6, Paint::strokeP(edge, 2.6f, CAP_BUTT));
    } else {
        c.drawRoundRect(x - h, y - h, x + h, y + h, 9, 9, Paint(plate));
        c.drawRoundRect(x - h, y - h, x + h, y + h, 9, 9, Paint::strokeP(edge, 1.8f, CAP_BUTT));
    }
    // vier 2,7 RP dicke Winkel (ein Symbol): Spitzen aussen = vergroessern, Spitzen innen = verkleinern
    const float o = 11 * S, k2 = 7 * S;
    for (int q = 0; q < 4; q++) {
        const float sx = q & 1 ? 1.f : -1.f, sy = q & 2 ? 1.f : -1.f;
        Path a;
        if (!inward) {                                                 // Spitze in der Ecke, Schenkel zur Mitte
            float px = x + sx * o, py = y + sy * o;
            a.moveTo(px - sx * k2, py); a.lineTo(px, py); a.lineTo(px, py - sy * k2);
        } else {                                                       // Spitze zur Mitte, Schenkel nach aussen
            float px = x + sx * (o - k2), py = y + sy * (o - k2);
            a.moveTo(px + sx * k2, py); a.lineTo(px, py); a.lineTo(px, py + sy * k2);
        }
        c.drawPath(a, Paint::strokeP(ink, 2.7f * S, CAP_BUTT, JOIN_MITER));
    }
}

/** Ruhebild als Textur im ganzzahligen Pixelrechteck des Rahmens (wie 2.20 driveTex). Vollbild: Rahmen und Bedienung. Kleine
 *  Karte ohne Kacheln: Karte nach Norden, Umkreis samt Rand; das Bild wird der Kamera nachgeschoben (texDx/texDy) und gedreht
 *  und erst neu gebaut, wenn der Rand nicht mehr reicht. */
bool Painter::miniTex(const MiniFrame& f, uint64_t key, bool demo) {
    MiniState& M = mini;
    const float rand = MiniState::RAND, m = 6;                         // Rand fuer Kontur und Akzentkanten
    const MiniFrame fe = f.big ? f : miniWeit(f);                      // kleine Karte: Umkreis + Verschieberand
    // Seite -> Display: x * ks + X, y * ks + Y (Seitenbehaelter hs/hox/hoy nur im Vollbild mit Systemleiste)
    const float ks = k * hs, X = ox + hox * k, Y = oy + (hoy - ly0) * k;
    int px0 = (int)std::floor((fe.l - m) * ks + X), py0 = (int)std::floor((fe.t - m) * ks + Y);
    int px1 = (int)std::ceil((fe.r + m) * ks + X), py1 = (int)std::ceil((fe.b + m) * ks + Y);
    uint64_t full = key ^ ((uint64_t)(uint32_t)px0 << 20) ^ ((uint64_t)(uint32_t)py0 << 34) ^ ((uint64_t)(uint32_t)(px1 - px0) << 46) ^ ((uint64_t)F.gen << 58);
    M.tl = (px0 - X) / ks; M.tt = (py0 - Y) / ks; M.tr = (px1 - X) / ks; M.tb = (py1 - Y) / ks;
    M.texDx = M.texDy = 0;
    if (M.tex && M.texKey == full) {
        if (f.big) return true;
        // Versatz der Kamera gegen die Bildmitte des Ruhebilds (stehend auf ganze Displaypixel gerundet, in der Fahrt stufenlos)
        const double dx = -(M.cam.cE - M.texE) / M.cam.k * 1.25, dy = (M.cam.cN - M.texN) / M.cam.k * 1.25;
        if (std::fabs(dx) <= rand - 2 && std::fabs(dy) <= rand - 2) {
            const bool ruht = M.cam.w == 0 && !M.faehrt(nowE) && !M.cam.gleitet;
            M.texDx = (float)(ruht ? std::round(dx * ks) / ks : dx); M.texDy = (float)(ruht ? std::round(dy * ks) / ks : dy);
            return true;
        }
    }
    int w = px1 - px0, h = py1 - py0;
    if (w <= 0 || h <= 0) return false;
    if (!M.tex || M.tex->w != w || M.tex->h != h) {
        M.tex = g.makeTarget(w, h, std::min(4, g.maxSamples));
        if (!M.tex) { M.texKey = 0; return false; }
    }
    Canvas s(g, w, h, M.tex.get());
    s.begin(); s.clear(0);
    s.translate(X - px0, Y - py0); s.scale(ks, ks);
    if (f.big) miniRahmen(s, f, demo); else miniPaint(s, fe, demo);
    s.end();
    M.texKey = full; M.texE = M.cam.cE; M.texN = M.cam.cN; M.texK = M.cam.k;
    M.texBuilds++;
    return true;
}

/** Kartenfenster der kleinen Karte als Quadrat um die Projektionsmitte: Umkreis (jede Drehung) samt Verschieberand. */
MiniFrame Painter::miniWeit(const MiniFrame& f) {
    MiniFrame e = f; const float r = umkreis(f.l, f.t, f.r, f.b, f.px, f.py) + MiniState::RAND;
    e.l = f.px - r; e.t = f.py - r; e.r = f.px + r; e.b = f.py + r;
    e.clip.reset(); e.clip.addRect(e.l, e.t, e.r, e.b);
    return e;
}

void Painter::miniGrid() {
    MiniState& M = mini;
    uint32_t key = (uint32_t)fam * 2 + (t.night ? 1 : 0) + 1;
    if (M.grid && M.gridKey == key) return;
    std::vector<uint32_t> px;
    mapGridPixels(kartenLook(fam, t.night), 160, px);
    M.grid = g.makeTexture(160, 160, px.data(), true, true);
    M.gridKey = M.grid ? key : 0;
}

/** Fahrzeug, Verlust, Randmarke „Auto“ (je Bild ueber dem Ruhebild). @return naechste Frist (ms) oder INT64_MAX. */
int64_t Painter::miniMarker(Canvas& c, const MiniFrame& f, bool demo) {
    MiniState& M = mini;
    const MapLook L = kartenLook(fam, t.night);
    int64_t next = INT64_MAX;
    M.edgeShown = false;
    if (demo) {                                                        // Vorschau: Pfeil in der Projektionsmitte
        c.save(); c.clipPath(f.clip); c.translate(f.px, f.py);
        mapMarkerBase(c, kartenStil(fam), t.night, f.mk * 1.25f); mapMarkerArrow(c, kartenStil(fam), t.night, f.mk * 1.25f, true, 48);
        c.restore();
        return next;
    }
    if (!M.hasPos || !M.cam.set) return next;
    double e, n; M.ort(nowE, e, n);
    double vx, vy; M.cam.toView(e, n, f.px / 1.25, f.py / 1.25, vx, vy);
    float x = (float)(vx * 1.25), y = (float)(vy * 1.25);
    const bool lost = M.alt(nowE);
    // Bildtakt nach Bildschirmweg, hoechstens 30 Bilder/s. Seit 2.22.1 bewegt sich die ganze Karte: ein Bild je 0,2 Bildpunkte
    // Fahrweg bzw. je 0,15° Drehung (am Rand rund 1 Bildpunkt); im Stand keins.
    auto takt = [&](double jeMs, double schritt, double restMs) {
        const int64_t rest = (int64_t)std::ceil(restMs) + 1, iv = jeMs > 1e-6 ? (int64_t)std::lround(schritt / jeMs) : rest;
        next = std::min<int64_t>(next, std::max<int64_t>(33, std::min<int64_t>({iv, rest, 1000})));
    };
    if (M.faehrt(nowE) && !lost) takt(std::hypot(M.toE - M.fromE, M.toN - M.fromN) / M.moveDur / (M.cam.k / 1.25), 0.2, M.moveT0 + M.moveDur - nowE);
    if (M.dreht(nowE)) takt(std::fabs(winkelWeg(M.courseFrom, M.courseTarget)) / M.courseDur, 0.15, M.courseT + M.courseDur - nowE);
    const float in = f.inset;
    const bool inside = x >= f.l + in && x <= f.r - in && y >= f.t + in && y <= f.b - in && miniInside(f, x - in * 0.7f, y) && miniInside(f, x, y);
    const bool edgeWas = M.edgeLatched;
    // 8 RP Hysterese zur normalen Marke zurueck
    bool deep = x >= f.l + in + 10 && x <= f.r - in - 10 && y >= f.t + in + 10 && y <= f.b - in - 10 && miniInside(f, x - in, y);
    M.edgeLatched = edgeWas ? !deep : !inside;
    if (!M.edgeLatched) {
        c.save(); c.clipPath(f.clip); c.translate(x, y);
        if (lost) mapMarkerLost(c, L, f.mk * 1.25f);
        else { mapMarkerBase(c, kartenStil(fam), t.night, f.mk * 1.25f); mapMarkerArrow(c, kartenStil(fam), t.night, f.mk * 1.25f, M.courseOk, (float)(M.course - M.cam.w)); }
        c.restore();
    } else {
        // Randmarke: hohler Winkel mit „Auto“ an der Seite Richtung Fahrzeug (keine angebliche Position am Rand)
        float cx = (f.l + f.r) / 2, cy = (f.t + f.b) / 2;
        
        float dx = x - cx, dy = y - cy;
        float hw = 47 * 1.25f, hh = 20 * 1.25f;
        float ex0 = f.l + hw + 10, ex1 = f.r - hw - 10, ey0 = f.t + hh + 10, ey1 = f.b - hh - 10;
        
        float sx = dx != 0 ? ((dx > 0 ? ex1 : ex0) - cx) / dx : 1e9f, sy = dy != 0 ? ((dy > 0 ? ey1 : ey0) - cy) / dy : 1e9f;
        float s = std::max(0.f, std::min(sx, sy));
        float qx = cx + dx * s, qy = cy + dy * s;
        // Kollision mit N, Umschalter, Quellenzeile vermeiden (entlang der Kontur verschieben)
        auto hitsBox = [&](float l2, float t2, float r2, float b2) { return qx + hw > l2 && qx - hw < r2 && qy + hh > t2 && qy - hh < b2; };
        for (int it = 0; it < 6; it++) {
            bool moved = false;
            if (hitsBox(f.nx - f.nr - 6, f.ny - f.nr - 6, f.nx + f.nr + 6, f.ny + f.nr + 6)) { if (qy - cy < 0) { qx = std::max(qx, f.nx + f.nr + hw + 8); } else qy = f.ny + f.nr + hh + 8; moved = true; }
            if (!f.big && hitsBox(f.tx - 33.75f, f.ty - 33.75f, f.tx + 33.75f, f.ty + 33.75f)) { qy = f.ty + 35 + hh + 4; moved = true; }
            if (hitsBox(f.oL - 4, f.oT - 4, f.oR + 4, f.oB + 4)) { qy = f.oT - hh - 6; moved = true; }
            if (!moved) break;
        }
        M.edgeShown = true; M.edgeX = qx; M.edgeY = qy;
        uint32_t lite, dark, edge; mapArrowColors(kartenStil(fam), lite, dark, edge);
        rrect(c, qx - hw, qy - hh, qx + hw, qy + hh, 10, mapAlpha(L.plate, 0.95f));
        srrect(c, qx - hw, qy - hh, qx + hw, qy + hh, 10, kartenStil(fam) == FAM_APEX && !t.night ? dark : lite, 2);
        float an = std::atan2(dy, dx), ax = qx - hw + 22, ay = qy;
        c.save(); c.translate(ax, ay); c.rotate(an * 180.f / (float)M_PI + 90);
        Path w; w.moveTo(0, -11); w.lineTo(9, 8); w.lineTo(0, 3); w.lineTo(-9, 8); w.close();
        c.drawPath(w, Paint::strokeP(kartenStil(fam) == FAM_APEX && !t.night ? dark : lite, 2.6f, CAP_ROUND, JOIN_ROUND));
        c.restore();
        text(c, "Auto", qx + 12, qy + 8, F.face[F_INTER_B], 21, L.ink, AL_CENTER);
        if (lost) text(c, "Letzter Fix", qx + 12, qy + hh + 18, F.face[F_INTER], 15, L.sub, AL_CENTER);
        hit(qx - hw, qy - 24 * 1.25f, qx + hw, qy + 24 * 1.25f, [this] { miniRecenter(); });
    }
    if (lost && !M.edgeLatched) {                                       // Alter des letzten Fixes, freie Statusflaeche
        int64_t s = (nowE - M.fixAt) / 1000;
        char b[48];
        if (s < 60) snprintf(b, sizeof b, "Letzter Fix \xC2\xB7 %lld s", (long long)s); else snprintf(b, sizeof b, "Letzter Fix \xC2\xB7 %lld min", (long long)(s / 60));
        const Face& FB = F.face[F_INTER_B];
        float fs = f.big ? 18.f : 15.f, tw = measure(c, b, FB, fs);
        float bx = std::max(f.l + 8 + tw / 2 + 10, std::min(f.r - 8 - tw / 2 - 10, x)), by = std::min(f.b - 40.f, y + 40 * f.mk * 1.25f);
        rrect(c, bx - tw / 2 - 10, by - fs - 4, bx + tw / 2 + 10, by + 8, 8, mapAlpha(L.plate, 0.94f));
        text(c, b, bx, by, FB, fs, L.sub, AL_CENTER);
        next = std::min<int64_t>(next, 1000 - (nowE - M.fixAt) % 1000 + 5);
    } else if (M.hasPos && !lost) next = std::min<int64_t>(next, std::max<int64_t>(5, MiniState::ALT_MS - (nowE - M.fixAt) + 5));   // Uebergang zu „Letzter Fix“
    return next;
}

void Painter::miniRecenter() {
    MiniState& M = mini;
    if (!M.hasPos) return;
    double e, n; M.ort(elapsed(), e, n);
    M.cam.center(e, n);                                                // k bleibt
    if (M.courseOk) M.cam.drehe(M.course);
    M.cam.frei = false; M.cam.gleitet = false;                         // 2.21.1: die Karte folgt wieder dem Fahrzeug
    M.edgeLatched = false;
}

/** Ein Kartenrahmen: Strassen, Ruhebild, Fahrzeug. @return naechste Frist (ms). */
int64_t Painter::miniView(Canvas& c, const MiniFrame& f, bool animate, bool demo) {
    MiniState& M = mini;
    M.mapLv = demo ? 0 : mapLoadLevel();
    const bool live = !demo && (animate || miniSync);
    miniStep(live);
    miniTop(f, live); if (M.mapLv < 2 && !M.topDa()) miniRoads(f, live);   // Offline-Index nur als Rueckfall ohne Kacheln
    miniGrid();
    const std::string st = miniStatus(demo);
    uint64_t key = 1469598103934665603ull;
    auto mix = [&key](uint64_t v) { key ^= v; key *= 1099511628211ull; };
    mix((uint64_t)fam); mix(t.night ? 1 : 0); mix(f.big ? 1 : 0);
    // Vollbild: Das Ruhebild traegt nur Rahmen und Bedienung, Lage und Drehung aendern es nicht. Kleine Karte: nur Massstab und
    // Ebene; die Lage gleicht der Verschieberand aus, die Drehung das Zeichnen.
    if (!f.big) { mix((uint64_t)(uintptr_t)M.mesh.get()); mix(M.argbKey); uint64_t la, lo; memcpy(&la, &M.cam.plane.lat0, 8); memcpy(&lo, &M.cam.plane.lon0, 8); mix(la); mix(lo); mix(M.cam.set ? 1 : 0); }
    // Mit Kacheln kommt die Karte als Kartenbild vom Worker (kleine Karte und Vollbild): Massstab und Lage gleicht das Bild
    // durch Strecken und Verschieben aus, bis das naechste fertig ist.
    KartenBild& B = f.big ? M.gross : M.bild; const KartenBild& andere = f.big ? M.bild : M.gross;
    bool bild = !demo && (animate || miniSync) && (M.topDa() || (B.da && !miniSync));
    KartenSicht sicht; bool halt = false;
    if (bild) { miniSicht(sicht, f); halt = kartenHalt(B, sicht, M.stepNext); }
    if (bild && !halt) {
        const int b0 = B.builds;
        const int64_t nb = kartenSchritt(B, sicht, &andere);
        M.texBuilds += B.builds - b0;
        if (nb != INT64_MAX) M.stepNext = std::min(M.stepNext, nb);
        if (!M.topDa() && kartenDeckt(&B, sicht) < KARTE_GENUG) bild = false;   // keine Kacheln und das alte Bild liegt woanders
    }
    if (!bild && (B.ziel || B.vorn)) B.resetGl();
    { uint64_t kb; double kk = M.cam.k; memcpy(&kb, &kk, 8); mix(kb); }   // Massstabsbalken bzw. ohne Kacheln die ganze kleine Karte
    mix(std::hash<std::string>()(st)); mix(demo ? 1 : 0); mix((uint64_t)M.mapLv);
    if (f.big) { mix(M.cam.set ? 1 : 0); mix(M.topDa() ? 1 : 0); mix(M.mesh && M.mesh->roads() ? 1 : 0); }
    else { mix((uint64_t)(uintptr_t)M.grid.get()); mix((uint64_t)M.top.size()); }
    const bool gesture = M.pinch.on || M.panning;
    if (bild && !f.big) {
        c.save(); c.clipRect(f.l, f.t, f.r, f.b); kartenZeichne(c, B, sicht, &andere); c.restore();
        M.texDx = M.bild.dx; M.texDy = M.bild.dy;
    } else if (f.big) {
        miniKs = bild ? &sicht : nullptr; miniPaint(c, f, demo); miniKs = nullptr;
        if (!mapSwitching) miniEcken(c, f);
        if (animate && !gesture && miniTex(f, key, demo)) c.drawTexture(M.tex.get(), M.tl, M.tt, M.tr, M.tb, 1, false);
        else miniRahmen(c, f, demo);                                   // Geste / offscreen: direkt
        miniRose(c, f);
    } else {
        const bool tex = miniTex(f, key, demo);
        c.save(); c.clipRect(f.l, f.t, f.r, f.b);
        if (M.cam.w != 0) { c.translate(f.px, f.py); c.rotate((float)-M.cam.w); c.translate(-f.px, -f.py); }
        if (tex) c.drawTexture(M.tex.get(), M.tl + M.texDx, M.tt + M.texDy, M.tr + M.texDx, M.tb + M.texDy, 1, false);
        else miniPaint(c, miniWeit(f), demo);
        c.restore();
    }
    int64_t next = f.big ? miniMarker(c, f, demo) : INT64_MAX;
    if (!f.big) hit(f.tx - 33.75f, f.ty - 33.75f, f.tx + 33.75f, f.ty + 33.75f, [this] { if (miniTapOk()) openMap(); });
    return std::min(next, M.stepNext);
}

bool Painter::miniTapOk() const {
    // Tasten erst beim Loslassen im selben Feld, Weg unter 9 RP, Dauer bis 320 ms; nach Pinch nie
    return !multiTouch && uptime() - touchDownAt <= 320 && std::hypot(touchUpX - touchDownX, touchUpY - touchDownY) <= 9 * 1.25f;
}

void Painter::openMap() {
    if (mode == HOME) { mode = MAP; pressed = -1; mini.switchT0 = uptime(); mini.switchOpen = true; }   // Zeit des Tipps, nicht des letzten Bildes (Stand = kein Bild)
}

void Painter::closeMap() {
    if (mode == MAP) { mode = HOME; pressed = -1; mini.switchT0 = uptime(); mini.switchOpen = false; }
}

// ================================================================== 2.22.1: Draufsicht im 3D-Fenster ohne Weltbild
bool Painter::fensterKarte(Canvas& c, float l, float t_, float r, float b, bool animate, int64_t& next) {
    MiniState& M = mini;
    fensterDa = false;
    if (!M.hasPos || !M.cam.set || !M.cam.plane.ok || !(animate || miniSync)) return false;
    // angezeigte Lage des Autos (zwischen den Fixen interpoliert, nie darueber hinaus) = Kartenmitte
    KartenSicht s;
    s.l = l; s.t = t_; s.r = r; s.b = b; s.px = (l + r) / 2; s.py = (t_ + b) / 2;
    M.ort(nowE, s.cE, s.cN); s.k = FENSTER_K; s.rand = FENSTER_RAND;
    s.w = M.courseOk ? M.course : 0; s.u = umkreis(l, t_, r, b, s.px, s.py); s.ruht = s.w == 0 && !M.faehrt(nowE);   // wie die kleine Karte: Fahrtrichtung oben
    s.grund = astraColors(fam, t.night).map;
    uint32_t own[draufsicht::ARTEN]; const uint32_t* col = topColors(fam, t.night, false, own);
    for (int i = 0; i < draufsicht::ARTEN; i++) s.farbe[i] = col[i];
    s.haeuser = true; s.zoom = draufsicht::ZOOM; s.kanal = 1; s.sofort = miniSync;
    const double km = s.k / 1.25, h0 = (s.u + FENSTER_RAND + 8) * km + 30;
    TopService& T = TopService::get();
    T.sync = miniSync;
    welt3d_app::karte_sichtbar(uptime());
    TopService::Sicht si;
    const int fehlt = T.view(M.cam.plane, s.cE - h0, -s.cN - h0, s.cE + h0, -s.cN + h0,
                             draufsicht::ZOOM, nowU, fensterTop, &si);
    fensterLuecken.swap(si.luecken); s.zoom = si.zoom;
    if (fehlt > 0 && !miniSync && si.naechst != INT64_MAX) next = std::min<int64_t>(next, std::max<int64_t>(250, si.naechst + 20));
    s.kacheln = &fensterTop; s.luecken = &fensterLuecken;
    uint64_t la, lo; memcpy(&la, &M.cam.plane.lat0, 8); memcpy(&lo, &M.cam.plane.lon0, 8);
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) { h ^= v; h *= 1099511628211ull; };
    mix(0xF3u); mix((uint64_t)fam); mix(t.night ? 1 : 0); mix(la); mix(lo);
    s.stil = s.ebene = h; s.laedt = fehlt > 0 && si.laedt;
    mix((uint64_t)s.zoom); mix((uint64_t)fensterTop.size()); mix((uint64_t)fensterLuecken.size());
    for (auto& q : fensterTop) mix((uint64_t)(uintptr_t)q.get());
    s.key = h;
    if (!kartenHalt(fensterBild, s, next)) {
        if (fensterTop.empty() && kartenDeckt(&fensterBild, s) < KARTE_GENUG) return false;   // keine Kachel, kein Bild: der Aufrufer zeigt Himmel und Boden
        // Nur Randkacheln, die unter dem Auto laedt noch: Das waere fast nur Kartengrund. Solange steht das letzte Weltbild
        // (Bruecke in astraHome, je Zeitraum ohne Welt einmal und laengstens KARTE_HALT_MS).
        bool mitte = miniSync || !s.laedt || (brueckeBis && nowU >= brueckeBis) || !welt3d::letztes().da;
        for (size_t i = 0; !mitte && i < fensterTop.size(); i++) { const auto& q = *fensterTop[i]; mitte = q.l <= s.cE && s.cE <= q.r && q.t <= -s.cN && -s.cN <= q.b; }
        if (!mitte && kartenDeckt(&fensterBild, s) < KARTE_GENUG) return false;
        next = std::min(next, kartenSchritt(fensterBild, s));
    }
    c.save(); c.clipRect(l, t_, r, b); kartenZeichne(c, fensterBild, s); c.restore();
    fensterDa = true; fensterX = s.px / 1.25f; fensterY = s.py / 1.25f;
    return true;
}

// ================================================================== HOME
bool Painter::miniHome(Canvas& c, bool animate, bool demo) {
    const MiniFrame& f = miniFrame(fam, false);
    int64_t nx = miniView(c, f, animate, demo);
    if (!demo && animate && nx != INT64_MAX) famNext = std::min(famNext, nx);
    return false;
}

void Painter::mapSwitchRect(int fam, float e, float out[4]) {
    const MiniFrame &a = miniFrame(fam, false), &b = miniFrame(fam, true);
    e = sat(e);
    out[0] = a.l + (b.l - a.l) * e; out[1] = a.t + (b.t - a.t) * e; out[2] = a.r + (b.r - a.r) * e; out[3] = a.b + (b.b - a.b) * e;
}

void Painter::miniRuhe(Canvas& c) {
    const MiniFrame& f = miniFrame(fam, false);
    KartenSicht s; miniSicht(s, f);
    c.save(); c.clipRect(f.l, f.t, f.r, f.b); kartenZeichne(c, mini.bild, s, &mini.gross); c.restore();
}

/** Kartenflaeche des Wechsels: Inhalt der Vollbildkarte (gleiche Kamera C/k), die Projektionsmitte wandert von der Minimap
 *  zur Vollbildkarte mit, die Flaeche waechst bzw. schrumpft als Rechteck. Das Ruhebild der Vollbildkarte wird einmal gebaut
 *  und fuer alle Bilder des Wechsels wiederverwendet. Trefferflaechen der Karte gelten erst nach dem Wechsel. */
void Painter::mapSwitch(Canvas& c, float e) {
    const MiniFrame &a = miniFrame(fam, false), &b = miniFrame(fam, true);
    float q[4]; mapSwitchRect(fam, e, q);
    e = sat(e);
    float dx = a.px + (b.px - a.px) * e - b.px, dy = a.py + (b.py - a.py) * e - b.py;
    const MapLook L = kartenLook(fam, t.night);
    size_t keep = hits.size();
    c.save();
    c.clipRect(q[0], q[1], q[2], q[3]);
    c.fillClip(L.land);
    c.translate(dx, dy);
    miniView(c, b, true, false);
    c.restore();
    hits.resize(keep);
    c.drawRect(q[0], q[1], q[2], q[1] + 1.5f, Paint(L.line)); c.drawRect(q[0], q[3] - 1.5f, q[2], q[3], Paint(L.line));
    c.drawRect(q[0], q[1], q[0] + 1.5f, q[3], Paint(L.line)); c.drawRect(q[2] - 1.5f, q[1], q[2], q[3], Paint(L.line));
}

void Painter::miniMotionCut(FlowMotion& m) const {
    const MiniFrame& f = miniFrame(fam, false);
    if (fam == 2) { m.mapCut[0] = 938; m.mapCut[1] = 186; m.mapCut[2] = 1254; m.mapCut[3] = 520; }
    else { m.mapCut[0] = f.l - 4; m.mapCut[1] = f.t - 4; m.mapCut[2] = f.r + 4; m.mapCut[3] = f.b + 4; }
}

// ================================================================== Vollbildkarte (vorhandene Kartenansicht, kein Routing)
void Painter::mapPage(Canvas& c) {
    const MapLook L = kartenLook(fam, t.night);
    const Face& FI = F.face[F_INTER]; const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    const float S = 1.25f;
    // Seitenbehaelter bei sichtbarer Systemleiste (wie das Fahrtenbuch)
    if (ly0 > 0) { hs = (720 - ly0) / 720.f; hox = (1280 - 1280 * hs) / 2; hoy = ly0; c.translate(hox, hoy); c.scale(hs, hs); }
    Shader bg = Shader::linear(0, 0, 0, 720, {L.bg, mapMix(L.bg, L.land, 0.35f)});
    { Paint p(0xFF000000); p.shader = &bg; c.drawRect(0, 0, 1280, 720, p); }
    // 2.22.1 (B3): Die Seite sammelt ihre Texte und zeichnet sie nach der Karte in einem Stapel; die Flaechen und Linien
    // bilden davor einen zweiten. Bildpunktgleich, weil sich Linien, Karte und Texte nirgends ueberdecken.
    struct Zeile { std::string s; float x, y; const Face* f; float g; uint32_t farbe; Align a; float sp; };
    std::vector<Zeile> texte; texte.reserve(20);
    auto schreibe = [&](const std::string& s, float x, float y, const Face& f2, float g2, uint32_t farbe, Align a, float sp = 0) { texte.push_back({s, x, y, &f2, g2, farbe, a, sp}); };
    auto alleTexte = [&] { for (const Zeile& z : texte) text(c, z.s, z.x, z.y, *z.f, z.g, z.farbe, z.a, z.sp); texte.clear(); };
    // Kopf: Verkleinern-Taste (vier innere Ecken), Titel, Tempo, Uhr, Marke
    const MiniFrame& f = miniFrame(fam, true);
    miniToggleIcon(c, f.tx, f.ty, f.tw, true);
    hit(f.tx - 33.75f, f.ty - 33.75f, f.tx + 33.75f, f.ty + 33.75f, [this] { if (miniTapOk()) closeMap(); });
    const Face& TF = kartenStil(fam) == FAM_APEX ? FB : BI;
    schreibe("Karte", 98 * S, 43 * S, TF, kartenStil(fam) == FAM_APEX ? 26 * S : 31 * S, L.ink, AL_LEFT);
    int64_t min = wallMs() / 60000;
    if (min != clockMin) { clockText = clockNow3(); clockMin = min; }
    float rx = 990 * S;
    const char* brand = fam == 1 ? "VEKTOR" : fam == 2 ? "FLUTLICHT" : "VIOLETT-NEON";   // Name des Themes, nicht der Formfamilie
    float bw = measure(c, brand, kartenStil(fam) == FAM_APEX ? FB : BI, kartenStil(fam) == FAM_APEX ? 22.f : 30.f, 3);
    schreibe(brand, rx, 43 * S, kartenStil(fam) == FAM_APEX ? FB : BI, kartenStil(fam) == FAM_APEX ? 22.f : 30.f, kartenStil(fam) == FAM_MAXIM ? L.ink : L.ink, AL_RIGHT, 3);
    rx -= bw + 40;
    schreibe(clockText, rx, 43 * S, FB, 30, L.ink, AL_RIGHT);
    rx -= measure(c, clockText, FB, 30) + 30;
    ln(c, rx, 22 * S, rx, 48 * S, L.line, 1.5f, CAP_BUTT);
    rx -= 26;
    {   // Tempo wie im Cockpit (CAN, sonst GPS); ohne gueltigen Wert ein Strich
        const float sp = cd.displaySpeed(nowE);
        std::string v = sp >= 0 ? std::to_string((int)std::lround(sp)) : std::string("\xE2\x80\x94");
        schreibe("km/h", rx, 43 * S, FB, 18, L.sub, AL_RIGHT);
        rx -= measure(c, "km/h", FB, 18) + 8;
        schreibe(v, rx, 43 * S, FB, 32, L.ink, AL_RIGHT);
    }
    ln(c, 24 * S, 64 * S, 1000 * S, 64 * S, mapAlpha(L.line, 0.8f), 1.2f, CAP_BUTT);
    // rechte Spalte: ehrlicher Stand statt Navigationsdaten
    float l = f.r + 24 * S, r = 1000 * S;
    if (kartenStil(fam) == FAM_MAXIM) r = 1000 * S;
    float y = f.t + 34 * S;
    schreibe("Navigation", l, y, TF, kartenStil(fam) == FAM_APEX ? 24 * S : 28 * S, L.ink, AL_LEFT);
    y += 34 * S;
    std::vector<std::string> lines = wrap(c, "Zielf\xC3\xBChrung, Suche und Fahrstreifen kommen mit dem Navigationspaket. "
                                             "Diese Karte zeigt Geb\xC3\xA4ude und Stra\xC3\x9F" "en aus den Kartenausschnitten der 3D-Fahrt.", r - l, FI, 18);
    for (const std::string& s : lines) { schreibe(s, l, y, FI, 18, L.sub, AL_LEFT); y += 26; }
    y += 18;
    for (int i = 0; i < 4; i++) ln(c, l, y - 30 + i * 50, r, y - 30 + i * 50, mapAlpha(L.line, 0.8f), 1, CAP_BUTT);   // Linien der vier Zeilen
    // Karte
    int64_t nx = miniView(c, f, true, false);
    if (nx != INT64_MAX) mapNext = std::min(mapNext, nx);
    // Bedienung in der grossen Karte: Fadenkreuz (einmal zentrieren), ± (Massstab um die Projektionsmitte)
    float bx = f.r - 44 * S, by = f.t + 44 * S, zx = f.r - 44 * S, zy0 = f.b - 152 * S, zy1 = f.b - 48 * S;
    hit(bx - 35, by - 35, bx + 35, by + 35, [this] { miniRecenter(); });
    hit(zx - 35, zy0, zx + 35, (zy0 + zy1) / 2, [this] { miniZoom(1 / 1.6); });
    hit(zx - 35, (zy0 + zy1) / 2, zx + 35, zy1, [this] { miniZoom(1.6); });
    std::string ds = MapService::get().datenstand();
    const MiniState& M = mini;
    std::string gps = !M.hasPos ? std::string("sucht") : M.alt(nowE) ? std::string("letzter Standort") : std::string("Empfang");
    const std::pair<std::string, std::string> rows[] = {
        // 2.22.1 (M1): "werden geladen" steht nur, solange wirklich etwas eingereiht oder unterwegs ist.
        {"Kartendaten", M.topDa() ? std::string(M.topMissing > 0 && M.topLaedt ? "Kartenausschnitte, weitere laden" : "Kartenausschnitte")
                            : MapService::get().hasIndex() ? std::string("Offline-Index")
                            : M.topLaedt ? std::string("werden geladen")
                            : !welt3d_app::ist_aktiviert() ? std::string("Laden ist abgeschaltet") : std::string("hier noch nicht geladen")},
        {"Datenstand", ds.empty() ? std::string("\xE2\x80\x94") : ds},
        {"GPS", gps},
        {"Ansicht", M.cam.frei ? std::string("von Hand verschoben") : M.courseOk ? std::string("Fahrtrichtung oben") : std::string("Norden oben")},
    };
    for (const auto& rw : rows) {
        schreibe(rw.first, l, y, FI, 18, L.sub, AL_LEFT);
        schreibe(cut(c, rw.second, r - l - 130, FB, 19), r, y, FB, 19, L.ink, AL_RIGHT);
        y += 50;
    }
    alleTexte();
    // Fahrzeugwarnungen und Hinweise behalten Vorrang: derselbe Meldeplatz wie in HOME (Mitte der Kopfzeile)
    if (slot(c, false)) mapNext = std::min<int64_t>(mapNext, 16);
    // Quellen- und Lizenzseite bleibt erreichbar (Tipp auf die Quellenzeile)
    hit(f.oL - 10, f.oT - 10, f.oR + 4, f.oB + 6, [this] { mapSources = true; });
    if (mapSources) {
        rrect(c, 60, 110, 1220, 650, 18, mapAlpha(L.plate, 0.97f));
        text(c, "Kartendaten", 100, 170, FB, 28, L.ink, AL_LEFT);
        const std::pair<const char*, std::string> src[] = {
            {"Quelle", M.topDa() ? "OpenFreeMap \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors" : OSM_TXT}, {"Lizenz", "Open Database License (ODbL) 1.0"}, {"Datenstand", ds.empty() ? std::string("\xE2\x80\x94") : ds},
            {"Urheberrecht", "https://www.openstreetmap.org/copyright"}, {"Verwendung", M.topDa() ? "Geb\xC3\xA4ude und Stra\xC3\x9F" "en aus den Kartenausschnitten der 3D-Fahrt" : "Stra\xC3\x9F" "ennetz aus dem lokalen Index, ohne Netzverbindung"}};
        float yy = 240;
        for (const auto& s2 : src) { text(c, s2.first, 100, yy, FI, 20, L.sub, AL_LEFT); text(c, s2.second, 300, yy, FB, 21, L.ink, AL_LEFT); yy += 56; }
        text(c, "Schlie\xC3\x9F" "en", 1160, 170, FB, 22, L.ac, AL_RIGHT);
        hit(60, 110, 1220, 650, [this] { mapSources = false; });
    }
}

void Painter::miniZoom(double factor) {
    MiniState& M = mini;
    M.cam.k = std::max(MiniCam::KMIN, std::min(MiniCam::KMAX, M.cam.k * factor));   // um die Projektionsmitte, C bleibt
    M.cam.user = true; M.cam.rev++;
    if (M.cam.frei) M.cam.handAt = uptime();
}

// ================================================================== Zwei Finger (Pinch) und Verschieben im Vollbild
void Painter::touch2(int action, float x0, float y0, float x1, float y1) {
    if (mapSwitching) return;
    // action 4 = zweiter Kontakt, 5 = Bewegung mit zwei Kontakten, 6 = ein Kontakt hebt ab, 7 = dritter Finger / Abbruch
    MiniState& M = mini;
    auto page = [this](float& x, float& y) { x = (x - hox) / hs; y = (y - hoy) / hs; };
    page(x0, y0); page(x1, y1);
    const MiniFrame& f = miniFrame(fam, mode == MAP);
    if (action == 4) {
        multiTouch = true;
        if (pressed >= 0) release(false);                              // zweiter Kontakt verwirft den Tipp sofort
        M.panning = false; M.cam.gleitet = false;
        if ((mode == HOME || mode == MAP) && miniInside(f, x0, y0) && miniInside(f, x1, y1) && M.cam.set) {
            float d = std::hypot(x1 - x0, y1 - y0) / 1.25f;
            M.pinch.start(M.cam, (x0 + x1) / 2 / 1.25f, (y0 + y1) / 2 / 1.25f, d, f.px / 1.25f, f.py / 1.25f);
        }
    } else if (action == 5) {
        // 2.22: Zwei Finger aendern den Massstab und verschieben die Karte in jede Richtung, die Drehung
        // bleibt. Der Ausschnitt steht: in HOME bis RUECK_MS nach der letzten Geste, im Vollbild bis zum Tipp auf „Auto“
        // (in der Fahrt laengstens RUECK_FAHRT_MS).
        if (M.pinch.on && M.pinch.move(M.cam, (x0 + x1) / 2 / 1.25f, (y0 + y1) / 2 / 1.25f, std::hypot(x1 - x0, y1 - y0) / 1.25f, f.px / 1.25f, f.py / 1.25f)) {
            M.cam.frei = true; M.cam.handAt = uptime();
        }
    } else {
        if (M.pinch.on) M.cam.handAt = uptime();                       // die Frist bis zum Zurueckfinden beginnt beim Loslassen
        M.pinch.on = false;                                            // nach dem Loslassen sofort stabil
        if (action == 7) { multiTouch = true; if (pressed >= 0) release(false); }
    }
}

/** Ein Finger im Vollbild verschiebt die Karte (HOME: ohne Wirkung). @return true = Geste verbraucht. */
bool Painter::mapPan(int phase, float x, float y) {
    MiniState& M = mini;
    if (mapSwitching || mode != MAP || !M.cam.set) return false;
    x = (x - hox) / hs; y = (y - hoy) / hs;
    const MiniFrame& f = miniFrame(fam, true);
    if (phase == 0) { M.panning = false; M.panX = x; M.panY = y; M.panE = M.cam.cE; M.panN = M.cam.cN; M.panArmed = miniInside(f, x, y); return false; }
    if (!M.panArmed || multiTouch) return false;
    if (!M.panning && std::hypot(x - M.panX, y - M.panY) < 9 * 1.25f) return false;
    if (!M.panning) { M.panning = true; if (pressed >= 0) release(false); }
    double e, n; M.cam.weg((x - M.panX) / 1.25, (y - M.panY) / 1.25, e, n); M.cam.cE = M.panE - e; M.cam.cN = M.panN - n;
    M.cam.user = true; M.cam.frei = true; M.cam.gleitet = false; M.cam.handAt = uptime(); M.cam.rev++;
    return true;
}

}  // namespace k706
