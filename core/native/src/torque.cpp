#include "torque.h"
#include <cmath>
#include <algorithm>

namespace k706 {

static const float G = 9.80665f;
static inline float sq(float x) { return x * x; }
TorqueC& torque() { static TorqueC t; return t; }

void TorqueC::onGps(int64_t t, double alt, float vAcc) {
    std::lock_guard<std::mutex> g(mu);
    if (std::isnan(alt) || (vAcc >= 0 && vAcc > 6)) return;
    altEma = std::isnan(altEma) ? alt : altEma + 0.25 * (alt - altEma);
    if (std::isnan(refAlt)) { refAlt = altEma; refDist = dist; return; }
    double ds = dist - refDist;
    if (ds >= 40) {
        float gr = (float)std::max(-0.15, std::min(0.15, (altEma - refAlt) / ds));
        o.grade = o.grade + 0.5f * (gr - o.grade);
        o.gradeFromGps = true; gradeAt = t;
        refAlt = altEma; refDist = dist;
    }
}

float TorqueC::median() const {
    if (lastN < 3) return last3[2];
    float a = last3[0], b = last3[1], c = last3[2];
    return std::max(std::min(a, b), std::min(std::max(a, b), c));
}

void TorqueC::onCan(int64_t t, float rpm, float vKmh, float outC, float fuelL, int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    const TorqueParams& P = par;
    if (pT != 0 && t > pT) dist += (t - pT) / 1000.0 * (vKmh + std::max(0.f, pV)) / 2 / 3.6;
    if (o.gradeFromGps && t - gradeAt > 60000) { o.grade = 0; o.gradeFromGps = false; }
    if (pT != 0 && t - pT > 2500) wn = 0;
    pT = t; pRpm = rpm; pV = vKmh;
    if (wn == 64) {
        std::copy(wt + 1, wt + wn, wt); std::copy(wv + 1, wv + wn, wv); std::copy(wr + 1, wr + wn, wr); wn--;
    }
    wt[wn] = t; wv[wn] = vKmh; wr[wn] = rpm; wn++;
    int i0 = 0;
    while (i0 < wn - 1 && t - wt[i0] > 1000) i0++;
    int m0 = wn - i0;
    int64_t span = t - wt[i0];
    if (m0 < 2 || span < 400) { invalid("sammelt Proben"); return; }
    float vMin = 1e9f, rMin = 1e9f;
    double st = 0, sv = 0, stt = 0, stv = 0, sr = 0;
    for (int i = i0; i < wn; i++) {
        double x = (wt[i] - t) / 1000.0;
        st += x; sv += wv[i]; stt += x * x; stv += x * wv[i]; sr += wr[i];
        vMin = std::min(vMin, wv[i]); rMin = std::min(rMin, wr[i]);
    }
    if (vMin < 10) { invalid("unter 10 km/h"); return; }
    if (rMin < 900) { invalid("Leerlauf/unter 900 U/min"); return; }
    float q0 = wr[i0] / wv[i0], q1 = rpm / vKmh;
    if (std::fabs(q1 - q0) / q0 > 0.04f) { invalid("Schalten/Kupplung"); return; }
    double den = m0 * stt - st * st;
    if (std::fabs(den) < 1e-9) { invalid("Fenster"); return; }
    float a = (float)((m0 * stv - st * sv) / den) / 3.6f;
    float v = (float)(sv / m0) / 3.6f;
    float w = (float)(sr / m0) * (float)(2 * M_PI / 60);
    float dt = span / 1000.f;
    float i = w * P.rdyn / v;
    float m = P.mass + P.load + (fuelL >= 0 && fuelL < 90 ? fuelL * 0.745f : 30);
    float delta = 1 + (P.jWheels + P.jEng * i * i) / (m * P.rdyn * P.rdyn);
    double h = std::isnan(altEma) ? 250 : altEma;
    double p = 101325 * std::pow(1 - 2.25577e-5 * h, 5.25588);
    float tk = (std::isnan(outC) ? 15 : outC) + 273.15f;
    float rh = (float)(p / (287.05 * tk));
    float th = (float)std::atan(o.grade);
    float f = m * delta * a + m * G * (P.crr * (float)std::cos(th) + (float)std::sin(th)) + 0.5f * rh * P.cw * P.area * v * v;
    float pw = f * v;
    float tq = pw >= 0 ? pw / (w * P.eta) : pw * P.eta / w;
    float rpmAvg = w / (float)(2 * M_PI / 60);
    float drag = -(P.dragBase + P.dragPerRpm * rpmAvg);
    o.braking = tq < drag;
    if (o.braking) tq = drag;
    float sa = (0.14f / 3.6f) / dt / (float)std::sqrt(std::max(1.f, m0 / 2.f));
    float sT = (float)std::sqrt(sq(m * delta * sa * P.rdyn / i / P.eta) + sq(m * G * 0.01f * P.rdyn / i / P.eta) + sq(0.05f * tq));
    lastN = std::min(3, lastN + 1);
    last3[0] = last3[1]; last3[1] = last3[2]; last3[2] = tq;
    o.nm = median(); o.kw = o.nm * w / 1000.f; o.sigmaNm = sT; o.accel = a; o.rho = rh; o.ratio = i; o.massNow = m;
    o.at = now;
    o.why = o.braking ? "Schub + Bremse" : "gueltig";
}

}  // namespace k706
