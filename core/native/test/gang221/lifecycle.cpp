// Regressions for interrupted motion, persistent refutation and aggregate snapshots.
#include "drive.h"
#include "bestaetigt.h"
#include <cassert>
#include <cstdio>
using namespace k706;
struct Trip {
    DriveState d;
    int64_t t=1000;
    int session=1;
    Trip() { d.link(1,true,true); }
    void stop() { t+=100; d.onG2(t,800,0,session,false,t); }
    void band(float q,float v=30) {
        for (int i=0;i<30;++i) d.onG2(t+=100,q*(v+i*.22f),v+i*.22f,session,false,0);
    }
};
int main() {
    // The first visible digit must not emit a shift from a previously hidden candidate.
    Trip first;
    first.band(53.3499f,45);
    assert(first.d.view(first.t).profile==PF_OPEN && first.d.view(first.t).gear==0);
    first.band(80.5861f,45);
    assert(first.d.view(first.t).gear==2 && first.d.view(first.t).gearAt==0);
    // Never connect a potential reverse/first band across a Kombi session change.
    Trip session;
    session.band(145,12);
    assert(session.d.view(session.t).bands==0);
    ++session.session;
    session.band(80.5861f);
    assert(session.d.view(session.t).bands==1 && session.d.view(session.t).profile==PF_OPEN);
    // One contradictory band must not age out and silently revive the FXQ profile.
    Trip t;
    t.d.link(1,false,true);
    assert(t.d.importModel(confirmedBlob()));
    t.d.link(2,true,true);
    t.band(60);
    assert(t.d.view(t.t).profile==PF_NO && t.d.gearCounters().refuted==1);
    for (int k=0;k<8;++k) for (int g=2;g<=5;++g) {
        t.stop(); t.band(GEAR_MID_DEFAULT[g-1],30+g*5);
    }
    assert(t.d.view(t.t).profile==PF_NO && t.d.gearCounters().confirmed==0);
    t.d.link(2,false,true);
    const auto totals=t.d.gearTotals();
    const std::string blob=t.d.exportModel();
    assert(blob.size()<=512);
    assert(t.d.importModel(blob));
    assert(t.d.gearTotals().g2==totals.g2); // importing on a used instance must not count twice
    assert(t.d.importModel(blob));
    assert(t.d.gearTotals().g2==totals.g2 && t.d.gearCounters().g2==0);
    DriveState restored;
    assert(restored.importModel(blob) && restored.view(0).profile==PF_NO);
    restored.reset();
    assert(restored.view(0).profile==PF_NO);
    restored.forgetModel();
    assert(restored.view(0).profile==PF_OPEN);
    Trip cruise;
    cruise.d.link(1,false,true);
    assert(cruise.d.importModel(confirmedBlob()));
    cruise.d.link(2,true,true);
    cruise.band(31.25f,80);
    const uint64_t revision=cruise.d.revision();
    const float speed=86.38f;
    for(int i=0;i<3100;++i) cruise.d.onG2(cruise.t+=100,speed*31.25f,speed,1,false,0);
    assert(cruise.d.revision()>revision && cruise.d.view(cruise.t).gear==5);
    std::puts("OK lifecycle: session boundary, sticky refutation, reload, aggregate snapshot, explicit forget");
}
