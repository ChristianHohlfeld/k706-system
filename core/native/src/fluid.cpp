#include "fluid.h"
#include <algorithm>
#include <cmath>
#include "k706.h"

namespace k706 {

// ------------------------------------------------------------------ Sensoreingang (JNI)
TiltInput& tiltInput() { static TiltInput t; return t; }

void TiltInput::push(int64_t tNs, float r, float f, float u, int src, int64_t recvMs) {
    std::lock_guard<std::mutex> l(mu);
    if (src != FLUID_SENSOR && src != FLUID_GRAVITY) { s.valid = false; init = false; return; }
    if (!std::isfinite(r) || !std::isfinite(f) || !std::isfinite(u)) return;
    if (init && tNs <= lastNs) return;                            // Zeit monoton
    float mag = std::sqrt(r * r + f * f + u * u);
    if (mag > MAX_G * G || u <= 4.9f) return;                     // Schlag > 2 g bzw. unplausible Schwerkraft
    float dt = init ? (float)((tNs - lastNs) * 1e-9) : 0.f;
    lastNs = tNs;
    if (!init || dt > 0.25f || !s.valid || s.src != src) { s.r = r; s.f = f; s.u = u; init = true; }
    else {
        float a = 1.f - std::exp(-dt / LP_S);
        s.r += (r - s.r) * a; s.f += (f - s.f) * a; s.u += (u - s.u) * a;
    }
    s.valid = true; s.src = src; s.recvMs = recvMs; s.count++;
}

TiltInput::Snap TiltInput::snap() { std::lock_guard<std::mutex> l(mu); return s; }
void TiltInput::reset() { std::lock_guard<std::mutex> l(mu); s = Snap(); init = false; lastNs = 0; }

// ------------------------------------------------------------------ Zustand
static float smooth01(float x) { x = std::max(0.f, std::min(1.f, x)); return x * x * (3 - 2 * x); }

static float dead(float v, bool& act) {
    float a = std::fabs(v);
    if (a < FluidState::DEAD) act = false;
    else if (a >= FluidState::ACT) act = true;
    return act ? v : 0.f;
}

void FluidState::reset() {
    qR = qF = tR = tF = vR = vF = amp = ph = 0; source = FLUID_NONE; last = 0; lostAt = 0; fadeStart = 0;
    fadeR = fadeF = 0; prevTF = 0; actR = actF = waveOn = false; lastSrc = -1;
}

bool FluidState::moving() const {
    return std::fabs(vR) + std::fabs(vF) > 2e-4f || std::fabs(tR - qR) > 4e-4f || std::fabs(tF - qF) > 4e-4f || amp != 0 || fadeStart != 0;
}

void FluidState::step(const FluidIn& in) {
    // Quelle und Rohziel
    int src = FLUID_NONE; float rR = 0, rF = 0;
    bool fresh = in.sensor.valid && in.now - in.sensor.recvMs <= HOLD_MS && in.now >= in.sensor.recvMs - 1000;
    if (fresh) { src = in.sensor.src; rR = target(in.sensor.r, in.sensor.u); rF = target(in.sensor.f, in.sensor.u); }
    else if (in.longOk || in.latOk) {
        src = FLUID_MODEL;
        rR = in.latOk && std::isfinite(in.aLat) ? target(in.aLat, TiltInput::G) : 0.f;
        rF = in.longOk && std::isfinite(in.aLong) ? target(in.aLong, TiltInput::G) : 0.f;
    }
    float nR = dead(rR, actR), nF = dead(rF, actF);
    int64_t dtMs = last == 0 ? -1 : in.now - last;
    last = in.now;
    bool reinit = dtMs < 0 || dtMs > GAP_MS || !in.animate;
    if (lastSrc != -1 && src != lastSrc && !reinit) {
        // Quellenwechsel (auch Sensorausfall > 200 ms): Lage in 400 ms per smoothstep ueberfuehren, Ableitungen und Welle neu
        fadeStart = in.now; fadeR = qR; fadeF = qF; vR = vF = 0; amp = 0; waveOn = false;
    }
    lastSrc = src; source = src;
    tR = nR; tF = nF;
    if (reinit) {
        qR = tR; qF = tF; vR = vF = 0; amp = 0; ph = 0; waveOn = false; prevTF = tF; fadeStart = 0;
        return;
    }
    float dt = dtMs / 1000.f;
    if (fadeStart != 0) {
        float u = (in.now - fadeStart) / (float)FADE_MS;
        if (u >= 1.f) { fadeStart = 0; qR = tR; qF = tF; prevTF = tF; }
        else { float e = smooth01(u); qR = fadeR + (tR - fadeR) * e; qF = fadeF + (tF - fadeF) * e; prevTF = tF; return; }
    }
    if (in.level <= 0) {                              // Flow Aus: statische Ebene mit Tiefpass, ohne Nachschwingen
        float a = 1.f - std::exp(-dt / 0.20f);
        qR += (tR - qR) * a; qF += (tF - qF) * a; vR = vF = 0; amp = 0; waveOn = false; prevTF = tF;
        if (std::fabs(tR - qR) < 2e-4f) qR = tR;
        if (std::fabs(tF - qF) < 2e-4f) qF = tF;
        return;
    }
    const float wR = (float)(2 * M_PI * 1.05), zR = 0.52f, wF = (float)(2 * M_PI * 1.35), zF = 0.46f;
    float rest = dt;
    float dTF = tF - prevTF; prevTF = tF;
    int steps = std::max(1, (int)std::ceil(rest / 0.010f));
    float h = rest / steps;
    for (int i = 0; i < steps; i++) {
        vR += (wR * wR * (tR - qR) - 2 * zR * wR * vR) * h; qR += vR * h;
        vF += (wF * wF * (tF - qF) - 2 * zF * wF * vF) * h; qF += vF * h;
        float imp = i == 0 ? 0.12f * dTF : 0.f;      // Impuls einmal je Zielaenderung
        if (imp != 0 && !waveOn && std::fabs(dTF) > 1e-4f) { waveOn = true; ph = 0; }
        amp = std::max(-0.045f, std::min(0.045f, amp * std::exp(-h / 0.46f) + imp));
        if (waveOn) ph += (float)(2 * M_PI * 1.8) * h;
    }
    if (ph > 1000.f) ph = std::fmod(ph, (float)(2 * M_PI));
    if (std::fabs(amp) < 0.0012f) { amp = 0; waveOn = false; }
    if (std::fabs(vR) < 1e-4f && std::fabs(tR - qR) < 2e-4f) { vR = 0; qR = tR; }
    if (std::fabs(vF) < 1e-4f && std::fabs(tF - qF) < 2e-4f) { vF = 0; qF = tF; }
}

// ------------------------------------------------------------------ Masken
void FluidMask::build(int family) {
    fam = famSanitize(family);
    clip.reset();
    if (fam == FAM_APEX) { ox = 1025; oy = 217; W = 158; H = 158; clip.addCircle(79, 79, 79); }
    else if (fam == FAM_MAXIM) { ox = 828; oy = 594; W = 246; H = 94; parseSvg("M27 0H246L219 94H0Z", clip); }
    else { ox = 989; oy = 376; W = 216; H = 68; parseSvg("M19 0H216V51L189 68H0V12Z", clip); }   // 2.20: Nitro-Tank ueber der Bremslasche
    D = 0.42f * W;
    full = 0;
    for (int i = 0; i < COLS; i++) {
        float z = W * (i + 0.5f) / COLS, u = z / W;
        if (fam == FAM_APEX) { float dh = H / 2 * std::sqrt(std::max(0.f, 1 - (2 * u - 1) * (2 * u - 1))); top[i] = H / 2 - dh; bot[i] = H / 2 + dh; }
        else if (fam == FAM_MAXIM) { top[i] = std::max(0.f, H * (1 - z / 27.f)); bot[i] = std::min(H, (W - z) / 27.f * H); }
        else { top[i] = std::max(0.f, 12 - z * 12 / 19.f); bot[i] = std::min(H, H - 17 + (W - z) * 17 / 27.f); }
        full += (bot[i] - top[i]) * DEPTH;
    }
}

float FluidMask::surfaceY(float x, float d, float c, float qR, float qF, float ampPx, float ph) const {
    float xc = x - W / 2;
    float y = c + qR * xc + qF * d;
    if (ampPx != 0) y += ampPx * std::cos((float)(2 * M_PI) * xc / W) * std::sin(ph - (float)M_PI * d / D);
    return y;
}

float FluidMask::volume(float c, float qR, float qF, float ampPx, float ph) const {
    if (full <= 0) return 0;
    double v = 0;
    for (int i = 0; i < COLS; i++) {
        float x = W * (i + 0.5f) / COLS, hgt = bot[i] - top[i];
        for (int j = 0; j < DEPTH; j++) {
            float d = D * ((j + 0.5f) / DEPTH - 0.5f);
            v += std::max(0.f, std::min(hgt, bot[i] - surfaceY(x, d, c, qR, qF, ampPx, ph)));
        }
    }
    return (float)(v / full);
}

float FluidMask::solve(float k, float qR, float qF, float ampPx, float ph) const {
    if (k <= 0) return H + W;
    if (k >= 1) return -W;
    float lo = -W, hi = H + W;
    for (int i = 0; i < 16; i++) {
        float mid = (lo + hi) / 2;
        if (volume(mid, qR, qF, ampPx, ph) > k) lo = mid;   // zu viel Fluessigkeit -> c erhoehen
        else hi = mid;
    }
    return (lo + hi) / 2;
}

// ------------------------------------------------------------------ Zeichnen
static float levelAmp(int level) { return level >= 2 ? 1.f : level == 1 ? 0.5f : 0.f; }

float FluidView::changePx(const FluidMask& m, const FluidState& s, float frac) const {
    if (lastK < 0 || frac < 0) return 99;
    float ampPx = s.amp * m.H;
    float c = lastC;
    float d = 0;
    for (int j = 0; j < FluidMask::PTS; j += 8) {
        float x = m.W * j / 48.f;
        d = std::max(d, std::fabs(m.surfaceY(x, -m.D / 2, c, s.qR, s.qF, ampPx, s.ph) - edgeNear[j]));
        d = std::max(d, std::fabs(m.surfaceY(x, m.D / 2, c, s.qR, s.qF, ampPx, s.ph) - edgeFar[j]));
    }
    return d + std::fabs(frac - lastK) * m.H;
}

void FluidView::draw(Canvas& c, const FluidMask& m, const FluidState& s, float frac, bool capOk, int fam, bool night, const FamPal& p, int level) {
    static const uint32_t LIQ[3][4] = {{0xFFD3FF77, 0xFF7BEC23, 0xFF029661, 0xFF004E41},
                                       {0xFFFFDCC8, 0xFFFF6470, 0xFFE31044, 0xFF740530},
                                       {0xFFC1FFFF, 0xFF00F4FF, 0xFF1293FF, 0xFF3531DD}};
    static const uint32_t TINT[3] = {0xFFAAFF4E, 0xFFFF7F72, 0xFF32EDFF};
    uint32_t line = fam == FAM_APEX ? (night ? 0xFFDBFFB6 : 0xFF03442E) : fam == FAM_MAXIM ? 0xFFFFE8C5 : 0xFFF3FFFF;
    uint32_t glass = fam == FAM_APEX ? (night ? 0xFF0A191A : 0xFFB6C5BF) : fam == FAM_MAXIM ? 0xFF340B2A : 0xFF101346;
    c.save();
    c.translate(m.ox, m.oy);
    c.drawPath(m.clip, Paint(glass));
    c.save();
    c.clipPath(m.clip);
    if (frac >= 0 && !capOk) {
        // Kapazitaet fehlt: nur gueltiger Literwert (vom Aufrufer) und unbefuellte Schraffur
        Paint hp = Paint::strokeP((p.sub & 0x00FFFFFF) | 0x55000000, 1.5f);
        for (float x = -m.H; x < m.W; x += 12) c.drawLine(x, m.H, x + m.H, 0, hp);
    } else if (frac >= 0) {
        float k = std::max(0.f, std::min(1.f, frac));
        float ampPx = s.amp * m.H * levelAmp(level);
        if (std::fabs(ampPx) < 0.2f) ampPx = 0;
        float cc;
        if (k == cK && s.qR == cR && s.qF == cF && ampPx == cA && s.ph == cP) cc = cC;
        else { cc = m.solve(k, s.qR, s.qF, ampPx, s.ph); cK = k; cR = s.qR; cF = s.qF; cA = ampPx; cP = s.ph; cC = cc; }
        lastC = cc; lastK = k;
        const uint32_t* lq = LIQ[famSanitize(fam)];
        Shader liq = Shader::linear(0, 0, 0, m.H, {lq[0], lq[1], lq[2], lq[3]});
        if (k >= 1.f) {
            dK = -1;
            Paint fp(0xFF000000); fp.shader = &liq;
            c.drawRect(-1, -1, m.W + 1, m.H + 1, fp);
            for (int j = 0; j < FluidMask::PTS; j++) edgeNear[j] = edgeFar[j] = -m.W;
        } else if (k > 0.f) {
            // v2.15 (Strom, Abschnitt 4b): Bereitschaftsgrenze 0,25 px – aendern sich beide Kanten gegenueber dem zuletzt
            // gezeichneten Zustand um weniger, bleibt die Geometrie bitgleich (das Fensterbild kann dann ganz entfallen)
            float qR = s.qR, qF = s.qF, ph = s.ph;
            if (dK == k && dW == m.W) {
                float dmax = 0;
                for (int j = 0; j < FluidMask::PTS && dmax < 0.25f; j++) {
                    float x = m.W * j / 48.f;
                    dmax = std::max(dmax, std::fabs(m.surfaceY(x, -m.D / 2, cc, qR, qF, ampPx, ph) - edgeNear[j]));
                    dmax = std::max(dmax, std::fabs(m.surfaceY(x, m.D / 2, cc, qR, qF, ampPx, ph) - edgeFar[j]));
                }
                if (dmax < 0.25f) { qR = dR; qF = dF; ampPx = dA; ph = dP; cc = dC; }
            }
            dK = k; dW = m.W; dR = qR; dF = qF; dA = ampPx; dP = ph; dC = cc;
            lastC = cc;
            nearP.reset(); farP.reset(); nearL.reset(); farL.reset();
            float maxGap = 0;
            for (int j = 0; j < FluidMask::PTS; j++) {
                float x = m.W * j / 48.f;
                float yn = m.surfaceY(x, -m.D / 2, cc, qR, qF, ampPx, ph), yf = m.surfaceY(x, m.D / 2, cc, qR, qF, ampPx, ph);
                edgeNear[j] = yn; edgeFar[j] = yf;
                maxGap = std::max(maxGap, std::fabs(yn - yf));
                if (j == 0) { nearP.moveTo(x, yn); farP.moveTo(x, yf); nearL.moveTo(x, yn); farL.moveTo(x, yf); }
                else { nearP.lineTo(x, yn); farP.lineTo(x, yf); nearL.lineTo(x, yn); farL.lineTo(x, yf); }
            }
            nearP.lineTo(m.W + 2, m.H + 2); nearP.lineTo(-2, m.H + 2); nearP.close();
            farP.lineTo(m.W + 2, m.H + 2); farP.lineTo(-2, m.H + 2); farP.close();
            Paint fp(0xFF000000); fp.shader = &liq;
            c.drawPath(nearP, fp);                                                       // nahe Flaeche (Heck), opak
            c.drawPath(farP, Paint((TINT[famSanitize(fam)] & 0x00FFFFFF) | 0x45000000));  // ferne Flaeche (Front), 27 %
            if (fam == FAM_NITRO) {
                for (int i = 0; i < 7; i++) {                                             // Glanzpunkte unter der Oberflaeche
                    float bx = 22 + 29.f * i, by = m.H - 12 - (float)((i * 13) % 31), r = 2.6f + (i % 3);
                    int col = std::min(48, std::max(0, (int)(bx / m.W * 48)));
                    if (by - r > edgeNear[col] + 2) c.drawCircle(bx, by, r, Paint(0x8CFFFFFF));
                }
            }
            if (maxGap >= 1.f) c.drawPath(farL, Paint::strokeP((line & 0x00FFFFFF) | 0xB8000000, 1.8f, CAP_ROUND, JOIN_ROUND));
            c.drawPath(nearL, Paint::strokeP(line, fam == FAM_NITRO ? 4.f : 2.5f, CAP_ROUND, JOIN_ROUND));
        } else {
            dK = -1;
            for (int j = 0; j < FluidMask::PTS; j++) edgeNear[j] = edgeFar[j] = m.H + m.W;
        }
    }
    // Glanzkante
    Path gl; gl.moveTo(0, 0); gl.lineTo(m.W * 0.29f, 0); gl.lineTo(m.W * 0.08f, m.H); gl.lineTo(0, m.H); gl.close();
    c.drawPath(gl, Paint(0x1FFFFFFF));
    c.restore();
    if (fam == FAM_NITRO) c.drawPath(m.clip, Paint::strokeP(p.key, 5, CAP_ROUND, JOIN_ROUND));
    else if (fam == FAM_MAXIM) c.drawPath(m.clip, Paint::strokeP(0xFFFFA2A1, 2, CAP_ROUND, JOIN_ROUND));
    else {
        Shader metal = Shader::linear(0, 0, 0, m.H, night ? std::initializer_list<uint32_t>{0xFF899BA6, 0xFF222E38, 0xFF566471, 0xFF151C24, 0xFF3D4853}
                                                          : std::initializer_list<uint32_t>{0xFFFBFDFE, 0xFF7B898D, 0xFFE5EBEC, 0xFF909B9F, 0xFFEFF3F5});
        Paint sp = Paint::strokeP(0xFF000000, 2, CAP_ROUND, JOIN_ROUND); sp.shader = &metal;
        c.drawPath(m.clip, sp);
    }
    c.restore();
}

}  // namespace k706
