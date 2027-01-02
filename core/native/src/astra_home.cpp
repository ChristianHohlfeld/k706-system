// P3.2 HOME adapter. World implementation belongs to strand d; no camera integration here.
#include "painter.h"
#include "sched.h"
#include "welt3d.h"
#include "messung.h"
#include <ctime>
#include "torque.h"
#include <chrono>
namespace k706 {
uint64_t astraShownKey(const CarData& c, uint32_t driveKey, int64_t now, int pbelt, int pseat) {
    uint64_t h = 0xCBF29CE484222325ull;
    auto mix = [&h](int64_t v) { h ^= (uint64_t)v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2); };
    const bool g2 = c.g2show(now) && !c.kombiOff, g1 = c.g1(now), g3 = c.g3(now);
    mix(g2 ? 1 : 0); mix(c.kombiOff ? 1 : 0); mix(driveKey);
    float sp = c.displaySpeed(now);
    mix(sp >= 0 ? jround(sp) : -1);
    mix(g2 && c.rpm >= 0 ? jround(c.rpm) : -1);
    mix(g2 && c.fuel >= 0 ? jround(c.fuel) : -1);
    mix(g2 && std::isfinite(c.outTemp) ? jround(c.outTemp * 10) : -9999);
    float volt = c.displayVolt(now);
    mix(g2 && c.rpm >= 500 && volt > 0 && (volt < 11.8f || volt > 15.0f) ? jround(volt * 10) : 0);
    mix(volt > 0 ? jround(volt * 5) : 0);   // 2.22: Bordspannung steht im Statusfeld; 0,2-V-Stufen wecken, die Anzeige rundet mit Hysterese
    mix(g3 ? (c.oilWarn ? 1 : 0) | (c.battWarn ? 2 : 0) : 4);
    mix(g1 && c.belt);
    mix(passengerWarn(mappedBit(pbelt,c.body1Byte(pbelt >> 16,now)),mappedBit(pseat,c.body1Byte(pseat >> 16,now))));
    auto doors=DoorSignal::read(c.doors,c.lastDoors,c.lastDoor24,now);
    mix(doors.open); mix(doors.stale());
    return h;
}
AstraDataGate& astraDataGate() { static AstraDataGate g; return g; }
welt3d::Bild (*astraWeltAttrappe)(int, bool, int, int) = nullptr;

