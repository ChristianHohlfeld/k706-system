// Unabhängiger Blackbox-Test, C++17. Keine aufgezeichneten Fahrten.
// Nur t, n, v und einmal R=0 erreichen das Prüfobjekt. Die Wahrheit wird
// ausschließlich NACH view() für die Auswertung benutzt. 1 Zeile = ein
// zusammenhängendes Szenario, 1 Probe = 100 ms. Keine Renderer-Zwischenbilder.
// Mit altem/neuem drive.cpp kompilieren, keine Änderungen am Testtreiber.
// Gezählt wird jede Ziffer, auch eine eventuell unsichere Altanzeige.
// K = Kraftschluss in Gang 1..5. T = Übergang inkl. Anfahren/Schleifen.
// O = getrenntes Rollen. S = Stillstand. Nur 1..5 sind hier korrekte Ziffern.
// Ziffern unter T/O/S separat ausweisen. Bei T ist im ersten Sample ggf.
// noch kein messbarer Hinweis auf den Beginn des Übergangs vorhanden.
// Falschrate_K_Anzeige = falsche / (richtige + falsche) bei Kraftschluss.
// Abdeckung_K = (richtige + falsche) / alle Kraftschlussproben.
// Phantomrate_TO = Ziffern in T und O / alle Proben in T und O.
// Falschrate_gesamt_Anzeige enthält auch alle Phantomziffern (T/O/S).
// Die beiden letzten Paare beweisen Grenzen der Beobachtbarkeit und sind
// absichtlich separat. Keine Statistik über echte Fahrten oder Getriebe.
#include "drive.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {
enum Truth { O=0, T=6, S=7 };
struct Count {
    int got=0, wrong=0, miss=0, n[8]{}, shown[8]{};
    void see(int truth, int digit) {
        ++n[truth];
        if (digit) ++shown[truth];
        if (truth>=1 && truth<=5) {
            if (!digit) ++miss;
            else if (digit==truth) ++got;
            else ++wrong;
        }
    }
    static void pct(int a,int b) {
        if (b) std::printf(",%.4f",100.*a/b);
        else std::printf(",NA");
    }
    void report(const char* label) const {
        int k=got+wrong+miss, digits=got+wrong;
        int po=shown[T]+shown[O], all=digits+po+shown[S];
        if (k!=n[1]+n[2]+n[3]+n[4]+n[5]) std::abort();
        std::printf("%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",label,
            k,got,wrong,miss,digits,n[T],shown[T],n[O],shown[O],n[S],shown[S],all,all-got);
        pct(wrong,digits); pct(digits,k); pct(po,n[T]+n[O]); pct(all-got,all);
        for (int i=1;i<=5;++i) std::printf(",%d,%d",n[i],shown[i]);
        std::puts("");
    }
};

// Den mutmaßlichen Mustern ähnliche, bewusst eigenständig definierte Zahlen.
// Weder diese Konstanten noch die simulierte Fahrzeugphase werden dem
// Klassifikator übergeben. Die Multiplikatoren sind reine Sensitivitätsfälle.
// Differenzen der Instrumentenskalierung können das gesamte Muster verschieben.
constexpr double model[6]={0.,145.9,81.1,53.8,39.7,31.25};
struct Rig {
    k706::DriveState car;
    int64_t t=10000;
    uint32_t seed=1;
    double factor,noise,lag,v=0.,n=790.;
    Count cnt;
    Rig(double scale, double amplitude, double speedLag, uint32_t start):
        seed(start),factor(scale),noise(amplitude),lag(speedLag) {
        car.link(1,true,true);
        car.onMcuReverse(t,0);
    }
    // Drei beschränkte Gleichverteilungen, kleine Abweichungen sind häufiger.
    double err() {
        double x=0;
        for (int i=0;i<3;++i) {
            seed=1664525u*seed+1013904223u;
            x+=double(seed>>8)/16777216.;
        }
        return (x-1.5)/1.5;
    }
    void send(double speed,double rpm,int truth) {
        t+=100;
        // lag = 0..1 Perioden Zeitversatz des Tempos gegenüber n.
        const double readV=speed+(v-speed)*lag+(speed>0 ? noise*.12*err():0.);
        const double readN=rpm+noise*14.*err();
        v=speed; n=rpm;
        car.onCan(t);
        car.onG2(t,float(std::round(readN)),float(std::round(readV*100.)/100.),1,false,0);
        const auto snapshot=car.view(t);
        const int digit=snapshot.gearKind==k706::GK_GEAR ? snapshot.gear : 0;
        if (snapshot.gearKind==k706::GK_REVERSE || digit<0 || digit>5 ||
            (snapshot.gearKind==k706::GK_GEAR && digit==0)) std::abort();
        cnt.see(truth,digit);
    }
    void report(const char* label) { cnt.report(label); cnt=Count{}; }
    void lock(int gear, double endSpeed, int ticks) {
        const double start=v;
        for (int i=1;i<=ticks;++i) {
            const double speed=start+(endSpeed-start)*i/ticks;
            send(speed,speed*factor*model[gear],gear);
        }
    }
    void shift(int into,int ticks) {
        const double old=n, speed=v;
        for (int i=1;i<=ticks;++i) {
            const double u=double(i)/ticks;
            const double x=speed-.04*i;
            // Die Enddrehzahl wird beim letzten offenen Sample nahezu erreicht.
            send(x,old+(x*factor*model[into]-old)*u*u*(3.-2.*u),T);
        }
    }
    void launch() {
        for(int i=0;i<24;++i) send(0,790,S);
        for(int i=1;i<=8;++i) send(0,790+106*i,S);
        for(int i=1;i<=19;++i) send(i*.56,1660+100*std::sin(i*.15),T);
    }
    void coast() {
        const double old=n;
        for (int i=1;i<=12;++i) send(v-.12,old+(790-old)*i/12,T);
        const double start=v;
        for (int i=1;i<40;++i) send(start*(40-i)/40.,790,O);
        for (int i=0;i<22;++i) send(0,790,S);
    }
    // Ca. 2 Minuten je Runde, moderates Anfahren, 1->2->3->4->5,
    // anschließende Verzögerung bis zurück in den zweiten Gang.
    void lap(int j) {
        const int dt=j%4;
        launch();
        lock(1,21+dt,29); lock(1,24+dt,18); shift(2,7+dt);
        lock(2,43+dt,54); lock(2,47,24); shift(3,6+dt);
        lock(3,64,78); lock(3,61,24); shift(4,8);
        lock(4,81,104); lock(4,86,47); shift(5,6);
        lock(5,104,161); lock(5,102,45); lock(5,102,61);
        lock(5,79,107); shift(4,8+dt); lock(4,60,78);
        shift(3,6+dt); lock(3,42,60); shift(2,9); lock(2,18,79);
        coast();
    }
    // Warm bewertete Sequenzen starten nach fünf vollständigen Lernrunden.
    void warm() { for(int i=0;i<5;++i) lap(i); cnt=Count{}; }
    // Start innerhalb einer Fahrt, zunächst nur 4/5. Keine Wahrheit als Anker.
    void partial() {
        for(int i=0;i<4;++i) {
            lock(4,83,115); shift(5,7); lock(5,102,148);
            lock(5,85,110); shift(4,9); lock(4,68,101);
        }
    }
};
}

