#include "flow.h"
#include <algorithm>
#include <cstdio>
#include "k706.h"
#include "pal.h"

namespace k706 {

// ================================================================== Beschleunigung (nur CAN)
AccelEstimator& flowAccel() { static AccelEstimator* a = new AccelEstimator(); return *a; }

void AccelEstimator::sample(int64_t t, float kmh, int session) {
    std::lock_guard<std::mutex> l(mu);
    if (session != sess) { n = 0; sess = session; }
    if (!(kmh >= 0) || kmh > 400) return;
    if (n > 0) {
        int64_t lastT = ts[(head - 1 + N) % N];
        if (t <= lastT) { if (t < lastT - (int64_t)GAP_MS) n = 0; else return; }   // Doppel / Zeitsprung
        else if (t - lastT > (int64_t)GAP_MS) n = 0;                                // Luecke: neu beginnen
    }
    ts[head] = t; vs[head] = kmh; head = (head + 1) % N; if (n < N) n++;
}

float AccelEstimator::value(int64_t now) {
    std::lock_guard<std::mutex> l(mu);
    if (n < 2) return NAN;
    int64_t newest = ts[(head - 1 + N) % N];
    if (now - newest > (int64_t)GAP_MS) return NAN;
    double st = 0, sv = 0; int m = 0; int64_t oldest = newest;
    for (int i = 0; i < n; i++) {
        int k = (head - 1 - i + N) % N;
        if (newest - ts[k] > (int64_t)WINDOW_MS) break;
        st += (double)(ts[k] - newest); sv += vs[k]; m++; oldest = ts[k];
    }
    if (m < 2 || newest - oldest < (int64_t)MIN_SPAN_MS) return NAN;
    double mt = st / m, mv = sv / m, num = 0, den = 0;
    for (int i = 0; i < m; i++) {
        int k = (head - 1 - i + N) % N;
        double dt = (double)(ts[k] - newest) - mt;
        num += dt * (vs[k] - mv); den += dt * dt;
    }
    if (den <= 0) return NAN;
    float a = (float)(num / den * 1000.0 / 3.6);            // km/h je ms -> m/s²
    return std::fabs(a) > MAX_MS2 ? NAN : a;
}

// ================================================================== Grenzen
FlowCaps flowCaps(int userLevel, bool calm, int thermal, int perfCap) {
    FlowCaps c;
    int lv = clampv(std::min(userLevel, perfCap), (int)FLOW_OFF, (int)FLOW_VIVID);
    if (thermal >= 3) lv = FLOW_OFF;                     // THERMAL_STATUS_SEVERE und hoeher: keine neue Bewegung
    if (thermal < 0 && lv > FLOW_SUBTLE) lv = FLOW_SUBTLE; // v2.11: Thermik unbekannt -> konservativ ohne Partikel
    c.level = lv;
    if (lv == FLOW_OFF) return c;
    bool warm = thermal >= 2;                            // MODERATE: keine Spuren, Partikel, Lichtlaeufe
    c.fade = true; c.impulse = true; c.edge = true;
    c.slide = !calm; c.ripple = !calm;
    c.sweep = !calm && !warm; c.trail = !calm && !warm;
    c.particles = lv == FLOW_VIVID && !calm && !warm;
    return c;
}

FlowGovernor& flowGovernor() { static FlowGovernor* g = new FlowGovernor(); return *g; }

void FlowGovernor::frame(float workMs, bool effects, int effectiveLevel, int64_t now) {
    if (perfCap < FLOW_VIVID && now - lastDrop >= RECOVER_MS) { perfCap++; lastDrop = now; slow = total = 0; }
    if (!effects) return;
    total++;
    if (workMs > SLOW_MS) slow++;
    if (total >= WINDOW) {
        if (slow * 100 >= SLOW_PCT * total && effectiveLevel > FLOW_OFF) { perfCap = effectiveLevel - 1; lastDrop = now; drops++; }
        slow = total = 0;
    }
}

std::string flowDescribe(int userLevel, bool calm, const FlowGovernor& g) {
    static const char* const N[3] = {"Aus", "Dezent", "Lebendig"};
    FlowCaps c = flowCaps(userLevel, calm, g.thermal, g.perfCap);
    char th[24];
    if (g.thermal < 0) snprintf(th, sizeof th, "unbekannt"); else snprintf(th, sizeof th, "%d", g.thermal);
    char b[260];
    snprintf(b, sizeof b, "%s (wirksam %s)%s · Thermik %s · Bildzeit-Stufe %s, %d Absenkung(en) · Swap Ø %.1f ms, max %.1f ms",
             N[clampv(userLevel, 0, 2)], N[c.level], calm ? " · Bewegung reduziert" : "", th, N[clampv(g.perfCap, 0, 2)], g.drops,
             g.swapAvgMs, g.swapMaxMs);
    return b;
}

// ================================================================== Geometrie
float FlowRail::x(float u) const { return rail ? rail->atX(u) : 52.f + 1176.f * clampv(u, 0.f, 1.f); }
float FlowRail::y(float u) const {
    if (rail) return rail->atY(u);
    float t = clampv(u, 0.f, 1.f);
    return 152.f + 146.f * (float)std::pow(std::max(0.f, 1.f - t / 0.52f), 2.8);
}

static uint32_t alphaOf(uint32_t c, float a) { return flowAlpha(c, a); }

// ================================================================== Effektzustand
void Flow::begin(int64_t nowU) {
    if (last == 0 || nowU - last > 250 || nowU < last) { dt = 0; clearLive(); }
    else dt = (nowU - last) / 1000.f;
    last = nowU; now = nowU;
    if (!caps.particles) { for (auto& p : pool) p.on = 0; for (auto& q : sparks) q.on = 0; }
}

void Flow::clearLive() {
    tN = 0; tHead = 0; uCur = -1;
    for (auto& p : pool) p.on = 0;
    bandAcc = loadAcc = 0; tqPrev = NAN; tqRate = 0; edgeVis = 0; impVis = impTarget;
    clearGame();                          // v2.13: nach Pause/Verbergen keine Deltas oder Funken nachholen
}

float Flow::rnd() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; }

