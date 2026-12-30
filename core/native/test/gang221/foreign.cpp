// Synthetic counterexamples. A steady ratio cannot prove the mechanical ordinal.
#include "drive.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace k706;
int main() {
    for(float q: {39.4477f,53.3499f,31.25f,44.7f,62.f}) {
        DriveState d;d.configure({});d.link(1,true,true);
        int early=0,late=0;int64_t t=1000;
        for(int i=0;i<1000;++i,t+=100){
            float v=70+std::min(i,40)*.2f;
            d.onG2(t,q*v,v,1,false,0);
            auto g=d.view(t);
            if(g.gearKind==GK_GEAR){if(i<400)++early;else ++late;}
        }
        assert(late==0);
        if(q==39.4477f)assert(early>0); // R2's documented foreign fifth / FXQ fourth ambiguity
        // A reconnect, data gap and standstill must not renew the same hypothesis.
        d.link(2,true,true);
        d.onG2(t,800,0,1,false,t);t+=100;
        for(int i=0;i<100;++i,t+=100){float v=70+i*.1f;d.onG2(t,q*v,v,1,false,0);assert(d.view(t).gearKind!=GK_GEAR);}
        printf("foreign q=%.4f: early=%d late=%d, no renewal after reconnect/stop\n",q,early,late);
    }
    DriveState d;d.link(1,true,true);
    for(int i=0;i<20;++i){float v=70+i*.2f;d.onG2(1000+i*100,v*31.25f,v,1,false,0);}
    assert(!std::strcmp(d.view(2900).glyph(),"5"));
    int64_t next;d.view(2900,&next);assert(next==251);
    d.onG2(3000,75*31.25f,75,1,false,0);d.view(3000,&next);assert(next==251);
    assert(d.view(3251).gearKind!=GK_GEAR);
    d.onBody1(3300,true);assert(d.view(3300).hand==DS_ON);assert(d.view(13301).hand==DS_UNK);
    puts("OK foreign gearbox, refreshed expiry and handbrake expiry");
}