int main() {
    std::puts("Szenario,K,K_richtig,K_falsch,K_leer,K_Ziffern,T,T_Ziffern,O,O_Ziffern,S,S_Ziffern,alle_Ziffern,alle_falsch,Falschrate_K_Anzeige_pct,Abdeckung_K_pct,Phantomrate_TO_pct,Falschrate_gesamt_Anzeige_pct,G1,G1_Anzeige,G2,G2_Anzeige,G3,G3_Anzeige,G4,G4_Anzeige,G5,G5_Anzeige");
    struct Env { double scale,noise,lag; const char *cold,*warm; };
    const Env env[]={
        {1.,1.,0.,"normal_kalt","normal_warm"},
        {.96,1.,0.,"minus4_kalt","minus4_warm"},
        {1.045,1.,0.,"plus4_5_kalt","plus4_5_warm"},
        {1.,1.,1.,"versatz100ms_kalt","versatz100ms_warm"},
        {1.,4.,.5,"rauschen4x_versatz50ms_kalt","rauschen4x_versatz50ms_warm"},
    };
    for(const auto& e:env) {
        Rig a(e.scale,e.noise,e.lag,321);
        for(int j=0;j<5;++j) a.lap(j);
        a.report(e.cold);
        for(int j=5;j<10;++j) a.lap(j);
        a.report(e.warm);
    }
    {
        Rig a(1,1,0,9); a.v=68;
        a.partial(); a.report("kalt_nur_4_5");
        a.warm();
        // 2->4, 4->2. Aus der Zahl der Wechsel folgt keine Gangnummer.
        for(int i=0;i<4;++i) {
            a.launch(); a.lock(1,27,54); a.shift(2,8); a.lock(2,49,71);
            a.shift(4,11); a.lock(4,67,108); a.lock(4,48,68);
            a.shift(2,11); a.lock(2,18,91); a.coast();
        }
        a.report("warm_2_4_2");
    }
    {
        Rig a(1,1,0,17); a.warm();
        // Schleichfahrt mit absichtlich schleifender Kupplung, dann Stand.
        for(int j=0;j<7;++j) {
            a.launch();
            for(int i=0;i<36;++i) a.send(10.64-.09*i,1900.-i*12,T);
            a.coast();
        }
        a.report("warm_schleifen");
    }
    {
        Rig a(1,1,0,81); a.warm(); a.factor=1.04;
        for(int i=0;i<5;++i) a.lap(i);
        a.report("sprung_skala_plus4");
    }
    // Zwei getrennte, jeweils beobachtungsgleiche Paare. Das erste Paar
    // beginnt ohne Vorkenntnis. Bei gleichem v und n kann das beobachtete
    // Verhältnis im anderen Getriebe an einer anderen Stelle stehen. Das
    // zweite Paar beginnt nach denselben fünf Runden mit Kraftschluss,
    // bei O bleiben n und v durch eine passend gewählte freie Drehzahl
    // und Ausrollen trotz getrennter Kupplung identisch. Nur das Label wechselt.
    for(int k=0;k<2;++k) {
        Rig a(1,1,0,5); a.v=52.;
        for(int i=0;i<180;++i) {
            const double v=52.+7.*std::sin(i*.025);
            a.send(v,v*model[4],k==0 ? 4 : 5);
        }
        a.report(k==0 ? "grenze_a1_nur_4" : "grenze_a2_fremder_5");
    }
    for(int k=0;k<2;++k) {
        Rig a(1,1,0,5); a.warm(); a.launch(); a.lock(1,24,44); a.shift(2,8);
        a.lock(2,39,50); a.shift(3,7); a.lock(3,56,94); a.cnt=Count{};
        for(int i=0;i<50;++i) {
            const double v=56.-.055*i;
            a.send(v,v*model[3],k==0 ? 3 : int(O));
        }
        a.report(k==0 ? "grenze_b1_geschlossen" : "grenze_b2_freilauf");
    }
    return 0;
}