void Flow::spawn(int kind, float u, float v, float life, float len) {
    for (auto& p : pool) {
        if (p.on) continue;
        p.kind = (uint8_t)kind; p.u = u; p.v = v; p.life = p.max = life; p.len = len; p.off = rnd() * 2 - 1; p.on = 1;
        return;
    }
}

int Flow::activeParticles() const { int n = 0; for (const auto& p : pool) n += p.on; return n; }

void Flow::live(float u, float accel, float tq, float maxTq, bool loadOk) {
    // Spur: Bandposition je Bild in den Ringpuffer (fester Speicher)
    uCur = u;
    if (u >= 0 && caps.trail) { tT[tHead] = now; tU[tHead] = u; tHead = (tHead + 1) % TN; if (tN < TN) tN++; }
    else tN = 0;
    // Impuls: Ziel aus der CAN-Beschleunigung, sanft nachgefuehrt
    impValid = caps.impulse && u >= 0 && !std::isnan(accel);
    impTarget = impValid ? clampv(accel / 2.5f, -1.f, 1.f) : 0.f;
    if (dt <= 0) impVis = impTarget;
    else impVis += (impTarget - impVis) * (1.f - (float)std::exp(-dt / 0.18f));
    // Lastwechsel: Rate der angezeigten (geglaetteten) Last
    tqOk = loadOk; tqNow = tq; tqMax = std::max(1.f, maxTq);
    if (loadOk && dt > 0 && !std::isnan(tqPrev)) {
        float r = (tq - tqPrev) / dt;
        tqRate += (r - tqRate) * (1.f - (float)std::exp(-dt / 0.15f));
    } else if (!loadOk) tqRate = 0;
    tqPrev = loadOk ? tq : NAN;
    // Partikel bewegen (Band: u je s, Last: px je s)
    for (auto& p : pool) {
        if (!p.on) continue;
        p.life -= dt; p.u += p.v * dt;
        if (p.life <= 0 || (p.kind == 0 && (p.u < 0 || p.u > 1))) p.on = 0;
    }
    // Band-Funken: Anzahl folgt dem Betrag der Beschleunigung, gedeckelt (nicht Tempo oder Leistung)
    if (caps.particles && impValid && std::fabs(accel) > 0.35f && dt > 0) {
        bandAcc += dt * std::min(16.f, std::fabs(accel) * 6.f);
        bool comet = (cosmetics & COS_COMET) != 0;
        while (bandAcc >= 1.f) {
            bandAcc -= 1.f;
            float v = accel > 0 ? -(0.10f + 0.08f * rnd()) : (0.05f + 0.04f * rnd());
            spawn(0, u - (accel > 0 ? 0.004f : -0.004f), v, 0.35f + 0.2f * rnd(), (comet ? 0.032f : 0.016f) + 0.01f * rnd());
        }
    } else bandAcc = 0;
}

