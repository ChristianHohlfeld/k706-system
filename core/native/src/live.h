// Echtzeit-Interpolation (Port von Live.java, v2.5.1): Extrapolation entlang der geschaetzten Steigung,
// exponentiell abklingender Versatz bei neuer Messung, kein Ueberschwingen. Thread-sicher (Mutex).
#pragma once
#include <cstdint>
#include <mutex>

namespace k706 {

struct Track {
    Track(float lo, float hi, float maxSlopePerMs, float damp) : lo(lo), hi(hi), maxSlope(maxSlopePerMs), damp(damp) {}
    void sample(int64_t t, float v, int64_t now);
    float at(int64_t now);            // NaN = ungueltig
    bool moving(int64_t now);
    float rate(int64_t now);
    float slopePerS();
    float periodMs();
    void reset();

  private:
    float estimateSlope() const;
    float horizon() const { return period < 500.f ? period : 500.f; }
    float model(int64_t now) const;
    float decayed(int64_t now) const;
    const float lo, hi, maxSlope, damp;
    int64_t ts[6] = {};
    float vs[6] = {};
    int n = 0;
    int64_t lastT = 0, offT = 0;
    float lastV = 0, slope = 0, offset = 0, period = 1000.f, tau = 70.f;
    float rangeLo = 0, rangeHi = 0;
    std::mutex mu;
};

/** Anzeigevertrag: 1-Hz-Fahrdaten ab 3.000 ms ohne gueltige Messung -> "—" (Car.SHOW_1HZ). */
static const int64_t SHOW_1HZ = 3000;

struct LiveSet {
    Track rpm{0, 9000, 6000.f / 1000.f, 0.85f};
    Track speed{0, 300, 40.f / 1000.f, 0.85f};
};
LiveSet& live();

}  // namespace k706
