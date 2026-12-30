#include "motion.h"
#include <algorithm>
#include <cmath>
#include "k706.h"

namespace k706 {

float motionSmooth(float x) { x = std::max(0.f, std::min(1.f, x)); return x * x * (3 - 2 * x); }
float motionCycles(float kmh, float g) {
    float s = motionSmooth((std::fabs(kmh) - 8) / 122), vis = motionSmooth((std::fabs(kmh) - 3) / 15);
    return (0.13f + 0.44f * s + 0.15f * g) * vis;
}
float motionRoadRate(float kmh) { return std::isfinite(kmh) ? std::fabs(kmh) / 400.f : 0.f; }
float motionBoostTarget(float rpmRate, float loadFrac) {
    float r = std::isfinite(rpmRate) ? motionSmooth((rpmRate - 500) / 2000) : 0.f;
    float l = std::isfinite(loadFrac) ? motionSmooth((loadFrac - 0.6f) / 0.35f) : 0.f;
    return std::max(r, l);
}
static float fract(float x) { return x - std::floor(x); }
static uint32_t al(uint32_t c, float a) { return (c & 0x00FFFFFFu) | ((uint32_t)clampv(jround(255 * a), 0, 255) << 24); }

void FlowMotion::reset() {
    g = h = s = vis = I = cps = 0; ox = 640; oy = 302; spread = 1; lines = 0; last = 0; invalidSince = 0; lastValid = false;
    roadKmh = boost = energy = rpmRate = 0; rpmPrev = NAN;
    bN = rN = lN = 0; rpmDirRef = NAN; rpmDir = 0; squashT = squashLock = 0; rpmSegLast = -1;
    for (auto& t : rpmSegDropT) t = 0;
}

void FlowMotion::step(const MotionIn& in, int fam) {
    float dt = last == 0 ? 0.f : (in.now - last) / 1000.f;
    last = in.now;
    if (dt > 0.25f || dt < 0) { g = h = 0; dt = 0; bN = rN = lN = 0; rpmPrev = NAN; rpmRate = 0; }   // nach Pause: Phase halten, Signale neu
    float rawDt = dt;                                          // Ableitung der Drehzahl mit echter Bildzeit
    dt = std::min(dt, 0.07f);
    bool severe = in.thermal >= 3, moderate = in.thermal >= 2, unknown = in.thermal < 0;
    vivid = in.level >= FLOW_VIVID && !unknown && !moderate && !in.calm;
    bool on = in.level > FLOW_OFF && !in.calm && !moderate && !severe;
    int fi = famSanitize(fam);
    static const int SUBTLE_N[3] = {7, 8, 10}, VIVID_N[3] = {21, 20, 20};
    lines = !on ? 0 : vivid ? VIVID_N[fi] : SUBTLE_N[fi];
    stars = vivid && !in.precip;
    if (in.precip) lines /= 2;
    intensity = vivid ? 1.f : 0.52f;
    if (in.paused) { rpmPrev = NAN; return; }                  // Pause: keine Simulation fortschreiben
    float target;
    if (in.valid && !in.reverse && std::isfinite(in.kmh)) {
        invalidSince = 0;
        float v = std::fabs(in.kmh);
        s = motionSmooth((v - 8) / 122);
        target = motionSmooth((v - 3) / 15);
        vis = target;
    } else {
        if (invalidSince == 0) invalidSince = in.now;
        if (in.reverse || in.now - invalidSince > 150) vis = std::max(0.f, vis - dt / 0.30f);   // gleichmaessig ausblenden
        if (in.reverse) s = 0;
    }
    float a = std::isfinite(in.accel) ? in.accel : 0.f;
    float gt = motionSmooth((a - 0.18f) / 2.62f), ht = motionSmooth((-a - 0.22f) / 3.18f);
    if (dt > 0) {
        g += (gt - g) * (1 - std::exp(-dt / (gt > g ? 0.09f : 0.26f)));
        h += (ht - h) * (1 - std::exp(-dt / (ht > h ? 0.09f : 0.26f)));
    }
    I = std::min(1.f, s + 0.40f * g);
    ox = 640; oy = 302 - 10 * g + 5 * h;
    spread = 1 + 0.09f * g - 0.045f * h;
    if (!vivid) spread = 1 + (spread - 1) * 0.5f;
    cps = (0.13f + 0.44f * s + 0.15f * g) * vis;
    if (lines > 0) phase += dt * cps * (1 + 0.6f * boost);     // Flow Aus / Waerme: Bild steht (kein Takt); v2.16 Schub
    if (phase >= 100.f) phase -= 100.f;                        // alle Faktoren x 100 ganzzahlig -> nahtlos
    // ---- v2.16 Fahrbahn: eigenes Integral, streng proportional zum Tempo (kurze Quellluecke haelt, danach ausrollen)
    if (in.valid && !in.reverse && std::isfinite(in.kmh)) roadKmh = std::fabs(in.kmh);
    else if (in.reverse) roadKmh = 0;
    else if (in.now - invalidSince > 150) { roadKmh *= (float)std::exp(-dt / 0.30f); if (roadKmh < 0.05f) roadKmh = 0; }
    if (lines > 0) { roadPhase += dt * motionRoadRate(roadKmh); roadPhase -= std::floor(roadPhase); }
    // ---- v2.16 Schub: gefilterte Drehzahlableitung oder Last; Anstieg 70 ms, Abklingen 420 ms
    bool rpmOk = std::isfinite(in.rpm) && in.rpm >= 0;
    if (rpmOk && std::isfinite(rpmPrev) && rawDt > 0) {
        float r = (in.rpm - rpmPrev) / rawDt;
        rpmRate += (r - rpmRate) * (1 - (float)std::exp(-rawDt / 0.12f));
    } else if (!rpmOk) rpmRate = 0;
    rpmPrev = rpmOk ? in.rpm : NAN;
    float bt = lines > 0 && !in.reverse ? motionBoostTarget(rpmOk ? rpmRate : NAN, in.load) : 0.f;
    if (dt > 0) boost += (bt - boost) * (1 - (float)std::exp(-dt / (bt > boost ? 0.07f : 0.42f)));
    if (bt == 0 && boost < 0.004f) boost = 0;
    float rpmE = rpmOk ? motionSmooth((in.rpm - 900) / 4600) : 0.f;
    energy = lines > 0 ? std::min(1.f, 0.6f * rpmE + boost) : 0.f;
}

// ------------------------------------------------------------------ Geometrie-Stapel
void FlowMotion::tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c0, uint32_t c1, uint32_t c2) {
    xy.insert(xy.end(), {x0, y0, x1, y1, x2, y2});
    col.insert(col.end(), {c0, c1, c2});
}
void FlowMotion::quad(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, uint32_t ca, uint32_t cb) {
    // a,d = Anfang (Farbe ca), b,c = Ende (Farbe cb)
    tri(ax, ay, bx, by, cx, cy, ca, cb, cb);
    tri(ax, ay, cx, cy, dx, dy, ca, cb, ca);
}
void FlowMotion::segment(float x0, float y0, float x1, float y1, float w, uint32_t c0, uint32_t c1) {
    float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
    if (l < 1e-3f) return;
    float nx = -dy / l * w / 2, ny = dx / l * w / 2;
    quad(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c0, c1);
}
void FlowMotion::glow(float cx, float cy, float r, uint32_t c, float a) {
    if (a < 0.004f) return;
    const int N = 36;
    uint32_t c0 = al(c, a), c1 = al(c, a * 0.42f), c2 = al(c, 0);
    for (int i = 0; i < N; i++) {
        float a0 = (float)(2 * M_PI * i / N), a1 = (float)(2 * M_PI * (i + 1) / N);
        float x0 = std::cos(a0), y0 = std::sin(a0), x1 = std::cos(a1), y1 = std::sin(a1);
        tri(cx, cy, cx + x0 * r * 0.4f, cy + y0 * r * 0.4f, cx + x1 * r * 0.4f, cy + y1 * r * 0.4f, c0, c1, c1);
        quad(cx + x0 * r * 0.4f, cy + y0 * r * 0.4f, cx + x0 * r, cy + y0 * r, cx + x1 * r, cy + y1 * r, cx + x1 * r * 0.4f, cy + y1 * r * 0.4f, c1, c2);
    }
}
void FlowMotion::flushTo(Canvas& c) {
    if (!xy.empty()) c.drawTriangles(xy.data(), col.data(), (int)col.size());
    xy.clear(); col.clear();
}