bool Painter::astraHome(Canvas& c,bool animate,bool headless) {
    famNext=INT64_MAX;
    astraDataGate().pbelt.store(prefs.pbelt); astraDataGate().pseat.store(prefs.pseat);
    const bool demo=demoRender;
    const auto& L=astraLayout(fam);const auto& C=astraColors(fam,t.night);
    if(!astraHud.load(g,fam,t.night)) {
        c.drawColor(C.surface);text(c,"Cockpit konnte nicht geladen werden",640,360,F.regular,28,C.ink,AL_CENTER);
        famNext=1000;return false;
    }
    auto& A=astraHud;
    // The engine owns pose, stable geometry and cache generations. No synthetic town.
    if(animate){welt3d::pause(demo);welt3d::kartenwechsel(mapSwitching);}
    auto world=(!demo && animate)?(astraWeltAttrappe?astraWeltAttrappe(fam,t.night,L.fw,L.fh):welt3d::bild(fam,t.night,L.fw,L.fh)):welt3d::Bild{};
    if(world.neu)++A.worldGen;
    // Opaque full-target base: clearing is pixel-equivalent to the old solid
    // quad, and avoids shading/blending the full panel a second time.
    c.clear(C.world);
    if(world.da && world.tex) {
        Texture borrowed;borrowed.id=world.tex;borrowed.w=world.w;borrowed.h=world.h;borrowed.flipY=true;borrowed.gen=A.worldGen;
        c.drawTexture(&borrowed,L.view.x*1.25f,L.view.y*1.25f,(L.view.x+L.view.w)*1.25f,(L.view.y+L.view.h)*1.25f);
        borrowed.id=0; // external ownership; recorded command holds GL id, not this pointer
    }
    timespec mapT0{},mapT1{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&mapT0);   // 3D-Fahrt (2.21): Karten-CPU fuer die Selbstmessung
    // Im Kartenwechsel zeichnet mapSwitch die wachsende Karte; im Rahmen der kleinen Karte steht solange ihr fertiges Bild (B1).
    if(!mapSwitching)miniHome(c,animate,demo);else miniRuhe(c);
    // 2.22.1 (H1, H2): Kann es kein Weltbild geben (3D abgeschaltet, Waermepause, kein GLES 3), steht im Fenster die Karte von
    // oben – dieselben Kacheln und Farben wie die kleine Karte, das Auto in der Mitte, die Karte faehrt mit. Nie ein Text.
    const bool fenster=!demo&&animate&&!(world.da&&world.tex)&&!astraWeltAttrappe&&welt3d::ersatz()
        &&fensterKarte(c,L.view.x*1.25f,L.view.y*1.25f,(L.view.x+L.view.w)*1.25f,(L.view.y+L.view.h)*1.25f,animate,famNext);
    if(!fenster&&animate&&!demo&&(fensterBild.ziel||fensterBild.vorn))fensterFrei();
    // B5: Ging die Welt aus, waehrend eine andere Seite offen war, gibt es noch kein Kartenbild fuer das Fenster. Bis die erste
    // Kachel gelesen ist, steht das letzte fertige Weltbild, laengstens KARTE_HALT_MS.
    bool bruecke=false;
    if(!fenster&&!demo&&animate&&!(world.da&&world.tex)&&!astraWeltAttrappe&&welt3d::ersatz()) {
        if(!brueckeBis){brueckeBis=nowU+KARTE_HALT_MS;++A.worldGen;}   // je Zeitraum ohne Welt nur einmal
        const auto alt=nowU<brueckeBis?welt3d::letztes():welt3d::Bild{};
        if(alt.da){
            bruecke=true;famNext=std::min(famNext,brueckeBis-nowU+1);
            Texture b;b.id=alt.tex;b.w=alt.w;b.h=alt.h;b.flipY=true;b.gen=A.worldGen;
            c.drawTexture(&b,L.view.x*1.25f,L.view.y*1.25f,(L.view.x+L.view.w)*1.25f,(L.view.y+L.view.h)*1.25f);
            b.id=0;
        }
    } else if(animate&&!demo){if(!fenster)brueckeBis=0;else if(!brueckeBis)brueckeBis=1;}
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&mapT1);messung::karte(float((mapT1.tv_sec-mapT0.tv_sec)*1000.+(mapT1.tv_nsec-mapT0.tv_nsec)/1e6));
    c.drawTexture(A.plate.get(),0,0,1280,720);
    // 2.22.1: Die Karte zeigt die Fahrtrichtung oben; das Nordzeichen der Platte dreht mit und zeigt weiter nach Norden.
    if(!demo&&mini.cam.w!=0){const auto& m=miniFrame(fam,false);c.drawTextureDisc(A.plate.get(),0,0,1280,720,m.nx,m.ny,m.nr,float(-mini.cam.w));}
    AstraValues& v=A.values;v.heading=NAN;
    int64_t deadline=INT64_MAX;
    v.drive=hasPreviewDrive?previewDrive:drive().view(nowE,&deadline);
    if(deadline!=INT64_MAX)famNext=std::min(famNext,std::max<int64_t>(1,deadline));
    bool g2=cd.g2show(nowE)&&!cd.kombiOff;
    v.speed=cd.displaySpeed(nowE);v.rpm=g2?cd.rpm:-1;v.fuel=g2?cd.fuel:-1;v.temp=g2?cd.outTemp:NAN;v.capacity=prefs.tankCap;
    // Drehzahlzahl in 10er-Stufen mit Hysterese wie 2.20 (Leerlaufzittern erzeugt keine Bilder); der Balken folgt dem Messwert
    // 2.22.8: kleines Schwanken gemittelt; der Balken folgt derselben Zahl und bleibt im Leerlauf stehen (keine Bilder ohne Aenderung)
    if(animate&&!demo){
        rpmHyst=v.rpm>=0?hyst(rpmHyst,rpmRuhe.schritt(v.rpm,nowE),10.f,6.f):(rpmRuhe.wert=-1,NONE);
        if(rpmHyst!=NONE){if(hyst(rpmHyst,v.rpm,10.f,6.f)!=rpmHyst)famNext=std::min<int64_t>(famNext,100);v.rpm=float(rpmHyst);}
    }else rpmHyst=v.rpm>=0?hyst(rpmHyst,v.rpm,10.f,6.f):NONE;
    v.rpmShown=rpmHyst==NONE?-1:rpmHyst;
    // Warnfunktionen von 2.20 (Meldungsfeld, Tuerstatus): nicht in Miniaturen; auch mit dauerhafter Systemleiste sichtbar
    v.noticeKind=0;v.door=false;
    DoorSignal doors;
    if(!demo){
        v.noticeKind=homeNotice(v.notice,v.noticeAlpha);
        // 2.22.1 (H2): Auch die Waermepause schreibt nichts ins Fenster. Es zeigt dann die Karte von oben (fensterKarte);
        // benannt wird die Pause nur noch in den Einstellungen unter 3D-Fahrt und Messung.
        if(v.noticeKind==3)famNext=std::min<int64_t>(famNext,33);                       // Toast blendet ein/aus
        else if(host.toastStart!=0&&nowU<host.toastStart)famNext=std::min<int64_t>(famNext,host.toastStart-nowU+1);
        doors=DoorSignal::read(cd.doors,cd.lastDoors,cd.lastDoor24,nowE);
        v.door=doors.open!=0||doors.stale();
        if(cd.lastGroup3&&cd.lastGroup3+10000>nowE)famNext=std::min<int64_t>(famNext,cd.lastGroup3+10000-nowE+1);
        if(cd.lastGroup1&&cd.lastGroup1+10000>nowE)famNext=std::min<int64_t>(famNext,cd.lastGroup1+10000-nowE+1);
    }else noticeKey=~0ull;
    // 2.22: Bordspannung (gemessen, 0,1 V mit Hysterese), Verbindungen, Drehzahlverlauf der letzten 30 s
    {float volt=demo?-1:cd.displayVolt(nowE);
        if(volt>0){if(voltKey==NONE||std::abs(volt*10-voltKey)>=.7f)voltKey=jround(volt*10);v.volt=voltKey/10.f;}else{voltKey=NONE;v.volt=-1;}
        v.wifi=host.wifi||host.paused;v.vpn=host.vpn;v.gps=cd.fixFresh(5000,nowE);
        if(v.gps)famNext=std::min<int64_t>(famNext,std::max<int64_t>(1,cd.fixTime+5001-nowE));
        v.histN=demo?0:histCopy();v.histT=hT;v.histV=hV;v.histGap=gapMaxCached;
        // Der Verlauf rueckt in der Fahrt je Punkt weiter, im Stand einmal je Sekunde (kein Dauerzeichnen fuer eine ruhende Linie).
        const int64_t step=v.speed>0?std::max<int64_t>(40,jroundl(30000.0/L.hist.w)):1000;
        v.histNow=nowE-nowE%step;
        // Eine volle, ruhende Linie (Motor aus oder gleichmaessiger Leerlauf) sieht nach dem Weiterruecken gleich aus: kein Bild.
        bool ruht=v.histN>1&&hT[0]<=v.histNow-29000;
        for(int i=1;ruht&&i<v.histN;++i)ruht=std::abs(hV[i]-hV[0])<20;
        v.histRuht=ruht;
        if(v.histN>0&&!ruht)famNext=std::min<int64_t>(famNext,step-nowE%step+1);
    }
    v.limit=0;v.excess=0;v.speedColor=v.limitRing=0;v.limitHeld=v.limitZone=v.limitKept=false;
    if(!demo){
        const auto ls=limitState();const auto& fr=ls.frame;
        int sign=fr.warning?fr.limit:ls.sign;
        if(signVisible(fr.warning,prefs.limitSign==1,sign)&&!(cd.kombiOff&&!fr.warning))v.limit=sign;
        v.excess=fr.warning?fr.excess:0;v.limitHeld=!fr.warning&&ls.signHeld;v.limitZone=ls.zone;v.limitKept=fr.kept(sign);
        v.limitRing=OVER_COLORS[clampv(prefs.overColor,0,2)][t.night?0:1];
        if(fr.warning&&prefs.overStyle==1)v.speedColor=v.limitRing;
        if(fr.warning&&fr.speed!=MISSING)v.speed=fr.speed;
        if(ls.until>nowE)famNext=std::min(famNext,ls.until-nowE+5);
    }
    if(cd.lastGroup2 && cd.lastGroup2+3000>nowE)famNext=std::min(famNext,cd.lastGroup2+3000-nowE);
    if(cd.fixTime && cd.fixTime+2000>nowE)famNext=std::min(famNext,cd.fixTime+2000-nowE);
    const bool hadFrame=A.at!=0;
    v.dt=hadFrame?double(nowE-A.at)/1000:1;A.at=nowE;
    // One impulse per fresh event. First frame, page return and resume never replay it.
    v.shift=hadFrame&&v.drive.gearAt>0&&v.drive.gearAt!=A.seenShift&&nowE>=v.drive.gearAt&&nowE-v.drive.gearAt<=200;
    A.seenShift=v.drive.gearAt;
    v.ax=g2?flowAccel().value(nowE):NAN;
    v.ay=cd.fixFresh(1000,nowE)&&nowE-cd.latAt<=1000&&cd.gpsSpeed>=15?cd.latAcc:NAN;
    if(mini.courseOk&&mini.hasPos&&!mini.alt(nowE))v.heading=mini.course;
    int64_t minute=wallMs()/60000;
    if(clockMin!=INT64_MAX&&clockMin!=minute){clockMin=minute;clockText=clockNow3();}
    v.clock=clockText;
    const char* sources=world.da?welt3d::quellen():"";
    v.credits=sources?sources:"";
    // 2.22: Die Minimap zeigt Gebaeude aus denselben Kacheln wie die 3D-Fahrt -> dieselbe Quellenzeile, auch ohne Weltbild.
    if(!demo&&(mini.topDa()||fenster)&&v.credits.find("OpenFreeMap")==std::string::npos)v.credits="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0";
    if(mini.mesh&&mini.mesh->roads()&&!mini.topDa()&&miniStatus(demo).empty()&&v.credits.find("OpenStreetMap")==std::string::npos){
        if(!v.credits.empty())v.credits+='\n';v.credits+="© OpenStreetMap contributors · ODbL 1.0";
    }
    // 2.22 (Vorgabe 31.12.): Das Fenster ist nie leer und zeigt nie einen Hinweistext. Ohne Weltbild steht dort der Himmel des Themes.
    // 2.22.1: Steht dort die Karte von oben, entfaellt der Himmel; er bleibt fuer die kurzen Uebergaenge und ohne jede Kachel.
    v.backdrop=!(world.da&&world.tex)&&!fenster&&!bruecke;
    if(demo){v.speed=108;v.rpm=3390;v.fuel=41;v.temp=6.5;v.clock="06:27";v.capacity=55;v.drive.gearKind=GK_GEAR;v.drive.gear=5;v.drive.stable=true;v.volt=12.4f;v.wifi=v.gps=true;v.heading=48;}
    A.begin();
    // 2.22.1: The map is heading-up (MiniCam::w); the sprite shows course relative to it. A stale position is a ring.
    mini.edgeShown=false;
    if(mini.hasPos&&mini.cam.set&&!mapSwitching){
        const auto& m=miniFrame(fam,false);double xx,yy;
        double oe,on;mini.ort(oe,on);mini.cam.toView(oe,on,m.px/1.25,m.py/1.25,xx,yy);
        bool lost=mini.alt(nowE);
        // 40 includes the transparent sprite fringe; preserve N and Expand areas. 2.22: Ist der Standort alt, bleibt der
        // Streifen der Zeile „Letzter Standort“ frei (Ring und Schrift ueberdecken sich nie).
        float x=xx,y=yy;bool inside=x>=L.map.x+40&&x<=L.map.x+L.map.w-40&&y>=L.map.y+55&&y<=L.map.y+L.map.h-(lost?54:40);
        inside=inside&&miniInside(m,(x-24)*1.25f,(y+24)*1.25f)&&miniInside(m,(x+24)*1.25f,(y+24)*1.25f);
        if(inside)A.marker(x,y,mini.courseOk?float(mini.course-mini.cam.w):0,lost||!mini.courseOk);
        else{
            float cx=L.map.x+L.map.w/2,cy=L.map.y+L.map.h/2,dx=x-cx,dy=y-cy;
            float f=std::min((L.map.w/2-48)/std::max(.01f,std::abs(dx)),(L.map.h/2-(lost?62:55))/std::max(.01f,std::abs(dy)));
            x=cx+dx*f;y=cy+dy*f;float a=std::atan2(dy,dx),co=std::cos(a),si=std::sin(a);
            mini.edgeShown=true;mini.edgeX=x*1.25f;mini.edgeY=y*1.25f;
            hitD(x-24,y-24,x+24,y+24,[this]{if(miniTapOk())miniRecenter();});
            A.text(7,"Auto",x,y+20,1,C.ink);
            A.line(x-12*co-8*si,y-12*si+8*co,x,y,2,C.accent);A.line(x,y,x-12*co+8*si,y-12*si-8*co,2,C.accent);
        }
        if(lost)A.text(7,"Letzter Standort",L.map.x+L.map.w/2,L.map.y+L.map.h-12,1,C.ink);   // 2.21.1: Karte bleibt am letzten bekannten Standort
        else famNext=std::min<int64_t>(famNext,mini.altIn(nowE));
        if(mini.faehrt()||mini.dreht())famNext=std::min<int64_t>(famNext,33);
    }
    // Auto in der Draufsicht des Fensters: dieselbe Marke wie in der kleinen Karte, in der Fenstermitte (die Karte faehrt darunter).
    if(fenster)A.marker(fensterX,fensterY,0,mini.alt(nowE)||!mini.courseOk);
    bool moving=A.instruments(v);A.moving=moving;
    // All four actions remain those of the existing launcher. Hit testing on the
    // real slanted shape is repeated at release (see painter.cpp).
    for(int i=0;i<4;++i){const auto& a=L.apps[i];
        if(pressed==int(hits.size())&&nowU-touchDownAt<90){
            uint32_t col=0x2effffff;float x=a.x+3,y=a.y+3,w=a.w-6,h=a.h-6,s=fam==2?9.6f:0;
            A.line(x+s,y,x+w+s,y,1.5,col);A.line(x+w+s,y,x+w,y+h,1.5,col);A.line(x+w,y+h,x,y+h,1.5,col);A.line(x,y+h,x+s,y,1.5,col);
            famNext=std::min<int64_t>(famNext,std::max<int64_t>(1,touchDownAt+90-nowU));
        }
        hitD(a.x,a.y,a.x+a.w+(fam==2?10:0),a.y+a.h,[this,i]{
            if(astraAppAt(fam,touchDownX/1.25f,touchDownY/1.25f)==i&&astraAppAt(fam,touchUpX/1.25f,touchUpY/1.25f)==i)openTile(i);
        });
    }
    // Status field opens the existing settings; no new visible design element.
    hitD(L.settings.x,L.settings.y,L.settings.x+L.settings.w,L.settings.y+L.settings.h,[this]{mode=SETTINGS;});
    c.save();c.scale(1.25f,1.25f);A.finish(c);
    if(!demo){
        // Tuersymbol (Vektorzeichnung von 2.9) auf der Traegerflaeche; ohne offene Tuer zeichnet es nichts (kein Draw).
        Pal dp=t;dp.text=C.ink;dp.text2=(C.ink&0xffffff)|0xb0000000;dp.bg=C.surface;dp.hint=t.night?0xffffb23e:0xffb85c00;
        int64_t dn=INT64_MAX;
        bool dm=doorStatus(c,animate,dn,&dp,L.doorX-32,L.doorY-32);
        if(dn!=INT64_MAX)famNext=std::min(famNext,dn);
        if(dm&&animate)famNext=std::min<int64_t>(famNext,33);
    }
    c.restore();
    if((moving||welt3d::bewegt())&&animate)famNext=std::min<int64_t>(famNext,welt3d::faehrt()?FrameScheduler::JEDER_MS:33);
    if(animate&&!demo)famNext=std::min(famNext,welt3d::frist());
    return false;
}
}
