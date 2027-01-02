// Real P2 + Kern GLES integration, synthetic suppliers (no CAN traffic, no real positions).
#include "../src/welt3d.h"
#include "../src/welt3d_app.h"
#include "../src/messung.h"
#include "../src/minimap.h"
#include "../src/car.h"
#include "../src/k706.h"
#include "../fahrt/p2_daten.h"
#include "../fahrt/p2_fahrt.h"
#include "../app-fahrt/timing.h"
#include "../app-fahrt/draufsicht.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cassert>
#include <functional>
#include <algorithm>
#include <atomic>
#include <unistd.h>
#include <sys/stat.h>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
#include <chrono>
namespace k706 {HomePos pos;CarC& car(){static CarC c;return c;}HomePos homePos(){return pos;}int homePosNeu(uint64_t seq,HomePos* aus,int max){if(max<1||pos.seq<=seq)return 0;aus[0]=pos;return 1;}}
static void signal(float speed,float course=0,double north=0){static uint64_t seq=0;auto now=k706::elapsed();k706::CarData d;d.speed=speed;d.lastGroup2=now;k706::car().testInject(d,nullptr,nullptr,0);k706::pos={now,north/111319.49,0,speed,course,2,++seq};}
static void wait(){std::this_thread::sleep_for(std::chrono::milliseconds(36));}
static std::vector<uint8_t> pixels(welt3d::Bild b){GLuint f;glGenFramebuffers(1,&f);glBindFramebuffer(GL_FRAMEBUFFER,f);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,b.tex,0);assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);std::vector<uint8_t> p(b.w*b.h*4);glReadPixels(0,0,b.w,b.h,GL_RGBA,GL_UNSIGNED_BYTE,p.data());glBindFramebuffer(GL_FRAMEBUFFER,0);glDeleteFramebuffers(1,&f);return p;}
struct Net : p2::Netz {int requests=0;int get(const std::string& u,std::vector<uint8_t>& b,uint64_t& bytes)override{
 ++requests;if(u==p2::Kachelcache::kTileJson){std::string t="{\"tiles\":[\"https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}\"]}";b.assign(t.begin(),t.end());bytes=b.size();return 200;}b.clear();bytes=0;return 204;
}};
static void cacheTest(const std::string& root){
 p2::ordner_anlegen(root+"/omt/14/1");
 for(int i=1;i<=5;i++){std::string path=root+"/omt/14/1/"+std::to_string(i)+".mvt";FILE* f=std::fopen(path.c_str(),"wb");assert(f);std::fseek(f,16*1024*1024-1,SEEK_SET);std::fputc(0,f);std::fclose(f);}
 Net net;p2::Kachelcache cache;cache.init(root,&net);std::vector<uint8_t> b;assert(cache.lade(14,2,2,b)==1);assert(net.requests==2);assert(cache.lade(14,2,2,b)==0);assert(net.requests==2);assert(b.size()==1&&b[0]==0);assert(cache.lade(23,0,0,b)==-2);
 p2::Kachelcache offline;offline.init(root,nullptr);assert(offline.lade(14,2,2,b)==0);assert(offline.lade(14,2,3,b)==-1);
 uint64_t bytes=0;for(int i=1;i<=5;i++){std::ifstream f(root+"/omt/14/1/"+std::to_string(i)+".mvt",std::ios::binary|std::ios::ate);if(f)bytes+=f.tellg();}assert(bytes<64*1024*1024);std::cout<<"OK cache: 64 MiB bound, eviction, 204 reuse, offline, coordinate validation\n";
}
// 2.22.1 (B6): Zwei Arbeiter teilen sich einen Kachelcache. Solange einer die Vorlage holt oder liest, wartet der andere.
struct Funk : p2::Netz {std::function<int(const std::string&)> tue;std::atomic<int> vorlage{0},kacheln{0};int get(const std::string& u,std::vector<uint8_t>& b,uint64_t& bytes)override{
 const bool v=u==p2::Kachelcache::kTileJson;++(v?vorlage:kacheln);const int st=tue?tue(u):200;if(st!=200)return st;
 std::string t=v?"{\"tiles\":[\"https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}\"]}":"x";b.assign(t.begin(),t.end());bytes=b.size();return 200;
}};
static void schlaf(int ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
static void laderTest(const std::string& root){
 int nr=0;auto ordner=[&]{std::string o=root+"/b6-"+std::to_string(nr++);p2::ordner_anlegen(o+"/omt");return o;};
 for(int lauf=0;lauf<12;lauf++){const std::string o=ordner();Funk net;net.tue=[&](const std::string&){schlaf(lauf%3*15);return 200;};
   if(lauf%2){const std::string v="https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}";assert(p2::datei_schreiben(o+"/omt/vorlage.txt",std::vector<uint8_t>(v.begin(),v.end())));}
   p2::Kachelcache c;c.init(o,&net);std::atomic<int> gut{0};std::vector<std::thread> f;for(int i=0;i<4;i++)f.emplace_back([&,i]{std::vector<uint8_t> b;gut+=c.lade(14,i,lauf,b)==1;});for(auto& x:f)x.join();
   assert(gut==4&&net.kacheln==4&&net.vorlage==(lauf%2?0:1)); }
 // Scheitert der laufende Abruf, versucht es der Wartende selbst; eine Ablehnung gilt fuer beide.
 for(int ablehnung=0;ablehnung<2;ablehnung++){const std::string o=ordner();Funk a,b;std::atomic<bool> los{false};p2::Kachelcache ca,cb;std::vector<uint8_t> m,n;
   ca.init(o,&a);cb.init(o,&b);assert(ca.lade(14,1,1,m)==1&&cb.lade(14,2,1,n)==1);
   a.tue=[&](const std::string&){los=true;schlaf(120);return ablehnung?404:-1;};int ra=0;std::thread f([&]{ra=ca.lade(14,3,3,m);});while(!los)schlaf(1);const int rb=cb.lade(14,3,3,n);f.join();
   if(ablehnung)assert(ra==-2&&rb==-2&&b.kacheln==1);else assert(rb==1&&b.kacheln==2); }
 // Vermisste Kachel: erst wenn ein anderer Lader sie ablegt, zaehlt nachgekommen() weiter.
 {const std::string o=ordner();Funk a,b;p2::Kachelcache ca,cb;std::vector<uint8_t> m;ca.init(o,&a);cb.init(o,&b);a.tue=[](const std::string&){return -1;};
  const auto n0=draufsicht::nachgekommen();assert(ca.lade(14,5,5,m)==-1);assert(cb.lade(14,6,5,m)==1&&draufsicht::nachgekommen()==n0);assert(cb.lade(14,5,5,m)==1&&draufsicht::nachgekommen()==n0+1);
  assert(ca.lade(14,5,5,m)==0);assert(ca.lade(14,7,5,m)==-1);a.tue={};assert(ca.lade(14,7,5,m)==1&&draufsicht::nachgekommen()==n0+1);}
 std::cout<<"OK lader: zwei Arbeiter, eine Vorlage, keine Kachel faelschlich fehlend; Wartender versucht es selbst; vermisste Kacheln gemeldet\n";
}
// 2.22.1 (B6, B7): Kaltstart im Stand, wenn das Netz spaeter kommt. Die Engine misst ihre 30 s mit der echten Uhr; jeder Teil laeuft
// deshalb in einem eigenen Prozess (fahrt_test <ordner> <teil>), alle gleichzeitig (fahrt-teile.sh).
struct Kaltnetz {std::string root;
 int quelle(const std::string& u,std::vector<uint8_t>& b,uint64_t& n)const{if(u==p2::Kachelcache::kTileJson){std::string t="{\"tiles\":[\"https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}\"]}";b.assign(t.begin(),t.end());n=b.size();return 200;}
   const std::string vor="https://tiles.openfreemap.org/synthetic";if(u.rfind(vor,0)!=0||!p2::datei_lesen(root+"/cache/omt"+u.substr(vor.size())+".mvt",b))return 404;n=b.size();return 200;}
 // Auto steht: zeichnen, bis die Welt ruht und (soll) Bildpunkt fuer Bildpunkt die erwartete ist. -1 = in der Zeit nicht
 std::pair<std::vector<uint8_t>,int> bis(const std::vector<uint8_t>* soll,int ms)const{const auto t0=k706::elapsed();std::vector<uint8_t> px;while(k706::elapsed()-t0<ms){signal(0,0);auto b=welt3d::bild(0,true,640,360);if(b.da&&!welt3d::bewegt()){px=pixels(b);if(!soll||px==*soll)return {px,int(k706::elapsed()-t0)};}wait();}return {px,-1};}
 // danach ruht sie wirklich: keine Arbeit, kein Netz, kein weiterer Versuch geplant
 static void ruht(){for(int i=0;i<150&&(welt3d::bewegt()||welt3d::frist()!=INT64_MAX);i++){signal(0,0);welt3d::bild(0,true,640,360);wait();}
   if(welt3d::bewegt()||welt3d_app::netz_erlaubt()||welt3d::frist()!=INT64_MAX)std::cerr<<"ruht nicht: bewegt "<<welt3d::bewegt()<<", Netz "<<welt3d_app::netz_erlaubt()<<", Frist "<<welt3d::frist()<<"\n";assert(!welt3d::bewegt()&&!welt3d_app::netz_erlaubt()&&welt3d::frist()==INT64_MAX);}
};
// So lange scheitert eine Kachel, ab ihrem ersten Abruf: laenger, als die zweite Welt unter Last bis zu ihrem Abruf braucht, kuerzer als die 30 s
// bis zum neuen Versuch der Engine.
constexpr int64_t AUSFALL_MS=20000;
static void spaetTest(int teil,const std::string& root,const std::string& cacheRoot){
 const auto asset=[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);};const Kaltnetz kalt{root};
 const auto soll=kalt.bis(nullptr,90000).first;   // Bezugsbild; unter Last dauert allein das erste Uebersetzen der Shader viele Sekunden
 assert(!soll.empty());welt3d_app::beenden();assert(welt3d::frist()==INT64_MAX);
 auto zeichne=[](int n){for(int i=0;i<n;i++){signal(0,0);welt3d::bild(0,true,640,360);wait();}};
 if(teil==1){   // Bleibt der Abruf ganz aus, plant die ruhende Welt einen neuen Versuch und fordert dafuer ein Bild an.
   std::atomic<bool> netz{false};welt3d_app::einrichten(cacheRoot+"/offline",asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){return netz?kalt.quelle(u,b,n):-1;});
   // Die Frist laeuft ab dem vergeblichen Abruf. Unter Last dauern die ersten Bilder Sekunden (Shader): mit dem Beginn rechnen, nicht mit dem Rest.
   const auto t0=k706::elapsed();zeichne(40);const auto rest=welt3d::frist();assert(rest<=31000&&rest+k706::elapsed()-t0>25000);netz=true;
   const int ms=kalt.bis(&soll,70000).second;assert(ms>=0&&k706::elapsed()-t0>25000);kalt.ruht();std::cout<<"OK spaet 1: Netz erst nach dem Start da, im Stand selbst nachgeholt nach "<<ms/1000<<" s\n";welt3d_app::beenden();
 }else if(teil==2||teil==3){   // B7: Genau eine von mehreren Kacheln scheitert, AUSFALL_MS lang (die am Standort, eine daneben). Der Ort liegt auf einer
   // Ursprungsgrenze der Engine: zwei Welten fragen dieselbe Kachel, darum nach Zeit und nicht nach Anzahl.
   const std::string welche=teil==2?"/14/8192/8191":"/14/8191/8191";std::atomic<int> gescheitert{0},andere{0};std::atomic<int64_t> h0{0};
   welt3d_app::einrichten(cacheRoot+"/einzeln",asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){if(u.size()>welche.size()&&!u.compare(u.size()-welche.size(),welche.size(),welche)){int64_t leer=0;h0.compare_exchange_strong(leer,k706::elapsed());if(k706::elapsed()<h0+AUSFALL_MS){++gescheitert;return -1;}}else ++andere;return kalt.quelle(u,b,n);});
   const int ms=kalt.bis(&soll,80000).second;if(ms<=20000||!gescheitert||andere<3)std::cerr<<"B7 "<<welche<<": "<<ms<<" ms, gescheitert "<<gescheitert<<", andere "<<andere<<"\n";assert(ms>20000&&gescheitert&&andere>=3);
   kalt.ruht();std::cout<<"OK spaet "<<teil<<": eine einzelne Kachel scheitert, nach "<<ms/1000<<" s im Stand im Bild\n";welt3d_app::beenden();
 }else if(teil==5){   // B7: Die fehlende Kachel kommt in der Fahrt nach, und genau dann haelt das Auto an.
   const std::string welche="/14/8192/8191";std::atomic<bool> nachher{false};std::atomic<int64_t> h0{0};const auto start=k706::elapsed();
   welt3d_app::einrichten(cacheRoot+"/anhalten",asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){const bool die=u.size()>welche.size()&&!u.compare(u.size()-welche.size(),welche.size(),welche);if(die){int64_t leer=0;h0.compare_exchange_strong(leer,k706::elapsed());if(k706::elapsed()<h0+AUSFALL_MS)return -1;}const int st=kalt.quelle(u,b,n);if(die)nachher=true;return st;});
   while(!nachher&&k706::elapsed()-start<90000){signal(5,0,0);welt3d::bild(0,true,640,360);schlaf(5);}assert(nachher&&k706::elapsed()-h0>20000);
   const auto steht=kalt.bis(nullptr,60000).first;assert(!steht.empty());kalt.ruht();
   // Gegenstueck: dieselbe Lage, alle Zellen nach einem Designwechsel neu gebaut
   for(int i=0;i<400&&(i<3||welt3d::bewegt());i++){signal(0,0);welt3d::bild(0,false,640,360);wait();}const auto neu=kalt.bis(nullptr,60000).first;
   assert(steht==neu);std::cout<<"OK spaet 5: Kachel kommt beim Anhalten nach und ist im Stand im Bild\n";welt3d_app::beenden();
 }else if(teil==9){   // Die gespeicherte Kachel am Standort ist beschaedigt (halbe Datei): verwerfen und neu holen statt leerer Welt.
   const std::string ordner=cacheRoot+"/kaputt",datei=ordner+"/omt/14/8192/8191.mvt";std::vector<uint8_t> ganz,jetzt;assert(p2::datei_lesen(root+"/cache/omt/14/8192/8191.mvt",ganz)&&ganz.size()>40);
   for(const char* d:{"","/omt","/omt/14","/omt/14/8192"})mkdir((ordner+d).c_str(),0755);{std::ofstream f(datei,std::ios::binary);f.write((const char*)ganz.data(),std::streamsize(ganz.size()/2));}
   std::atomic<int> geholt{0};welt3d_app::einrichten(ordner,asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){geholt+=u.find("/14/8192/8191")!=std::string::npos;return kalt.quelle(u,b,n);});
   const int ms=kalt.bis(&soll,60000).second;assert(ms>=0&&geholt==1);assert(p2::datei_lesen(datei,jetzt)&&jetzt==ganz);kalt.ruht();std::cout<<"OK spaet 9: beschaedigte Kachel ersetzt, Welt vollstaendig nach "<<ms<<" ms\n";welt3d_app::beenden();
 }else{assert(teil==4);   // B7: Die ersten Abrufe haengen laenger als das Ladefenster (20 s). Der Stand sieht einmal je Sekunde nach.
   std::atomic<int> gehangen{0};const auto h0=k706::elapsed();
   welt3d_app::einrichten(cacheRoot+"/haengt",asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){const auto rest=h0+24000-k706::elapsed();if(rest>0){++gehangen;schlaf(int(rest));return -1;}return kalt.quelle(u,b,n);});
   bool lauert=false;while(k706::elapsed()-h0<23000){zeichne(1);if(!welt3d::bewegt()){lauert=true;assert(welt3d::frist()<=1000&&welt3d_app::netz_erlaubt());}}assert(lauert&&gehangen>0);
   const int ms=kalt.bis(&soll,50000).second;assert(ms>=0);kalt.ruht();std::cout<<"OK spaet 4: erste Abrufe haengen 24 s, Welt vollstaendig "<<ms/1000<<" s danach\n";welt3d_app::beenden();
 }
 assert(glGetError()==GL_NO_ERROR);
}
// 2.22.1: keine Aussetzer von ein bis zwei Bildern an Kreuzungen. Dreimal fast dieselbe Lage (je 3 mm weiter): was nur im mittleren
// Bild anders ist, ist keine Bewegung, sondern eine Flaeche, die sich mit einer anderen um die Tiefe streitet. Die Engine zeichnet
// gleiche Lagen gleich (keine Uhr), der Test haengt also nicht am Tempo des Rechners. Ort: weitester Punkt vom Ursprung der Welt.
static void kantenTest(const std::string& root,const char* look){
 GLuint fb,tex,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,640,360);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
 glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,640,360);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,rb);assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
 p2::FahrtStart s;s.asset=[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);};s.cache_ordner=root+"/kreuzung";assert(p2::fahrt_start(s,640,360));p2::fahrt_ziel_haelt(true);
 const p2::FahrtFenster f;p2::FahrtStat st;const double mitte=100*2*3.14159265358979*6378137/16384/4096,grad=3.14159265358979/180*6378137;int fehler=0;
 auto lage=[&](double nord,double ost,float kurs){p2::FahrtLage l;l.gueltig=true;l.lon=(mitte+ost)/grad;l.lat=nord/grad;l.kurs_grad=kurs;l.kmh=30;return l;};
 auto bild=[&](const p2::FahrtLage& l,std::vector<uint8_t>& p){p2::fahrt_bild(fb,f,l,false,st);p.resize(640*360*4);glBindFramebuffer(GL_FRAMEBUFFER,fb);glReadPixels(0,0,640,360,GL_RGBA,GL_UNSIGNED_BYTE,p.data());};
 for(bool dunkel:{true,false}){
   assert(p2::fahrt_look(look,dunkel));std::vector<uint8_t> a,b,c;int ruhig=0;for(int i=0;i<4000&&ruhig<3;i++){bild(lage(40,0,0),a);ruhig=st.zellen_offen||st.zellen_wartend?0:ruhig+1;if(!ruhig)schlaf(2);}assert(ruhig==3);
   int aussetzer=0,groesster=0,lagen=0;size_t bunt=0;for(size_t i=4;i<a.size();i+=4)bunt+=a[i]!=a[0];assert(bunt>1000);
   for(double nord=40;nord<240;nord+=.97){const float kurs=lagen%4==3?float(lagen%90-45):float(lagen%7-3);const double ost=(lagen%5-2)*.4;++lagen;
     bild(lage(nord-.003,ost,kurs),a);bild(lage(nord,ost,kurs),b);bild(lage(nord+.003,ost,kurs),c);int n=0;
     for(size_t i=0;i<a.size();i+=4){int ab=0,ac=0;for(int k=0;k<3;k++){ab=std::max(ab,std::abs(a[i+k]-b[i+k]));ac=std::max(ac,std::abs(a[i+k]-c[i+k]));}n+=ab>24&&ac<8;}
     if(n>=12)++aussetzer;groesster=std::max(groesster,n);}
   std::cout<<(aussetzer?"FEHLER":"OK")<<" Kanten "<<look<<(dunkel?" dunkel":" hell")<<": "<<aussetzer<<" von "<<lagen<<" Lagen mit Aussetzer, groesster "<<groesster<<" Bildpunkte\n";fehler+=aussetzer;}
 p2::fahrt_stop();glDeleteFramebuffers(1,&fb);glDeleteTextures(1,&tex);glDeleteRenderbuffers(1,&rb);assert(glGetError()==GL_NO_ERROR);if(fehler)std::exit(1);
}
// 2.22.6: Fahrbahnmarkierung nach Astra. Das Auto steht auf der Mitte einer geraden Strasse und rueckt eine halbe Strichlaenge-und-Luecke
// (4,5 m) vor: Auf breiten Strassen wechselt die Mittellinie Strich und Luecke, auf schmalen gibt es keine.
static void markTest(const std::string& root,const char* look){
 GLuint fb,tex,rb;glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,640,360);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
 glGenRenderbuffers(1,&rb);glBindRenderbuffer(GL_RENDERBUFFER,rb);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,640,360);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,rb);assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
 const double mitte=100*2*3.14159265358979*6378137/16384/4096,grad=3.14159265358979/180*6378137;int zahl[2][2]={};
 for(int schmal:{0,1}){p2::FahrtStart s;s.asset=[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);};s.cache_ordner=root+(schmal?"/schmal":"/breit");assert(p2::fahrt_start(s,640,360));p2::fahrt_ziel_haelt(true);
  const p2::FahrtFenster f;p2::FahrtStat st;
  auto bild=[&](double nord,std::vector<uint8_t>& p){p2::FahrtLage l;l.gueltig=true;l.lon=mitte/grad;l.lat=nord/grad;l.kurs_grad=0;l.kmh=30;p2::fahrt_bild(fb,f,l,false,st);p.resize(640*360*4);glBindFramebuffer(GL_FRAMEBUFFER,fb);glReadPixels(0,0,640,360,GL_RGBA,GL_UNSIGNED_BYTE,p.data());};
  for(int hell:{0,1}){assert(p2::fahrt_look(look,!hell));std::vector<uint8_t> a,b;int ruhig=0;for(int i=0;i<4000&&ruhig<3;i++){bild(i%2?80:80.003,a);ruhig=st.zellen_offen||st.zellen_wartend?0:ruhig+1;if(!ruhig)schlaf(2);}assert(ruhig==3);
   for(double n:{80.,82.,84.}){bild(n,a);bild(n+4.5,b);for(int y=0;y<150;y++)for(int x=308;x<332;x++){const size_t i=(size_t(y)*640+x)*4;int d=0;for(int k=0;k<3;k++)d=std::max(d,std::abs(a[i+k]-b[i+k]));zahl[schmal][hell]+=d>24;}}}
  p2::fahrt_stop();}
 glDeleteFramebuffers(1,&fb);glDeleteTextures(1,&tex);glDeleteRenderbuffers(1,&rb);assert(glGetError()==GL_NO_ERROR);bool gut=true;
 for(int h:{0,1}){const bool ok=zahl[0][h]>=250&&zahl[1][h]*4<zahl[0][h];gut=gut&&ok;std::cout<<(ok?"OK":"FEHLER")<<" Markierung "<<look<<(h?" hell":" dunkel")<<": Mittellinie auf breiter Strasse "<<zahl[0][h]<<" Bildpunkte, auf schmaler "<<zahl[1][h]<<"\n";}
 if(!gut)std::exit(1);
}
int main(int argc,char** argv){assert(argc==2||argc==3);const int teil=argc==3?std::atoi(argv[2]):0;std::cout<<std::unitbuf;std::string root=argv[1];std::string cacheRoot=root+"/cache-test-XXXXXX";assert(mkdtemp(&cacheRoot[0]));
 if(!teil){cacheTest(cacheRoot);laderTest(cacheRoot);}
 assert(fahrt_gl::query_plausible(15,100));assert(!fahrt_gl::query_plausible(1000,50));assert(!fahrt_gl::query_plausible(NAN,50));assert(!fahrt_gl::query_plausible(-1,50));
 messung::zuruecksetzen();messung::geraet(-5,-10,INT32_MIN,INT32_MIN,INT32_MIN,INT32_MIN);messung::bild(1000000000,1);
 auto cold=messung::abschluss("2.21.0");assert(cold.find("\"soc_c\":{\"n\":1,\"mean\":-5.000,\"max\":-5.000}")!=std::string::npos);assert(cold.find("\"battery_c\":{\"n\":1,\"mean\":-10.000,\"max\":-10.000}")!=std::string::npos);
 // 2.22.1 (H3): Streifen des Kartenbilds in der Selbstmessung (Dreiecke und CPU-Zeit je Streifen)
 messung::zuruecksetzen();messung::bild(1000000000,1);messung::kartenbild(2400,1.5f);messung::kartenbild(900,0.5f);
 {auto k=messung::abschluss("2.22.1");assert(k.find("\"map_build_triangles\":{\"n\":2,\"mean\":1650.000,\"max\":2400.000}")!=std::string::npos);assert(k.find("\"map_build_cpu_ms\":{\"n\":2")!=std::string::npos);assert(k.find("\"app\":\"2.22.1\"")!=std::string::npos);}
 messung::zuruecksetzen();messung::variante(0,true);messung::zustand(true,true);messung::bild(1000000000,2);messung::bild(1100000000,4);messung::gpu_probe(1,false);messung::gpu_probe(-1,true);messung::cache_bytes(123);
 auto json=messung::abschluss("2.21.0");assert(json.find("\"missed_30hz\":2")!=std::string::npos);assert(json.find("\"gpu_discarded\":1")!=std::string::npos);assert(json.find("\"cache_bytes\":123")!=std::string::npos);assert(json.find("lat")==std::string::npos);std::cout<<json;
 assert(!welt3d::bild(0,true,640,360).da);
 EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(d,nullptr,nullptr));eglBindAPI(EGL_OPENGL_ES_API);
 EGLint attrs[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE};EGLConfig cfg;EGLint n;assert(eglChooseConfig(d,attrs,&cfg,1,&n)&&n);
 EGLint ca[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(ctx!=EGL_NO_CONTEXT);assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
 const char* renderer=(const char*)glGetString(GL_RENDERER);assert(renderer&&std::strstr(renderer,"llvmpipe"));std::cout<<"Renderer: "<<renderer<<'\n';
 int gets=0;welt3d_app::einrichten(root+"/cache",[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);},[&](const std::string&,std::vector<uint8_t>&,uint64_t&){++gets;return -1;});welt3d_app::aktiviert(true);
 if(teil>=6&&teil<9){const char* look[]={"violett","vektor","flutlicht"};kantenTest(root,look[teil-6]);markTest(root,look[teil-6]);return 0;}
 if(teil){spaetTest(teil,root,cacheRoot);return 0;}
 // The rejected CRT profile must never be shown. A missing Vektor asset is explicit.
 { std::vector<uint8_t> v;if(!p2::datei_lesen(root+"/assets/themes/astra-vektor-nacht.theme",v)){signal(30);assert(!welt3d::bild(1,true,436,216).da);assert(std::strstr(welt3d::grund(),"Vektor"));} }
 for(int look=0;look<3;look++)for(bool dark:{true,false}){
    if(look==1){std::vector<uint8_t> v;if(!p2::datei_lesen(root+"/assets/themes/astra-vektor-nacht.theme",v))continue;}
    signal(30);welt3d::Bild b;std::vector<double> cost;std::vector<uint8_t> early;
    for(int i=0;i<55;i++){signal(30,i*.2f,i*2.0);auto begin=k706::nanoTime();b=welt3d::bild(look,dark,640,360);cost.push_back((k706::nanoTime()-begin)/1e6);if(i==10&&b.da)early=pixels(b);wait();}
    std::sort(cost.begin(),cost.end());std::cout<<"HOST API wall ms (55 moving synthetic poses, startup/loading included), look="<<look<<" dark="<<dark<<" p50="<<cost[27]<<" p95="<<cost[52]<<" p99/max="<<cost[54]<<"\n";
    std::cout<<messung::anzeige()<<"\n";
    assert(b.da&&b.tex);auto image=pixels(b);assert(!early.empty()&&early!=image);size_t varied=0;for(size_t i=4;i<image.size();i+=4)if(image[i]!=image[0])++varied;assert(varied>1000);
    // Stand holds exact pixels despite fresh noisy course, and restores caller GL state.
    // Stand: warten, bis das Nachladen im Stand fertig ist (unter Last dauert der Lader laenger als acht Bilder).
    signal(0);for(int i=0;i<8||(welt3d::bewegt()&&i<600);i++){if(i==4)signal(0);b=welt3d::bild(look,dark,640,360);wait();}   // der Ort springt 108 m: gilt ab der zweiten Meldung
    auto still=pixels(b);glViewport(3,5,71,79);glScissor(7,9,65,66);glEnable(GL_SCISSOR_TEST);glEnable(GL_BLEND);glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE,GL_ONE,GL_ZERO);glActiveTexture(GL_TEXTURE3);
    signal(0,90);b=welt3d::bild(look,dark,640,360);GLint v[4];glGetIntegerv(GL_VIEWPORT,v);assert(v[0]==3&&v[1]==5&&v[2]==71&&v[3]==79);GLint active;glGetIntegerv(GL_ACTIVE_TEXTURE,&active);assert(active==GL_TEXTURE3);assert(glIsEnabled(GL_BLEND)&&glIsEnabled(GL_SCISSOR_TEST));glDisable(GL_SCISSOR_TEST);assert(pixels(b)==still);assert(!welt3d::bewegt());
    std::vector<std::vector<uint8_t>> turn;
    // Gleiche Lage aus beiden Anfahrrichtungen: Die Kamera setzt je Lage neu auf (lage_neu), die Welt behaelt ihre Vorgeschichte.
    auto an=[&](int angle){welt3d_app::lage_neu();signal(0,angle,angle*40.0);for(int i=0;i<8||(welt3d::bewegt()&&i<600);i++){b=welt3d::bild(look,dark,640,360);wait();}return pixels(b);};
    for(int angle=0;angle<=3;angle++)turn.push_back(an(angle));
    for(int angle=3;angle>=0;angle--){auto reverse=an(angle);if(reverse!=turn[angle]){size_t count=0;int maxdiff=0;for(size_t k=0;k<reverse.size();k++){int diff=std::abs(int(reverse[k])-int(turn[angle][k]));if(diff)++count;maxdiff=std::max(maxdiff,diff);}std::cerr<<"POSE-DIFF look="<<look<<" dark="<<dark<<" angle="<<angle<<" channels="<<count<<" max="<<maxdiff<<"\n";std::ofstream(root+"/forward.rgba",std::ios::binary).write((const char*)turn[angle].data(),turn[angle].size());std::ofstream(root+"/reverse.rgba",std::ios::binary).write((const char*)reverse.data(),reverse.size());assert(false);}}
    assert(glGetError()==GL_NO_ERROR);std::cout<<"OK look "<<look<<" dark "<<dark<<": world, stand pixels, GL state\n";
 }
 // 2.21 (Lauf 5): geparktes Auto nach kaltem Start, GPS-Fix ohne Kurs. Die Welt erscheint aus dem Zwischenspeicher
 // (Regel W-Kurs: Blick nach Norden), danach ist Stand = keine Arbeit, kein Netz, kein neues Bild.
 { welt3d_app::beenden();bool da=false;auto t0=k706::elapsed();int calls=0;
   while(k706::elapsed()-t0<30000){signal(0,-1);auto b=welt3d::bild(0,true,640,360);++calls;da=b.da;if(da&&!welt3d::bewegt())break;wait();}
   assert(da&&!welt3d::bewegt()&&!welt3d_app::netz_erlaubt());
   int before=gets;for(int i=0;i<10;i++){signal(0,-1);auto b=welt3d::bild(0,true,640,360);assert(b.da&&!b.neu);wait();}assert(gets==before);
   std::cout<<"OK stand: Welt ohne Bewegung und ohne Kurs nach "<<(k706::elapsed()-t0)<<" ms / "<<calls<<" Aufrufen, danach keine Arbeit\n"; }
 // 2.22.1 (B2): Rueckkehr nach HOME. In der Pause gibt die Engine die Welt frei; danach steht das letzte fertige Weltbild, bis
 // das neue da ist – nie nur Himmel und Boden. Im Stand am selben Ort sind alle Bilder bildpunktgleich. Ein anderes Theme
 // endet beim neuen Weltbild; nach dem Beenden gibt es kein gehaltenes Bild mehr.
 { auto ruhe=[&](int look,bool dark){welt3d::Bild b;for(int i=0;i<800;i++){signal(0);b=welt3d::bild(look,dark,640,360);if(b.da&&!welt3d::bewegt())break;wait();}assert(b.da&&!welt3d::bewegt());return b;};
   welt3d_app::beenden();auto b=ruhe(0,true);const auto soll=pixels(b);int gehalten=0,anders=0;
   for(int runde=0;runde<3;runde++){welt3d::pause(true);assert(!welt3d::bild(0,true,640,360).da);welt3d::pause(true);welt3d::pause(false);   // mehrfache Pause wie beim Zeichnen der Einstellungen
     if(runde==1){welt3d::kartenwechsel(true);for(int i=0;i<5;i++){signal(0);b=welt3d::bild(0,true,640,360);assert(b.da&&b.tex&&!b.neu&&!welt3d_app::netz_erlaubt());assert(pixels(b)==soll);wait();}welt3d::kartenwechsel(false);}
     unsigned erst=0;
     for(int i=0;i<800;i++){signal(0);b=welt3d::bild(0,true,640,360);assert(b.da&&b.tex);if(!i)erst=b.tex;if(b.tex==erst)++gehalten;if(pixels(b)!=soll)++anders;if(i>3&&!welt3d::bewegt())break;wait();}
     assert(!welt3d::bewegt()); }
   assert(anders==0&&gehalten>=3);
   welt3d::pause(true);welt3d::pause(false);signal(0);b=welt3d::bild(0,false,640,360);assert(b.da&&pixels(b)==soll);b=ruhe(0,false);assert(pixels(b)!=soll);   // anderes Theme: altes Bild, dann das neue
   welt3d::pause(true);welt3d_app::beenden();welt3d::pause(false);signal(0);b=welt3d::bild(0,true,640,360);assert(!b.da||pixels(b)!=soll);
   // In der Fahrt haelt das alte Bild hoechstens HALT_FAHRT_MS; danach faehrt die Welt.
   ruhe(0,true);welt3d::pause(true);welt3d::pause(false);{const auto t0=k706::elapsed();std::vector<uint8_t> erstes;bool bewegt=false;
     for(int i=0;i<400&&!bewegt&&k706::elapsed()-t0<4000;i++){signal(30,0,i*.3);b=welt3d::bild(0,true,640,360);assert(b.da);auto px=pixels(b);if(erstes.empty())erstes=px;else bewegt=px!=erstes;wait();}
     assert(bewegt);assert(k706::elapsed()-t0<3000);}
   assert(glGetError()==GL_NO_ERROR);std::cout<<"OK rueckkehr: letztes Weltbild steht, bis das neue da ist ("<<gehalten<<" gehaltene Bilder, 0 abweichend); Theme und Fahrt loesen es ab\n"; }
 // 2.22.1 (B4): Design- und Tag/Nacht-Wechsel bei offenem Cockpit, 3D-Fahrt aus und wieder an. Kein Bild zeigt nur Himmel und Boden:
 // Im Stand ist jedes Bild entweder das alte oder das fertige neue, in der Fahrt hat jedes Bild Gebaeude und Strassen.
 { auto ruhe=[&](int look,bool dark){welt3d::Bild b;for(int i=0;i<800;i++){signal(0);b=welt3d::bild(look,dark,640,360);if(b.da&&!welt3d::bewegt())break;wait();}assert(b.da&&!welt3d::bewegt());return pixels(b);};
   auto kanten=[](const std::vector<uint8_t>& p){size_t n=0;for(size_t i=0;i+12<p.size();i+=4)if(std::abs(p[i]-p[i+8])+std::abs(p[i+1]-p[i+9])+std::abs(p[i+2]-p[i+10])>30)++n;return n;};
   struct W{int look;bool dark;};std::vector<W> folge={{0,true},{0,false},{2,false},{2,true},{0,true}};
   {std::vector<uint8_t> v;if(p2::datei_lesen(root+"/assets/themes/astra-vektor-nacht.theme",v))folge={{0,true},{0,false},{1,false},{1,true},{2,true},{2,false},{0,true}};}
   welt3d_app::beenden();std::vector<std::vector<uint8_t>> fertig;for(auto f:folge)fertig.push_back(ruhe(f.look,f.dark));
   int alt=0,neu=0,fremd=0;
   for(size_t k=1;k<folge.size();k++){ruhe(folge[k-1].look,folge[k-1].dark);bool da=false;
     for(int i=0;i<800;i++){signal(0);auto b=welt3d::bild(folge[k].look,folge[k].dark,640,360);assert(b.da&&b.tex);auto px=pixels(b);if(px==fertig[k]){da=true;++neu;}else if(!da&&px==fertig[k-1])++alt;else ++fremd;if(!welt3d::bewegt())break;wait();}
     assert(da);}
   assert(fremd==0&&alt>=int(folge.size())-1);
   // zurueck, bevor das neue Design steht: das gehaltene Bild bleibt das fertige
   ruhe(0,true);signal(0);welt3d::bild(0,false,640,360);for(int i=0;i<800;i++){signal(0);auto b=welt3d::bild(0,true,640,360);assert(b.da&&pixels(b)==fertig[0]);if(!welt3d::bewegt())break;wait();}
   // 3D-Fahrt abschalten (Fenster zeigt die Karte), wieder einschalten: das letzte Weltbild steht, bis das neue da ist
   welt3d_app::aktiviert(false);for(int i=0;i<3;i++){signal(0);assert(!welt3d::bild(0,true,640,360).da&&welt3d::ersatz());auto l=welt3d::letztes();assert(l.da&&l.tex&&!l.neu&&pixels(l)==fertig[0]);}   // B5: letztes() fuer das Cockpit, auch nach dem Verbergen
   welt3d::pause(true);{auto l=welt3d::letztes();assert(l.da&&pixels(l)==fertig[0]);}welt3d::pause(false);welt3d_app::aktiviert(true);
   for(int i=0;i<800;i++){signal(0);auto b=welt3d::bild(0,true,640,360);assert(b.da&&pixels(b)==fertig[0]);if(!welt3d::bewegt())break;wait();}
   // in der Fahrt
   size_t kleinster=SIZE_MAX,voll=0;double weg=0;auto fahre=[&](bool dark,int n,bool zaehlt){for(int i=0;i<n;i++){weg+=.3;signal(30,0,weg);auto b=welt3d::bild(0,dark,640,360);assert(!zaehlt||b.da);if(zaehlt)kleinster=std::min(kleinster,kanten(pixels(b)));else if(b.da)voll=kanten(pixels(b));wait();}};
   fahre(true,80,false);for(int r=0;r<4;r++){fahre(r%2!=0,25,true);}
   welt3d_app::beenden();assert(!welt3d::letztes().da);
   assert(voll>200&&kleinster*4>voll);   // Himmel und Boden allein haben rund ein Achtel der Kanten
   assert(glGetError()==GL_NO_ERROR);std::cout<<"OK designwechsel: nie nur Himmel und Boden ("<<alt<<" gehaltene, "<<neu<<" neue, 0 andere Bilder; Fahrt: Kanten mindestens "<<kleinster<<" von "<<voll<<")\n"; }
 // 2.22.1 (B6): leerer Zwischenspeicher, langsames Netz, Auto steht. Die Welt ist nach wenigen Sekunden vollstaendig – nie dauerhaft
 // Himmel und Boden. Ebenso, wenn ihr eigener Abruf scheitert und die Kacheln spaeter ueber die Karte kommen.
 { const auto asset=[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);};
   Kaltnetz kalt{root};auto quelle=[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){return kalt.quelle(u,b,n);};auto bis=[&](const std::vector<uint8_t>* soll,int ms){return kalt.bis(soll,ms);};
   welt3d_app::beenden();const auto soll=bis(nullptr,60000).first;assert(!soll.empty());int laengste=0;
   for(int lauf=0;lauf<8;lauf++){welt3d_app::beenden();std::atomic<unsigned> nr{unsigned(lauf)};
     welt3d_app::einrichten(cacheRoot+"/kalt"+std::to_string(lauf),asset,[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& n){schlaf(40+int(nr++*37%120));return quelle(u,b,n);});
     const int ms=bis(&soll,8000).second;assert(ms>=0);laengste=std::max(laengste,ms);welt3d_app::beenden();for(int i=0;p2::fahrt_lader_aktiv()&&i<200;i++)schlaf(10); }
   // Eigener Abruf scheitert; ein anderer Lader (die Karte) legt die Kacheln danach ab.
   const std::string ohne=cacheRoot+"/nachgekommen";welt3d_app::einrichten(ohne,asset,[](const std::string&,std::vector<uint8_t>&,uint64_t&){return -1;});
   for(int i=0;i<40;i++){signal(0,0);welt3d::bild(0,true,640,360);wait();}
   {auto leer=pixels(welt3d::bild(0,true,640,360));assert(leer!=soll);}
   {struct K:p2::Netz{decltype(quelle)* q;int get(const std::string& u,std::vector<uint8_t>& b,uint64_t& n)override{return (*q)(u,b,n);}} k;k.q=&quelle;p2::Kachelcache karte;karte.init(ohne,&k);std::vector<uint8_t> m;for(int x=8190;x<8194;x++)for(int y=8189;y<8194;y++)karte.lade(14,x,y,m);}
   const int nach=bis(&soll,6000).second;assert(nach>=0);
   welt3d_app::beenden();welt3d_app::einrichten(root+"/cache",asset,[&](const std::string&,std::vector<uint8_t>&,uint64_t&){++gets;return -1;});
   assert(glGetError()==GL_NO_ERROR);std::cout<<"OK kaltstart: 8 von 8 mit langsamem Netz vollstaendig (laengstens "<<laengste<<" ms); ueber die Karte nachgekommen in "<<nach<<" ms\n"; }
 // 2.21.1 (Chris, 31.12.: "kein GPS", "Bild bewegt sich nicht"): Ein Standort ist bekannt, aber der juengste Fix ist alt
 // (in der Fahrt kommen keine neuen), ungenau oder ohne Genauigkeitsangabe. Bis 2.21.0 gab es dann kein Bild und
 // "Kein GPS". Jetzt steht die Welt am letzten bekannten Standort; "Kein GPS" nur ganz ohne Standort.
 { static uint64_t nr=1u<<30;
   auto zeigt=[&](float can,int64_t alter,float acc,double north){
     welt3d_app::beenden();const auto t=k706::elapsed();k706::pos={t-alter,north/111319.49,0,can,-1,acc,++nr};welt3d::Bild b;
     for(int i=0;i<800;i++){k706::CarData d;d.speed=can;d.lastGroup2=k706::elapsed();k706::car().testInject(d,nullptr,nullptr,0);b=welt3d::bild(0,true,640,360);if(b.da&&(!welt3d::bewegt()||(can>0&&!alter&&i>60)))break;wait();}   // 2.22.2: in der Fahrt laeuft die Welt weiter
     return b.da; };
   double la=1,lo=1;float ku=0;
   assert(zeigt(50,10000,2,0));assert(!*welt3d::grund());                       // Tacho 50 km/h, Fix 10 s alt
   assert(!welt3d::bewegt());assert(welt3d_app::lage(la,lo,ku)&&std::abs(la)<1e-5&&std::abs(lo)<1e-5);   // Kamera steht am letzten Standort (keine Blindfahrt)
   assert(zeigt(0,600000,2,40));assert(welt3d_app::lage(la,lo,ku)&&std::abs(la*111319.49-40)<1);   // letzter bekannter Standort, 10 min alt
   assert(zeigt(30,0,-1,80));assert(!*welt3d::grund());                          // frisch, ohne Genauigkeitsangabe
   assert(zeigt(30,0,120,120));assert(!*welt3d::grund());                        // frisch, 120 m ungenau
   welt3d_app::beenden();k706::pos={};signal(30);k706::pos={};assert(!welt3d::bild(0,true,640,360).da);assert(!std::strcmp(welt3d::grund(),"Kein GPS"));   // ganz ohne Standort
   assert(!welt3d::ersatz());                                                   // 2.22.1: "Kein GPS" geht vorueber -> kein Ersatzbild im Fenster (Himmel und Boden)
   signal(0);std::cout<<"OK standort: Welt am letzten bekannten Standort (alt, ohne Angabe, ungenau); 'Kein GPS' nur ohne Standort\n"; }
 // 4x-MSAA-Ziel mit einem Resolve je neuem Bild (Vektor-Vorgabe), hier am vorhandenen Violett-Profil erprobt.
 { messung::zuruecksetzen();welt3d_app::msaa(0,4);welt3d::Bild b;
   for(int i=0;i<12;i++){signal(30,i*.2f,i*2.0);b=welt3d::bild(0,true,436,216);messung::bild(k706::nanoTime(),1);wait();}
   for(int i=0;i<40&&(welt3d::bewegt()||i<6);i++){signal(0);b=welt3d::bild(0,true,436,216);wait();}
   assert(b.da&&b.w==436&&b.h==216);auto ms=pixels(b);assert(glGetError()==GL_NO_ERROR);
   messung::bild(1000000000,1);auto j=messung::abschluss("2.21.0");assert(j.find("\"world_msaa\":4")!=std::string::npos);long resolves=0;for(size_t at=0;(at=j.find("\"world_resolves\":",at))!=std::string::npos;at+=17)resolves+=std::atol(j.c_str()+at+17);assert(resolves>0);
   welt3d_app::msaa(0,0);for(int i=0;i<40&&(welt3d::bewegt()||i<6);i++){signal(0);b=welt3d::bild(0,true,436,216);wait();}
   assert(b.da);auto plain=pixels(b);assert(ms.size()==plain.size());size_t klein=0,sichtbar=0,far=0;
   for(size_t i=0;i<ms.size();i+=4){int d=0;for(int c=0;c<3;c++)d=std::max(d,std::abs(int(ms[i+c])-int(plain[i+c])));if(d>0&&d<=8)++klein;if(d>8)++sichtbar;if(d>96)++far;}
   std::cout<<"OK msaa: 4 Proben, "<<resolves<<" Resolves gezaehlt; gegen ohne MSAA bei gleicher Lage von "<<ms.size()/4<<" Pixeln "<<klein<<" um hoechstens 8 Stufen, "<<sichtbar<<" um mehr (Kanten), davon "<<far<<" um mehr als 96\n";
   assert(sichtbar>0&&sichtbar<ms.size()/4/4); }
 messung::geraet(86,NAN,INT32_MIN,INT32_MIN,INT32_MIN,INT32_MIN);signal(30);assert(!welt3d::bild(0,true,640,360).da);assert(std::strstr(welt3d::grund(),"warm"));
 // 2.22.1 (H2): In der Waermepause zeigt das Fenster die Karte von oben; die Karte darf dafuer weiter laden, aber nur solange
 // sie gezeichnet wird (5 s nach dem letzten Kartenbild ist Schluss) – die Welt selbst laedt in der Pause nichts.
 assert(welt3d::waermepause()&&welt3d::ersatz());
 welt3d_app::karte_sichtbar(k706::uptime());assert(welt3d_app::karte_netz_erlaubt());
 welt3d_app::karte_sichtbar(k706::uptime()-welt3d_app::KARTE_NETZ_MS-1);assert(!welt3d_app::karte_netz_erlaubt());
 messung::geraet(80,NAN,INT32_MIN,INT32_MIN,INT32_MIN,INT32_MIN);assert(!welt3d::bild(0,true,640,360).da);
 messung::geraet(77,NAN,INT32_MIN,INT32_MIN,INT32_MIN,INT32_MIN);signal(30);assert(welt3d::bild(0,true,640,360).tex);
 assert(!welt3d::waermepause()&&!welt3d::ersatz());                            // Weltbild wieder da: kein Ersatz
 welt3d_app::karte_sichtbar(k706::uptime());
 welt3d::pause(true);assert(!welt3d::bild(0,true,640,360).da);assert(!welt3d_app::netz_erlaubt());
 assert(!welt3d_app::karte_netz_erlaubt()&&!welt3d::ersatz());                  // Cockpit verdeckt: auch die Karte ruft nichts ab
 welt3d::pause(false);
 // Moving without a cache must leave the loader enabled even while no image exists yet.
 welt3d_app::beenden();std::atomic<int> downloads{0};std::string onlineRoot=root+"/online-XXXXXX";assert(mkdtemp(&onlineRoot[0]));
 welt3d_app::einrichten(onlineRoot,[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);},[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& bytes){++downloads;if(u==p2::Kachelcache::kTileJson){std::string t="{\"tiles\":[\"https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}\"]}";b.assign(t.begin(),t.end());}else b={0};bytes=b.size();return 200;});
 for(int i=0;i<20&&downloads.load()<2;i++){signal(30);welt3d::bild(0,true,640,360);wait();}assert(downloads>=2);
 welt3d::pause(true);wait();int stopped=downloads.load();wait();assert(downloads==stopped);assert(!welt3d_app::netz_erlaubt());welt3d::pause(false);
 std::cout<<"OK loader: empty cache can load while moving, pause blocks new requests\n";
 // Ein haengender Abruf (2 s) darf weder Pause noch Beenden auf dem GL-Thread aufhalten (fahrt_abbrechen/_freigeben/_stop).
 std::atomic<int> slow{0};auto ms=[](std::chrono::steady_clock::time_point a){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-a).count();};
 auto haengen=[&]{welt3d_app::beenden();std::string slowRoot=root+"/slow-XXXXXX";assert(mkdtemp(&slowRoot[0]));int before=slow.load();
  welt3d_app::einrichten(slowRoot,[&](const std::string& p,std::vector<uint8_t>& b){return p2::datei_lesen(root+"/assets/"+p,b);},[&](const std::string& u,std::vector<uint8_t>& b,uint64_t& bytes){if(u==p2::Kachelcache::kTileJson){std::string t="{\"tiles\":[\"https://tiles.openfreemap.org/synthetic/{z}/{x}/{y}\"]}";b.assign(t.begin(),t.end());bytes=b.size();return 200;}++slow;std::this_thread::sleep_for(std::chrono::milliseconds(2000));b={0};bytes=1;return 200;});
  for(int i=0;i<60&&slow.load()==before;i++){signal(30);welt3d::bild(0,true,640,360);wait();}assert(slow.load()>before);};
 auto ausklingen=[&]{for(int i=0;i<100&&p2::fahrt_lader_aktiv()>0;i++)std::this_thread::sleep_for(std::chrono::milliseconds(50));assert(p2::fahrt_lader_aktiv()==0);};
 haengen();auto t0=std::chrono::steady_clock::now();welt3d::pause(true);double pauseMs=ms(t0);assert(p2::fahrt_lader_aktiv()>0);ausklingen();welt3d::pause(false);
 haengen();t0=std::chrono::steady_clock::now();welt3d_app::beenden();double endMs=ms(t0);assert(p2::fahrt_lader_aktiv()>0);ausklingen();
 std::cout<<"stop while request hangs: pause "<<pauseMs<<" ms, shutdown "<<endMs<<" ms\n";
 assert(pauseMs<700&&endMs<700);
 std::cout<<"OK stop: hanging request blocks neither pause nor shutdown; old loader ends on its own\n";
 // Loss after new context exists must never delete that context's texture names.
 EGLContext ctx2=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx2));GLuint sentinel;glGenTextures(1,&sentinel);glBindTexture(GL_TEXTURE_2D,sentinel);assert(glIsTexture(sentinel));welt3d::gl_verloren();assert(glIsTexture(sentinel));assert(glGetError()==GL_NO_ERROR);
 welt3d_app::aktiviert(false);assert(!welt3d::bild(0,true,640,360).da);
 // 2.22.1 (H1): 3D-Fahrt abgeschaltet -> Ersatzbild im Fenster (Karte von oben); ohne die Einwilligung der 3D-Fahrt ruft auch
 // die Karte nichts ab (sie zeigt, was im Zwischenspeicher liegt).
 assert(welt3d::ersatz()&&!std::strcmp(welt3d::grund(),"3D-Fahrt aus"));
 welt3d_app::karte_sichtbar(k706::uptime());assert(!welt3d_app::karte_netz_erlaubt());
 {std::vector<uint8_t> b;uint64_t n=0;int vor=gets;assert(welt3d_app::karte_get("https://tiles.openfreemap.org/planet",b,n)==-1&&gets==vor);}
eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(d,ctx);eglDestroyContext(d,ctx2);eglTerminate(d);
 std::cout<<"OK heat hysteresis, pause, context loss, disabled; offline transport calls="<<gets<<'\n';
}
