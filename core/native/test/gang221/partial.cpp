// Kaltstart mit Teilmengen der Gänge. Je Zeile ein neues DriveState ohne
// importiertes Profil. Kein vorgegebenes Ganglabel und kein Hilfssignal.
// Tatsächlicher Gang erst nach view() für die Auswertung verwendet.
// K: simulierter Kraftschluss, T: Übergang einschließlich Schleifen, S: Stand.
// "erst_*" zählt ab erster Probe der Messfahrt, "erst_ab_K_ms" ab erster
// Kraftschlussprobe. Erstziffer bezieht sich auf jede ausgegebene Zahl 1..5.
// Gänge_bis_erst = unterschiedliche tatsächlich eingekuppelte Gänge bis dahin.
// Fehlt eine Ziffer oder ein Nenner, steht NA. Prozentwerte je Zeile, nie
// arithmetisch über Fahrten mitteln. Alle Messpunkte haben 100 ms Abstand.
#include "drive.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int T=0, S=-1;
constexpr double center[6]={0,146.45,81.35,53.62,39.86,31.29};
struct Trial {
    k706::DriveState car;
    int64_t t=5000;
    uint32_t seed=48512673;
    double v=0,n=810,scale;
    int elapsed=0, firstK=-1, first=-1, digit=0, distinct=0, atFirst=0;
    int k=0, good=0,bad=0,transition=0,phantom=0,idle=0,idleDigit=0,rev=0;
    int den[6]{}, ok[6]{};
    explicit Trial(double f):scale(f) { car.link(1,true,true); }
    double noise() {
        seed=1664525u*seed+1013904223u;
        return double(seed>>8)/8388608.0-1;
    }
    void sample(double speed, double rpm, int truth) {
        t+=100;
        // Kanalversatz 30 ms, geringe Messfehler. Auch die Rundung des
        // Eingangssignals ist synthetisch, kein zugesicherter Sensorfehler.
        const auto readV=std::max(0.,speed+.30*(v-speed)+.045*(noise()+noise()));
        const auto readN=rpm+5.0*(noise()+noise());
        v=speed; n=rpm;
        car.onCan(t);
        car.onG2(t,float(std::round(readN)),float(std::round(readV*100)/100.),1,false,0);
        const auto u=car.view(t);
        const int shown=u.gearKind==k706::GK_GEAR ? u.gear : 0;
        if (shown<0 || shown>5 || (u.gearKind==k706::GK_GEAR && !shown)) std::abort();
        rev+=u.gearKind==k706::GK_REVERSE;
        if (truth==S) { ++idle; idleDigit+=shown!=0; }
        else if (truth==T) { ++transition; phantom+=shown!=0; }
        else {
            if (firstK<0) firstK=elapsed;
            if (++den[truth]==1) ++distinct;
            ++k;
            if (shown==truth) { ++good; ++ok[truth]; }
            else if (shown) ++bad;
        }
        if (shown && first<0) { digit=shown; first=elapsed; atFirst=distinct; }
        elapsed+=100;
    }
    void ramp(int gear,double end,int ticks) {
        const double a=v;
        for(int i=1;i<=ticks;++i) {
            const double x=double(i)/ticks;
            const double kmh=a+(end-a)*x*x*(3-2*x);
            sample(kmh,kmh*center[gear]*scale,gear);
        }
    }
    void shift(int into,int ticks) {
        const double a=v, b=n;
        for(int i=1;i<=ticks;++i) {
            const double x=double(i)/(ticks+1);
            const double kmh=a-.04*i;
            sample(kmh,b+(kmh*center[into]*scale-b)*x*x*(3-2*x),T);
        }
    }
    // Einziger R-Impuls dieses Tests: vor der Vorwärtsfahrt im Stand
    // einlegen und herausnehmen. Die ON-Phase wird nicht bewertet, OFF
    // liegt 100 ms vor der ersten bewerteten Probe. Danach nie ein Refresh.
    void edges() {
        car.onMcuReverse(t,1);
        for(int i=0;i<20;++i) {
            t+=100; car.onCan(t); car.onG2(t,810,0,1,false,t-1);
        }
        car.onMcuReverse(t,0);
    }
    void launch() {
        for(int i=0;i<16;++i) sample(0,810,S);
        for(int i=1;i<=5;++i) sample(0,810+130*i,S);
        for(int i=1;i<20;++i) sample(.56*i,1460+5*i,T);
        ramp(1,24,43);
    }
    void run(int profile) {
        switch(profile) {
            case 0:
                v=83; ramp(5,98,148); ramp(5,98,36); ramp(5,85,124);
                break;
            case 1:
                v=68; ramp(4,82,84); shift(5,8); ramp(5,97,135);
                ramp(5,80,130); shift(4,10); ramp(4,66,100);
                break;
            case 2:
                v=21; ramp(2,38,61); shift(3,8); ramp(3,58,98);
                ramp(3,36,105); shift(2,9); ramp(2,23,57);
                break;
            case 3:
                v=24; ramp(2,46,87); shift(4,11); ramp(4,65,112);
                ramp(4,43,118); shift(2,12); ramp(2,22,93);
                break;
            case 4:
                launch(); ramp(1,13,51);
                break;
            case 5:
                launch(); shift(2,8); ramp(2,39,62); shift(3,8); ramp(3,57,90);
                shift(4,7); ramp(4,77,133); shift(5,8); ramp(5,92,139);
                ramp(5,76,108); shift(4,8); ramp(4,52,161);
                shift(3,8); ramp(3,34,90); shift(2,9); ramp(2,18,70);
                shift(1,10); ramp(1,11,45);
                break;
            case 6:
                v=88; ramp(5,88,100); ramp(5,100,112);
                break;
        }
    }
    static void pct(int a,int b) {
        if (b) std::printf(",%.4f",100.*a/b);
        else std::printf(",NA");
    }
    void print(const char* label, const char* mode) const {
        std::printf("%s,%s,%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
            label,mode,scale,k,good,bad,k-good-bad,transition,phantom,idle,idleDigit,rev,distinct);
        if(first>=0) std::printf(",%d,%d,%d,%d",digit,first,first-firstK,atFirst);
        else std::printf(",NA,NA,NA,NA");
        pct(good+bad,k); pct(bad,good+bad); pct(phantom,transition);
        pct(bad+phantom+idleDigit,good+bad+phantom+idleDigit);
        for(int g=1;g<=5;++g) std::printf(",%d,%d",den[g],ok[g]);
        std::puts("");
    }
};
}
int main() {
    std::puts("Szenario,MCU28,Skala,K,K_richtig,K_falsch,K_leer,T,T_Ziffern,S,S_Ziffern,R_falsch,Gaenge,erst_Ziffer,erst_ms,erst_ab_K_ms,Gaenge_bis_erst,Abdeckung_K_pct,Fehler_K_je_Ziffer_pct,T_Ziffern_pct,Fehler_alle_Ziffern_pct,G1,G1_richtig,G2,G2_richtig,G3,G3_richtig,G4,G4_richtig,G5,G5_richtig");
    const char* name[]={"nur_5","nur_45","nur_23","sprung_24","nur_1","anfahrt_123454321","5_konstant_dann_Zug"};
    for (double scale : {1.,.965,1.035}) {
        for (int j=0;j<7;++j) {
            for(int edges=0;edges<=((j==4 || j==5)?1:0);++edges) {
                Trial a(scale);
                if (edges) a.edges();
                a.run(j);
                a.print(name[j],edges?"nur_Aenderung":"nie");
            }
        }
    }
}
