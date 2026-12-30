// v2.19 Streckenkarte: reine Geometrie (siehe tripgeo.h).
#include "tripgeo.h"
#include <algorithm>
#include <climits>
#include <cstdio>

namespace k706 {

double geoDist(double lat1, double lon1, double lat2, double lon2) {
    double p1 = lat1 * M_PI / 180, p2 = lat2 * M_PI / 180, dp = p2 - p1, dl = LocalPlane::dlon(lon2, lon1) * M_PI / 180;
    double a = std::sin(dp / 2) * std::sin(dp / 2) + std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    return 2 * GEO_R * std::asin(std::min(1.0, std::sqrt(a)));
}

static bool finitePos(const GeoIn& g) {
    return std::isfinite(g.lat) && std::isfinite(g.lon) && g.lat >= -90 && g.lat <= 90 && g.lon >= -180 && g.lon <= 180 && !(g.lat == 0 && g.lon == 0);
}

bool geoCenter(const std::vector<GeoIn>& in, double& lat, double& lon) {
    double la0 = 0, la1 = 0, lo0 = 0, lo1 = 0, ref = 0; bool any = false;
    for (const auto& g : in) {
        if (!finitePos(g)) continue;
        double lo = g.lon;
        if (!any) { ref = lo; la0 = la1 = g.lat; lo0 = lo1 = 0; any = true; continue; }
        double d = LocalPlane::dlon(lo, ref);
        la0 = std::min(la0, g.lat); la1 = std::max(la1, g.lat); lo0 = std::min(lo0, d); lo1 = std::max(lo1, d);
    }
    if (!any) return false;
    lat = (la0 + la1) / 2; lon = ref + (lo0 + lo1) / 2;
    if (lon > 180) lon -= 360; else if (lon <= -180) lon += 360;
    return true;
}

GeoTrack geoBuild(const std::vector<GeoIn>& in, const LocalPlane& plane) {
    GeoTrack t;
    // 1) Kandidaten: gleicher Fixzeitstempel zaehlt einmal, ruecklaeufige Zeit und GI_BREAK trennen
    std::vector<int> idx; std::vector<uint8_t> brk;
    bool pend = false; int32_t prevMs = INT32_MIN;
    for (int i = 0; i < (int)in.size(); i++) {
        const GeoIn& g = in[i];
        if (g.flags & GI_BREAK) pend = true;
        if (g.flags & GI_RESUME) { pend = true; t.resume = true; }
        if (!finitePos(g)) { pend = true; continue; }
        if (!idx.empty() && g.ms == prevMs) { t.dupes++; continue; }
        if (!idx.empty() && g.ms < prevMs) pend = true;
        t.fixes++;
        idx.push_back(i); brk.push_back(pend || idx.size() == 1 ? 1 : 0);
        pend = false; prevMs = g.ms;
    }
    int n = (int)idx.size();
    if (n == 0) return t;
    std::vector<float> E(n), N(n);
    for (int k = 0; k < n; k++) plane.toLocal(in[idx[k]].lat, in[idx[k]].lon, E[k], N[k]);
    auto dist = [&](int a, int b) { const GeoIn& p = in[idx[a]]; const GeoIn& q = in[idx[b]]; return geoDist(p.lat, p.lon, q.lat, q.lon); };
    auto dt = [&](int a, int b) { return (int64_t)in[idx[b]].ms - in[idx[a]].ms; };
    auto jump = [&](int a, int b) { int64_t d = dt(a, b); return d > 0 && geoJump(dist(a, b), d); };
    // 2) isolierte Ausreisser: A->B unmoeglich, B->C unmoeglich (oder B zuletzt, unbestaetigt) und A->C plausibel
    std::vector<uint8_t> sup(n, 0);
    for (int k = 1; k < n; k++) {
        if (!jump(k - 1, k)) continue;
        if (k + 1 >= n) { sup[k] = 1; continue; }
        if (jump(k, k + 1) && !jump(k - 1, k + 1)) sup[k] = 1;
    }
    // 3) Abschnitte: verbinden bei 0 < Δt <= 3000 ohne Trennung, ohne Sprung, ohne verworfenen Punkt dazwischen
    int prevC = -1; bool supBetween = false, brkBetween = false;
    for (int k = 0; k < n; k++) {
        if (sup[k]) { t.suppressed++; supBetween = true; continue; }
        brkBetween = brkBetween || brk[k];
        bool cont = (in[idx[k]].flags & GI_CONT) != 0;
        bool connect = prevC >= 0 && !brkBetween && !supBetween && dt(prevC, k) > 0 && (dt(prevC, k) <= 3000 || cont) && !jump(prevC, k);
        const GeoIn& g = in[idx[k]];
        if (connect) {
            t.gpsLenM += dist(prevC, k);
            const GeoPt& last = t.pts.back();
            if (std::fabs(last.e - E[k]) < 0.05f && std::fabs(last.n - N[k]) < 0.05f) { t.dupes++; t.lastMs = g.ms; prevC = k; continue; }
        } else t.segStart.push_back((int)t.pts.size());
        GeoPt p; p.e = E[k]; p.n = N[k]; p.kmh = g.kmh >= 0 ? g.kmh : NAN; p.course = g.course; p.ms = g.ms;
        t.pts.push_back(p);
        if (t.firstMs < 0) t.firstMs = g.ms;
        t.lastMs = g.ms;
        prevC = k; supBetween = brkBetween = false;
    }
    if (t.pts.empty()) return t;
    t.minE = t.maxE = t.pts[0].e; t.minN = t.maxN = t.pts[0].n;
    for (const auto& p : t.pts) { t.minE = std::min(t.minE, p.e); t.maxE = std::max(t.maxE, p.e); t.minN = std::min(t.minN, p.n); t.maxN = std::max(t.maxN, p.n); }
    return t;
}

std::string geoLen(double m) {
    char b[32];
    if (!(m >= 0)) return "\xE2\x80\x94";
    if (m < 100) snprintf(b, sizeof b, "%d m", (int)std::lround(m));
    else if (m < 995) snprintf(b, sizeof b, "%d m", (int)(std::lround(m / 10) * 10));
    else if (m < 99950) { long d = std::lround(m / 100); snprintf(b, sizeof b, "%ld,%ld km", d / 10, d % 10); }
    else snprintf(b, sizeof b, "%ld km", std::lround(m / 1000));
    return b;
}

GeoInfo geoClassify(const GeoTrack& t, int64_t durMs, double totalKm, bool live, bool damaged, bool endpointsOnly) {
    GeoInfo g;
    g.gpsLenM = t.gpsLenM;
    if (t.pts.empty()) return g;
    float ext = std::max(t.spanE(), t.spanN());
    if (endpointsOnly) {
        g.kind = t.pts.size() >= 2 && ext >= 3 ? GK_ENDPOINTS : GK_SINGLE;
        g.label = g.kind == GK_ENDPOINTS ? "Nur Endpunkte" : "Position erfasst";
        return g;
    }
    g.gaps = std::max(0, t.segments() - 1);
    g.missingStart = durMs >= 0 && t.firstMs > 3000;
    g.missingEnd = !live && durMs >= 0 && durMs - t.lastMs > 3000;
    g.partial = g.gaps > 0 || g.missingStart || g.missingEnd || t.resume || damaged;
    g.discrepancy = totalKm >= 1.0 && t.gpsLenM < 0.7 * totalKm * 1000;
    const GeoPt& a = t.pts.front(); const GeoPt& b = t.pts.back();
    g.roundTrip = t.pts.size() >= 3 && std::hypot(a.e - b.e, a.n - b.n) < 25 && t.gpsLenM > 200;
    bool single = t.pts.size() == 1 || ext < 3;          // GPS-Drift im Stand bleibt ein Punkt
    std::string len = geoLen(t.gpsLenM);
    if (single) { g.kind = GK_SINGLE; g.label = t.fixes <= 1 ? "1 GPS-Punkt" : "Position erfasst"; g.partial = false; return g; }
    if (g.partial) {
        g.kind = GK_PARTIAL;
        if (g.gaps > 0) g.label = (g.gaps == 1 ? std::string("1 GPS-L\xC3\xBC" "cke") : std::to_string(g.gaps) + " GPS-L\xC3\xBC" "cken") + " \xC2\xB7 " + len + " erfasst";
        else g.label = "GPS-Teilspur \xC2\xB7 " + len;
        return g;
    }
    if (t.gpsLenM < 250 || ext < 100) { g.kind = GK_SHORT; g.label = "Kurze GPS-Spur \xC2\xB7 " + len; return g; }
    g.kind = GK_REGULAR;
    g.label = "GPS-Spur \xC2\xB7 " + len;
    return g;
}

int geoSpeedBucket(float kmh) {
    if (!(kmh >= 0)) return 4;
    if (kmh < 30) return 0;
    if (kmh < 60) return 1;
    if (kmh < 100) return 2;
    return 3;
}

uint32_t geoSpeedColor(int bucket, bool night) {
    // 2.21 Streckenkarte v2 (Astra, K706-Stile.json): in allen Themes gleich, nur Dunkel/Hell
    static const uint32_t D[5] = {0xFF52DBFF, 0xFF98F745, 0xFFFFCF4C, 0xFFFF7166, 0xFFB6BDCB};
    static const uint32_t L[5] = {0xFF006CA6, 0xFF057537, 0xFFA05A00, 0xFFC51B3B, 0xFF606573};
    bucket = std::max(0, std::min(4, bucket));
    return night ? D[bucket] : L[bucket];
}

int geoLegendActive(float gpsKmh) {
    if (!(gpsKmh >= 0) || !std::isfinite(gpsKmh)) return -1;           // fehlend, negativ, nicht endlich: keine aktive Zahlenzelle
    return geoSpeedBucket((float)std::lround(gpsKmh));
}

int geoEdgeClass(const std::vector<GeoPt>& p, int i) {
    if (i < 0 || i + 1 >= (int)p.size()) return 4;
    float a = p[i].kmh, b = p[i + 1].kmh;
    if (!std::isfinite(a) || !std::isfinite(b) || a < 0 || b < 0) return 4;
    return geoSpeedBucket((a + b) / 2);
}

void geoKeptClasses(const std::vector<GeoPt>& p, std::vector<int>& keep, std::vector<int>& cls) {
    cls.clear();
    if (keep.size() < 2) return;
    std::vector<int> out; out.reserve(keep.size());
    out.push_back(keep[0]);
    for (size_t q = 0; q + 1 < keep.size(); q++) {
        int a = keep[q], b = keep[q + 1];
        int c = geoEdgeClass(p, a);
        // Pruefung: alle uebersprungenen Originalkanten tragen dieselbe Klasse; sonst an der Wechselstelle teilen
        for (int i = a + 1; i < b; i++) {
            int ci = geoEdgeClass(p, i);
            if (ci != c) { cls.push_back(c); out.push_back(i); c = ci; }
        }
        cls.push_back(c);
        out.push_back(b);
    }
    keep.swap(out);
}

GeoBar geoScaleBar(double mPerPx, float maxPx) {
    GeoBar r;
    if (!(mPerPx > 0) || !(maxPx > 0)) return r;
    static const double M[3] = {1, 2, 5};
    for (double p = 1; p <= 1e7; p *= 10)
        for (double m : M) { double v = m * p; if (v / mPerPx <= maxPx) { r.meters = v; r.px = (float)(v / mPerPx); } }
    char b[32];
    if (r.meters <= 0) return r;
    if (r.meters < 1000) snprintf(b, sizeof b, "%d m", (int)r.meters); else snprintf(b, sizeof b, "%d km", (int)(r.meters / 1000));
    r.text = b;
    return r;
}

double geoThumbScale(double spanE, double spanN, float w, float h, bool partial) {
    double s = std::max(spanE / (w * 0.9), spanN / (h * 0.9));
    s = std::max(s, partial ? 12.0 : 6.0);
    if (partial) s = std::max(s, std::max(spanE / (0.48 * w), spanN / (0.48 * h)));
    return s;
}

GeoView geoArchiveView(const GeoTrack& t, const GeoInfo& info, float W, float H, const std::vector<GeoRect>& occ) {
    GeoView v;
    if (t.pts.empty() || W < 40 || H < 40) return v;
    double sE = t.spanE(), sN = t.spanN();
    double uw = std::min<double>(W - 64, 0.76 * W), uh = std::min<double>(H - 96, 0.72 * H);
    double sFit = std::max(sE / uw, sN / uh);
    double s;
    switch (info.kind) {
        case GK_SHORT: s = std::max(sFit, 1.6); break;
        case GK_SINGLE: s = 1.6; break;
        case GK_ENDPOINTS: s = std::max(sFit, 1.6); break;
        case GK_PARTIAL: {
            s = std::max(sFit, 2.6);
            // mehrere weit auseinanderliegende Abschnitte: keine 48-%-Grenze, die ganze Huelle bleibt sichtbar
            bool far = false;
            for (int k = 1; k < t.segments(); k++) {
                const GeoPt& a = t.pts[t.segStart[k] - 1]; const GeoPt& b = t.pts[t.segStart[k]];
                if (std::hypot(a.e - b.e, a.n - b.n) > 0.3 * std::max(sE, sN) && std::hypot(a.e - b.e, a.n - b.n) > 200) far = true;
            }
            if (!far) s = std::max(s, std::max(sE / (0.48 * W), sN / (0.48 * H)));
            break;
        }
        default: s = std::max(sFit, 1.25);
    }
    double cE = (t.minE + t.maxE) / 2.0, cN = (t.minN + t.maxN) / 2.0;
    // Stichprobe der Spur (Punkte + Markerradius) fuer die Verdraengung
    std::vector<int> sample;
    int step = std::max(1, (int)t.pts.size() / 400);
    for (int i = 0; i < (int)t.pts.size(); i += step) sample.push_back(i);
    sample.push_back((int)t.pts.size() - 1);
    for (int k : t.segStart) sample.push_back(k);
    for (int tries = 0; tries < 7; tries++) {
        float best = 1e9f, bdx = 0, bdy = 0; bool found = false;
        for (int iy = -18; iy <= 18; iy++) for (int ix = -24; ix <= 24; ix++) {
            float dx = ix * 10.f, dy = iy * 10.f, d = dx * dx + dy * dy;
            if (d >= best) continue;
            bool ok = true;
            for (int i : sample) {
                float x = W / 2 + (float)((t.pts[i].e - cE) / s) + dx, y = H / 2 - (float)((t.pts[i].n - cN) / s) + dy;
                float rad = 14;
                if (x < 32 - 18 || x > W - 32 + 18 || y < 26 || y > H - 26) { ok = false; break; }
                for (const GeoRect& r : occ) if (x + rad > r.l - 12 && x - rad < r.r + 12 && y + rad > r.t - 12 && y - rad < r.b + 12) { ok = false; break; }
                if (!ok) break;
            }
            if (ok) { best = d; bdx = dx; bdy = dy; found = true; }
        }
        if (found) { v.cE = cE - bdx * s; v.cN = cN + bdy * s; v.s = s; v.ok = true; return v; }
        s *= 1.15;
    }
    v.cE = cE; v.cN = cN; v.s = s; v.ok = true;
    return v;
}

// ---------------------------------------------------------------- Live-Kamera
static float angDiff(float to, float from) { float d = std::fmod(to - from + 540.f, 360.f) - 180.f; return d; }
static double median(std::vector<double> v) {
    if (v.empty()) return NAN;
    std::sort(v.begin(), v.end());
    size_t m = v.size() / 2;
    return v.size() % 2 ? v[m] : (v[m - 1] + v[m]) / 2;
}

void LiveCam::reset() { *this = LiveCam(); }

double LiveCam::levelFor(double kmh, double cur) {
    if (!(kmh >= 0)) return cur;
    double up = kmh >= 140 ? 4.5 : kmh >= 100 ? 3.25 : kmh >= 60 ? 2.0 : 1.25;
    if (up >= cur) return up;
    // Herunterschalten erst 5 km/h unter der Grenze der aktuellen Stufe
    double lim = cur >= 4.5 ? 140 : cur >= 3.25 ? 100 : cur >= 2.0 ? 60 : 0;
    if (kmh >= lim - 5) return cur;
    double h = kmh + 5;
    return h >= 140 ? 4.5 : h >= 100 ? 3.25 : h >= 60 ? 2.0 : 1.25;
}

void LiveCam::fix(const LiveFix& f) {
    hist.push_back(f);
    if (hist.size() > 8) hist.erase(hist.begin());
    holding = false;
    if (!hasPos) {
        hasPos = true; camE = fromE = toE = ancE = f.e; camN = fromN = toN = ancN = f.n; moveDur = 0; lastStep = f.at;
    }
    std::vector<double> iv, sp;
    for (size_t i = hist.size() >= 6 ? hist.size() - 5 : 1; i < hist.size(); i++) iv.push_back((double)(hist[i].at - hist[i - 1].at));
    for (size_t i = hist.size() >= 5 ? hist.size() - 5 : 0; i < hist.size(); i++) if (hist[i].kmh >= 0) sp.push_back(hist[i].kmh);
    double med = median(iv);
    double vRob = median(sp);
    // Position: kleine Verschiebungen im Stand im Anker puffern (kumulativ gegen den letzten Anker)
    double d = std::hypot(f.e - ancE, f.n - ancN);
    bool slow = !(f.kmh >= 6);
    if (slow && d < 5) standing = true;
    else {
        standing = slow;
        ancE = f.e; ancN = f.n;
        fromE = camE; fromN = camN; toE = f.e; toN = f.n; moveT0 = f.at;
        moveDur = calm ? 0 : (int64_t)std::max(120.0, std::min(950.0, std::isnan(med) ? 950.0 : 0.95 * med));
    }
    // Richtung
    bool courseOk = f.kmh >= 10 && f.course >= 0 && (!(f.courseAcc >= 0) || f.courseAcc <= 30);
    float dir = NAN;
    if (courseOk) { movingFixes++; if (movingFixes >= 2) dir = f.course; }
    else {
        if (!(f.kmh >= 6)) movingFixes = 0;
        if (f.kmh >= 6 || !(f.kmh >= 0)) {           // ohne Kurs: aus >= 15 m zusammenhaengender Bewegung innerhalb 5 s
            for (int i = (int)hist.size() - 2; i >= 0; i--) {
                if (f.at - hist[i].at > 5000 || hist[i + 1].at - hist[i].at > 3000) break;
                double de = f.e - hist[i].e, dn = f.n - hist[i].n;
                if (std::hypot(de, dn) >= 15) { dir = (float)(std::fmod(std::atan2(de, dn) * 180 / M_PI + 360.0, 360.0)); break; }
            }
        }
    }
    if (!std::isnan(dir)) {
        if (!thetaSet) { thetaSet = true; markerDeg = dir; }   // erster gesicherter Kurs: Pfeil direkt, Karte bleibt Nord
        thetaTarget = dir;
        arrow = true;
    } else arrow = false;
    // Zoom: robustes Tempo der letzten fuenf gueltigen Werte, neue Stufe erst nach 4 s stabiler Anforderung
    double lvl = levelFor(vRob, reqLevel);
    if (std::fabs(lvl - reqLevel) > 1e-6) { reqLevel = lvl; reqSince = f.at; }
}

void LiveCam::settle(int64_t now) {
    if (!hasPos) return;
    camE = fromE = toE; camN = fromN = toN; moveDur = 0;
    if (thetaSet) { markerDeg = thetaTarget; turning = false; }
    double want = std::max(1.05, std::min(5.0, reqLevel * density));
    s = sFrom = sTo = sTarget = wantPend = want; zoomT0 = 0; zoomInit = true; wantSince = now;
    lastStep = now;
}

void LiveCam::densityEval(double v, bool good, int64_t now, double e, double n) {
    if (!good || !(v >= 0)) return;                                  // Kachelfehler, leere Karte, Tunnel: kein Zoom
    if (densAt != 0 && now - densAt < 5000 && std::hypot(e - densE, n - densN) < 150) return;
    densAt = now; densE = e; densN = n;
    double cand;
    if (density < 1) cand = v < 14 / 1.15 ? 1 : 0.85;
    else if (density > 1) cand = v > 4 * 1.15 ? 1 : 1.25;
    else cand = v > 14 ? 0.85 : v < 4 ? 1.25 : 1;
    if (cand == densCand) densAgree++; else { densCand = cand; densAgree = 1; }
    if (densAgree >= 2) density = cand;
}

void LiveCam::step(int64_t now) {
    moving = false;
    if (!hasPos) return;
    int64_t dt = lastStep ? std::max<int64_t>(0, now - lastStep) : 0;
    lastStep = now;
    // Position (keine Bewegung ueber den juengsten Fix hinaus)
    if (moveDur > 0) {
        double u = std::min(1.0, std::max(0.0, (now - moveT0) / (double)moveDur));
        camE = fromE + (toE - fromE) * u; camN = fromN + (toN - fromN) * u;
        if (u < 1) moving = true; else moveDur = 0;
    } else { camE = toE; camN = toN; }
    // Karte: immer Norden oben (theta = 0). Nur der Pfeil folgt dem Kurs: kuerzester Winkel, Totband 3°, τ 280 ms,
    // hoechstens 180°/s (zuegig genug fuer Abbiegen, ruhig bei Kursrauschen). "Bewegung reduzieren": ohne Animation.
    if (thetaSet && !holding) {
        float d = angDiff(thetaTarget, markerDeg);
        if (calm) { markerDeg = thetaTarget; turning = false; }
        else if (std::fabs(d) > 3.f || turning) {
            float k = 1.f - (float)std::exp(-dt / 280.0);
            float stepD = d * k, lim = 180.f * dt / 1000.f;
            stepD = std::max(-lim, std::min(lim, stepD));
            markerDeg = std::fmod(markerDeg + stepD + 360.f, 360.f);
            turning = std::fabs(angDiff(thetaTarget, markerDeg)) > 0.5f;
            if (turning) moving = true;
        }
    }
    // Zoom: Stufe × Gegend, erst nach 4 s stabiler Anforderung, logarithmisch ueber 1,2 s
    double want = std::max(1.05, std::min(5.0, reqLevel * density));
    if (!zoomInit) { zoomInit = true; s = sFrom = sTo = wantPend = want; wantSince = now; }
    if (std::fabs(want - wantPend) > 1e-6) { wantPend = want; wantSince = now; }
    if (std::fabs(wantPend - sTo) > 1e-6 && now - wantSince >= 4000) { sFrom = s; sTo = wantPend; zoomT0 = now; }
    if (zoomT0) {
        double u = calm ? 1.0 : std::min(1.0, (now - zoomT0) / 1200.0);
        s = sFrom * std::pow(sTo / sFrom, u);
        if (u >= 1) { zoomT0 = 0; s = sTo; } else moving = true;
    }
    sTarget = sTo;
    // Anker: Fahrzeug immer mittig (Nordkarte: keine Vorausrichtung, kein Ankerwechsel)
    anchorY = 0.5f;
}

// ---------------------------------------------------------------- Vereinfachung
void geoSimplify(const std::vector<GeoPt>& p, int a, int b, float tol, std::vector<int>& out) {
    out.clear();
    if (b - a <= 0) return;
    if (b - a <= 2) { for (int i = a; i < b; i++) out.push_back(i); return; }
    auto edgeB = [&](int i) { return geoEdgeClass(p, i); };           // 2.21: dieselbe Kantenklasse wie der Farbaufbau
    std::vector<uint8_t> keep(b - a, 0);
    keep[0] = keep[b - a - 1] = 1;
    for (int i = a + 1; i < b - 1; i++) if (edgeB(i - 1) != edgeB(i)) keep[i - a] = 1;   // Farbwechsel bleibt Stuetzpunkt
    float t2 = tol * tol;
    std::vector<std::pair<int, int>> st;
    int prev = 0;
    for (int i = 1; i < b - a; i++) if (keep[i]) { if (i - prev > 1) st.push_back({prev, i}); prev = i; }
    while (!st.empty()) {
        auto q = st.back(); st.pop_back();
        const GeoPt& A = p[a + q.first]; const GeoPt& B = p[a + q.second];
        float dx = B.e - A.e, dy = B.n - A.n, l2 = dx * dx + dy * dy, best = -1; int bi = -1;
        for (int i = q.first + 1; i < q.second; i++) {
            float px = p[a + i].e - A.e, py = p[a + i].n - A.n, d2;
            if (l2 <= 0) d2 = px * px + py * py;
            else { float u = std::max(0.f, std::min(1.f, (px * dx + py * dy) / l2)); float ex = px - u * dx, ey = py - u * dy; d2 = ex * ex + ey * ey; }
            if (d2 > best) { best = d2; bi = i; }
        }
        if (bi >= 0 && best > t2) { keep[bi] = 1; if (bi - q.first > 1) st.push_back({q.first, bi}); if (q.second - bi > 1) st.push_back({bi, q.second}); }
    }
    for (int i = 0; i < b - a; i++) if (keep[i]) out.push_back(a + i);
}

}  // namespace k706