// ------------------------------------------------------------------ Polygone gleicher Umlaufrichtung (Nicht-Null-Clip mit Loechern)
static void reversedPoly(Path& p, const float* pts, int n, bool reverse) {
    for (int i = 0; i < n; i++) {
        int k = reverse ? n - 1 - i : i;
        if (i == 0) p.moveTo(pts[2 * k], pts[2 * k + 1]); else p.lineTo(pts[2 * k], pts[2 * k + 1]);
    }
    p.close();
}
static float area2(const float* pts, int n) {
    float a = 0;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; a += pts[2 * i] * pts[2 * j + 1] - pts[2 * j] * pts[2 * i + 1]; }
    return a;
}
static void orientedPoly(Path& p, const float* pts, int n, bool positive) { reversedPoly(p, pts, n, (area2(pts, n) > 0) != positive); }

// ------------------------------------------------------------------ Apex: Spuren aus den oberen Fluegeln
void FlowMotion::drawApex(Canvas& c, const FamPal& p, bool night) {
    if (!running() && !boosting()) return;
    uint32_t acc = night ? p.a : 0xFF23813F, head = night ? 0xFFFFFFFF : p.tip;
    // Fluegel oberhalb der Kante, ohne das Zifferblatt (r 269 um 640/344): beide Fluegel positiv, Kreis negativ
    Path clip;
    for (int side = -1; side <= 1; side += 2) {
        float w[8] = {640 + side * 210.f, 223, 640 + side * 660.f, 131, 640 + side * 660.f, 73, 640 + side * 210.f, 73};
        if (side > 0 && mapCut[0] >= 0) {
            // 2.21: rechter Fluegel ohne die Minimap-Ecke (Unterkante 850,223 -> 1300,131 schneidet die Kartenoberkante)
            const float l = mapCut[0], t = mapCut[1], sl = (131.f - 223.f) / 450.f;
            const float yl = 223 + sl * (l - 850), xt = 850 + (t - 223) / sl;
            if (yl < t || xt <= l) orientedPoly(clip, w, 4, true);
            else { float w2[14] = {850, 223, l, yl, l, t, xt, t, 1300, 131, 1300, 73, 850, 73}; orientedPoly(clip, w2, 7, true); }
        } else orientedPoly(clip, w, 4, true);
    }
    float circ[128];
    for (int i = 0; i < 64; i++) { float an = (float)(i * M_PI / 32); circ[2 * i] = 640 + 269 * std::cos(an); circ[2 * i + 1] = 344 + 269 * std::sin(an); }
    orientedPoly(clip, circ, 64, false);
    c.save();
    c.clipPath(clip);
    float k = std::sqrt(intensity);
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < lines; i++) {
            float u = fract(0.618034f * i + phase * (0.62f + 0.19f * (i % 3)));
            float x = 230 + 490 * u * u, y = -120 - 0.197f * (x - 215) - 13 * (i % 9);
            float len = (40 + 64 * u) * (1 + 0.3f * energy), w = 1.4f + 0.55f * (i % 3);
            float a = std::min(1.f, 0.58f * (float)std::sin(M_PI * u) * vis * k * (1 + 0.4f * energy));
            if (a < 0.01f) continue;
            float x1 = x + len, y1 = y - 0.197f * len;
            segment(640 + side * x, 350 + y, 640 + side * x1, 350 + y1, w, al(acc, 0), al(acc, a));
            if (vivid && i < 4) segment(640 + side * (x1 - 7), 350 + y1 + 1.4f, 640 + side * x1, 350 + y1, 3, al(head, a), al(head, std::min(1.f, a * 1.4f)));
        }
    }
    // v2.16 Schub: die Fluegel gluehen vom Zifferblatt nach aussen (Verlauf genau in der Fluegelflaeche – der Gegenkreis
    // des Clips wirkt nur innerhalb der Fluegel, ein radiales Gluehen wuerde das Zifferblatt faerben)
    float ba = boost * (night ? 0.30f : 0.22f);
    if (ba >= 0.004f)
        for (int side = -1; side <= 1; side += 2) {   // heller Kern an der Fluegelwurzel unten, laeuft nach oben/aussen aus
            float ix = 640 + side * 210.f, ox2 = 640 + side * 660.f, mx = 640 + side * 400.f;
            uint32_t c0 = al(acc, ba), c1 = al(acc, ba * 0.35f), cz = al(acc, 0);
            tri(ix, 223, mx, 179, mx, 73, c0, c1, cz);
            tri(ix, 223, mx, 73, ix, 73, c0, cz, cz);
            tri(mx, 179, ox2, 131, ox2, 73, c1, cz, cz);
            tri(mx, 179, ox2, 73, mx, 73, c1, cz, cz);
        }
    flushTo(c);
    c.restore();
}

