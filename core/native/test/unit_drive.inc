// 2.21 replaces the rejected 2.20 pedal/approximation UI contract.
// Full R2 and foreign-gearbox simulations: gang221/run.sh.
static void driveTests() {
    DriveState d;d.configure(driveCfgParse("24:01","24:02","","1"));d.link(1,true,true);
    bool early=false,digit=false;int64_t t=1000;
    // 2.21 R3: a single band (5th gear) proves no gear number. The FXQ start profile is only shown after the
    // vehicle itself confirmed it with a second forward band (here 2nd gear after a stop).
    for(int i=0;i<30;++i){float v=70+i*.2f;t+=100;d.onG2(t,v*31.25f,v,1,false,0);d.onBody24(t,7);auto a=d.view(t);
        early|=a.gearKind==GK_GEAR;check(a.brake==BK_NONE&&a.pedal==DS_UNK&&a.decel==DS_UNK,"2.21 legacy pedal flags never enable UI");}
    check(!early&&d.view(t).profile==PF_OPEN,"2.21 single band shows no digit before the profile is confirmed");
    for(int i=0;i<2;++i){t+=100;d.onG2(t,800,0,1,false,0);}
    for(int i=0;i<30;++i){float v=25+i*.25f;t+=100;d.onG2(t,v*80.5861f,v,1,false,0);digit|=d.view(t).gearKind==GK_GEAR;}
    check(digit&&d.view(t).profile==PF_OK,"2.21 digit without MCU OFF and without five learned bands");
    int64_t next=0;auto v=d.view(t,&next);
    check(std::string(v.glyph())=="2"&&next==701,"2.21 glyph and refreshed deadline");
    check(d.view(t+701).gearKind==GK_UNKNOWN,"2.21 lost G2 clears digit");
    d.onBody1(t+750,true);check(d.view(t+750).hand==DS_ON&&d.view(t+10751).hand==DS_UNK,"2.21 parking brake expiry");
    d.onMcuReverse(t+11000,1);check(std::string(d.view(t+11000).glyph())=="R","2.21 true MCU ON gives R at standstill");
    // Abnahme B-2: R bleibt, solange der Rueckwaertsgang eingelegt ist (wie 2.20.0), nicht nur 1,2 s.
    check(std::string(d.view(t+12200).glyph())=="R"&&std::string(d.view(t+71000).glyph())=="R","2.21 R stays while reverse is engaged");
    // Schutz gegen haengendes R: Geht die AUS-Meldung verloren, beendet bestaetigte Vorwaertsfahrt (2. Gang ab 18 km/h) das R.
    int64_t u=t+71000;bool held=true;
    for(int i=0;i<60;++i){float v=10+i*.25f;u+=100;d.onG2(u,v*80.5861f,v,1,false,0);if(v<17)held&=std::string(d.view(u).glyph())=="R";}
    check(held,"2.21 R without OFF holds below the refuting speed");
    check(std::string(d.view(u).glyph())!="R","2.21 missing MCU OFF cannot hold R forever: confirmed forward driving ends it");
    for(int i=0;i<5;++i){u+=100;d.onG2(u,800,0,1,false,0);}
    check(std::string(d.view(u).glyph())!="R","2.21 refuted R does not return at the next stop");
    d.onMcuReverse(u+100,0);d.onMcuReverse(u+200,1);check(std::string(d.view(u+200).glyph())=="R","2.21 new MCU ON after OFF gives R again");
    d.onMcuReverse(u+300,0);check(std::string(d.view(u+300).glyph())!="R","2.21 MCU OFF ends R at once");
}
static void driveRenderTests() {
    for(int kind:{GK_UNKNOWN,GK_STAND,GK_COAST}){DriveView v;v.gearKind=kind;check(std::string(v.glyph())=="—","2.21 no approximation, neutral or question mark");}
    DriveView v;v.gearKind=GK_GEAR;v.gear=4;v.stable=true;check(std::string(v.glyph())=="4","2.21 single digit UI contract");
    v.stable=false;check(std::string(v.glyph())=="—","2.21 no uncertain digit");
}
static void driveGeometryTests() {
    for(int f=0;f<3;++f)for(int i=0;i<4;++i){const auto& a=astraLayout(f).apps[i];check(astraAppAt(f,a.x+a.w/2,a.y+a.h/2)==i,"2.21 P3.2 action center");}
    check(astraAppAt(2,625,405)==-1,"2.21 Flutlicht outside slanted button");
}
