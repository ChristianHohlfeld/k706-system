// Release acceptance, intentionally SEPARATE from the regression suite.
// Exit 1 means the requested guarantee is NOT satisfied. Synthetic inputs only.
// No gear label or gearbox identity is passed to DriveState. No MCU/IMU input.
#include "drive.h"
#include <algorithm>
#include <cstdio>
using namespace k706;
struct Trip {
    DriveState d;
    int64_t t=1000;
    float v=0, n=800;
    int wrong=0, digits=0;
    Trip() { d.link(1,true,true); }
    void pair(float speed,float rpm,int truth) {
        v=speed; n=rpm;
        d.onCan(t+=100); d.onG2(t,n,v,1,false,0);
        const int shown=d.view(t).gear;
        digits+=shown!=0; wrong+=shown && shown!=truth;
    }
    void ramp(float q,float target,int truth) {
        while (v<target-.25f) { const float next=v+.25f; pair(next,q*next,truth); }
    }
    void hold(float q,int truth,int count=24000) {
        for(int i=0;i<count;++i) pair(v,q*v,truth);
    }
    void change(float q,int truth) {
        const float initial=n;
        for(int i=1;i<=8;++i) pair(v,initial+(q*v-initial)*i/8.f,i==8?truth:0);
    }
    void stop() { pair(0,800,0); pair(0,800,0); }
};
int main() {
    int failures=0;
    // Same 1st/2nd ratios; foreign 5th lies EXACTLY on FXQ 4th. The intermediate
    // foreign gears (q3=60,q4=48) are skipped and cannot contradict the profile.
    Trip actual, reference;
    for (Trip* t:{&actual,&reference}) {
        t->stop(); t->pair(12,12*GEAR_MID_DEFAULT[0],1);
        t->ramp(GEAR_MID_DEFAULT[0],22,1);
        t->change(GEAR_MID_DEFAULT[1],2); t->ramp(GEAR_MID_DEFAULT[1],40,2);
    }
    actual.change(GEAR_MID_DEFAULT[3],5); reference.change(GEAR_MID_DEFAULT[3],4);
    actual.ramp(GEAR_MID_DEFAULT[3],100,5); reference.ramp(GEAR_MID_DEFAULT[3],100,4);
    const int before=actual.wrong;
    actual.hold(GEAR_MID_DEFAULT[3],5); reference.hold(GEAR_MID_DEFAULT[3],4);
    const int wrong=actual.wrong-before;
    std::printf("Alias 5=FXQ4 after matching 1/2, 40 min: wrong_s=%.1f, glyph=%s, profile=%d; "
                "identical FXQ inputs: glyph=%s, wrong_samples=%d\n",wrong*.1,actual.d.view(actual.t).glyph(),
                actual.d.view(actual.t).profile,reference.d.view(reference.t).glyph(),reference.wrong);
    if (wrong>300) { ++failures; std::puts("FAIL: false number persists beyond 30 seconds; no time bound without new evidence"); }
    // A genuinely new contradictory band DOES retract the profile (measure the latency).
    actual.change(60,3);
    const int64_t began=actual.t;
    while (actual.d.view(actual.t).profile!=PF_NO && actual.t-began<5000) {
        const float next=actual.v-.25f; actual.pair(next,60*next,3);
    }
    std::printf("Then contradictory q=60: profile=%d, refutation_after_ms=%lld\n",
                actual.d.view(actual.t).profile,(long long)(actual.t-began));
    if (actual.d.view(actual.t).profile!=PF_NO) { ++failures; std::puts("FAIL: contradictory band not rejected"); }
    // Learned ranking cannot distinguish a close double jump from a single jump.
    // Synthetic six-speed: q=145,81,60,48,42,36. Never observe the fourth band.
    Trip rank;
    for (int visit=0;visit<4;++visit) {
        rank.stop(); rank.pair(12,145*12,1); rank.ramp(145,22,1);
        rank.change(81,2); rank.ramp(81,38,2);
        rank.change(60,3); rank.ramp(60,55,3);
        rank.change(42,5); rank.ramp(42,78,5);
        rank.change(36,6); rank.ramp(36,100,6);
    }
    const int rankBefore=rank.wrong;
    rank.hold(36,6);
    std::printf("Rank with skipped fourth, 40 min: wrong_s=%.1f, glyph=%s, profile=%d\n",
                (rank.wrong-rankBefore)*.1,rank.d.view(rank.t).glyph(),rank.d.view(rank.t).profile);
    if(rank.wrong-rankBefore>300) { ++failures; std::puts("FAIL: rank assumes an unproven consecutive gear"); }
    std::printf("RELEASE ACCEPTANCE: %d unmet requirement(s); no device measurement\n",failures);
    return failures ? 1 : 0;
}
