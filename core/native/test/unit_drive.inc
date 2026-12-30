// 2.21 replaces the rejected 2.20 pedal/approximation UI contract.
// Full R2 and foreign-gearbox simulations: gang221/run.sh.
static void driveTests() {
    DriveState d;d.configure(driveCfgParse("24:01","24:02","","1"));d.link(1,true,true);
    bool digit=false;
    for(int i=0;i<30;++i){float v=70+i*.2f;int64_t t=1000+i*100;d.onG2(t,v*31.25f,v,1,false,0);d.onBody24(t,7);auto a=d.view(t);
        digit|=a.gearKind==GK_GEAR;check(a.brake==BK_NONE&&a.pedal==DS_UNK&&a.decel==DS_UNK,"2.21 legacy pedal flags never enable UI");}
    check(digit,"2.21 digit without MCU OFF and without five learned bands");
    int64_t next=0;auto v=d.view(3900,&next);
    check(std::string(v.glyph())=="5"&&next==251,"2.21 glyph and refreshed deadline");
    check(d.view(4151).gearKind==GK_UNKNOWN,"2.21 lost G2 clears digit");
    d.onBody1(4200,true);check(d.view(4200).hand==DS_ON&&d.view(14201).hand==DS_UNK,"2.21 parking brake expiry");
    d.onMcuReverse(15000,1);check(std::string(d.view(15000).glyph())=="R","2.21 true MCU ON gives R at standstill");
    check(std::string(d.view(16200).glyph())=="—","2.21 missing MCU OFF cannot hold R forever");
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