void Flow::gradStroke(Canvas& c, const FlowRail& r, float u0, float u1, uint32_t c0, uint32_t c1, float w) {
    u0 = clampv(u0, 0.f, 1.f); u1 = clampv(u1, 0.f, 1.f);
    if (std::fabs(u1 - u0) < 0.0005f) return;
    int n = clampv((int)(std::fabs(u1 - u0) * 160.f) + 2, 2, 40);
    pth.reset();
    for (int i = 0; i <= n; i++) {
        float q = u0 + (u1 - u0) * i / n;
        if (i == 0) pth.moveTo(r.x(q), r.y(q)); else pth.lineTo(r.x(q), r.y(q));
    }
    Shader s = Shader::linear(r.x(u0), 0, r.x(u1), 0, {c0, c1});
    Paint p = Paint::strokeP(0xFF000000, w, CAP_BUTT, JOIN_ROUND);
    p.shader = &s;
    c.drawPath(pth, p);
}

bool Flow::drawBand(Canvas& c, const FlowRail& r) {
    bool anim = false;
    if (caps.trail && uCur >= 0 && tN > 0) {
        float lo = uCur, hi = uCur;
        for (int i = 0; i < tN; i++) {
            int k = (tHead - 1 - i + TN) % TN;
            if (now - tT[k] > FLOW_TRAIL_MS) break;
            lo = std::min(lo, tU[k]); hi = std::max(hi, tU[k]);
        }
        if (hi - uCur > 0.003f) {           // Verzoegern: Nachleuchten des Bandes jenseits der Spitze
            gradStroke(c, r, uCur, hi, alphaOf(accent, 0.45f), alphaOf(accent, 0.f), r.width);
            anim = true;
        }
        if (uCur - lo > 0.003f) {           // Beschleunigen: Lichtstreif im Band bis zur Spitze
            uint32_t tip = night ? light : blendColor(light, accent, 0.25f);
            uint32_t tail = (cosmetics & COS_TWOTONE) ? alphaOf(accent2, 0.f) : alphaOf(tip, 0.f);
            if (cosmetics & COS_TWOTONE) gradStroke(c, r, lo, uCur, tail, alphaOf(accent2, 0.55f), r.width * 0.55f);
            gradStroke(c, r, lo, uCur, alphaOf(tip, 0.f), alphaOf(tip, night ? 0.42f : 0.5f), r.width * 0.5f);
            anim = true;
        }
    }
    if (caps.particles) {
        uint32_t pc = night ? light : accent;
        for (const auto& p : pool) {
            if (!p.on || p.kind != 0) continue;
            float a = std::min(1.f, p.life / p.max * 1.6f) * 0.8f;
            particle(c, r, p, pc, a);           // v2.10: Form je Design (Streif, Kristall, Chevron, Perle, Datenbit)
            anim = true;
        }
    }
    return anim;
}

bool Flow::drawImpulse(Canvas& c, float cx, float y, float half) {
    if (!caps.impulse || uCur < 0) return false;
    if (!impValid && std::fabs(impVis) < 0.01f) return false;
    float x = cx + impVis * half;
    impulseShape(c, cx, y, half, x);         // v2.10: Form je Design
    if (cosmetics & COS_GLOW) {                          // v2.8 "Nachtglut": weicher Schein um den Impulspunkt
        Shader sh = Shader::radial(x, y, 14.f, alphaOf(night ? light : accent, night ? 0.42f : 0.3f), alphaOf(night ? light : accent, 0.f));
        Paint q(0xFF000000); q.shader = &sh;
        c.drawRect(x - 14, y - 14, x + 14, y + 14, q);
    }
    return std::fabs(impTarget - impVis) > 0.004f;
}

