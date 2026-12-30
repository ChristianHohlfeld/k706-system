// Blackbox-Test mit synthetischen 41/02-Paaren. Jede Zeile startet eine neue
// Instanz. Nur onCan, onG2, link und optionale MCU-Ereignisse kommen an.
// Die Wahrheit bleibt beim Generator. Takt 100 ms. Keine UI-Zwischenbilder.
// F = vorwärts eingekuppelt, R = Rückwärtsgang (inkl. Rangieren, Schleifen,
// Anhalten, Anfahren). X = sonstige Phasen (Stillstand, Schalten, Ausrollen).
// R_falsch_ohne_R zählt auch X. Bei angezeigtem R während F ist F leer.
// Die letzten Paare sind Gegenbeispiele und keine normalen Fahrten.
#include "drive.h"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {
constexpr int R=6, X=0;
enum class Feed { Never, Edges, OnOnly, OffOnly, StuckOn, Delayed, Noisy, InitialOff };
struct Counts {
    int f=0, ok=0, bad=0, r=0, reverseDigits=0, reverseSymbol=0;
    int x=0, looseDigits=0, falseR=0, falseRF=0, first=0, g1=0, show1=0;
    void see(int truth, const k706::DriveView& z) {
        const int digit = z.gearKind==k706::GK_GEAR ? z.gear : 0;
        const bool hasR = z.gearKind==k706::GK_REVERSE;
        assert(digit>=0 && digit<=5 && (z.gearKind!=k706::GK_GEAR || digit>0));
        falseR+=hasR && truth!=R;
        if(truth==R) { ++r; reverseDigits+=digit>0; reverseSymbol+=hasR; }
        else if(truth==X) { ++x; looseDigits+=digit>0; }
        else {
            ++f; falseRF+=hasR;
            ok+=digit==truth; bad+=(digit>0 && digit!=truth);
            if(!first && digit==truth) first=f;
            if(truth==1) { ++g1; show1+=digit==1; }
        }
    }
    static void pct(int a,int b) {
        if(b) std::printf(",%.4f",100.*a/b);
        else std::printf(",NA");
    }
    void row(const char* label) const {
        std::printf("%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",label,
            f,ok,bad,f-ok-bad,r,reverseDigits,reverseSymbol,x,looseDigits,
            f+x,falseR,falseRF,first,g1,show1,ok+bad+reverseDigits+looseDigits);
        pct(bad,ok+bad); pct(ok,f); pct(reverseDigits,r); pct(falseR,f+x);
        pct(bad+reverseDigits+looseDigits,ok+bad+reverseDigits+looseDigits);
        std::puts("");
    }
};
struct Car {
    k706::DriveState car;
    int64_t t=500;
    int tickNo=0;
    uint32_t seed=141592u;
    float scale, v=0, rpm=790;
    Feed feed;
    bool stuck=false;
    Counts c;
    explicit Car(Feed f,float k=1):scale(k),feed(f) {
        car.link(1,true,true);
        if(feed==Feed::InitialOff) car.onMcuReverse(t,0);
    }
    float noise() {
        seed=1664525u*seed+1013904223u;
        return float(seed>>8)/8388608.f-1.f;
    }
    void step(float speed,float n,int truth,int dt=100) {
        v=speed; rpm=n; t+=dt;
        if(stuck && (++tickNo%3==0)) car.onMcuReverse(t,1);
        car.onCan(t);
        const float readV=v>0 ? std::round((v+.04f*noise())*100.f)/100.f : 0.f;
        car.onG2(t,std::round(n+6.f*noise()),readV,1,false,0);
        c.see(truth,car.view(t));
    }
    void pause(int ticks) { for(int i=0;i<ticks;++i) step(0,800,X); }
    void lock(int g,float end,int ticks) {
        const float q[]={0,145.9f,81.1f,53.8f,39.7f,31.25f};
        const float a=v,n=rpm;
        if(g>1) for(int j=1;j<=7;++j) {
            float u=j/8.f;
            step(a,n+(q[g]*scale*a-n)*u*u*(3.f-2.f*u),X);
        }
        for(int i=1;i<=ticks;++i) {
            const float s=a+(end-a)*i/ticks;
            step(s,q[g]*scale*s,g);
        }
    }
    void forward(bool full) {
        pause(10);
        for(int i=1;i<=25;++i) step(.44f*i,1450+6*i,X);
        lock(1,23,43); lock(2,42,66); lock(3,59,80);
        if(full) { lock(4,77,85); lock(5,95,96); }
        const float a=v,n=rpm;
        const int steps=full ? 163 : 105;
        for(int i=1;i<=steps;++i) {
            float u=i<15 ? float(i)/15.f : 1.f;
            step(a*(steps-i)/steps,n+(800-n)*u,X);
        }
        pause(12);
    }
    void warm() {
        for(int i=0;i<4;++i) forward(true);
        c=Counts{};
    }
    void backwards(bool longSlip,bool gap=false) {
        // Alle MCU-Meldungen sind unabhängig von der Wahrheitsauswertung.
        const bool on=feed==Feed::Edges || feed==Feed::OnOnly ||
                      feed==Feed::StuckOn || feed==Feed::Noisy;
        const bool off=feed==Feed::Edges || feed==Feed::OffOnly || feed==Feed::Noisy;
        if(on) car.onMcuReverse(t+50,1);
        if(feed==Feed::StuckOn) stuck=true;
        const float q=124.1f*scale;
        for(int j=0;j<5;++j) step(0,820,R);
        // Abschleifen ab Stand, Kriechen und beschleunigtes Einrücken.
        for(int j=1;j<=17;++j) step(.30f*j,1050+9*j,R);
        for(int j=0;j<12;++j) step(5.1f+.24f*std::sin(.4f*j),1100,R);
        for(int j=1;j<=18;++j) {
            if(feed==Feed::Noisy && j==4) car.onMcuReverse(t+50,0);
            const float s=5.f+.31f*j;
            const float goal=longSlip ? 146.f : 124.1f;
            step(s,1100+(10.58f*goal*scale-1100)*j/18.f,R);
        }
        if(longSlip) {
            // Kupplung schleift so, dass q für 2,8 s wie G1 aussieht.
            for(int j=1;j<=28;++j) {
                float s=10.58f+j*.14f;
                step(s,s*146.f*scale,R);
            }
            const float start=v;
            for(int j=1;j<=8;++j) {
                const float s=start+.1f*j;
                step(s,s*(146.f-21.9f*j/8.f)*scale,R);
            }
        }
        const float a=v;
        for(int j=1;j<=36;++j) {
            if(feed==Feed::Noisy && j==6) car.onMcuReverse(t+50,1);
            if(feed==Feed::Delayed && j==9) car.onMcuReverse(t+50,1);
            const float s=a+(19.f-a)*j/36.f;
            step(s,q*s,R,(gap && j==13) ? 1100 : 100);
        }
        for(int j=1;j<=42;++j) {
            const float s=19.f-6.f*j/42.f;
            step(s,q*s,R);
        }
        for(int j=1;j<=28;++j) {
            float s=13.f*(28-j)/28.f;
            step(s,s*q>800.f ? s*q : 800.f,R);
        }
        for(int j=0;j<3;++j) step(0,800,R);
        if(off) car.onMcuReverse(t+50,0);
        if(feed==Feed::Delayed) { pause(3); car.onMcuReverse(t+50,0); }
    }
    // R für eine kurze Einparkbewegung, dann sofortige Vorwärtsanfahrt.
    void shortR() {
        car.onMcuReverse(t+50,1);
        for(int j=1;j<=10;++j) step(.46f*j,1140,R);
        for(int j=1;j<=10;++j) step(.46f*(10-j),1000,R);
    }
};
void run(const char* label,Feed feed,bool warm,bool slip,bool gap=false,float k=1.f) {
    Car a(feed,k);
    if(warm) a.warm();
    a.backwards(slip,gap);
    a.forward(false);
    a.c.row(label);
}
}

