#include "limit.h"
#include <cmath>
#include <algorithm>

namespace k706 {

LimitFrame LimitGateC::eval(int64_t now, int src, float kmh, int64_t sampleAt, int64_t ttl, int L, bool usable, int64_t gen) {
    bool valid = (src == SRC_CAN || src == SRC_GPS) && !std::isnan(kmh) && !std::isinf(kmh)
            && kmh >= 0 && kmh <= 300 && sampleAt > 0 && sampleAt <= now && ttl > 0 && now - sampleAt < ttl;
    int v = valid ? jround(kmh) : MISSING;
    if (src != source || L != limit || generation != gen || now >= expires_ || sampleAt < last) reset();
    source = src; limit = L; generation = gen;
    if (!valid || !usable || L < 1 || L > 250 || v <= L) { reset(); return LimitFrame(v, L, false); }
    if (sampleAt > last) {
        if (first < 0) first = now;
        if (v >= L + 2 || sampleAt - first >= 300) active = true;
        last = sampleAt;
        expires_ = sampleAt + ttl;
    }
    return LimitFrame(v, L, active);
}

bool limitUsable(int64_t now, int64_t trustedAt, double meters, bool indexOk, bool continuous, bool conflict) {
    return indexOk && continuous && !conflict && trustedAt > 0 && now >= trustedAt
            && now - trustedAt < TRUST_MS && meters >= 0 && meters < TRUST_M;
}

int64_t canTtl(float periodMs) {
    if (!(periodMs > 0)) return 1500;
    return std::max<int64_t>(500, std::min<int64_t>(1500, jround(2.5f * periodMs)));
}

LimitWarnC& limitWarn() { static LimitWarnC w; return w; }

void LimitWarnC::onCan(int64_t t, float kmh) {
    std::lock_guard<std::mutex> g(mu);
    if (canT > 0 && t > canT && t - canT <= 2000) canPeriod = canPeriod * 0.8f + 0.2f * (float)(t - canT);
    canT = t; canV = kmh;
}

void LimitWarnC::onGps(int64_t fixT, float kmh, float acc, float speedAcc) {
    std::lock_guard<std::mutex> g(mu);
    if (fixT > gpsT) {
        gpsT = fixT; gpsV = kmh;
        gpsOk = kmh >= 0 && acc >= 0 && acc <= 25 && (speedAcc < 0 || speedAcc <= 2.f);
    }
}

LimitWarnC::Sel LimitWarnC::select(int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    Sel s{};
    int64_t ttlC = canTtl(canPeriod);
    if (canT > 0 && canV >= 0 && now - canT < ttlC) { s.src = SRC_CAN; s.v = canV; s.at = canT; s.ttl = ttlC; }
    else if (gpsOk && gpsT > 0 && now - gpsT < GPS_TTL) { s.src = SRC_GPS; s.v = gpsV; s.at = gpsT; s.ttl = GPS_TTL; }
    else { s.src = SRC_NONE; s.v = NAN; s.at = 0; s.ttl = 0; }
    // Strecke seit der letzten Stuetze (SpeedLimit.onSpeed in Java mit diesen Werten aufrufen)
    s.distValid = false;
    if (s.src != SRC_NONE && s.at > lastDistT) {
        s.distT0 = lastDistT; s.distV0 = lastDistV; s.distValid = true;
        lastDistT = s.at; lastDistV = s.v;
    } else if (s.src == SRC_NONE) { lastDistT = 0; lastDistV = -1; }
    return s;
}

void LimitWarnC::evaluate(int64_t now, const Sel& s, const LimitSnap& snap, int session) {
    std::lock_guard<std::mutex> g(mu);
    int64_t gen = ((int64_t)session << 32) ^ snap.generation;
    LimitFrame f = gate.eval(now, s.src, s.v, s.at, s.ttl, snap.limit, snap.usable, gen);
    int64_t until = f.warning ? std::min(gate.expires(), snap.usableUntil) : -1;
    LimitState st;
    st.frame = f; st.sign = snap.sign; st.signHeld = snap.held; st.zone = snap.zone; st.until = until; st.source = s.src; st.why = snap.why;
    state = st;
}

LimitState LimitWarnC::current(int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    LimitState s = state;
    if (s.frame.warning && now >= s.until) {
        LimitState e = s;
        e.frame = s.frame.withoutWarning(); e.signHeld = true; e.until = -1; e.why = "Frist abgelaufen";
        return e;
    }
    return s;
}

std::string LimitWarnC::describe(int64_t now) {
    LimitState s = current(now);
    float per;
    { std::lock_guard<std::mutex> g(mu); per = canPeriod; }
    const char* src = s.source == SRC_CAN ? "CAN" : s.source == SRC_GPS ? "GPS" : "keine";
    const LimitFrame& f = s.frame;
    std::string r = "Warnung ";
    r += f.warning ? "an +" + std::to_string(f.excess) : std::string("aus");
    r += " · Quelle "; r += src;
    if (f.speed != MISSING) r += " " + std::to_string(f.speed) + " km/h";
    r += " · Limit "; r += f.limit > 0 ? std::to_string(f.limit) : std::string("–");
    r += " · Freigabe " + s.why + " · CAN-Frist " + std::to_string(canTtl(per)) + " ms (nativ)";
    return r;
}

}  // namespace k706
