#pragma once
#include <cmath>
#include <cstdint>

namespace k706 {

// Passive observation only. No pedal state, UI callback, logging, bus access or I/O.
// Serialize with the existing DriveState lock. All times use the same monotonic clock.
struct MotionCounts {
    uint64_t stopped, slow, strong, mild, steady, gaining;
    uint64_t total() const { return stopped + slow + strong + mild + steady + gaining; }
};

struct ProbeEdges {
    uint64_t seen, withBit1, withOtherBits;
    uint64_t interrupted, overlap;
    MotionCounts after;
};

struct BrakeProbeStats {
    uint64_t frames24, samples, invalid, gaps, duplicateG2, backwards;
    uint64_t handChanges, handNearBit0, reverseChanges, reverseNearBit0;
    ProbeEdges rising, falling;
    MotionCounts background; // All complete, non-overlapping G2 windows, including edges.
    MotionCounts noEdge;     // Subset without an observed bit 0 transition in this window.
};

class BrakeProbe {
    struct Window {
        int64_t start = -1;
        float first = 0, lo = 0, hi = 0;
        // First real sample to first sample >=600 ms later. No interpolation.
        bool add(int64_t ms, float v, MotionCounts& out) {
            if (start < 0) { start = ms; first = lo = hi = v; return false; }
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            const int64_t dt = ms - start;
            if (dt < 600) return false;
            const float a = (v - first) * 1000.f / (3.6f * static_cast<float>(dt));
            if (hi < 1.f) ++out.stopped;
            else if (lo < 10.f) ++out.slow;
            else if (a <= -1.5f) ++out.strong;
            else if (a <= -0.3f) ++out.mild;
            else if (a < 0.3f) ++out.steady;
            else ++out.gaining;
            return true;
        }
    };
    struct Control {
        int last = -1;
        int64_t waiting = -1;
    };
    struct Data {
        int64_t now = -1, prevG2 = -1, edge = -1;
        int raw = -1;
        bool pending = false;
        Control hand, reverse;
        Window after, background;
    } d;
    BrakeProbeStats s{};
    ProbeEdges& side() { return (d.raw & 1) ? s.rising : s.falling; }
    void stopAfter() {
        if (d.pending) ++side().interrupted;
        d.pending = false;
        d.after = Window{};
    }
    void clearMotion() {
        stopAfter();
        d.prevG2 = -1;
        d.background = Window{};
    }
    bool advance(int64_t ms) {
        if (ms < 0) { ++s.invalid; discontinuity(); return false; }
        if (ms < d.now) { ++s.backwards; discontinuity(); }
        d.now = ms;
        if (d.prevG2 >= 0 && ms - d.prevG2 > 250) {
            ++s.gaps;
            // Do not discard an edge that arrived *after* the beginning of a gap.
            if (d.after.start >= 0) stopAfter();
            d.prevG2 = -1;
            d.background = Window{};
        }
        if (d.pending && d.after.start < 0 && ms - d.edge > 150) stopAfter();
        return true;
    }
    // Count at most one match per control change. Multiple control changes may
    // share one bit edge. Windows are diagnostic, not transport latency claims.
    void control(Control& c, int v, int64_t span, uint64_t& changes, uint64_t& near) {
        if (c.last >= 0 && c.last != v) {
            ++changes;
            c.waiting = d.now;
            if (d.edge >= 0 && d.now - d.edge <= span) { ++near; c.waiting = -1; }
        }
        c.last = v;
    }
    void match(Control& c, int64_t span, uint64_t& near) {
        if (c.waiting >= 0 && d.now - c.waiting <= span) ++near;
        c.waiting = -1;
    }

  public:
    void reset() { *this = BrakeProbe{}; }
    void discontinuity() { stopAfter(); d = Data{}; }
    BrakeProbeStats stats() const { return s; }
    void onG2(int64_t ms, float kmh) {
        if (!advance(ms)) return;
        if (!std::isfinite(kmh) || kmh < 0 || kmh > 300) {
            ++s.invalid; clearMotion(); return;
        }
        if (ms == d.prevG2) { ++s.duplicateG2; return; }
        ++s.samples;
        d.prevG2 = ms;
        if (d.pending && d.after.add(ms, kmh, side().after)) {
            d.pending = false;
            d.after = Window{};
        }
        MotionCounts one{};
        if (d.background.add(ms, kmh, one)) {
            // Use identical classification for the baseline and its subset.
            accumulate(s.background, one);
            if (d.edge < d.background.start) accumulate(s.noEdge, one);
            d.background = Window{};
        }
    }
    void onBody24(int64_t ms, int raw) {
        if (!advance(ms)) return;
        if (raw < 0 || raw > 255) { ++s.invalid; discontinuity(); return; }
        ++s.frames24;
        const int change = d.raw < 0 ? 0 : (raw ^ d.raw);
        if (!(change & 1)) { d.raw = raw; return; }
        if (d.pending) ++side().overlap;
        d.raw = raw;
        d.edge = ms;
        d.pending = true;
        d.after = Window{};
        auto& e = side();
        ++e.seen;
        if (change & 2) ++e.withBit1;
        if (change & 0xFC) ++e.withOtherBits;
        match(d.hand, 3000, s.handNearBit0);
        match(d.reverse, 300, s.reverseNearBit0);
    }
    void onHand(int64_t ms, bool on) {
        if (advance(ms)) control(d.hand, on ? 1 : 0, 3000, s.handChanges, s.handNearBit0);
    }
    void onReverse(int64_t ms, int v) {
        if (!advance(ms)) return;
        if (v != 0 && v != 1) {
            if (v != -1) ++s.invalid;
            d.reverse = Control{};
            return;
        }
        control(d.reverse, v, 300, s.reverseChanges, s.reverseNearBit0);
    }

  private:
    static void accumulate(MotionCounts& a, const MotionCounts& b) {
        a.stopped += b.stopped; a.slow += b.slow; a.strong += b.strong;
        a.mild += b.mild; a.steady += b.steady; a.gaining += b.gaining;
    }
};

} // namespace k706