// ------------------------------------------------------------------ Maxim: Asphalt aus der Tiefe nach vorn
void FlowMotion::drawMaxim(Canvas& c, const FamPal& p, bool night) {
    // Randsteine und Mittellinie gehoeren zur Strecke (stehen bei Stillstand/Flow Aus), die Flankenreflexe sind Fluss.
    // v2.16: die Strecke laeuft mit roadPhase streng proportional zum echten Tempo (vorher Astra-Phase mit Sockel).
    Path clip;
    clip.moveTo(688, 160); clip.lineTo(1110, 160); clip.lineTo(1110, 471); clip.lineTo(617, 471); clip.lineTo(545, 505); clip.lineTo(521, 505); clip.close();
    c.save();
    c.clipPath(clip);
    float k = std::sqrt(intensity);
    bool run = running();
    for (int sd = -1; sd <= 1; sd += 2) {
        float width = sd < 0 ? 431.f : 301.f;
        auto P = [&](float z, float f, float& x, float& y) { x = 833 + sd * (18 + z * width * f); y = 338 + 193 * z; };
        for (int j = 0; j < 20; j++) {
            float u = fract(j / 20.f + roadPhase), v = u * u * u, kk = std::min(1.f, u + 0.024f); kk = kk * kk * kk;
            float ax, ay, bx, by, cx, cy, dx, dy;
            P(v, 1, ax, ay); P(kk, 1, bx, by); P(kk, 1.19f, cx, cy); P(v, 1.19f, dx, dy);
            quad(ax, ay, bx, by, cx, cy, dx, dy, al(0xFFFFFFFF, 0.86f), al(0xFFFFFFFF, 0.86f));
            if (j % 2) {
                P(v, 0.52f, ax, ay); P(kk, 0.52f, bx, by);
                segment(ax, ay, bx, by, 1 + v * 5, al(0xFFFFFFFF, 0.76f), al(0xFFFFFFFF, 0.76f));
            }
        }
        if (!run) continue;
        // Flankenreflexe an den Tribuenen (Anzahl = Stufe)
        for (int j = 0; j < lines; j++) {
            float r = fract(j / (float)lines + phase * 0.66f), rx = 36 + 300 * r * r, sl = 0.08f + 0.042f * (j % 6), y = 338 - rx * sl;
            uint32_t rc = j % 3 ? 0xFFFF4760 : 0xFFFFF3AC;
            float ra = std::min(1.f, 0.75f * r * vis * k * (1 + 0.4f * energy)), rl = 96 * (1 + 0.3f * energy);
            if (ra > 0.01f) segment(838 + sd * rx * spread, y, 838 + sd * (rx + rl) * spread, y - rl * sl, 1 + r * 3.4f, al(rc, ra * 0.3f), al(rc, ra));
        }
    }
    glow(833, 330, 430, 0xFFFF9A5C, boost * (night ? 0.36f : 0.26f));   // v2.16 Schub: Nachbrenner am Fluchtpunkt
    flushTo(c);
    // Schatten der Fahrbahnmitte (Studie: #310720, 14 %)
    Path sh; sh.moveTo(797, 338); sh.lineTo(1005, 548); sh.lineTo(618, 548); sh.close();
    c.drawPath(sh, Paint(al(0xFF310720, 0.14f)));
    c.restore();
    (void)p; (void)night;
}

