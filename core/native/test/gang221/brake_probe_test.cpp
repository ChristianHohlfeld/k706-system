#include "brake_probe.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <type_traits>
using namespace k706;
static_assert(std::is_trivial<BrakeProbeStats>::value, "plain counters");
static_assert(std::is_standard_layout<BrakeProbeStats>::value, "plain counters");

int main() {
    BrakeProbe b;
    // 400 synthetic rising and falling edges, no labels supplied by the car.
    for (int i = 0; i < 400; ++i) {
        const int64_t t = i * 2400;
        b.onBody24(t, 4);
        for (int j = 0; j < 7; ++j) b.onG2(t + j * 100, 60.f - 0.2f*j);
        b.onBody24(t + 700, 5);
        for (int j = 0; j < 7; ++j) b.onG2(t + 700 + j * 100, 58.8f - 0.72f*j);
        b.onBody24(t + 1400, 4);
        for (int j = 0; j < 7; ++j) b.onG2(t + 1400 + j * 100, 54.48f);
    }
    auto s = b.stats();
    assert(s.rising.seen == 400 && s.falling.seen == 400);
    assert(s.rising.after.strong == 400 && s.falling.after.steady == 400);
    assert(s.background.total() == 1200 && s.noEdge.mild == 400 && s.noEdge.total() == 400);
    std::printf("brake_probe synthetic: rising+strong=%llu/400 falling+steady=%llu/400 noEdge+mild=%llu/400\n",
                (unsigned long long)s.rising.after.strong,
                (unsigned long long)s.falling.after.steady,
                (unsigned long long)s.noEdge.mild);
    // Standstill, controls preceding and following an edge, repeated frames.
    b.reset();
    b.onHand(0, true); b.onHand(100, false);
    b.onReverse(110, 0); b.onBody24(200, 4); b.onBody24(300, 7);
    b.onG2(350, 0); b.onReverse(560, 1); b.onReverse(570, 1); b.onG2(570, 0);
    b.onBody24(600, 7); b.onBody24(620, 5);
    b.onBody24(680, 0); b.onHand(800, true);
    for (int dt : {0, 101, 240, 450, 640}) b.onG2(800 + dt, 0);
    s = b.stats();
    assert(s.rising.withBit1 == 1 && s.rising.seen == 1 && s.rising.overlap == 1);
    assert(s.falling.withOtherBits == 1 && s.falling.after.stopped == 1);
    assert(s.handNearBit0 == 2 && s.reverseNearBit0 == 1);
    assert(s.handChanges == 2 && s.reverseChanges == 1);
    b.onReverse(1500, -1); b.onReverse(1600, 0);
    assert(b.stats().reverseChanges == 1);
    b.onReverse(1900, 1); b.onBody24(2300, 1); // >300 ms
    b.onG2(2500, 80); // no first speed within 150 ms
    b.onBody24(2600, 0); b.onG2(2600, 78); b.onG2(2600, 77);
    b.onG2(2851, 70); // interruption during window
    b.onG2(2900, NAN);
    b.onBody24(3000, 5); b.discontinuity(); b.onBody24(3100, 4);
    s = b.stats();
    assert(s.reverseChanges == 2 && s.reverseNearBit0 == 1);
    assert(s.rising.interrupted == 2 && s.falling.interrupted == 1);
    assert(s.falling.seen == 2 && s.gaps == 2 && s.invalid == 1 && s.duplicateG2 == 1);
    b.onBody24(2000, 1); b.onBody24(2001, -3); b.onBody24(2100, 0);
    s = b.stats();
    assert(s.falling.seen == 2 && s.rising.seen == 3 && s.backwards == 1 && s.invalid == 2);
    // No received bit edges, including strong braking. Absence of bit data is not pedal-off.
    b.reset();
    for (int j = 0; j < 7; ++j) b.onG2(100*j, 30.f - 0.8f*j);
    assert(b.stats().frames24 == 0 && b.stats().noEdge.strong == 1);
    // Irregular real dt, positive acceleration, low speed.
    b.onBody24(699, 0); b.onBody24(700, 1);
    for (int dt : {0, 200, 390, 590, 790}) b.onG2(700 + dt, 30.f + 0.002f*dt);
    assert(b.stats().rising.after.gaining == 1);
    b.onBody24(1600, 0);
    for (int j = 0; j < 7; ++j) b.onG2(1600 + j*100, 8.f);
    assert(b.stats().falling.after.slow == 1);
    b.reset();
    assert(!b.stats().samples && !b.stats().frames24 && !b.stats().rising.seen);
    std::puts("brake_probe OK (aggregate counts only)");
}