int main() {
    std::puts("Szenario,F,F_richtig,F_falsche_Zahl,F_ohne_Zahl,R,R_mit_Zahl,R_mit_R,X,X_mit_Zahl,ohne_R,R_falsch_ohne_R,R_falsch_bei_F,erste_richtige_F_Probe_0_wenn_nie,F1,F1_richtig,Ziffern_gesamt,F_falsch_unter_Ziffern_pct,F_richtig_pct,Ziffer_in_R_pct,R_falsch_ohne_R_pct,Fehler_alle_Ziffern_pct");
    for(int w=0;w<2;++w) {
        Car f(Feed::Never);
        if(w) f.warm();
        f.forward(true); f.c.row(w ? "nie_warm_1_5" : "nie_fabrikneu_1_5");
        run(w ? "nie_warm_R" : "nie_kalt_R",Feed::Never,w,false);
        run(w ? "nie_warm_R_schlupf" : "nie_kalt_R_schlupf",Feed::Never,w,true);
        run(w ? "Flanken_warm" : "Flanken_kalt",Feed::Edges,w,true);
    }
    run("nie_warm_R_minus4_Luecke",Feed::Never,true,true,true,.96f);
    run("nie_warm_R_plus4_Luecke",Feed::Never,true,true,true,1.04f);
    run("nur_ON",Feed::OnOnly,true,true);
    run("nur_OFF",Feed::OffOnly,true,true);
    run("altes_OFF_verlorenes_ON",Feed::InitialOff,true,true);
    run("ON_stuck_300ms",Feed::StuckOn,true,false);
    run("beide_verspaetet",Feed::Delayed,true,false);
    run("Fehlflanke_OFF_in_R",Feed::Noisy,true,true);
    {
        Car a(Feed::OnOnly); a.warm(); a.shortR(); a.forward(false);
        a.c.row("kurz_ON_dann_OFF_verloren");
    }
    {
        Car a(Feed::Never); a.warm();
        // Neuer Link mitten in Rückwärtsfahrt, keine frische MCU-Meldung.
        a.car.link(2,true,true);
        for(int i=0;i<60;++i) {
            const float s=11.f+.12f*i;
            a.step(s,124.1f*s,R);
        }
        a.c.row("R_rollend_neuer_Link");
    }
    for(int k=0;k<2;++k) {
        Car a(Feed::Never); a.warm();
        // Dasselbe |v|, dieselbe Motordrehzahl, dieselben Zeitstempel.
        // Fall A rollt in G2 aus, Fall B rollt mit eingelegtem R und offener
        // Kupplung rückwärts, die freie Drehzahl trifft zufällig das Verhältnis.
        a.car.link(2,true,true);
        for(int j=0;j<55;++j) {
            const float s=23.f-.13f*j;
            a.step(s,81.1f*s,k ? R : 2);
        }
        a.c.row(k ? "Grenze_B_R_getrennt" : "Grenze_A_F2_eingekuppelt");
    }
}
