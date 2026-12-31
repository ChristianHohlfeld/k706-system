// R-Anzeige aus der echten MCU-Meldung 0x28: bleibt, solange der Rueckwaertsgang eingelegt ist, und haengt nicht.
// Synthetisch, C++17. Zeiten sind Empfangszeiten in ms, Abfragetakt 120 ms.
#include "drive.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <algorithm>

using namespace k706;
namespace {
constexpr float QR=122.4f, Q1=144.97f, Q2=80.59f, Q3=53.35f;
struct Car {
    DriveState d; int64_t t=1000;
    Car() { d.link(1,true,true); stand(2400); }
    bool r() { return !std::strcmp(d.view(t).glyph(),"R"); }
    bool digit() { const char* g=d.view(t).glyph(); return g[0]>='1' && g[0]<='5'; }
    void g2(float v,float rpm) { t+=120; d.onCan(t); d.onG2(t,rpm,v,1,false,v<.5f ? t-500 : 0); }
    void stand(int ms) { for(int i=0;i<ms;i+=120) g2(0,820); }
    // Fahrt mit Kraftschluss im Verhaeltnis q von v0 auf v1; repeat>0 wiederholt die 1 alle repeat ms.
    // Liefert, ob in JEDEM Schritt R stand.
    bool drive(float q,float v0,float v1,int ms,int repeat=0) {
        bool all=true;
        for(int i=0;i<ms;i+=120) {
            const float v=v0+(v1-v0)*float(i)/float(ms);
            g2(v,std::max(820.f,v*q));
            if (repeat && i%repeat==0) d.onMcuReverse(t,1);
            all&=r();
        }
        return all;
    }
};
}

int main() {
    // 1. Nur die Flanke (reines Aenderungssignal): R ab der Meldung, im Stand, in 20 s Rueckwaertsfahrt,
    //    ueber einen Halt hinweg und beim Weiterrangieren. Die echte AUS-Meldung beendet es sofort.
    for(int repeat:{0,480,120}) {
        Car c; assert(!c.r());
        c.d.onMcuReverse(c.t,1); assert(c.r());
        c.stand(2000); assert(c.r());
        assert(c.drive(QR,0,9,6000,repeat));
        assert(c.drive(QR,9,9,14000,repeat));
        assert(c.drive(QR,9,0,3000,repeat));
        c.stand(5000); assert(c.r());                      // Halt mit eingelegtem Rueckwaertsgang
        assert(c.drive(QR,0,7,5000,repeat));               // weiter rueckwaerts
        c.stand(1200); assert(c.r());
        c.d.onMcuReverse(c.t,0); assert(!c.r());           // AUS: sofort weg
        c.stand(600); assert(!c.r());
        c.drive(Q1,0,25,5000); c.drive(Q2,25,40,5000);
        assert(!c.r());
    }
    // 2. Verlorene AUS-Meldung: Vorwaertsfahrt im 2. Gang ab 18 km/h widerlegt das R mit der ersten Probe,
    //    es kommt bei langsamer Fahrt nicht zurueck, und danach kann wieder eine Zahl erscheinen.
    {
        Car c; c.d.onMcuReverse(c.t,1); c.stand(1200);
        assert(c.drive(QR,0,8,4000)); c.drive(QR,8,0,2000); c.stand(2400);
        assert(c.r());                                     // AUS ging verloren, R steht noch
        c.drive(Q1,0,24,4000);                             // 1. Gang ist von R nicht zu unterscheiden: R bleibt (Grenze)
        assert(c.r());
        c.g2(24,24*Q2); c.g2(24.3f,24.3f*Q2);              // 2. Gang, 24 km/h
        assert(!c.r());
        c.drive(Q2,24,40,6000); c.drive(Q3,40,55,6000);
        assert(!c.r() && c.digit());                       // Zahl wieder moeglich
        c.drive(Q3,55,12,8000);                            // langsam werden: R kommt nicht zurueck
        assert(!c.r());
        c.drive(Q1,12,0,2000); c.stand(2400); assert(!c.r());
        // Nach dem Halt ist das alte EIN vergessen: das naechste EIN ist wieder eine Flanke.
        c.d.onMcuReverse(c.t,1); assert(c.r());
        assert(c.drive(QR,0,6,4000));
        c.d.onMcuReverse(c.t,0); assert(!c.r());
    }
    // 3. EIN mitten in bestaetigter Vorwaertsfahrt (Stoerung): kein R, auch nicht spaeter in derselben Fahrt.
    {
        Car c; c.d.onMcuReverse(c.t,0);
        c.drive(Q1,0,22,4000); c.drive(Q2,22,40,6000); c.drive(Q3,40,60,6000);
        assert(c.digit());
        c.d.onMcuReverse(c.t,1);
        assert(!c.r());
        c.drive(Q3,60,62,3000);
        assert(!c.r());
    }
    // 4. Defekte Dauer-1 (alle 300 ms) in Vorwaertsfahrt: R verschwindet ab dem 2. Gang und bleibt weg.
    {
        Car c; c.d.onMcuReverse(c.t,1); c.stand(1200);
        c.drive(Q1,0,22,4000,300); c.drive(Q2,22,40,6000,300);
        assert(!c.r());
        c.drive(Q3,40,60,8000,300); c.drive(Q3,60,14,8000,300);
        assert(!c.r());
    }
    // 5. Zuendung aus und neue Verbindung loeschen das R.
    {
        Car c; c.d.onMcuReverse(c.t,1); assert(c.r());
        c.d.link(2,true,true); assert(!c.r());
        c.d.onMcuReverse(c.t,1); assert(c.r());
        c.d.link(2,true,false); assert(!c.r());
    }
    std::puts("OK rhalt: R bleibt bis AUS (Flanke, 480 ms, 120 ms; Halt, Weiterrangieren), verlorenes AUS endet im 2. Gang ab 18 km/h, Stoer-EIN und Dauer-1 zeigen kein R");
}
