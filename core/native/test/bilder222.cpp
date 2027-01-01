// 2.22: Bilder des fertigen Cockpits mit echter 3D-Welt (gleicher Painter, gleiche Engine, private Offline-Kacheln und
// Pruefroute wie feste-welt.cpp). Je Variante: stand.ppm (nach dem Start im Stand, Handbremse), fahrt.ppm (in der Fahrt),
// start.ppm (erstes Bild nach einem Neustart ohne neuen Fix: letzter bekannter Standort), karte.ppm (Vollbildkarte),
// 2.22.1: weit.ppm (Vollbildkarte weit herausgezoomt), aus.ppm (3D-Fahrt abgeschaltet), pause.ppm (Waermepause).
// Dazu je Variante eine Zeile KARTE mit den Kosten eines Neuaufbaus des Kartenbilds. Keine Abnahme, nur Ansicht;
// die Pruefung "nie leer, nie Text" steht in unit_cockpit222.inc und feste-welt.cpp.
#include "../src/painter.h"
#include "gl-count.h"
#include "../src/welt3d.h"
#include "../src/welt3d_app.h"
#include "../src/messung.h"
#include "../fahrt/p2_daten.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>
#include <chrono>
#include <filesystem>
#include <regex>
#include <atomic>
#include <cmath>
using namespace k706;
struct Pose { double lon,lat; float course,speed; };
static std::vector<uint8_t> pixels(unsigned tex,int w,int h){
 GLuint fb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
 assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);std::vector<uint8_t> p(w*h*4);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,p.data());glBindFramebuffer(GL_FRAMEBUFFER,0);glDeleteFramebuffers(1,&fb);return p;
}
static void save(const std::string& path,const std::vector<uint8_t>& p,int w,int h){
 std::ofstream f(path,std::ios::binary);assert(f);f<<"P6\n"<<w<<" "<<h<<"\n255\n";
 for(int y=h-1;y>=0;--y)for(int x=0;x<w;++x)f.write((const char*)&p[(y*w+x)*4],3);
}
static double cpu(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000.+t.tv_nsec/1e6;}
int main(int argc,char** argv){
 assert(argc==4);std::cout<<std::unitbuf;std::string root=argv[1],fontsPath=argv[2],out=argv[3];
 std::ifstream in(root+"/poses.txt");std::vector<Pose> poses;Pose pos{};while(in>>pos.lon>>pos.lat>>pos.course>>pos.speed)poses.push_back(pos);assert(poses.size()>=4);
 EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(d,nullptr,nullptr));eglBindAPI(EGL_OPENGL_ES_API);
 EGLint attrs[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE};EGLConfig cfg;EGLint n;assert(eglChooseConfig(d,attrs,&cfg,1,&n)&&n);
 EGLint ca[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};auto ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
 std::string renderer=(const char*)glGetString(GL_RENDERER);assert(renderer.find("llvmpipe")!=std::string::npos);std::cout<<renderer<<"\n";
 Gfx g;assert(g.init());Fonts fonts;for(int id:{F_INTER,F_INTER_B}){std::ifstream f(fontsPath+"/Fonts/inter/Inter_700Bold.ttf",std::ios::binary);assert(f);fonts.setEmbedded(id,std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),{}));}fonts.rebuild();auto target=g.makeTarget(1280,720,4);assert(target);
 welt3d_app::Eingang source;source.now_ms=100000;source.can=true;source.acc=2;
 welt3d_app::test_quelle([&](welt3d_app::Eingang& e){e=source;return true;});
 // Cold private cache, file-backed transport double. No socket or internet access.
 static std::atomic<unsigned> reads{0};
 welt3d_app::einrichten(root+"/cache",[root](const std::string& name,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+name,b);},
 [root](const std::string& url,std::vector<uint8_t>& b,uint64_t& bytes){
  if(url==p2::Kachelcache::kTileJson){std::string json="{\"tiles\":[\"https://tiles.openfreemap.org/offline/{z}/{x}/{y}\"]}";b.assign(json.begin(),json.end());bytes=b.size();return 200;}
  std::smatch m;static const std::regex tile("https://tiles.openfreemap.org/offline/([0-9]+)/([0-9]+)/([0-9]+)");
  if(!std::regex_match(url,m,tile)||!p2::datei_lesen(root+"/source-cache/omt/"+m[1].str()+"/"+m[2].str()+"/"+m[3].str()+".mvt",b))return -1;
  ++reads;bytes=b.size();return b.size()==1&&b[0]==0?204:200;
 });welt3d_app::aktiviert(true);
 auto signal=[&](const Pose& p,float speed,int dt){source.now_ms+=dt;source.fix_ms=source.now_ms;source.lon=p.lon;source.lat=p.lat;source.kurs=p.course;source.kmh=source.can_kmh=speed;++source.seq;CarData v;v.speed=speed;v.rpm=2380;v.fuel=41;v.outTemp=6.5;v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);homePosSet(elapsed(),p.lat,p.lon,speed,p.course,2);};
 int bad=0;
 for(int look=0;look<3;++look)for(bool dark:{true,false}){
  const char* names[]={"violett","vektor","flutlicht"};std::string theme=std::string(names[look])+(dark?"-dunkel":"-hell");
  welt3d_app::beenden();welt3d::pause(false);
  Painter p(g,fonts);p.prefs.family=look;p.prefs.theme=dark?2:1;p.prefs.flow=0;p.hasPreviewDrive=true;p.setPreviewClock("06:27");   // Karte wie in der App: Kacheln und Kartenbild vom Worker
  const auto& layout=astraLayout(look);welt3d::Bild b;
  static int64_t ht[400];static float hv[400];
  // Fahrzeugdaten wie am Radio: Tempo/Drehzahl aus der Probefahrt, Drehzahlverlauf der letzten 30 s, Bordspannung
  auto fahrzeug=[&](float kmh,float rpm,int gear,bool hand,int n){
   CarData v;v.speed=kmh;v.rpm=rpm;v.fuel=41;v.outTemp=6.5;v.volt=kmh>0?14.1f:12.4f;v.lastGroup2=elapsed();
   int64_t now=elapsed();for(int i=0;i<n;++i){ht[i]=now-int64_t(n-1-i)*100;float u=float(i)/std::max(1,n-1);hv[i]=n<2?rpm:std::max(820.f,rpm*(.35f+.65f*u)+420*std::sin(u*17)*u);}
   car().testInject(v,ht,hv,n);
   p.previewDrive=DriveView();if(gear>0){p.previewDrive.gearKind=GK_GEAR;p.previewDrive.gear=gear;p.previewDrive.stable=true;}p.previewDrive.hand=hand?DS_ON:DS_UNK;
  };
  auto draw=[&](){Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);b=welt3d::bild(look,dark,layout.fw,layout.fh);return c.drawCalls;};
  auto warte=[&](const Pose& at){welt3d_app::lage_neu();for(int k=0;k<500;++k){signal(at,0,34);draw();if(k>=2&&b.da&&!welt3d::bewegt())return true;std::this_thread::sleep_for(std::chrono::milliseconds(10));}return false;};
  auto bild=[&](const char* name){int calls=draw();save(out+"/"+theme+"-"+name+".ppm",pixels(target->id,1280,720),1280,720);std::cout<<"BILD "<<theme<<"-"<<name<<" welt="<<(b.da?"da":"FEHLT")<<" zeichenaufrufe="<<calls<<"\n";if(!b.da)++bad;};
  homePosReset();flowAccel().reset();fahrzeug(0,840,0,true,300);
  // start.ppm: erstes Bild nach einem Neustart, bevor der Empfaenger einen Fix hat. Die App meldet nur den gemerkten letzten
  // Standort (Messzeit 1 = nie frisch, mit dem letzten Fahrkurs): Fenster und Karte zeigen ihn als stehende Szene.
  {source.now_ms+=34;source.can=true;source.can_kmh=0;source.fix_ms=1;source.lat=poses[0].lat;source.lon=poses[0].lon;source.kurs=poses[0].course;source.kmh=-1;source.acc=-1;++source.seq;
   homePosSet(1,poses[0].lat,poses[0].lon,-1,poses[0].course,-1);
   bool da=false;for(int k=0;k<500&&!da;++k){source.now_ms+=34;fahrzeug(0,840,0,true,0);draw();da=k>=2&&b.da&&!welt3d::bewegt()&&p.mini.topDa()&&p.mini.topMissing==0&&p.mini.bild.da;std::this_thread::sleep_for(std::chrono::milliseconds(10));}
   if(!da){std::cout<<"FEHLER "<<theme<<" Start ohne Fix: Welt oder Karte fehlt ("<<welt3d::grund()<<"; welt="<<b.da<<" bewegt="<<welt3d::bewegt()<<" kacheln="<<p.mini.top.size()<<" fehlend="<<p.mini.topMissing<<" kartenbild="<<p.mini.bild.da<<")\n";++bad;}
   fahrzeug(0,840,0,true,300);bild("start");source.acc=2;}
  homePosSet(elapsed(),poses[0].lat,poses[0].lon,0,-1,3);
  if(!warte(poses[0])){std::cout<<"FEHLER "<<theme<<" Welt laedt nicht: "<<welt3d::grund()<<"\n";++bad;continue;}
  fahrzeug(0,840,0,true,300);homePosSet(elapsed(),poses[0].lat,poses[0].lon,0,-1,3);
  bild("stand");
  // Fahrt bis zur Mitte der Probestrecke (Standort im Sekundentakt, Fahrzeugtempo alle 136 ms)
  int64_t naechste=source.now_ms+500;float can=0;const size_t ziel=std::min<size_t>(poses.size()-1,96);   // noch in der Beschleunigung
  for(size_t i=0;i<=ziel;++i){
   const Pose& q=poses[i];source.now_ms+=34;
   if(i%4==0){can=q.speed;flowAccel().sample(elapsed(),can,1);}
   if(source.now_ms>=naechste){naechste+=1000;source.fix_ms=source.now_ms;source.lon=q.lon;source.lat=q.lat;source.kurs=q.course;source.kmh=q.speed;++source.seq;homePosSet(elapsed(),q.lat,q.lon,q.speed,q.course,2);}
   source.can_kmh=can;fahrzeug(can,can>0?1100+can*24:840,can>40?4:can>25?3:can>12?2:can>0?1:0,false,300);
   if(i<ziel){draw();std::this_thread::sleep_for(std::chrono::milliseconds(34));}
  }
  bild("fahrt");
  // Kosten eines Neuaufbaus des Kartenbilds im Zeichenpfad, wie in der App (2.22.1): Der Worker rechnet die Ecken und teilt
  // sie in Streifen; der Zeichenpfad baut je Bild einen Streifen, das alte Bild bleibt so lange stehen. Das Bild wird fuer
  // veraltet erklaert, danach laufen Bilder im Takt, bis das neue da ist. Gemessen wird das teuerste dieser Bilder (alle
  // GL-Dreiecke und Zeichenaufrufe, Hauptthread-CPU) gegen ein Bild ohne Neuaufbau.
  {int kacheln=0,ecken=0;for(auto& k:p.mini.top){++kacheln;ecken+=int(k->art.size());}
   auto eins=[&](double& ms,int& tri,int& dr){host_count::value={};Canvas c(g,1280,720,target.get());const double t0=cpu();p.draw(c,1280,720,true,0);ms=cpu()-t0;tri=int(host_count::value.triangles);dr=int(host_count::value.draws);};
   double ruheMs=0,ms=0,maxMs=0;int tri=0,dr=0,maxTri=0,maxDr=0,ruheTri=0,bilder=0;
   for(int i=0;i<5;++i){fahrzeug(can,1100+can*24,3,false,0);eins(ms,tri,dr);ruheMs=std::max(ruheMs,ms);ruheTri=std::max(ruheTri,tri);std::this_thread::sleep_for(std::chrono::milliseconds(34));}
   const int b0=p.mini.texBuilds,s0=p.mini.bild.streifen;p.mini.bild.key=0;p.mini.bild.jobKey=0;p.mini.bild.eckenMax=0;
   for(int i=0;i<90&&p.mini.texBuilds==b0;++i){fahrzeug(can,1100+can*24,3,false,0);eins(ms,tri,dr);++bilder;if(ms>maxMs)maxMs=ms;if(tri>maxTri){maxTri=tri;maxDr=dr;}std::this_thread::sleep_for(std::chrono::milliseconds(34));}
   std::cout<<"KARTE "<<theme<<" neuaufbau="<<(p.mini.texBuilds-b0)<<" kacheln="<<kacheln<<" dreiecke_in_kacheln="<<ecken/3<<" bilder_bis_fertig="<<bilder<<" streifen="<<(p.mini.bild.streifen-s0)<<" groesster_streifen_dreiecke="<<p.mini.bild.eckenMax/3<<" teuerstes_bild: dreiecke="<<maxTri<<" zeichenaufrufe="<<maxDr<<" cpu_ms="<<maxMs<<" (ohne Neuaufbau "<<ruheTri<<" Dreiecke, "<<ruheMs<<" ms; llvmpipe rastert im Aufrufer)\n";
   if(p.mini.texBuilds==b0){std::cout<<"FEHLER "<<theme<<" Kartenbild kam nicht\n";++bad;}
   if(p.mini.bild.eckenMax/3>TopService::STREIFEN_DREIECKE+TopService::STREIFEN_DREIECKE/2){std::cout<<"FEHLER "<<theme<<" Streifen zu gross\n";++bad;}}
  // karte.ppm: Vollbildkarte (Umschalter der Minimap), gleiche Kamera, Gebaeude von oben
  {p.openMap();for(int i=0;i<12;++i){fahrzeug(can,1100+can*24,3,false,0);Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);std::this_thread::sleep_for(std::chrono::milliseconds(34));}
   Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);save(out+"/"+theme+"-karte.ppm",pixels(target->id,1280,720),1280,720);
   std::cout<<"BILD "<<theme<<"-karte vollbild="<<(p.mode==Painter::MAP&&!p.mapSwitching?"ja":"NEIN")<<" kacheln="<<p.mini.top.size()<<"\n";if(p.mode!=Painter::MAP||p.mini.top.empty())++bad;
   // weit.ppm: Vollbildkarte weit herausgezoomt (2.22.1: grobe Kartenstufe statt leerer Karte)
   for(int i=0;i<5;++i)p.miniZoom(1.6);
   for(int i=0;i<40;++i){fahrzeug(can,1100+can*24,3,false,0);Canvas c2(g,1280,720,target.get());p.draw(c2,1280,720,true,0);std::this_thread::sleep_for(std::chrono::milliseconds(34));}
   {Canvas c2(g,1280,720,target.get());p.draw(c2,1280,720,true,0);save(out+"/"+theme+"-weit.ppm",pixels(target->id,1280,720),1280,720);}
   std::cout<<"BILD "<<theme<<"-weit k="<<p.mini.cam.k<<" stufe=z"<<p.mini.topZoom<<" kacheln="<<p.mini.top.size()<<" fehlend="<<p.mini.topMissing<<" status='"<<p.miniStatus(false)<<"'\n";
   if(p.mini.top.empty()||!p.miniStatus(false).empty())++bad;
   for(int i=0;i<5;++i)p.miniZoom(1/1.6);
   p.closeMap();for(int i=0;i<12;++i){fahrzeug(can,1100+can*24,3,false,0);draw();std::this_thread::sleep_for(std::chrono::milliseconds(34));}}
  // aus.ppm: 3D-Fahrt in den Einstellungen abgeschaltet (2.22.1: das Fenster zeigt die Karte von oben, keinen Text)
  {welt3d_app::aktiviert(false);
   for(int i=0;i<40;++i){source.now_ms+=34;fahrzeug(0,840,0,true,0);draw();std::this_thread::sleep_for(std::chrono::milliseconds(20));}
   fahrzeug(0,840,0,true,300);int calls=draw();save(out+"/"+theme+"-aus.ppm",pixels(target->id,1280,720),1280,720);
   std::cout<<"BILD "<<theme<<"-aus fensterkarte="<<(p.fensterDa?"ja":"NEIN")<<" kacheln="<<p.fensterTop.size()<<" welt="<<(b.da?"da":"aus")<<" zeichenaufrufe="<<calls<<"\n";if(!p.fensterDa||b.da)++bad;
   welt3d_app::aktiviert(true);}
  // pause.ppm: Waermepause (2.22.1: das Fenster zeigt solange die Karte von oben, keine Meldung im Fenster)
  {messung::geraet(86,30,0,0,0,0);
   for(int i=0;i<40;++i){source.now_ms+=34;fahrzeug(0,840,0,true,0);draw();std::this_thread::sleep_for(std::chrono::milliseconds(20));}
   fahrzeug(0,840,0,true,300);int calls=draw();save(out+"/"+theme+"-pause.ppm",pixels(target->id,1280,720),1280,720);
   std::cout<<"BILD "<<theme<<"-pause fensterkarte="<<(p.fensterDa?"ja":"NEIN")<<" waermepause="<<welt3d::waermepause()<<" zeichenaufrufe="<<calls<<"\n";if(!p.fensterDa||!welt3d::waermepause())++bad;
   messung::geraet(60,30,0,0,0,0);for(int i=0;i<10;++i){source.now_ms+=34;draw();std::this_thread::sleep_for(std::chrono::milliseconds(20));}}
 }
 welt3d_app::beenden();welt3d_app::test_quelle({});std::cout<<"RESULT fehlend="<<bad<<"\n";return bad?1:0;
}
