// Zielgerichtete Grenzfälle, C++17. Zeitwerte sind Empfangszeiten in ms.
#include "drive.h"
#include "model_store.h"
#include <cassert>
#include <cstdio>
#include <cstring>

using namespace k706;
namespace {
constexpr float q[6]={0,146,81,54,40,31.25f};
struct Trip {
    DriveState d;
    int64_t t=500;
    int session=1;
    DriveView val() { return d.view(t); }
    void start(bool off=true) {
        d.link(1,true,true);
        if (off) d.onMcuReverse(t,0);
    }
    DriveView pair(float v,float rpm,int ms=100) {
        t+=ms;
        d.onCan(t); d.onG2(t,rpm,v,session,false,0);
        auto u=val();
        assert(u.brake==BK_NONE && u.pedal==DS_UNK && u.pedalAt==0 && u.decel==DS_UNK);
        assert(!u.held && !u.unsure() && u.gearKind!=GK_COAST);
        assert(u.inferred==(u.gearKind==GK_GEAR));
        assert(std::strcmp(u.glyph(),"N")!=0);
        return u;
    }
    void segment(int g,float v,float step=.25f,int count=14,float scale=1) {
        for(int i=0;i<count;++i) {
            pair(v,v*q[g]*scale);
            v+=step;
        }
    }
    void learn(int g,float scale=1) {
        pair(0,800); pair(0,800); // bestätigter Stillstand trennt zwei Besuche
        if (g==1) {
            for(int j=0;j<20;++j) {
                const float speed=12+.4f*j;
                d.onLongitudinal(t+100,1.11111f);
                pair(speed,q[1]*speed*scale);
            }
        } else segment(g,11+g*7,.24f,18,scale);
    }
    void cycle(float scale=1) { for(int i=1;i<=5;++i) learn(i,scale); }
    void warm(const std::string& blob) {
        assert(d.importModel(blob)); start();
        assert(val().ready && val().gear==0);
    }
};
}
int main() {
    float out[5];
    assert(driveMidsParse("147.1,81.9,54.2,40.2,31.6",out));
    assert(!driveMidsParse("147.1,81.9,54.2,40.2,40.1",out));
    auto legacy=driveCfgParse("24:01","24:02!","","true");
    assert(!legacy.pedal && !legacy.rev && !legacy.calibrated);
    Trip cold;
    cold.start(false);
    cold.segment(3,43);
    // R3: Ein einzelnes Band bestaetigt das Profil nicht -> Strich (R2 zeigte hier sofort die 3; genau diese
    // Fruehfreigabe ergab bei fremdem Getriebe die falsche Zahl). Gelernt wird trotzdem.
    assert(!cold.val().gear && cold.val().profile==PF_OPEN && cold.val().reverse==DS_UNK && cold.d.revision()>=1);
    assert(std::strcmp(cold.val().glyph(),"\xe2\x80\x94")==0);
    cold.d.onMcuReverse(cold.t,0);
    cold.segment(3,48,.25f,80);
    assert(cold.val().learned==0); // keine zweite Stimme in derselben Fahrtphase
    cold.learn(3);
    assert(!cold.val().gear && cold.val().profile==PF_OPEN);   // weiter nur das 3er-Band
    cold.learn(2);
    // R3: zweites Vorwaertsband auf einem Profilplatz, eines davon Platz 2, gleicher Massstab -> bestaetigt.
    assert(cold.val().profile==PF_OK && cold.val().gear==2);
    for(int i:{5,2,5}) cold.learn(i);
    assert(!cold.val().ready && cold.val().learned==3 && cold.val().gear==5);
    const auto partial=cold.d.exportModel();
    Trip b;
    assert(b.d.importModel(partial)); b.start();
    assert(b.val().learned==3 && b.val().gear==0);
    for(int i:{1,4,1,4}) b.learn(i);
    assert(b.val().ready && b.val().gear==4 && !b.val().gearAt);
    // R3: Die Leiter zaehlt Besuche bis 3; danach aendert normales Fahren nichts mehr (kein Schreiben).
    for (int i=0;i<2;++i) b.cycle();
    uint64_t saved;
    std::string blob=b.d.exportModel(&saved);
    assert(saved==b.d.revision() && !b.d.importModel(blob));
    for (int i=0;i<8;++i) b.cycle();
    assert(saved==b.d.revision());
    std::string bad=blob; bad[6]^=1;
    Trip x;
    assert(!x.d.importModel(bad) && !x.d.importModel("") &&
           !x.d.importModel(blob.substr(1)) && !x.d.importModel(std::string(513,'0')));
    x.d.configure(driveCfgParse("","","150,82,54,40,31.6",""));
    assert(!x.d.importModel(blob));
    x.d.configure(DriveCfg{});
    x.warm(blob);
    for(int i=0;i<45;++i) assert(!x.pair(50,2700).gear); // keine Anregung, noch kein Dauerband
    // R3 Dauerband: 5 s ruhig genau im Band (>= 1500 U/min, >= 30 km/h) geben bei bestaetigtem Profil die Zahl,
    // sonst stuende auf der Autobahn nach jedem Neustart ein Strich bis zur naechsten Tempoaenderung.
    for(int i=0;i<10;++i) x.pair(50,2700);
    assert(x.val().gear==3);
    x.segment(3,50);
    assert(x.val().gear==3);
    // R3: Frische 700 ms statt 250 ms. Der Abfragetakt ist 100-150 ms und adaptiv; ein einzelner verlorener
    // Rahmen (300 ms) darf die Zahl weder ausblenden noch die Bewegung verwerfen.
    int64_t rem=0;
    assert(x.d.view(x.t,&rem).gear==3 && rem==701);
    assert(x.d.view(x.t+700,&rem).gear==3 && rem==1);
    assert(!x.d.view(x.t+701,&rem).gear && rem==INT64_MAX);
    assert(x.pair(51,2754,251).gear==3);   // kurze Luecke, gleiches Verhaeltnis: derselbe Gang
    assert(!x.pair(54,2916,701).gear);     // lange Luecke: alles verwerfen
    for(int i=0;i<12;++i) x.d.onG2(x.t,2916,54,1,false,0);
    assert(!x.val().gear); // keine Extra-Stimmen durch Renderaufrufe und Duplikate
    x.segment(3,54);
    assert(x.val().gear==3);
    // Schub mit Motorbremse, dann sprunghaft neue Drehzahl, aber selber Gang danach.
    x.segment(3,57.25f,-.2f,20);
    assert(x.val().gear==3);
    assert(!x.pair(53.3f,2250).gear);
    x.segment(3,53);
    assert(x.val().gear==3 && !x.val().gearAt);
    x.pair(56,2120);
    for(int i=0;i<9;++i) x.pair(56-.1f*i,850);
    assert(!x.val().gear && !x.val().gearAt);
    assert(!x.pair(54,NAN).gear && !x.pair(NAN,2200).gear);
    assert(!x.pair(0,2900).gear && x.val().gearKind==GK_STAND);
    assert(std::strcmp(x.val().glyph(),"\xe2\x80\x94")==0);
    x.segment(1,3,.1f,65);
    assert(!x.val().gear);
    x.segment(1,14);
    assert(!x.val().gear); // aus Stand keine Richtung
    assert(!x.pair(18,3550).gear);
    x.d.onG2(x.t+10,2500,17,1,false,x.t);
    assert(x.d.view(x.t+10).gearKind==GK_STAND);
    Trip shift; shift.warm(blob);
    shift.segment(2,44);
    assert(shift.val().gear==2);
    for(float n:{3500.f,3000.f,2400.f,2070.f}) assert(!shift.pair(47,n).gear);
    const auto origin=shift.t+100;
    shift.segment(4,47,.27f,5);
    assert(!shift.val().gear);
    shift.pair(48.35f,1934);
    assert(shift.val().gear==4 && shift.val().gearAt==origin+500 && shift.val().shiftFrom==2);
    shift.segment(4,48.5f,-.15f,10);
    assert(shift.val().gearAt==origin+500);
    shift.segment(2,47,-.15f,10);
    assert(shift.val().gear==2 && shift.val().shiftFrom==4);
    shift.pair(46,2350);
    for(int i=0;i<32;++i) shift.pair(46,2150);
    shift.segment(3,46);
    assert(shift.val().gear==3 && !shift.val().gearAt);
    shift.pair(52,2496,1000);
    for(int i=0;i<20;++i) assert(!shift.pair(52+.2f*i,(52+.2f*i)*54,1000).gear);
    shift.segment(3,56);
    assert(shift.val().gear==3 && shift.val().gearAt==0);
    ++shift.session;
    assert(!shift.pair(59,3186).gear);
    shift.segment(3,59);
    assert(shift.val().gear==3);
    shift.d.onG2(shift.t-10,3350,62,2,false,0);
    assert(!shift.val().gear && shift.val().reverse==DS_UNK);
    // Keine alte Freischaltung, eigener R- und Handbrems-Lebenszyklus.
    Trip s; s.warm(blob);
    legacy.pedal=1; legacy.rev=2; legacy.calibrated=true;
    s.d.configure(legacy);
    s.d.onBody1(s.t,true);
    const auto hb=s.t;
    const auto key=s.val().key();
    s.d.onBody24(s.t,4);
    s.d.onBody24(s.t+10,7);
    s.pair(0,900);
    assert(s.val().key()==key && s.val().hand==DS_ON && s.val().reverse==DS_OFF);
    assert(s.d.brakeStats().rising.seen==1);
    s.d.onMcuReverse(s.t,1);
    assert(!std::strcmp(s.val().glyph(),"R"));
    s.segment(1,14);
    // R bleibt bis zur echten AUS-Meldung (Einzelheiten und Schutz gegen haengendes R: rhalt.cpp).
    assert(!s.val().gear && s.val().reverse==DS_ON && !std::strcmp(s.val().glyph(),"R"));
    assert(s.d.view(s.t+3600).reverse==DS_ON);
    assert(s.d.view(hb+10000).hand==DS_ON && s.d.view(hb+10001).hand==DS_UNK);
    s.t+=3700; s.segment(1,17.5f);
    assert(!s.val().gear && s.val().reverse==DS_ON);
    s.d.onMcuReverse(s.t,0);
    assert(s.val().reverse==DS_OFF && std::strcmp(s.val().glyph(),"R"));
    s.segment(1,21);
    assert(!s.val().gear); // nur ein OFF ist kein Richtungsnachweis
    s.d.link(2,true,true);
    assert(!s.val().gear && s.val().reverse==DS_UNK && s.val().hand==DS_UNK);
    s.d.onMcuReverse(s.t,0); s.segment(2,26);
    assert(s.val().gear);
    s.d.link(2,true,false);
    assert(!s.val().gear && s.val().reverse==DS_UNK);
    s.d.link(2,true,true);
    s.d.onG2(s.t+=100,0,0,2,true,0);
    s.d.onMcuReverse(s.t+=10,0);
    s.segment(2,30);
    assert(s.val().gear==2);
    s.d.reset(); assert(s.val().ready && !s.val().gear);
    s.d.forgetModel(); assert(!s.val().ready && !s.val().learned);
    // Skalensprung: keine Retusche eines einzelnen eingefrorenen Zentrums.
    for(float f:{1.024f,1.04f,.96f}) {
        Trip z; z.warm(blob);
        z.learn(2,f);
        assert(!z.val().gear);
        z.learn(4,f); z.learn(2,f); z.learn(4,f);
        assert(!z.val().ready);
        z.cycle(f); z.cycle(f);
        // Mixing old and shifted bands can refute the profile. A later matching subset must not silently
        // undo that verdict. An explicit model reset permits learning the new consistent scale.
        if (z.val().profile==PF_NO) {
            assert(!z.val().gear);
            z.d.forgetModel();
            z.cycle(f); z.cycle(f);
        }
        assert(z.val().ready && z.val().gear==5);
    }
    // Ein Kandidat außerhalb des Filters wird nicht in die FXQ-Reihe einnummeriert.
    // R3: Ein um 13 % verschobener Satz ist ein fremdes Getriebe -> Profil widerlegt, nie eine Profilzahl.
    // Die Rangfolge nummeriert nur, was die Struktur belegt: hier nie ein direkter Wechsel (immer Stand
    // dazwischen), also bleibt das zuletzt gefahrene 5er-Band ohne Zahl.
    Trip exotic; exotic.start();
    for(int i=0;i<4;++i) exotic.cycle(1.13f);
    assert(!exotic.val().ready && !exotic.val().gear && exotic.val().profile==PF_NO);
    std::puts("OK drive: Teilprofil, Wechsel, Datenalter, Ganggrenzen, MCU, Hand, Bremse, Persistenz, Skala");
}
