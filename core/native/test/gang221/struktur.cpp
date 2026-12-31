// 2.21.0 R3: Strukturbestaetigung der Ganganzeige. Ausschliesslich simulierte Fahrten (kein Radio, keine
// echte Fahrt). Der Generator kennt die mechanische Wahrheit und gibt sie nie an das Modell.
// Ausgabe: eine CSV-Zeile je Szenario. Harte Pruefungen stehen als assert im Text.
//   bewegt_s      Zeit mit Tempo >= 3 km/h
//   kraft_s       davon vorwaerts eingekuppelt (ein Gang ist mechanisch eindeutig)
//   zahl_s        Zeit mit Ziffer; anteil_bewegt / anteil_kraft in Prozent
//   erste_s       Zeit vom ersten Rollen bis zur ersten Ziffer (-1 = nie)
//   falsch_s      Ziffer != Gang bei Kraftschluss; falsch_max_s laengste zusammenhaengende Dauer
//   rueck_s       Ziffer waehrend Rueckwaertsfahrt
//   ueber_s       Ziffer waehrend Kupplung/Schalten/Rollen (alte Zahl steht noch), ueber_max_s laengste Dauer
#include "drive.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace k706;
namespace {
constexpr int X=0, REV=7;
struct Box { const char* name; int n; float q[7]; float qr; };
// U/min je km/h = Gang x Achse x 1000 / (60 x Abrollumfang).
Box fromRatios(const char* name,int n,const float* i,float r,float fd,float u) {
    Box b{name,n,{0},0};
    const float f=fd*1000.f/(60.f*u);
    for (int g=1;g<=n;++g) b.q[g]=i[g-1]*f;
    b.qr=r*f;
    return b;
}
const Box FXQ{"FXQ",5,{0,144.9704f,80.5861f,53.3499f,39.4477f,31.25f},122.3776f};
// Astras Gegenbeispiel: fremder 5. Gang exakt auf FXQ-4. Schaerfste Fassung: 1. und 2. Gang wie FXQ.
const Box GEGEN{"Gegenbeispiel 5.=FXQ-4",5,{0,144.9704f,80.5861f,60.f,48.f,39.4477f},122.3776f};
// Vom unterbrochenen Stand uebernommene, NICHT gegen Werkstatttabellen gepruefte Verhaeltnisse.
// Ausschliesslich synthetische Stufungen, kein Nachweis fuer die verlangten drei realen Getriebe.
const float I020[]={3.455f,2.118f,1.444f,1.129f,0.891f};
const float IMX5[]={3.136f,1.888f,1.330f,1.000f,0.814f};
const float IS2K[]={3.133f,2.045f,1.481f,1.161f,0.971f,0.811f};
const float I02J[]={3.455f,1.944f,1.286f,0.969f,0.805f};
// Variante derselben Getriebefamilie: 1./2. Gang und Achse wie FXQ, laengerer 3. bis 5. Gang.
const float IVAR[]={3.769f,2.095f,1.281f,0.927f,0.740f};

struct Stat {
    long moving=0, engaged=0, digits=0, ok=0, wrong=0, rev=0, trans=0, stand=0;
    long wrongRun=0, wrongMax=0, transRun=0, transMax=0;
    int64_t firstMove=-1, firstDigit=-1;
    long ms=0, movingMs=0, engagedMs=0, okMs=0, digitMs=0, wrongMs=0, revMs=0, transMs=0, wrongMaxMs=0, transMaxMs=0;
    long wrongRunMs=0, transRunMs=0;
};

struct Sim {
    DriveState d;
    Box box;
    int64_t t=1000, standSince=0;
    float v=0, vPrev=0, n=800;
    float tau=30;          // Tempo ist gegenueber der Drehzahl um tau ms alt
    int period=100, jitter=15;
    float loss=0;          // Anteil verlorener Rahmen
    int dropLeft=0;
    uint32_t seed;
    Stat st;
    // blob: gespeichertes Profil einer frueheren Fahrt (nullptr = leeres Profil, allererste Fahrt)
    explicit Sim(const Box& b,float scale=1,uint32_t s=20261230u,const std::string* blob=nullptr):box(b),seed(s) {
        for (float& q:box.q) q*=scale;
        box.qr*=scale;
        if (blob) { const bool ok=d.importModel(*blob); assert(ok); (void)ok; }
        d.link(1,true,true);
    }
    float rnd() { seed=1664525u*seed+1013904223u; return (seed>>8)/16777216.f; }
    void feed(int truth) {
        const int dt=period+int((rnd()-.5f)*2*jitter);
        t+=dt;
        st.ms+=dt;
        bool lost=rnd()<loss;
        if (dropLeft>0) { --dropLeft; lost=true; }
        if (!lost) {
            float vm=v-(v-vPrev)*tau/float(dt)+.18f*(rnd()-.5f);
            if (v<=0) vm=0;
            vm=std::max(0.f,std::round(vm*100.f)/100.f);
            const float nm=std::max(0.f,std::round(n+20.f*(rnd()-.5f)));
            if (vm<.5f) { if (!standSince) standSince=t; } else standSince=0;
            d.onCan(t);
            d.onG2(t,nm,vm,1,false,standSince);
        }
        vPrev=v;
        const DriveView u=d.view(t);
        const int digit=u.gearKind==GK_GEAR ? u.gear : 0;
        assert(digit>=0 && digit<=5);
        assert(std::strcmp(u.glyph(),"R")!=0);            // nie ein R ohne echtes Signal
        const bool moving=v>=3;
        if (moving && st.firstMove<0) st.firstMove=t;
        if (digit && st.firstDigit<0) st.firstDigit=t;
        if (moving) { ++st.moving; st.movingMs+=dt; }
        if (digit) { ++st.digits; st.digitMs+=dt; }
        if (!moving && digit) ++st.stand;
        bool w=false, tr=false;
        if (truth>=1 && truth<=6) {
            ++st.engaged; st.engagedMs+=dt;
            if (digit==truth) { ++st.ok; st.okMs+=dt; }
            else if (digit) { w=true; ++st.wrong; st.wrongMs+=dt; }
        } else if (truth==REV) { if (digit) { ++st.rev; st.revMs+=dt; } }
        else if (digit) { tr=true; ++st.trans; st.transMs+=dt; }
        st.wrongRunMs=w ? st.wrongRunMs+dt : 0; st.wrongMaxMs=std::max(st.wrongMaxMs,st.wrongRunMs);
        st.transRunMs=tr ? st.transRunMs+dt : 0; st.transMaxMs=std::max(st.transMaxMs,st.transRunMs);
    }
    float q(int g) const { return g==REV ? box.qr : box.q[g]; }
    // ---- Fahrbausteine ----
    void stand(float sec,float idle=800) {
        v=0;
        for (int i=0;i<int(sec*10);++i) { n=idle+15*std::sin(i*.7f); feed(X); }
    }
    // Anfahren mit schleifender Kupplung bis zum Gleichlauf, dann eingekuppelt bis toV.
    void launch(int g,float toV,float acc=1.8f,float slipRpm=1500) {
        bool closed=false;
        while (v<toV) {
            v+=acc*3.6f*period/1000.f;
            const float sync=q(g)*v;
            if (!closed && sync>=slipRpm) closed=true;
            n=closed ? sync : slipRpm+60*std::sin(v);
            feed(closed ? g : (g==REV ? REV : X));
        }
    }
    void drive(int g,float toV,float acc) {
        const float step=std::fabs(acc)*3.6f*period/1000.f;
        while (std::fabs(v-toV)>step) {
            v+=v<toV ? step : -step;
            n=q(g)*v;
            feed(g);
        }
    }
    void cruise(int g,float sec,float wobble=.6f,float periodS=7) {
        const float v0=v;
        for (int i=0;i<int(sec*10);++i) {
            v=v0+wobble*std::sin(i*.1f*6.2832f/periodS);
            n=q(g)*v;
            feed(g);
        }
        v=v0;
    }
    // Kupplung treten: Drehzahl faellt frei, Tempo rollt aus; dann im neuen Gang einkuppeln.
    void shift(int g,float sec=.8f) {
        const float n0=n;
        const int steps=std::max(2,int(sec*10));
        for (int i=1;i<=steps;++i) {
            v=std::max(0.f,v-.3f*3.6f*period/1000.f);
            n=800+(n0-800)*std::exp(-i*period/1000.f/.7f);
            feed(X);
        }
        const float from=n;
        for (int i=1;i<=3;++i) {
            n=from+(q(g)*v-from)*i/3.f;
            feed(i==3 ? g : X);
        }
    }
    void coast(float sec,float rpm,float acc=-.3f) {
        for (int i=0;i<int(sec*10);++i) {
            v=std::max(0.f,v+acc*3.6f*period/1000.f);
            n+=(rpm-n)*.25f;
            feed(X);
        }
    }
    // Im Gang bis knapp ueber Leerlauf verzoegern, dann auskuppeln und bis zum Stand bremsen.
    void stop(int g,float dec=2.2f) {
        while (v>0 && q(g)*v>1000) { v-=dec*3.6f*period/1000.f; n=q(g)*std::max(0.f,v); feed(v>0 ? g : X); }
        while (v>0) { v=std::max(0.f,v-dec*3.6f*period/1000.f); n+=(800-n)*.3f; feed(X); }
        stand(2);
    }
    void upTo(int top,const float* at,float acc=1.6f) {       // 1 -> top mit Schaltpunkten at[g] (km/h)
        launch(1,at[1],acc+.4f);
        for (int g=2;g<=top;++g) { shift(g); drive(g,at[g],std::max(.5f,acc-.25f*g)); }
    }
    void row(const char* name) const {
        const auto c=const_cast<DriveState&>(d).gearCounters();
        std::printf("%s;%s;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%.1f;%d;%llu;%llu;%llu\n",name,box.name,
            st.movingMs/1000.,st.engagedMs/1000.,st.digitMs/1000.,
            st.movingMs ? 100.*st.digitMs/st.movingMs : 0.,st.engagedMs ? 100.*st.okMs/st.engagedMs : 0.,
            st.firstDigit<0 ? -1. : (st.firstDigit-st.firstMove)/1000.,
            st.wrongMs/1000.,st.wrongMaxMs/1000.,st.revMs/1000.,st.transMs/1000.,st.transMaxMs/1000.,
            const_cast<DriveState&>(d).view(t).profile,
            (unsigned long long)c.confirmed,(unsigned long long)c.refuted,(unsigned long long)c.steady);
    }
};
const float CITY[]={0,17,34,50,62,80};
const float LAND[]={0,20,40,62,82,100};

// Eine Stadtrunde: anfahren, bis top hochschalten, kurz halten, herunterschalten, anhalten.
void cityLap(Sim& s,int top,float hold=6) {
    s.upTo(top,CITY);
    s.cruise(top,hold);
    for (int g=top-1;g>=2;--g) { s.drive(g+1,CITY[g]-4,-1.2f); s.shift(g); }
    s.drive(2,14,-1.5f);
    s.stop(2);
}
void city(Sim& s,int laps,int top=3) {
    s.stand(3);
    for (int i=0;i<laps;++i) cityLap(s,i%3==2 ? std::min(4,s.box.n) : top,4+2*(i%3));
}
std::string warmBlob() {
    Sim s(FXQ);
    city(s,6,4);
    s.upTo(5,LAND); s.cruise(5,20); s.stop(5);
    assert(s.st.wrong==0 && s.d.view(s.t).profile==PF_OK);
    s.d.link(1,false,true);
    return s.d.exportModel();
}
int fails=0;
}  // namespace
// Alle Szenarien laufen durch, auch wenn eine Pruefung verletzt ist; der Prozess endet dann mit 1.
#define CHECK(c) do { if (!(c)) { std::printf("# FEHLER Zeile %d: %s\n",__LINE__,#c); ++fails; } } while (0)