bool Flow::drawLoad(Canvas& c, const FlowBar& b) {
    if (!tqOk) { edgeVis = 0; return false; }
    float end = tqNow >= 0 ? b.xz + (b.x1 - b.xz) * std::min(1.f, tqNow / tqMax) : b.xz - (b.xz - b.x0) * std::min(1.f, -tqNow / 80.f);
    bool anim = false;
    if (caps.edge) {
        float target = 0.35f + 0.45f * std::min(1.f, std::fabs(tqRate) / 180.f);
        if (dt <= 0 || edgeVis <= 0) edgeVis = target;
        else edgeVis += (target - edgeVis) * (1.f - (float)std::exp(-dt / 0.2f));
        anim = std::fabs(target - edgeVis) > 0.01f;
        uint32_t lc = night ? light : accent;
        Shader s = Shader::radial(end, b.y, b.h * 1.9f, alphaOf(lc, 0.5f * edgeVis), alphaOf(lc, 0.f));
        Paint q(0xFF000000); q.shader = &s;
        float rr = b.h * 1.9f;
        c.drawRect(end - rr, b.y - rr, end + rr, b.y + rr, q);
        c.drawLine(end, b.y - b.h * 0.9f, end, b.y + b.h * 0.9f, Paint::strokeP(alphaOf(lc, std::min(0.9f, 0.5f + edgeVis * 0.5f)), 2, CAP_ROUND));
    }
    if (caps.particles) {
        float lo = std::min(b.xz, end), hi = std::max(b.xz, end);
        if (std::fabs(tqRate) > 25 && hi - lo > 12 && dt > 0) {
            loadAcc += dt * std::min(12.f, std::fabs(tqRate) / 22.f);
            while (loadAcc >= 1.f) {
                loadAcc -= 1.f;
                bool right = tqRate > 0;           // Ende wandert mit steigender Last nach rechts
                spawn(1, right ? lo : hi, (right ? 1.f : -1.f) * (150.f + 60.f * rnd()), 0.45f + 0.15f * rnd(), 8.f + 6.f * rnd());
            }
        } else loadAcc = 0;
        uint32_t pc = night ? light : accent;
        for (auto& p : pool) {
            if (!p.on || p.kind != 1) continue;
            if (p.u < lo - 1 || p.u > hi + 1) { p.on = 0; continue; }
            float a = std::min(1.f, p.life / p.max * 1.6f) * 0.75f;
            float x0 = p.u, x1 = clampv(p.u - (p.v > 0 ? p.len : -p.len), lo, hi);
            c.drawLine(x0, b.y, x1, b.y, Paint::strokeP(alphaOf(pc, a), std::max(2.f, b.h * 0.5f), CAP_ROUND));
            anim = true;
        }
    }
    return anim;
}

void Flow::preview(float u, float accel, float rate, const FlowBar& b) {
    if (u < 0) return;
    tN = 0; tHead = 0;
    for (int i = 0; i < 6; i++) {               // 0,5 s Verlauf bis zur aktuellen Position
        float q = i / 5.f;
        tT[tHead] = now - (int64_t)(500 * (1 - q)); tU[tHead] = u - (accel > 0 ? 0.07f : -0.06f) * (1 - q);
        tHead = (tHead + 1) % TN; tN++;
    }
    uCur = u;
    impValid = caps.impulse; impTarget = impVis = clampv(accel / 2.5f, -1.f, 1.f);
    tqRate = rate; edgeVis = 0.35f + 0.45f * std::min(1.f, std::fabs(rate) / 180.f);
    for (auto& p : pool) p.on = 0;
    if (!caps.particles) return;
    for (int i = 0; i < 12; i++) {
        float f = i / 12.f;
        spawn(0, u + (accel > 0 ? -1.f : 1.f) * (0.01f + 0.06f * f), accel > 0 ? -0.14f : 0.07f, 0.5f, (cosmetics & COS_COMET) ? 0.032f : 0.018f);
        pool[i].life = 0.5f * (1 - f * 0.8f);
    }
    float end = tqNow >= 0 ? b.xz + (b.x1 - b.xz) * std::min(1.f, tqNow / tqMax) : b.xz - (b.xz - b.x0) * std::min(1.f, -tqNow / 80.f);
    float lo = std::min(b.xz, end), hi = std::max(b.xz, end);
    for (int i = 0; i < 5 && hi - lo > 12; i++) {
        float f = (i + 0.5f) / 5.f;
        spawn(1, lo + (hi - lo) * f, rate > 0 ? 180.f : -180.f, 0.5f, 10.f);
    }
}

// ---------------------------------------------------------------- Bedienung
void Flow::pageChanged(int, bool home) {
    clearGame();                         // v2.13: keine Deltas/Funken der vorigen Seite (die Kette bleibt)
    pageStart = caps.fade && !home ? std::max<int64_t>(1, now) : 0;
    sweepStart = caps.sweep && home ? std::max<int64_t>(1, now) : 0;
}

float Flow::pageEase() const {
    if (pageStart == 0) return 1.f;
    float u = clampv((now - pageStart) / (float)FLOW_PAGE_MS, 0.f, 1.f);
    return 1.f - (1.f - u) * (1.f - u) * (1.f - u);
}

float Flow::pageShift() const { return caps.slide && pageRunning() ? 12.f * (1.f - pageEase()) : 0.f; }

bool Flow::drawPageFade(Canvas& c, uint32_t bg) {
    if (!pageRunning()) { pageStart = 0; return false; }
    pageShape(c, bg, pageEase());            // v2.10: Uebergang je Design (Blende, Iris, Schraegwischer, Vorhang, Jalousie)
    return true;
}

