// Berechnetes Motordrehmoment (Port von Torque.java, v2.5): Leistungsbilanz am Rad aus gelesenen Werten.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>

namespace k706 {

struct TorqueParams {
    float mass = 1310, load = 80, cw = 0.32f, area = 2.22f, crr = 0.011f, rdyn = 0.308f, eta = 0.90f,
          jEng = 0.16f, jWheels = 3.6f, dragBase = 12.f, dragPerRpm = 0.008f;
};

struct TorqueOut {
    float nm = NAN_INIT(), kw = NAN_INIT(), sigmaNm = NAN_INIT(), accel = NAN_INIT(), grade = 0, rho = 1.2f,
          ratio = NAN_INIT(), massNow = NAN_INIT();
    bool braking = false, gradeFromGps = false;
    int64_t at = 0;
    std::string why = "noch keine Probe";
    static constexpr float NAN_INIT() { return __builtin_nanf(""); }
};

class TorqueC {
  public:
    void setParams(const TorqueParams& p) { std::lock_guard<std::mutex> g(mu); par = p; }
    void onGps(int64_t t, double alt, float vAcc);
    void onCan(int64_t t, float rpm, float vKmh, float outC, float fuelL, int64_t now);
    TorqueOut out() { std::lock_guard<std::mutex> g(mu); return o; }
    bool valid(int64_t now) { std::lock_guard<std::mutex> g(mu); return validL(now); }
  private:
    bool validL(int64_t now) const { return !__builtin_isnan(o.nm) && o.at != 0 && now - o.at < 3000; }
    void invalid(const char* r) { o.why = r; lastN = 0; }
    float median() const;
    std::mutex mu;
    TorqueParams par;
    TorqueOut o;
    int64_t pT = 0; float pRpm = -1, pV = -1;
    float last3[3] = {0, 0, 0}; int lastN = 0;
    double dist = 0, altEma = __builtin_nan(""), refAlt = __builtin_nan(""), refDist = 0;
    int64_t gradeAt = 0;
    int64_t wt[64] = {}; float wv[64] = {}, wr[64] = {}; int wn = 0;
};
TorqueC& torque();

}  // namespace k706