int main() {
    std::puts("Szenario;Getriebe;bewegt_s;kraft_s;zahl_s;anteil_bewegt_%;richtig_kraft_%;erste_s;falsch_s;falsch_max_s;"
              "rueck_s;ueber_s;ueber_max_s;profil;bestaetigt;widerlegt;dauerband");
    const std::string blob=warmBlob();

    // ---- 1 Richtiges Getriebe, allererste Fahrt (leeres Profil) ----
    {
        Sim s(FXQ); city(s,12); s.row("Stadt erste Fahrt");
        CHECK(s.st.wrong==0 && s.st.rev==0 && s.st.stand==0 && s.d.view(s.t).profile==PF_OK);
        CHECK(s.st.firstDigit>=0 && s.st.firstDigit-s.st.firstMove<25000);
    }
    {
        Sim s(FXQ); s.stand(3);
        for (int i=0;i<4;++i) {
            s.upTo(5,LAND); s.cruise(5,90,1.5f,11); s.drive(5,78,-.8f); s.shift(4); s.cruise(4,25,1.f);
            s.drive(4,60,-1); s.shift(3); s.cruise(3,15); s.drive(3,40,-1.2f); s.shift(2); s.stop(2);
        }
        s.row("Land erste Fahrt");
        CHECK(s.st.wrong==0 && s.d.view(s.t).profile==PF_OK);
    }
    // ---- 2 Autobahn: die Zahl bleibt stehen ----
    for (int flat=0;flat<2;++flat) {
        Sim s(FXQ,1,7,&blob); s.stand(3);
        const float at[]={0,22,45,75,105,130};
        s.upTo(5,at);
        const long before=s.st.digits;
        long gapsInCruise=0, run=0, longest=0;
        // 40 min im 5. Gang; flat = Tempomat ohne jede Tempoaenderung.
        for (int i=0;i<24000;++i) {
            s.v=130+(flat ? 0.f : .8f*std::sin(i*.1f*6.2832f/23));
            s.n=s.q(5)*s.v; s.feed(5);
            const bool digit=s.d.view(s.t).gear==5;
            gapsInCruise+=!digit; run=digit ? run+1 : 0; longest=std::max(longest,run);
        }
        s.row(flat ? "Autobahn 40 min Tempomat" : "Autobahn 40 min");
        CHECK(s.st.wrong==0 && s.st.digits-before>=23900 && gapsInCruise<100);
        CHECK(longest>=18000);   // mehr als 30 min ununterbrochen dieselbe Zahl
    }
    // ---- 3 Update / Neustart mitten in der Gleichfahrt ----
    {
        Sim s(FXQ,1,7,&blob); s.v=s.vPrev=120; s.n=s.q(5)*120;
        const int64_t t0=s.t;
        s.st.firstMove=t0;
        for (int i=0;i<600;++i) { s.n=s.q(5)*s.v; s.feed(5); }
        s.row("Neustart in Gleichfahrt, Profil bekannt");
        CHECK(s.st.wrong==0 && s.st.firstDigit>=0 && s.st.firstDigit-t0<=6500);
    }
    {
        Sim s(FXQ); s.v=s.vPrev=120; s.n=s.q(5)*120;
        for (int i=0;i<3000;++i) { s.v=120+.7f*std::sin(i*.03f); s.n=s.q(5)*s.v; s.feed(5); }
        const long digitsCruise=s.st.digits;
        s.drive(5,70,-1.2f); s.shift(3); s.drive(3,35,-1.5f); s.shift(2); s.stop(2);
        const int64_t relaunch=s.t;
        s.upTo(4,CITY); s.cruise(4,20);
        s.row("Update in Gleichfahrt, Profil leer");
        // Ein einzelnes Band bestaetigt nichts: 5 min Strich, bis das Fahrzeug ein zweites Band zeigt.
        CHECK(s.st.wrong==0 && digitsCruise==0 && s.st.firstDigit>0);
        std::printf("#   erste Zahl %.1f s nach Beginn des Abbremsens bzw. %.1f s vor/nach dem naechsten Anfahren\n",
            (s.st.firstDigit-(s.st.firstMove+300000))/1000.,(s.st.firstDigit-relaunch)/1000.);
    }
    // ---- 4 Fremde Getriebe ----
    {
        // Astras Gegenprobe woertlich: nur der fremde 5. Gang, 180 Proben, leeres Profil.
        Sim s(GEGEN); s.v=s.vPrev=70; s.n=s.q(5)*70;
        for (int i=0;i<1800;++i) { s.v=70+std::min(i,40)*.2f+.5f*std::sin(i*.05f); s.n=s.q(5)*s.v; s.feed(5); }
        s.row("Gegenbeispiel nur 5. Gang 3 min");
        CHECK(s.st.digits==0);
    }
    const Box boxes[]={GEGEN,
        fromRatios("Variante 1./2. wie FXQ",5,IVAR,3.182f,4.533f,1.964f),
        fromRatios("Synthetisch A 5-Gang",5,I020,3.167f,3.667f,1.80f),
        fromRatios("Synthetisch B 5-Gang",5,I02J,3.167f,4.250f,1.93f),
        fromRatios("Synthetisch C 5-Gang",5,IMX5,3.758f,4.100f,1.83f),
        fromRatios("Synthetisch D 6-Gang",6,IS2K,2.800f,4.756f,1.93f)};
    for (const Box& b:boxes) {
        Sim s(b); s.stand(3);
        const int n=b.n;
        for (int i=0;i<10;++i) {
            cityLap(s,i%2 ? std::min(4,n) : 3);
            if (i%3==2) {
                // Rangieren rueckwaerts und Landstrasse bis in den hoechsten Gang
                s.launch(REV,13,1.2f); s.cruise(REV,2,.8f,2); s.stop(REV);
                const float at[]={0,20,40,62,82,100,118};
                s.upTo(n,at); s.cruise(n,40,1.2f,9);
                for (int g=n-1;g>=2;--g) { s.drive(g+1,at[g]-6,-1.f); s.shift(g); }
                s.stop(2);
            }
        }
        s.row("Stadt+Land erste Fahrt");
        const DriveView v=s.d.view(s.t);
        CHECK(v.profile==PF_NO && s.st.rev==0);
        // Bei fremdem Getriebe steht eine falsche Zahl hoechstens bis zur ersten widersprechenden Beobachtung.
        CHECK(s.st.wrongMaxMs<=20000 && s.st.wrongMs<=30000);
        CHECK(s.st.ok*3>=s.st.engaged);    // die gelernte Rangfolge liefert danach richtige Zahlen
    }
    {
        // Gegenbeispiel zweite Fahrt mit gespeicherter Leiter: sofort richtige Rangzahlen, nie die 4 im 5.
        Sim a(GEGEN); city(a,6,4); const float at[]={0,20,40,62,82,100}; a.upTo(5,at); a.cruise(5,30); a.stop(5);
        a.d.link(1,false,true);
        const std::string learned=a.d.exportModel();
        Sim s(GEGEN,1,7,&learned);
        s.stand(3); s.upTo(5,at); s.cruise(5,600,1.f,13); s.stop(5);
        s.row("Gegenbeispiel zweite Fahrt");
        CHECK(s.st.wrong==0 && s.st.ok*10>=s.st.engaged*8);
    }
    // ---- 5 Gaenge ueberspringen, Anfahren im 2. ----
    for (int cold=0;cold<2;++cold) {
        Sim s(FXQ,1,7,cold ? nullptr : &blob); s.stand(2);
        for (int i=0;i<4;++i) {
            s.launch(1,24,2.2f); s.shift(3,1.f); s.drive(3,70,1.2f); s.shift(5); s.drive(5,95,.7f); s.cruise(5,15);
            s.drive(5,80,-1); s.shift(3); s.drive(3,45,-1.2f); s.cruise(3,8); s.stop(3);
        }
        s.row(cold ? "1->3 und 5->3, erste Fahrt" : "1->3 und 5->3, Profil bekannt");
        CHECK(s.st.wrong==0);
    }
    for (int cold=0;cold<2;++cold) {
        Sim s(FXQ,1,7,cold ? nullptr : &blob); s.stand(2);
        for (int i=0;i<4;++i) {
            s.launch(2,30,1.4f,1700); s.shift(3); s.drive(3,52,1.f); s.cruise(3,10); s.drive(3,30,-1.2f);
            s.shift(2); s.stop(2);
        }
        s.row(cold ? "Anfahren im 2., erste Fahrt" : "Anfahren im 2., Profil bekannt");
        CHECK(s.st.wrong==0 && s.st.digits>0);
    }
    // ---- 6 Rueckwaerts ohne Signal ----
    {
        Sim s(FXQ,1,7,&blob); s.stand(2);
        for (int i=0;i<200;++i) {
            const float slip=1300+900*s.rnd(), top=11+17*s.rnd();
            s.launch(REV,top,.8f+1.2f*s.rnd(),slip); s.cruise(REV,1+2*s.rnd(),.8f,2); s.stop(REV,1.5f);
        }
        s.row("200 Rueckwaertsfahrten, Profil bekannt");
        CHECK(s.st.digits==0);
    }
    for (int one=0;one<2;++one) {
        // Belastung wie direction.cpp: Kupplung schleift mit festem Anteil, Drehzahl proportional zum Tempo.
        // one=1 schaltet die im Release abgeschaltete "1 beim Anfahren" ein und misst deren Preis.
        long digits=0, samples=0, trips=0;
        uint32_t seed=99;
        auto rnd=[&]{ seed=1664525u*seed+1013904223u; return (seed>>8)/16777216.f; };
        for (int i=0;i<2000;++i) {
            Sim s(FXQ,1,1000u+i,&blob);
            if (one) { DriveCfg c=s.d.config(); c.launchOne=true; s.d.configure(c); }
            const float k=.94f+.12f*rnd(), top=12+17*rnd(), slip=.05f+.21f*rnd();
            for (int j=0;j<160;++j) {
                s.v=top*(1-std::cos(j*6.283185307f/159.f))*.5f;
                s.n=std::max(850.f,s.v*122.38f*k*(j<55 ? 1.f/(1.f-slip) : 1.f));
                s.feed(REV);
            }
            digits+=s.st.digits; samples+=s.st.moving; trips+=s.st.digits>0;
        }
        std::printf("# Rueckwaerts-Belastung 2000 Fahrten, Profil bekannt, proportionaler Schlupf 5-26 %%, "
                    "1 beim Anfahren %s: %ld Proben, %ld mit Ziffer in %ld Fahrten\n",one ? "EIN (nur Test)" : "aus (Release)",
                    samples,digits,trips);
        if (!one) CHECK(digits==0);
        else CHECK(digits>0);   // belegt die Grenze, wegen der die Option im Release aus ist
    }
    for (int one=0;one<2;++one) {
        // Nutzen der Option: wie lange stuende die 1 je Anfahren? (Stadt, Profil bekannt)
        Sim s(FXQ,1,7,&blob);
        if (one) { DriveCfg c=s.d.config(); c.launchOne=true; s.d.configure(c); }
        city(s,12);
        s.row(one ? "Stadt Profil bekannt, 1 beim Anfahren EIN (nur Test)" : "Stadt Profil bekannt (Release)");
        const auto c=s.d.gearCounters();
        std::printf("#   Proben mit 1: %llu, mit 2: %llu, mit 3: %llu\n",(unsigned long long)c.shown[0],
            (unsigned long long)c.shown[1],(unsigned long long)c.shown[2]);
        CHECK(s.st.wrong==0);
    }
    // ---- 7 Kupplung, Rollen, Leerlauf ----
    {
        Sim s(FXQ,1,7,&blob); s.stand(2);
        for (int i=0;i<6;++i) {
            s.upTo(4,CITY); s.cruise(4,5);
            s.coast(8,800+60*i); s.shift(3); s.cruise(3,4);
            s.coast(6,1150+40*i,.15f);            // bergab im Leerlauf, erhoehte Leerlaufdrehzahl
            s.coast(5,2500); s.coast(4,900);      // Zwischengas, dann wieder Leerlauf
            s.shift(2); s.stop(2);
            s.stand(4,900+500*(i%2));             // Gas im Stand
        }
        s.row("Kupplung, Rollen, Leerlauf");
        CHECK(s.st.wrong==0 && s.st.stand==0 && s.st.transMaxMs<=1500);
    }
    {
        // Bergab im Leerlauf genau durch die Tempi, bei denen Leerlauf zu einem Gang passt.
        Sim s(FXQ,1,7,&blob); s.v=s.vPrev=45; s.n=1200;
        for (int j=0;j<8;++j) {
            for (int i=0;i<300;++i) { s.v=std::max(12.f,45-.11f*i); s.n=1100+50*j+10*std::sin(i*.3f); s.feed(X); }
        }
        s.row("Bergab im Leerlauf 1100-1450 U/min");
        CHECK(s.st.digits==0);
    }
    // ---- 8 Signalluecken und langsamer Takt ----
    for (int mode=0;mode<4;++mode) {
        Sim s(FXQ,1,7,&blob); s.stand(2);
        if (mode==0) s.loss=.10f;
        if (mode==1) { s.period=150; s.loss=.10f; }
        if (mode==2) s.loss=.03f;
        if (mode==3) { s.period=300; s.jitter=30; }
        for (int i=0;i<4;++i) {
            if (mode==2) s.dropLeft=9;            // 1-s-Aussetzer
            cityLap(s,4);
            s.upTo(5,LAND); if (mode==2) s.dropLeft=12; s.cruise(5,60,1.f,9); s.stop(5);
        }
        const char* name[]={"10 % Rahmenverlust bei 100 ms","10 % Rahmenverlust bei 150 ms",
            "Aussetzer 1 s","Takt 300 ms"};
        s.row(name[mode]);
        CHECK(s.st.wrong==0);
        if (mode<3) CHECK(s.st.ok*2>=s.st.engaged);
    }
    // ---- 9 Reifen / Massstab, Zeitversatz ----
    for (float scale:{.97f,1.03f}) {
        Sim s(FXQ,scale); city(s,10,4); s.upTo(5,LAND); s.cruise(5,60); s.stop(5);
        s.row(scale<1 ? "Massstab -3 %, erste Fahrt" : "Massstab +3 %, erste Fahrt");
        CHECK(s.st.wrong==0 && s.d.view(s.t).profile==PF_OK);
    }
    for (float tau:{0.f,60.f,100.f}) {
        Sim s(FXQ); s.tau=tau; city(s,10,4); s.upTo(5,LAND); s.cruise(5,60); s.stop(5);
        s.row(tau==0 ? "Zeitversatz 0 ms" : tau==60 ? "Zeitversatz 60 ms" : "Zeitversatz 100 ms");
        CHECK(s.st.wrong==0);
    }
    // ---- 10 Stand ----
    {
        Sim s(FXQ,1,7,&blob);
        for (int i=0;i<10;++i) s.stand(6,800+300*i);
        s.row("Leerlauf und Gas im Stand");
        CHECK(s.st.digits==0);
    }
    // ---- 11 Speicherformat und Summenzaehler ----
    {
        Sim s(FXQ,1,7,&blob); city(s,3);
        const auto before=s.d.gearTotals();
        s.d.link(1,false,true);
        const std::string out=s.d.exportModel();
        CHECK(out.size()<=512);
        Sim r(FXQ); r.d.link(1,false,true);
        CHECK(r.d.importModel(out) && !r.d.importModel(out.substr(1)));
        const auto after=r.d.gearTotals();
        CHECK(after.g2==before.g2 && after.dash==before.dash && after.shown[1]==before.shown[1] &&
               after.confirmed==before.confirmed && before.confirmed>=1);
        CHECK(r.d.view(1).profile==PF_OK);
        std::string old=out; old[3]='2';     // R2-Format 2212 wird abgelehnt
        CHECK(!r.d.importModel(old));
        std::printf("# Speicherformat 2213: %zu Bytes; Summen g2=%llu zahl2=%llu strich=%llu bestaetigt=%llu\n",out.size(),
            (unsigned long long)after.g2,(unsigned long long)after.shown[1],(unsigned long long)after.dash,
            (unsigned long long)after.confirmed);
    }
    if (fails) { std::printf("FEHLER struktur: %d Pruefungen verletzt\n",fails); return 1; }
    std::puts("OK struktur: Profil bestaetigt/widerlegt, Rangfolge, Dauerband, Luecken, Rueckwaerts, Speicher");
}