static const float NITRO_BOLT[] = {409, 353, 444, 289, 418, 291, 494, 220, 550, 251, 731, 220, 852, 275, 810, 303, 816, 352, 803, 382, 809, 448,
                                   694, 436, 652, 499, 538, 451, 426, 482, 468, 396};

void FlowMotion::drawNitro(Canvas& c, const FamPal& p, bool night) {
    if (!running() && !boosting()) return;
    static const float SL[20] = {-0.22f, 0.37f, -0.43f, 0.59f, 0.19f, -0.10f, 0.64f, 0.04f, -0.35f, 0.49f, -0.16f, 0.35f, -0.29f, 0.58f, 0.21f, -0.37f, 0.45f, 0.11f, 0.52f, -0.19f};
    static const float DEP[3] = {0.62f, 1.f, 1.42f};
    // Clip: Flaeche zwischen Band und Dock, ohne Panels und Blitzsilhouette (Nicht-Null mit Gegenrichtung)
    Path clip;
    const float outer[] = {0, 160, 1280, 160, 1280, 573, 0, 573};
    float ao = area2(outer, 4);
    reversedPoly(clip, outer, 4, false);
    const float lp[] = {32, 199, 379, 199, 379, 520, 32, 520};
    float rp[] = {955, 199, 1247, 199, 1247, 520, 955, 520};
    if (mapCut[0] >= 0) {   // 2.21: Kartenschild mit Zeile und Bremslasche
        rp[0] = rp[6] = mapCut[0]; rp[1] = rp[3] = mapCut[1]; rp[2] = rp[4] = mapCut[2]; rp[5] = rp[7] = std::max(520.f, mapCut[3]);
    }
    reversedPoly(clip, lp, 4, (area2(lp, 4) > 0) == (ao > 0));
    reversedPoly(clip, rp, 4, (area2(rp, 4) > 0) == (ao > 0));
    int nb = (int)(sizeof NITRO_BOLT / sizeof NITRO_BOLT[0]) / 2;
    reversedPoly(clip, NITRO_BOLT, nb, (area2(NITRO_BOLT, nb) > 0) == (ao > 0));
    c.save();
    c.clipPath(clip);
    uint32_t cyc[3] = {p.a, p.tip, night ? 0xFFFFFFFFu : p.b};
    int starN = 0;
    for (int sd = -1; sd <= 1; sd += 2) {
        for (int i = 0; i < lines; i++) {
            int j = i % 3;
            float u = fract(0.618034f * i + phase * DEP[j] + (sd > 0 ? 0.16f : 0.f));
            float z = 0.14f + 0.9f * (float)std::pow(u, 1.65f);
            float rad = 130 + 558 * z, ang = SL[i % 20];
            float len = 115 * (0.3f + 0.8f * I) * (0.55f + 0.35f * j) * (0.6f + z) * (0.9f + 0.42f * g - 0.35f * h) * (1 + 0.3f * energy);
            float hw = 3.7f * (0.6f + z) * (j + 2) / 2;
            float a = (0.2f + 0.65f * I) * (float)std::pow(std::max(0.0, std::sin(M_PI * u)), 0.7) * vis;
            if (j == 0) a *= 0.45f;
            if (!night) a *= 0.8f;
            a = std::min(1.f, a * std::sqrt(intensity) * (1 + 0.4f * energy));
            if (a < 0.01f) continue;
            // wie die Studie: Kopf bei (r, r·Steigung), Schwanz bei (r−len, (r−len)·Steigung), Spreizung um origin
            float hx = ox + sd * rad * spread, hy = oy + rad * ang * spread;
            float tx = ox + sd * (rad - len) * spread, ty = oy + (rad - len) * ang * spread;
            uint32_t cc = cyc[i % 3];
            tri(tx, ty, hx, hy - hw, hx, hy + hw, al(cc, 0), al(cc, a), al(cc, a));
            if (stars && j > 0 && starN < 4 && u > 0.3f && u < 0.8f) {
                starN++;
                float r = 5 + 7 * z, ri = r * 0.26f;
                uint32_t sc = al(p.tip, std::min(1.f, a * 1.6f));
                for (int q = 0; q < 4; q++) {
                    float an = (float)(q * M_PI / 2), bx = hx + std::cos(an) * r, by = hy + std::sin(an) * r;
                    float a1 = an + (float)(M_PI / 4), a2 = an - (float)(M_PI / 4);
                    tri(hx, hy, bx, by, hx + std::cos(a1) * ri, hy + std::sin(a1) * ri, sc, sc, sc);
                    tri(hx, hy, bx, by, hx + std::cos(a2) * ri, hy + std::sin(a2) * ri, sc, sc, sc);
                }
            }
        }
    }
    glow(ox, oy, 720, p.tip, boost * (night ? 0.34f : 0.26f));   // v2.16 Schub: Kranz um den Blitz
    flushTo(c);
    c.restore();
}

