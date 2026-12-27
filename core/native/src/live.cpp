#include "live.h"
#include <algorithm>
#include <cmath>

namespace k706 {

LiveSet& live() { static LiveSet s; return s; }

void Track::reset() { std::lock_guard<std::mutex> g(mu); n = 0; lastT = 0; offT = 0; lastV = slope = offset = 0; period = 1000.f; tau = 70.f; }

void Track::sample(int64_t t, float v, int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    bool restart = lastT == 0 || t - lastT > 3000 || t <= lastT;
    float vis = restart ? v : model(now) + decayed(now);
    if (restart) n = 0;
    else period = period * 0.8f + 0.2f * (float)std::min<int64_t>(2000, t - lastT);
    if (n == 6) { for (int i = 0; i < 5; i++) { ts[i] = ts[i + 1]; vs[i] = vs[i + 1]; } n--; }
    ts[n] = t; vs[n] = v; n++;
    lastT = t; lastV = v;
    slope = restart ? 0 : estimateSlope();
    rangeLo = v; rangeHi = v;
    for (int i = 0; i < n; i++) { rangeLo = std::min(rangeLo, vs[i]); rangeHi = std::max(rangeHi, vs[i]); }
    float reach = std::fabs(slope) * horizon();
    rangeLo -= reach; rangeHi += reach;
    tau = std::max(25.f, std::min(70.f, 0.35f * period));
    offset = restart ? 0 : vis - model(now);
    offT = now;
}

float Track::estimateSlope() const {
    int64_t win = (int64_t)std::max(400.f, std::min(1500.f, 3 * period));
    double sw = 0, st = 0, sv = 0, stt = 0, stv = 0;
    int64_t t0 = ts[n - 1];
    int used = 0;
    for (int i = 0; i < n; i++) {
        int64_t age = t0 - ts[i];
        if (age > win) continue;
        double w = 1.0 / (1.0 + age / (double)period);
        double x = (double)-age;
        sw += w; st += w * x; sv += w * vs[i]; stt += w * x * x; stv += w * x * vs[i];
        used++;
    }
    if (used < 2) return 0;
    double den = sw * stt - st * st;
    if (std::fabs(den) < 1e-9) return 0;
    float s = (float)((sw * stv - st * sv) / den) * damp;
    return std::max(-maxSlope, std::min(maxSlope, s));
}

float Track::model(int64_t now) const {
    float dt = std::min((float)std::max<int64_t>(0, now - lastT), horizon());
    return lastV + slope * dt;
}

float Track::decayed(int64_t now) const {
    if (offset == 0) return 0;
    return offset * (float)std::exp((double)((float)(-(now - offT)) / tau));
}

float Track::at(int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    if (lastT == 0 || now - lastT > SHOW_1HZ) return NAN;
    float m = model(now);
    m = std::max(rangeLo, std::min(rangeHi, m));
    float v = m + decayed(now);
    return std::max(lo, std::min(hi, v));
}

bool Track::moving(int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    if (lastT == 0 || now - lastT > SHOW_1HZ) return false;
    bool extrap = slope != 0 && now - lastT < horizon();
    bool corr = std::fabs(decayed(now)) > 0.05f;
    return extrap || corr;
}

float Track::rate(int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    if (lastT == 0 || now - lastT > SHOW_1HZ) return 0;
    float r = now - lastT < horizon() ? std::fabs(slope) : 0;
    if (offset != 0) r += std::fabs(decayed(now)) / tau;
    return r;
}

float Track::slopePerS() { std::lock_guard<std::mutex> g(mu); return slope * 1000.f; }
float Track::periodMs() { std::lock_guard<std::mutex> g(mu); return period; }

}  // namespace k706
