// Synthetische Gegenproben. Ein einzelnes gleichbleibendes Verhaeltnis beweist die Gangnummer nicht.
// R3 ersetzt die 30-s-Frist (Zahl verschwand auch beim richtigen Getriebe) durch die Strukturbestaetigung:
// vor der Bestaetigung gar keine Zahl, danach bleibt sie stehen. Ausfuehrliche Szenarien: struktur.cpp.
#include "drive.h"
#include "bestaetigt.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace k706;
int main() {
    // Leeres Profil, ein einziges Band (auch exakt auf einem FXQ-Platz): nie eine Zahl, auch nicht kurz.
    for(float q: {39.4477f,53.3499f,31.25f,44.7f,62.f}) {
        DriveState d;d.configure({});d.link(1,true,true);
        int digits=0;int64_t t=1000;
        for(int i=0;i<1000;++i,t+=100){
            float v=70+std::min(i,40)*.2f;
            d.onG2(t,q*v,v,1,false,0);
            digits+=d.view(t).gearKind==GK_GEAR;
        }
        // Auf einem FXQ-Platz bleibt das Profil offen; daneben (44,7 / 62) ist es sofort widerlegt.
        const bool onProfile=q==39.4477f || q==53.3499f || q==31.25f;
        assert(digits==0 && d.view(t).profile==(onProfile ? PF_OPEN : PF_NO));
        // Neuverbindung, Luecke und Stand aendern daran nichts.
        d.link(2,true,true);
        d.onG2(t,800,0,1,false,t);t+=100;
        for(int i=0;i<100;++i,t+=100){float v=70+i*.1f;d.onG2(t,q*v,v,1,false,0);assert(d.view(t).gearKind!=GK_GEAR);}
        printf("foreign q=%.4f: 0 Ziffern in 100 s Einzelband, auch nach Neuverbindung/Stand\n",q);
    }
    // Bestaetigtes Profil: die Zahl kommt und BLEIBT (35 min Gleichfahrt mit leichtem Schwanken).
    DriveState d;
    {const bool ok=d.importModel(confirmedBlob());assert(ok);(void)ok;}
    d.link(1,true,true);
    int64_t t=1000;
    for(int i=0;i<20;++i){float v=70+i*.2f;d.onG2(t+=100,v*31.25f,v,1,false,0);}
    assert(!std::strcmp(d.view(t).glyph(),"5"));
    int shown=0;
    for(int i=0;i<21000;++i){float v=74+.5f*std::sin(i*.02f);d.onG2(t+=100,v*31.25f,v,1,false,0);shown+=d.view(t).gear==5;}
    assert(shown==21000);
    int64_t next;d.view(t,&next);assert(next==701);
    assert(d.view(t+701).gearKind!=GK_GEAR);
    d.onBody1(t+800,true);assert(d.view(t+800).hand==DS_ON);assert(d.view(t+10801).hand==DS_UNK);
    puts("OK foreign: Einzelband ohne Zahl, bestaetigte Zahl bleibt 35 min, Datenalter, Handbremse");
}
