// Tempolimit-Warnfilter (Port von LimitGate.java + Kern von LimitWarn.java, v2.5.12, Astras Referenzlogik).
// Nur Anzeige: kein Ton, keine Sperre, keine Regelung. Zeiten in ms derselben monotonen Uhr.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include "k706.h"

namespace k706 {

enum { SRC_NONE = 0, SRC_CAN = 1, SRC_GPS = 2 };

struct LimitFrame {
    int speed = MISSING, limit = -1, excess = 0;
    bool warning = false;
    LimitFrame() {}
    LimitFrame(int speed, int limit, bool active) : speed(speed), limit(limit) {
        warning = active && speed != MISSING && limit > 0 && speed > limit;
        excess = warning ? speed - limit : 0;
    }
    LimitFrame withoutWarning() const { return warning ? LimitFrame(speed, limit, false) : *this; }
    /** v2.6.4: Limit eingehalten (gruener Ring) – frischer Messwert, freigegebenes Limit = Schild, Tempo <= Limit. */
    bool kept(int signLimit) const { return !warning && speed != MISSING && limit > 0 && limit == signLimit && speed <= limit; }
};

class LimitGateC {
  public:
    int64_t expires() const { return expires_; }
    LimitFrame eval(int64_t now, int src, float kmh, int64_t sampleAt, int64_t ttl, int L, bool usable, int64_t generation);
  private:
    void reset() { first = last = expires_ = -1; active = false; }
    int source = SRC_NONE, limit = -1;
    int64_t generation = -1, first = -1, last = -1, expires_ = -1;
    bool active = false;
};

static const int64_t TRUST_MS = 3000;
static const double TRUST_M = 75;
static const int64_t GPS_TTL = 1500;
bool limitUsable(int64_t now, int64_t trustedAt, double meters, bool indexOk, bool continuous, bool conflict);
int64_t canTtl(float periodMs);

/** Ein Bildzustand: Warnung + neutrales Schild aus demselben Durchlauf (LimitWarn.State). */
struct LimitState {
    LimitFrame frame;
    int sign = -1;
    bool signHeld = false, zone = false;
    int64_t until = -1;
    int source = SRC_NONE;
    std::string why = "–";
};

/** Auszug aus SpeedLimit.snap (Kartenzuordnung bleibt in Java). */
struct LimitSnap { int limit = -1, sign = -1; bool usable = false, held = false, zone = false; int64_t generation = 0, usableUntil = -1; std::string why; };

/**
 * LimitWarn-Kern: Quellenwahl CAN/GPS und Bewertung. Ablauf je Messung (Car-/GPS-Thread):
 *   select(now) -> {src, v, at}; Java fuehrt damit SpeedLimit.onSpeed/snap aus; evaluate(now, snap, session).
 */
class LimitWarnC {
  public:
    void onCan(int64_t t, float kmh);
    void onGps(int64_t fixT, float kmh, float acc, float speedAcc);
    struct Sel { int src; float v; int64_t at, ttl; int64_t distT0; float distV0; bool distValid; };
    Sel select(int64_t now);
    void evaluate(int64_t now, const Sel& s, const LimitSnap& snap, int session);
    LimitState current(int64_t now);
    std::string describe(int64_t now);
  private:
    std::mutex mu;
    LimitGateC gate;
    LimitState state;
    int64_t canT = 0, gpsT = 0; float canV = -1, gpsV = -1, canPeriod = 1000; bool gpsOk = false;
    int64_t lastDistT = 0; float lastDistV = -1;
};
LimitWarnC& limitWarn();

}  // namespace k706