bool Flow::drawSweep(Canvas& c, const FlowRail& r) {
    if (sweepStart == 0) return false;
    if (!caps.sweep) { sweepStart = 0; return false; }
    int64_t el = now - sweepStart;
    float dur = (float)flowIntroMs(style);
    // Garage-Kosmetik (zweiter Lauf, Zielflagge): klassischer Lichtlauf als Zieldurchfahrt, bei Eigen von Anfang an
    bool classic = style == 0 || (cosmetics & (COS_SWEEP2 | COS_FLAG));
    float cOff = style == 0 ? 0.f : dur * 0.55f;
    int passes = (cosmetics & COS_SWEEP2) ? 2 : 1;
    float cEnd = cOff + FLOW_SWEEP_MS * (1.f + 0.3f * (passes - 1));
    float end = std::max(dur, classic ? cEnd : 0.f);
    if (el > end || el < 0) { sweepStart = 0; return false; }
    float e = el / dur;
    if (e <= 1.f) {
        switch (style) {
            case 1: introPrisma(c, r, e); break;
            case 2: introLights(c, r, e); break;
            case 3: introGloss(c, r, e); break;
            case 4: introHud(c, r, e); break;
            default: introNeon(c, r, e); break;
        }
    }
    if (classic && el >= cOff) classicSweep(c, r, (el - cOff) / (float)FLOW_SWEEP_MS, style == 0);
    return true;
}

bool Flow::classicSweep(Canvas& c, const FlowRail& r, float e, bool firstPass) {
    int passes = (cosmetics & COS_SWEEP2) ? 2 : 1;
    bool drew = false;
    for (int k = 0; k < passes; k++) {
        float le = e - 0.3f * k;
        if (le < 0 || le > 1) continue;
        if (k == 0 && !firstPass && !(cosmetics & COS_FLAG)) continue;
        float s = -0.1f + 1.2f * (1.f - (1.f - le) * (1.f - le)), h = 0.08f;
        uint32_t col = k == 0 ? (night ? light : accent) : accent2;
        float a = (night ? 0.55f : 0.6f) * std::min(1.f, (1.f - le) * 4.f);
        if (k > 0 || firstPass) {
            gradStroke(c, r, s - h, s, alphaOf(col, 0.f), alphaOf(col, a), r.width * 0.8f);
            gradStroke(c, r, s, s + h, alphaOf(col, a), alphaOf(col, 0.f), r.width * 0.8f);
        }
        if (k == 0 && (cosmetics & COS_FLAG)) {          // v2.8 "Zielflagge": Karomuster an der Spitze des Lichtlaufs
            float q = r.width * 0.26f, step = 0.012f;
            for (int j = 0; j < 6; j++) {
                float u0 = s - step * (j + 1), u1 = s - step * j;
                if (u0 < 0 || u1 > 1) continue;
                float dy = (j % 2 == 0) ? -q : q;
                c.drawLine(r.x(u0), r.y(u0) + dy, r.x(u1), r.y(u1) + dy, Paint::strokeP(alphaOf(col, a * (1.f - j / 7.f)), q * 1.6f, CAP_BUTT));
            }
        }
        drew = true;
    }
    return drew;
}

void Flow::press(float l, float t, float r, float b, float x, float y, int64_t at) {
    if (!caps.ripple) { ripStart = 0; return; }
    ripL = l; ripT = t; ripR = r; ripB = b; ripX = clampv(x, l, r); ripY = clampv(y, t, b); ripStart = std::max<int64_t>(1, at);
}

bool Flow::drawRipple(Canvas& c) {
    if (ripStart == 0) return false;
    if (!caps.ripple) { ripStart = 0; return false; }
    float u = (now - ripStart) / (float)FLOW_RIPPLE_MS;
    if (u >= 1.f || u < 0) { ripStart = 0; return false; }
    float dx = std::max(ripX - ripL, ripR - ripX), dy = std::max(ripY - ripT, ripB - ripY);
    float rad = std::sqrt(dx * dx + dy * dy) * (1.f - (1.f - u) * (1.f - u));
    clip.reset();
    float cr = std::min(18.f, std::min(ripR - ripL, ripB - ripT) / 2);
    clip.addRoundRect(ripL, ripT, ripR, ripB, cr, cr);
    c.save();
    c.clipPath(clip);
    rippleShape(c, u, rad);                  // v2.10: Tipp-Rueckmeldung je Design
    if (cosmetics & COS_RING)
        c.drawCircle(ripX, ripY, std::max(1.f, rad), Paint::strokeP(alphaOf(accent, 0.55f * (1.f - u)), 3.5f, CAP_ROUND));
    c.restore();
    return true;
}

}  // namespace k706