// ------------------------------------------------------------------ Nachlauf (Ringpuffer)
void FlowMotion::band(float u, int64_t now) {
    if (u < 0) { bN = 0; return; }
    bT[bHead] = now; bU[bHead] = u; bHead = (bHead + 1) % RB; if (bN < RB) bN++;
}
float FlowMotion::bandOld(int64_t now) const {
    float best = -1;
    for (int i = 0; i < bN; i++) {
        int k = (bHead - 1 - i + RB * 2) % RB;
        if (now - bT[k] > 340) break;
        best = bU[k];
    }
    return best;
}
void FlowMotion::rpm(float r, bool ok, int64_t now) {
    if (!ok || !std::isfinite(r)) { rN = 0; rpmDirRef = NAN; return; }
    rT[rHead] = now; rV[rHead] = r; rHead = (rHead + 1) % RB; if (rN < RB) rN++;
    // Nitro: Richtungswechsel nach >= 300 U/min Differenz -> Endpunkt einmal stauchen (600 ms Sperre)
    if (std::isnan(rpmDirRef)) { rpmDirRef = r; rpmDir = 0; return; }
    float d = r - rpmDirRef;
    int dir = d > 0 ? 1 : d < 0 ? -1 : 0;
    if (rpmDir == 0 && std::fabs(d) >= 300) { rpmDir = dir; rpmDirRef = r; }
    else if (rpmDir != 0) {
        if (dir == rpmDir) rpmDirRef = r;
        else if (std::fabs(d) >= 300) {
            if (now - squashLock >= 600) { squashT = now; squashLock = now; }
            rpmDir = dir; rpmDirRef = r;
        }
    }
}
float FlowMotion::rpmOld(int64_t now, int64_t ms) const {
    float best = NAN;
    for (int i = 0; i < rN; i++) {
        int k = (rHead - 1 - i + RB * 2) % RB;
        if (now - rT[k] > ms) break;
        best = rV[k];
    }
    return best;
}
void FlowMotion::load(float nm, bool ok, int64_t now) {
    if (!ok || !std::isfinite(nm)) { lN = 0; return; }
    lT[lHead] = now; lV[lHead] = nm; lHead = (lHead + 1) % RB; if (lN < RB) lN++;
}
float FlowMotion::loadOld(int64_t now, int64_t ms) const {
    float best = NAN;
    for (int i = 0; i < lN; i++) {
        int k = (lHead - 1 - i + RB * 2) % RB;
        if (now - lT[k] > ms) break;
        best = lV[k];
    }
    return best;
}
void FlowMotion::squash(int64_t now, float& sx, float& sy) const {
    sx = sy = 1;
    if (squashT == 0) return;
    float u = (now - squashT) / 160.f;
    if (u < 0 || u >= 1) return;
    float e = 1 - (1 - u) * (1 - u) * (1 - u);
    sx = 1.20f + (1 - 1.20f) * e; sy = 0.85f + (1 - 0.85f) * e;
}

}  // namespace k706
