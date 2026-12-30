// Ereignisprüfung und separater letzter Kontrolllauf. Deterministische
// Kunstfahrten mit Jitter. Keine versteckten Labels in den 41/02-Eingaben.
#include "drive.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>
namespace {
struct Summary {
    int ready=0, cold=0, changes=0, events=0, wrongEvent=0, missed=0;
    int good=0,bad=0,blank=0,phantom=0,loose=0, affected=0, old=0, maxIndex=0;
    std::vector<int> delays;
    void print() {
        std::sort(delays.begin(),delays.end());
        auto quant=[&](size_t pc) {return delays.empty() ? -1 : delays[(pc*delays.size()+99)/100-1];};
        std::printf("Fahrten,Profil_bereit,Wechsel,Ereignis_korrekt,Ereignis_falsch,ohne_neue_Zahl,K_richtig,K_falsch,K_leer,Uebergang,Uebergang_mit_Ziffer,Uebergaenge_betroffen,neue_Zahl_n,p50_ms,p95_ms,max_ms,alte_Ziffer,letzte_Probe_im_Wechsel\n");
        std::printf("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%zu,%d,%d,%d,%d,%d\n",
            cold,ready,changes,events,wrongEvent,missed,good,bad,blank,loose,phantom,affected,
            delays.size(),quant(50),quant(95),quant(100),old,maxIndex);
    }
};
struct Car {
    k706::DriveState d;
    uint32_t seed;
    bool extra;
    int64_t t=500;
    float v=0,n=810,lag=0,noise=0,mid[6]={0,146.2f,81.4f,53.7f,39.8f,31.3f};
    float u() { seed=1664525u*seed+1013904223u; return (seed>>8)/16777216.f; }
    float e() { return (u()+u()+u()-1.5f)/1.5f; }
    Car(uint32_t s, bool harder):seed(s),extra(harder) {
        d.link(1,true,true); d.onMcuReverse(t,0);
        const float k=.96f+.08f*u();
        for(int i=1;i<=5;++i) mid[i]*=k*(.995f+.01f*u());
        lag=.8f*u(); noise=.7f+.55f*u();
        if (extra) { lag=u(); noise=.8f+u(); }
    }
    k706::DriveView tick(float x,float y) {
        const float z=x+lag*(v-x)+.10f*noise*e();
        v=x; n=y; t+=85+int(31*u());
        d.onCan(t); d.onG2(t,std::round(n+14*noise*e()),std::round(std::max(0.f,z)*100.f)/100.f,1,false,0);
        return d.view(t);
    }
    // Festgelegte Wegpunkte der Simulation. Nur Gangwechsel bei fahrendem Auto
    // werden ausgewertet, kein Trigger bei Datenlücken oder beim Anfahren.
    void lap(Summary* out) {
        const int gear[]={1,2,3,4,5,4,2,4,3,2};
        const float end[]={23,40,59,80,99,47,51,65,41,20};
        for(int i=0;i<15;++i) tick(0,800);
        for(int i=1;i<=20;++i) tick(i*.54f,1470+140*std::sin(float(i)*.12f));
        for(int k=0;k<10;++k) {
            if (k) {
                const float start=n, speed=v;
                const int ticks=5+int(u()*8);
                bool hit=false;
                for(int j=1;j<=ticks;++j) {
                    const float w=float(j)/(ticks+1);
                    const float x=speed-.06f*j;
                    const float y=start+(mid[gear[k]]*x-start)*w*w*(3-2*w);
                    auto z=tick(x,y);
                    if (out) {
                        ++out->loose;
                        if(z.gear) {
                            ++out->phantom; hit=true;
                            out->old+=(z.gear==gear[k-1]);
                            out->maxIndex=std::max(out->maxIndex,j);
                        }
                        if(z.gearAt==t) ++out->wrongEvent;
                    }
                }
                if(out) {++out->changes;out->affected+=hit;}
            }
            const float a=v,b=end[k]+u()*1.5f;
            const int count=std::max(30,int(std::fabs(b-a)/(.12f+.21f*u())));
            int64_t begin=-1;
            bool seen=false, event=false;
            for(int j=1;j<=count;++j) {
                const float u0=float(j)/count;
                const float f=extra ? u0-.093f*std::sin(6.2831853f*u0) : u0;
                const float x=a+(b-a)*f;
                auto z=tick(x,mid[gear[k]]*x);
                if (!out) continue;
                if (begin<0) begin=t;
                if (z.gear==gear[k]) ++out->good;
                else if (z.gear) ++out->bad;
                else ++out->blank;
                if (z.gearAt==t) {
                    if (k && !event && z.shiftFrom==gear[k-1] && z.gear==gear[k]) {
                        ++out->events; event=true;
                    } else ++out->wrongEvent;
                }
                if (!seen && k && z.gear==gear[k]) {
                    out->delays.push_back(int(t-begin)); seen=true;
                }
            }
            if (out && k && !seen) ++out->missed;
        }
        const float speed=v;
        for(int j=0;j<35;++j) tick(speed*(34-j)/34.f,800);
    }
};
}
int main(int argc, char**) {
    const bool extra=argc>1;
    Summary out;
    for(uint32_t s=0;s<64;++s) {
        Car car((extra ? 2654435761u : 860281u)+s*65537u,extra);
        for(int k=0;k<4;++k) car.lap(nullptr);
        ++out.cold; out.ready+=car.d.view(car.t).ready;
        car.lap(&out);
    }
    assert(out.changes==576 && out.missed+int(out.delays.size())==out.changes);
    out.print();
}
