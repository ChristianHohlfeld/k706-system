// Belastungstest ausschließlich mit simulierten Zuständen.
#include "drive.h"
#include <cassert>
#include <cmath>
#include <cstdio>
namespace {
struct Run {
    k706::DriveState d;
    int64_t t=5000;
    int digits=0, r=0, first=0, wrong=0, n=0;
    Run() { d.link(1,true,true); }
    void send(float v,float rpm,int truth,float a=NAN,int age=10,int dt=100) {
        t+=dt;
        if(std::isfinite(a)) d.onLongitudinal(t-age,a);
        d.onCan(t); d.onG2(t,rpm,v,1,false,0);
        auto u=d.view(t);
        ++n;
        if(u.gear) {
            assert(u.gearKind==k706::GK_GEAR && u.stable && !u.held);
            ++digits; wrong+=u.gear!=truth;
            if(!first) first=n;
        }
        r+=u.gearKind==k706::GK_REVERSE;
    }
    void row(const char* test) const {
        std::printf("%s,%d,%d,%d,%d,%d\n",test,n,digits,wrong,r,first);
    }
};
unsigned seed=20261230;
float randf() { seed=1664525u*seed+1013904223u; return (seed>>8)/16777216.f; }
void stress() {
    int samples=0,digits=0, wrongLearn=0;
    for(int i=0;i<2000;++i) {
        Run trip;
        const float k=.94f+.12f*randf();
        const float top=12.f+17.f*randf();
        const float slip=.05f+.21f*randf();
        const float lag=randf();
        float prev=0;
        for(int j=0;j<160;++j) {
            const float v=top*(1-std::cos(j*6.283185307f/159.f))*.5f;
            const float vCAN=std::max(0.f,v+(prev-v)*lag+.15f*(randf()-.5f));
            const float factor=j<55 ? 1.f/(1.f-slip) : 1.f;
            const float rpm=std::max(850.f,v*122.38f*k*factor)+20.f*(randf()-.5f);
            trip.send(vCAN,rpm,0,NAN,0,j==71 && (i%2) ? 450 : 85+int(randf()*31));
            prev=v;
        }
        samples+=trip.n; digits+=trip.digits; wrongLearn+=trip.d.revision()!=0;
    }
    std::printf("R_2000_ohne_MCU,%d,%d,%d,0,0\n",samples,digits,digits);
    assert(digits==0 && wrongLearn==0);
}
}
int main() {
    std::puts("Szenario,Proben,Ziffern,Falsche_Ziffern,R_Symbol,erste_Probe_0_wenn_nie");
    stress();
    // Zahlenwerte von v und n in allen sieben Fällen identisch. Nur Richtung
    // der IMU und die tatsächliche Gangstellung variieren.
    for(int mode=0;mode<7;++mode) {
        Run v;
        for(int i=0;i<32;++i) {
            float s=11.f+.4f*i;
            float a=(mode==0 || mode==1) ? NAN : (mode==3 ? -1.11f : 1.11f);
            v.send(s,s*145.f,(mode==0||mode==2||mode==4||mode==5) ? 1 : 0,
                   a,mode==4 ? 95 : 10);
            if(mode==5 && i==14) v.d.link(2,true,true);
        }
        const char* const name[]={"1_ohne_Richtung","R_Schlupf_wie_1","1_mit_IMU",
            "R_Schlupf_mit_IMU","1_IMU_veraltet","1_IMU_Linkwechsel","Grenze_R_IMU_falsch_gepolt"};
        v.row(name[mode]);
        if(mode==2 || mode==5) assert(v.digits>0 && v.wrong==0);
        else if(mode!=6) assert(!v.digits && v.d.revision()==0);
        else assert(v.wrong>0);
    }
    for(int k=0;k<2;++k) {
        Run f;
        for(int j=0;j<45;++j) {
            float s=32.f-.10f*j;
            f.send(s,s*80.6f,k ? 0 : 2);
        }
        f.row(k?"Grenze_R_frei_wie_2":"Grenze_2_mit_Kraftschluss");
        assert(!f.digits);
        Run a;
        for(int j=0;j<45;++j) {
            float s=23.f+.15f*j;
            a.send(s,s*80.6f,k ? 0 : 2);
        }
        a.row(k?"Grenze_R_bergab_frei_wie_2":"Grenze_2_beschleunigt");
        assert(a.digits>0 && (k ? a.wrong==a.digits : a.wrong==0));
    }
    // ON alle 1,3 s darf nie als neue ON-Flanke in derselben Fahrt wirken.
    Run v;
    for(int j=0;j<100;++j) {
        if(j%13==0) v.d.onMcuReverse(v.t+10,1);
        float s=43+.18f*j;
        v.send(s,53.35f*s,3);
    }
    v.row("wiederholte_1_1300ms");
    assert(v.digits>=70 && !v.wrong && !v.r);
    assert(v.d.gearCounters().rawOn==8);
    assert(!v.d.view(v.t+251).forwardContext);
    Run a;
    // Druck auf falsche ON-Flanke: kein automatisches Wiederverwenden der
    // unter dem Veto gesammelten 41/02-Paare.
    for(int j=0;j<22;++j) {
        if(!j) a.d.onMcuReverse(a.t,1);
        float s=52+.2f*j;
        a.send(s,s*53.35f,3);
        if (j<18) assert(!a.digits);
    }
    assert(a.digits>0 && a.d.gearCounters().unknownRDigits>0);
    a.row("Veto_Frist_neues_Fenster");
    // Normale Fahrt ohne Abhängigkeit vom Abwärtswechsel ins erste Band.
    Run w;
    for(int j=0;j<30;++j) {
        float s=23.f-.15f*j;
        w.send(s,s*80.6f,2);
    }
    assert(!w.digits);
    for(int j=0;j<25;++j) {
        float s=18.5f+.18f*j;
        w.send(s,s*80.6f,2);
    }
    assert(w.digits);
    for(int j=0;j<30;++j) {
        float s=23-.26f*j;
        w.send(s,s*145.f,1);
    }
    assert(w.d.view(w.t).gear==1);
    w.row("2_dann_1_ohne_MCU");
    w.send(0,800,0); w.send(0,800,0);
    for(int j=0;j<22;++j) {
        float s=10.f+.4f*j;
        w.send(s,s*145.f,0);
    }
    assert(!w.wrong && !w.d.view(w.t).gear);
}
