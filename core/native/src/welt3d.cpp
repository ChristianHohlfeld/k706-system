// 3D-Fahrt (2.21): owns an isolated target; the engine knows no application/UI state.
#include "welt3d.h"
#include "welt3d_app.h"
#include "welt3d_lage.h"
#include "drive.h"
#include "messung.h"
#include "minimap.h"
#include "car.h"
#include "k706.h"
#include <atomic>
#include <cmath>
#include <mutex>
#include <algorithm>
#include <ctime>
#include <cstring>
#ifdef K706_FAHRT
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include "../fahrt/p2_fahrt.h"
#include "../fahrt/compat.h"
namespace fahrt_gl { extern thread_local bool lost; }
// Only the transport adapter needs this implementation interface.
#include "../fahrt/p2_daten.h"
#include "../app-fahrt/draufsicht.h"
#endif
namespace {
std::atomic<bool> enabled{false}, netAllowed{false};
std::atomic<int64_t> karteBis{0};   // 2.22.1: bis zu dieser Uptime darf die Karte abrufen (welt3d_app::karte_sichtbar)
std::mutex configMutex;
std::string cachePath;
welt3d_app::Asset assets;
welt3d_app::Get httpGet;
const char* reason="3D-Fahrt aus";
bool ersatzF=true;   // 2.22.1: der Grund ist von Dauer -> das Fenster zeigt die Draufsicht (welt3d::ersatz)
bool paused=false, moving=false; std::atomic<bool> warm{false};
// Laden im Stand: nur bis die Sicht steht, hoechstens STAND_LADEN_MS nach dem letzten Fortschritt (nie laenger als
// STAND_LADEN_MAX_MS am Stueck). Danach ist Stand = keine Arbeit, kein Netz.
// Die Welt entsteht hoechstens 30-mal je Sekunde. Bis 2.22.0 stand hier 34: Zwei Displaytakte sind 33,3 ms, in ganzen Millisekunden
// meist 33 – dann blieb das Weltbild ein Bild laenger stehen, waehrend alles andere weiterlief (ungleichmaessige Fahrt).
constexpr int64_t BILD_MS=30;
constexpr int64_t STAND_LADEN_MS=20000, STAND_LADEN_MAX_MS=90000;
bool standLaden=false; int64_t standBis=0, standSeit=0;
int msaaWunsch[3]={0,4,0};
std::function<bool(welt3d_app::Eingang&)> testQuelle;
welt3d_lage::Folger folger;   // Kamerafahrt zwischen den Standortproben, Regeln L-1 bis L-7 in welt3d_lage.h
welt3d_lage::Lage gezeichnet, standOrt;   // Lage des letzten Weltbilds; Lage, fuer die das Ladefenster im Stand laeuft
unsigned testTextur=0;   // je Look: 0 = ohne; Vektor 4x nach Astras P3.2 §3 (Silhouetten der Linien)
std::string attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0";
bool wechselF=false;   // welt3d::kartenwechsel
#ifdef K706_FAHRT
struct Transport : p2::Netz {
 int get(const std::string& u,std::vector<uint8_t>& b,uint64_t& n) override {
    if(!welt3d_app::netz_erlaubt()) return -1;
    welt3d_app::Get fn; {std::lock_guard<std::mutex> l(configMutex);fn=httpGet;}
    return fn?fn(u,b,n):-1;
 }
} transport;
struct State {
 GLint draw=0,read=0,viewport[4]{},scissor[4]{},program=0,vao=0,array=0,renderbuffer=0,active=0;
 GLint textures[16][4]{}, samplers[16]{},srcRgb=0,dstRgb=0,srcA=0,dstA=0,eqRgb=0,eqA=0,depthFunc=0,cullFace=0,frontFace=0;
 GLfloat clear[4]{},depthClear=1,blendColor[4]{},depthRange[2]{},polygon[2]{};
 GLint unpack[5]{},unpackBuffer=0;
 static constexpr GLenum unpackNames[5]={GL_UNPACK_ALIGNMENT,GL_UNPACK_ROW_LENGTH,GL_UNPACK_SKIP_ROWS,GL_UNPACK_SKIP_PIXELS,GL_UNPACK_IMAGE_HEIGHT}; GLboolean color[4]{},depthMask=0;
 static constexpr GLenum caps[8]={GL_BLEND,GL_DEPTH_TEST,GL_SCISSOR_TEST,GL_CULL_FACE,GL_STENCIL_TEST,GL_DITHER,GL_POLYGON_OFFSET_FILL,GL_RASTERIZER_DISCARD};
 GLboolean cap[8]{};
 State(){
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);glGetIntegerv(GL_VIEWPORT,viewport);glGetIntegerv(GL_SCISSOR_BOX,scissor);
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);glGetIntegerv(GL_RENDERBUFFER_BINDING,&renderbuffer);glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    for(int i=0;i<16;++i){glActiveTexture(GL_TEXTURE0+i);glGetIntegerv(GL_TEXTURE_BINDING_2D,&textures[i][0]);glGetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP,&textures[i][1]);glGetIntegerv(GL_TEXTURE_BINDING_3D,&textures[i][2]);glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&textures[i][3]);glGetIntegerv(GL_SAMPLER_BINDING,&samplers[i]);}
    glGetIntegerv(GL_BLEND_SRC_RGB,&srcRgb);glGetIntegerv(GL_BLEND_DST_RGB,&dstRgb);glGetIntegerv(GL_BLEND_SRC_ALPHA,&srcA);glGetIntegerv(GL_BLEND_DST_ALPHA,&dstA);glGetIntegerv(GL_BLEND_EQUATION_RGB,&eqRgb);glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&eqA);
    glGetIntegerv(GL_DEPTH_FUNC,&depthFunc);glGetIntegerv(GL_CULL_FACE_MODE,&cullFace);glGetIntegerv(GL_FRONT_FACE,&frontFace);
    glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);glGetFloatv(GL_DEPTH_CLEAR_VALUE,&depthClear);glGetFloatv(GL_BLEND_COLOR,blendColor);glGetFloatv(GL_DEPTH_RANGE,depthRange);glGetBooleanv(GL_COLOR_WRITEMASK,color);glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&polygon[0]);glGetFloatv(GL_POLYGON_OFFSET_UNITS,&polygon[1]);
    for(int i=0;i<5;i++)glGetIntegerv(unpackNames[i],&unpack[i]);glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpackBuffer);
    for(int i=0;i<8;i++)cap[i]=glIsEnabled(caps[i]);
 }
 ~State(){
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);glBindFramebuffer(GL_READ_FRAMEBUFFER,read);glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);glScissor(scissor[0],scissor[1],scissor[2],scissor[3]);
    glUseProgram(program);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,array);glBindRenderbuffer(GL_RENDERBUFFER,renderbuffer);
    for(int i=0;i<16;i++){glActiveTexture(GL_TEXTURE0+i);glBindTexture(GL_TEXTURE_2D,textures[i][0]);glBindTexture(GL_TEXTURE_CUBE_MAP,textures[i][1]);glBindTexture(GL_TEXTURE_3D,textures[i][2]);glBindTexture(GL_TEXTURE_2D_ARRAY,textures[i][3]);glBindSampler(i,samplers[i]);}glActiveTexture(active);
    glBlendFuncSeparate(srcRgb,dstRgb,srcA,dstA);glBlendEquationSeparate(eqRgb,eqA);glBlendColor(blendColor[0],blendColor[1],blendColor[2],blendColor[3]);
    glDepthFunc(depthFunc);glDepthMask(depthMask);glDepthRangef(depthRange[0],depthRange[1]);glCullFace(cullFace);glFrontFace(frontFace);glColorMask(color[0],color[1],color[2],color[3]);glClearColor(clear[0],clear[1],clear[2],clear[3]);glClearDepthf(depthClear);
    glPolygonOffset(polygon[0],polygon[1]);for(int i=0;i<5;i++)glPixelStorei(unpackNames[i],unpack[i]);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpackBuffer);
    for(int i=0;i<8;i++){if(cap[i])glEnable(caps[i]);else glDisable(caps[i]);}
 }
};
GLuint fb=0,tex=0,depth=0,msFb=0,msColor=0,msDepth=0; int width=0,height=0,samples=0,samplesWant=-1,oldLook=-1;bool oldDark=false,started=false,valid=false;
int64_t lastRender=0; EGLContext owner=EGL_NO_CONTEXT;
bool gemalt=false;   // 2.22: die Textur traegt ein Weltbild des aktuellen Looks (auch ohne Gebaeude: Himmel und Boden am Standort)
p2::FahrtLage pose; uint64_t seq=0;
int64_t genauAt=0;   // 2.21.1: Messzeit des letzten genauen Fixes (<= 50 m), 0 = noch keiner
float lastCourse=-1; uint32_t offen=0, geladen=0;
// 2.22.1 (B2): Beim Pausieren gibt die Engine die Welt frei und braucht danach einige Bilder, bis Gebaeude und Strassen wieder
// stehen. So lange zeigt das Fenster das letzte fertige Weltbild weiter (nur die Farbtextur, kein Ziel, keine Tiefe).
GLuint haltTex=0; int haltW=0,haltH=0; int64_t haltBis=0; double haltDreiecke=0, dreieckeZuletzt=0;
// 2.22.1 (B6): Kacheln, die der Lader der Welt nicht bekam. Die Engine versucht sie fruehestens nach 30 s wieder und nur, solange
// sie Bilder zeichnet; im Stand blieb die Welt deshalb leer. (1) Hat inzwischen ein anderer Lader (die Karte) eine davon abgelegt,
// baut die Engine die Sicht neu aus dem Zwischenspeicher auf (in Fahrt nur, wenn bisher nichts als Himmel und Boden steht). (2) Sonst
// oeffnet der Stand das Ladefenster nach 31, 62, 124 ... hoechstens 300 s noch einmal. Was zu sehen war, steht solange weiter.
// B7: (3) Zellen ueber einer nachgekommenen Kachel baut die Engine neu, ohne sie als offen zu melden. Solange eine Kachel gefehlt hat
// (spaet), zeichnet der Stand deshalb weiter, bis NACH_RUHE_MS lang nichts mehr offen war und sich nichts geaendert hat. (4) Haengt
// ein Abruf laenger als das Ladefenster, sieht der Stand hoechstens bis STAND_LADEN_MAX_MS einmal je Sekunde nach (lauern); danach
// gilt (2).
uint32_t fehlend=0, fehlendStart=0, geladenStart=0; uint64_t nachGesehen=0; int64_t neuAb=0, nachAt=0, nachPause=0, nachRuhe=0, zuletztJetzt=0;
bool nachholen=false, spaet=false, lauern=false, leerF=false;
constexpr int64_t NACH_MS=31000, NACH_MAX_MS=300000, NEU_MS=2000, NACH_RUHE_MS=3000, LAUER_MS=1000;
void nachNeu(){offen=fehlend=0;nachAt=nachPause=0;nachholen=spaet=lauern=false;}   // neue Welt: nichts offen, nichts geplant
constexpr int64_t HALT_MS=3000, HALT_FAHRT_MS=1500;   // laengstens (Stand, Fahrt); danach steht, was die Engine am jetzigen Standort zeigen kann
void haltWeg(bool erase){if(erase&&haltTex)glDeleteTextures(1,&haltTex);haltTex=0;haltW=haltH=0;haltBis=0;}
void dropTarget(bool erase){
 if(erase){glDeleteFramebuffers(1,&fb);glDeleteTextures(1,&tex);glDeleteRenderbuffers(1,&depth);
    if(msFb){glDeleteFramebuffers(1,&msFb);glDeleteRenderbuffers(1,&msColor);glDeleteRenderbuffers(1,&msDepth);}}
 fb=tex=depth=msFb=msColor=msDepth=0;width=height=samples=0;samplesWant=-1;valid=false;gemalt=false;
}
// Das fertige Weltbild aus dem Ziel nehmen und halten (Pause, 3D abgeschaltet, anderes Design, Tag/Nacht). Ein Bild, das selbst noch
// nicht fertig war, ersetzt das gehaltene nicht. Danach fehlt dem Ziel die Farbtextur: der Aufrufer verwirft es.
void halten(){
 if(!tex||!gemalt||!valid||haltBis)return;
 haltWeg(true);haltTex=tex;haltW=width;haltH=height;haltDreiecke=dreieckeZuletzt;
 glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);tex=0;
}
// Ziel: Textur w x h (RGBA8, linear). Ohne MSAA haengt die Tiefe (D24) am selben FBO. Mit MSAA zeichnet die Engine in
// ein eigenes FBO aus zwei Renderbuffern (RGBA8 + D24, n-fach) und welt3d loest nach jedem neuen Bild einmal in die
// Textur auf (GLES-3-Blit). Ohne die geforderte Probenzahl kein stiller Qualitaetsabstrich.
bool targetSize(int w,int h,int want){
 if(fb&&width==w&&height==h&&samplesWant==want)return true;
 dropTarget(true);width=w;height=h;samplesWant=want;glActiveTexture(GL_TEXTURE0);glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);
 glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,w,h);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
 glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
 GLint maxSamples=0;glGetIntegerv(GL_MAX_SAMPLES,&maxSamples);
 if(want>maxSamples){dropTarget(true);return false;}int n=want;
 if(n>1){
    glGenRenderbuffers(1,&msColor);glBindRenderbuffer(GL_RENDERBUFFER,msColor);glRenderbufferStorageMultisample(GL_RENDERBUFFER,n,GL_RGBA8,w,h);
    glGenRenderbuffers(1,&msDepth);glBindRenderbuffer(GL_RENDERBUFFER,msDepth);glRenderbufferStorageMultisample(GL_RENDERBUFFER,n,GL_DEPTH_COMPONENT24,w,h);
    glGenFramebuffers(1,&msFb);glBindFramebuffer(GL_FRAMEBUFFER,msFb);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,msColor);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,msDepth);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE)samples=n;
    else{dropTarget(true);return false;}
    glBindFramebuffer(GL_FRAMEBUFFER,fb);
 }
 if(!samples){glGenRenderbuffers(1,&depth);glBindRenderbuffer(GL_RENDERBUFFER,depth);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);}
 if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){dropTarget(true);return false;}return true;
}
double cpuMs(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000.0+t.tv_nsec/1e6;}
// Keine neuen Netzabrufe, Lader haelt an (nicht blockierend, sobald die Engine fahrt_abbrechen kennt).
void abbrechen(){
#if K706_FAHRT_ABBRECHEN
 if(started)p2::fahrt_abbrechen();
#endif
}
// Speicher der Welt freigeben (Naht: "pause: Speicher frei, kein Netz"). Nur mit fahrt_freigeben() der Engine, denn
// fahrt_stop() des aelteren Engine-Stands wartet auf den Lade-Thread und koennte den GL-Thread bis zum HTTP-Timeout
// anhalten (Surface-Abbau hat Fristen). Ohne die Funktion bleibt die Welt bis Stop/Kontextverlust im Speicher.
void freigeben(){
#if K706_FAHRT_FREIGEBEN
 if(!started&&!fb)return;
 if(eglGetCurrentContext()==EGL_NO_CONTEXT||(owner!=EGL_NO_CONTEXT&&owner!=eglGetCurrentContext()))return;
 State restore;
 if(started)p2::fahrt_freigeben();
 halten();haltBis=0;
 dropTarget(true);lastRender=0;nachNeu();
#endif
}
#endif
}
namespace welt3d_app {
void einrichten(const std::string& c,Asset a,Get g){std::lock_guard<std::mutex> l(configMutex);cachePath=c;assets=std::move(a);httpGet=std::move(g);}
void aktiviert(bool an){enabled.store(an);if(!an){netAllowed.store(false);karteBis.store(0);}}
std::string cache_ordner(){std::lock_guard<std::mutex> l(configMutex);return cachePath;}
int netz_get(const std::string& u,std::vector<uint8_t>& b,uint64_t& n){
 if(!netz_erlaubt())return -1;
 Get fn;{std::lock_guard<std::mutex> l(configMutex);fn=httpGet;}
 return fn?fn(u,b,n):-1;
}
void karte_sichtbar(int64_t jetzt){karteBis.store(jetzt+KARTE_NETZ_MS);}
bool karte_netz_erlaubt(){return enabled.load()&&k706::uptime()<karteBis.load();}
int karte_get(const std::string& u,std::vector<uint8_t>& b,uint64_t& n){
 if(!karte_netz_erlaubt())return -1;
 Get fn;{std::lock_guard<std::mutex> l(configMutex);fn=httpGet;}
 return fn?fn(u,b,n):-1;
}
bool ist_aktiviert(){return enabled.load();}
bool netz_erlaubt(){return netAllowed.load()&&enabled.load();}
void test_quelle(std::function<bool(Eingang&)> q){testQuelle=std::move(q);}
void test_textur(unsigned t){testTextur=t;}
void lage_neu(){folger.zuruecksetzen();}
bool lage(double& lat,double& lon,float& kurs){const auto l=folger.lage();if(!l.gueltig)return false;lat=l.lat;lon=l.lon;kurs=l.kurs;return true;}
void msaa(int look,int n){if(look>=0&&look<3)msaaWunsch[look]=n<2?0:n;}
bool waerme_wechsel(float t){return std::isfinite(t)&&enabled.load()&&(warm.load()?t<=78:t>=85);}
void verborgen(){
 netAllowed=false;karteBis=0;
#ifdef K706_FAHRT
 abbrechen();freigeben();
#endif
}
void beenden(){netAllowed=false;karteBis=0;
#ifdef K706_FAHRT
 if(started)p2::fahrt_stop();started=false;dropTarget(true);haltWeg(true);oldLook=-1;pose={};folger.zuruecksetzen();seq=0;lastRender=0;lastCourse=-1;geladen=0;nachNeu();owner=EGL_NO_CONTEXT;
#endif
 standLaden=false;standBis=standSeit=0;
}
}
namespace welt3d {
const char* grund(){return reason;}
bool waermepause(){return enabled.load()&&warm.load();}
bool ersatz(){return ersatzF;}
Bild letztes(){
#ifdef K706_FAHRT
 if(tex&&gemalt&&valid)return {tex,width,height,true,false};
 if(haltTex)return {haltTex,haltW,haltH,true,false};
#endif
 return {};
}
int64_t frist(){
#ifdef K706_FAHRT
 if(!enabled.load()||paused||warm)return INT64_MAX;
 if(lauern)return std::max<int64_t>(1,lastRender+LAUER_MS-zuletztJetzt);
 if(nachAt>zuletztJetzt)return nachAt-zuletztJetzt;
#endif
 return INT64_MAX;
}
const char* quellen(){return attribution.c_str();}
bool bewegt(){return enabled.load()&&!paused&&!warm&&(moving||standLaden);}
void pause(bool an){
 if(an&&!paused){
#ifdef K706_FAHRT
    abbrechen();
#endif
 }
 if(!an&&paused){standBis=0;folger.zuruecksetzen();}   // Rueckkehr: Stand darf die Sicht einmal vervollstaendigen; die Kamera setzt am aktuellen Standort neu auf (kein Flug)
 paused=an;
 if(an){netAllowed=false;karteBis=0;moving=false;standLaden=false;
#ifdef K706_FAHRT
    // Sofort freigeben: im ruhenden Hintergrund folgt kein weiterer Bildaufruf.
    freigeben();
#endif
 }
}
void kartenwechsel(bool laeuft){wechselF=laeuft;}
void gl_verloren(){
 netAllowed=false;standLaden=false;
#ifdef K706_FAHRT
 // Discard engine names without deleting objects in a replacement context.
 fahrt_gl::lost=true;
 if(started)p2::fahrt_stop();started=false;dropTarget(false);haltWeg(false);oldLook=-1;pose={};folger.zuruecksetzen();seq=0;lastRender=0;geladen=0;nachNeu();owner=EGL_NO_CONTEXT;
 fahrt_gl::lost=false;
#endif
 reason="3D wird vorbereitet";ersatzF=false;
}
Bild bild(int look,bool dark,int w,int h){
 if(testTextur)return {testTextur,w,h,true,true};   // nur Tests: fremde Flaeche statt Welt
 messung::variante(look,dark);
 const auto carNow=k706::car().snapshot(); int64_t now=k706::elapsed();
 bool g2=carNow.g2show(now); float canSpeed=carNow.speed; auto hp=k706::homePos();
 bool rueckSignal=!testQuelle&&k706::drive().view(now).reverse==k706::DS_ON;   // echtes Rueckwaertssignal (MCU), nie aus GPS
 if(testQuelle){welt3d_app::Eingang e;if(testQuelle(e)){now=e.now_ms;g2=e.can;canSpeed=e.can_kmh;hp={e.fix_ms,e.lat,e.lon,e.kmh,e.kurs,e.acc,e.seq};rueckSignal=e.rueck;}}
 moving=g2&&canSpeed>0;
 auto no=[&](const char* why,bool dauer=true){reason=why;ersatzF=dauer;netAllowed=false;standLaden=false;
#ifdef K706_FAHRT
    lauern=false;
#endif
    messung::zustand(moving,false);return Bild{};};
 if(!enabled){
#ifdef K706_FAHRT
    abbrechen();freigeben();
#endif
    return no("3D-Fahrt aus");
 }if(paused)return no("3D pausiert",false);
 float temperature=messung::temperatur();
 if(!warm&&std::isfinite(temperature)&&temperature>=85){warm=true;messung::schutz_ausgeloest();
#ifdef K706_FAHRT
    abbrechen();
#endif
 }
 if(warm&&std::isfinite(temperature)&&temperature<=78){warm=false;standBis=0;}
 if(warm)return no("3D pausiert: Gerät warm");
#ifndef K706_FAHRT
 (void)hp;(void)canSpeed;(void)w;(void)h;
 return no("3D-Engine nicht eingebunden");
#else
 zuletztJetzt=now;
 if(wechselF&&haltTex){reason="";ersatzF=false;netAllowed=false;return {haltTex,haltW,haltH,true,false};}
 // 2.21.1: "Kein GPS" steht nur, wenn es gar keinen Standort gibt. Bis 2.21.0 verschwand die Welt schon, wenn der juengste
 // Fix aelter als 3 s oder ungenauer als 50 m war (auch ohne Genauigkeitsangabe), obwohl ein Standort bekannt war.
 // Jetzt bleibt sie am letzten bekannten Standort stehen; die Kamera faehrt erst mit frischen Fixen weiter (keine Blindfahrt).
 if(!hp.at||!std::isfinite(hp.lat)||!std::isfinite(hp.lon))return no("Kein GPS",false);
 const bool frisch=welt3d_lage::frisch(hp.at,now);
 if(w<=0||h<=0||w>2048||h>2048)return no("3D-Größe ungültig");
 if(eglGetCurrentContext()==EGL_NO_CONTEXT)return no("Kein GLES 3");
 if(owner!=EGL_NO_CONTEXT&&owner!=eglGetCurrentContext())return no("3D-Kontext nicht freigegeben");
 if(!started){const char* version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
 if(!version||!std::strstr(version,"OpenGL ES 3"))return no("Kein GLES 3");}
 if(look<0||look>2)return no("3D-Profil fehlt");
 // Regel W-Kurs: Ein Fix ohne Kurs (Stand, Schritttempo) behaelt den letzten echten Kurs; gab es noch keinen, blickt die
 // Kamera nach Norden, bis der erste echte Kurs kommt. Die Position ist immer die echte.
 if(hp.course>=0&&hp.course<=360)lastCourse=hp.course;
 const float course=lastCourse>=0?lastCourse:0;
 // Stand: CAN meldet 0 km/h; ohne CAN gilt GPS-Tempo unter 3 km/h als Stand (GPS-Rauschen bewegt die Welt nicht).
 // 2.21.1: Ein alter Standort (kein frischer Fix) gilt fuer die Kamera als Stand.
 const bool stationary=!frisch||(g2?canSpeed==0:(hp.kmh>=0&&hp.kmh<3));
 const float kmh=frisch?std::max(0.f,g2?canSpeed:hp.kmh):0.f, vms=kmh/3.6f;
 // Kamerafahrt (welt3d_lage.h): Die Standortproben kommen einmal je Sekunde und legen nur den Weg fest; das Tempo
 // auf dem Weg kommt vom Fahrzeug. Die Kamera laeuft nie rueckwaerts. Sie haelt nur mit echtem Rueckwaertssignal an;
 // ohne Signal folgt sie der Bewegung und steht in Vorwaertsfahrt nur fuer die kurze Drehung nach einem Neuansatz
 // (Abnahme B-1, B-3, B-4, B-5). Bleibt das Signal haengen, steht sie, bis eine Fahrprobe es widerlegt oder der
 // Tacho 25 km/h zeigt. Ein Kurs zaehlt als Fahrtrichtung erst ab 5 km/h GPS-Tempo.
 // 2.21.1: Ein ungenauer Fix fuehrt die Kamera nur als Rueckfall (noch kein genauer oder der letzte ueber 3 s aelter).
 if(!folger.gueltig()||hp.seq!=seq){
    const bool nimm=welt3d_lage::brauchbar(hp.acc,hp.at,genauAt)||!folger.gueltig();
    if(welt3d_lage::genau(hp.acc))genauAt=std::max(genauAt,hp.at);
    seq=hp.seq;
    if(nimm)folger.probe(hp.lat,hp.lon,course,hp.course>=0&&hp.course<=360&&hp.kmh>=5,std::min(hp.at,now),stationary?0:vms);   // im Stand zaehlt keine Probe (L-6)
 }
 const auto lage=folger.schritt(now,vms,stationary,rueckSignal&&kmh<25);
 pose={true,lage.lon,lage.lat,lage.kurs,stationary?0:kmh};
 moving=!stationary||folger.laeuft_aus(now);
#if K706_FAHRT_FREIGEBEN
 // B7: Ist das Ladefenster zu, stammt "offen" aus dem letzten Bild davor; die Kacheln koennen seither ueber die Karte gekommen sein.
 if(!fehlend&&!offen)nachGesehen=draufsicht::nachgekommen();
 if(started&&now>=neuAb&&draufsicht::nachgekommen()!=nachGesehen&&(offen?!moving&&!standLaden&&!lauern:fehlend>0)&&(!moving||leerF)){
    nachGesehen=draufsicht::nachgekommen();neuAb=now+NEU_MS;freigeben();standBis=0;
 }
#endif
 const bool same=look==oldLook&&dark==oldDark&&w==width&&h==height&&samplesWant==msaaWunsch[look];
 // Stand: laden, bis die Sicht steht (begrenzt); danach keine Arbeit und kein Netz bis zur naechsten Bewegung.
 // Setzt die Kamera im Stand neu auf (erster Standort, Rueckkehr nach HOME, Sprung), zeigt die ruhende Textur einen
 // anderen Ort: Sie entsteht einmal neu, und das Ladefenster beginnt fuer diesen Ort von vorn.
 auto anders=[&](const welt3d_lage::Lage& a){return a.lon!=lage.lon||a.lat!=lage.lat||a.kurs!=lage.kurs;};
 const bool versetzt=anders(gezeichnet);
 if(moving||!standBis||!same||anders(standOrt)){standSeit=now;standBis=now+STAND_LADEN_MS;standOrt=lage;}
 // Ruhe: nichts offen, und seit NACH_RUHE_MS kam nichts dazu. Ein Versuch endet damit, mit oder ohne Erfolg; hat er etwas gebracht,
 // folgt der naechste nach NACH_MS, sonst nach der doppelten Pause (gleiche Pause, wenn der Fehlschlag erst jetzt bekannt wurde).
 const bool ruhig=!offen&&now-nachRuhe>NACH_RUHE_MS;
 if(moving){nachAt=nachPause=0;nachholen=false;}
 else if(nachholen&&(ruhig||now>=standSeit+STAND_LADEN_MAX_MS)){
    nachholen=false;standBis=now;
    if(fehlend||offen){nachPause=geladen!=geladenStart?NACH_MS:fehlendStart?std::min(NACH_MAX_MS,nachPause*2):nachPause;nachAt=now+nachPause;}
 }else if(!nachholen&&nachAt&&now>=nachAt){
    nachholen=true;nachAt=0;nachRuhe=standSeit=now;standBis=now+STAND_LADEN_MS;fehlendStart=fehlend;geladenStart=geladen;
 }
 if(!fehlend&&!offen&&!nachholen){nachAt=nachPause=0;if(ruhig)spaet=false;}
 standLaden=!moving&&(!valid||!same||offen>0||versetzt||nachholen||(spaet&&!ruhig))&&now<standBis;
 lauern=!moving&&!standLaden&&offen>0&&now<standSeit+STAND_LADEN_MAX_MS;
 if(!moving&&!nachholen&&!nachAt&&(fehlend||(offen&&!standLaden&&!lauern))){nachPause=NACH_MS;nachAt=now+nachPause;}
 const bool arbeiten=moving||standLaden||lauern;
 netAllowed=arbeiten;
 // 2.22 (Vorgabe 31.12.): Das Fenster ist nie leer. Sobald die Engine den Standort einmal gezeichnet hat, bleibt dieses
 // Bild stehen – auch wenn (noch) keine Kachel geladen ist: dann zeigt es Himmel und Boden ohne Gebaeude, nichts Erfundenes.
 // B2: Das gehaltene Bild weicht, sobald die neue Sicht steht, nichts mehr zu laden ist oder die Frist um ist.
 if(haltTex&&!haltBis)haltBis=now+(moving?HALT_FAHRT_MS:HALT_MS);
 auto zeig=[&](bool neu,bool steht){
    if(haltTex){if(!steht&&now<haltBis)return Bild{haltTex,haltW,haltH,true,false};haltWeg(true);neu=true;}
    return Bild{tex,width,height,true,neu};
 };
 if(gemalt&&same&&(!arbeiten||now-lastRender<(lauern?LAUER_MS:BILD_MS))){reason="";ersatzF=false;messung::zustand(moving,valid);return zeig(false,!moving&&!standLaden);}
 if(oldLook==-2-look&&oldDark==dark){moving=false;return no(look==1?"3D-Profil Vektor fehlt":"3D-Profil fehlt");}
 if(!arbeiten)return no("Keine Kartendaten");
 const double cpu0=cpuMs();p2::FahrtStat st;p2::FahrtBild art=p2::FahrtBild::nichts;bool resolved=false;
 {
 State restore;
 for(int i=0;i<16;i++)glBindSampler(i,0);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
 glPixelStorei(GL_UNPACK_ALIGNMENT,4);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);glPixelStorei(GL_UNPACK_IMAGE_HEIGHT,0);
 if(!started){
    p2::FahrtStart cfg;{std::lock_guard<std::mutex> l(configMutex);cfg.cache_ordner=cachePath;cfg.asset=assets;}cfg.netz=&transport;
    cfg.strassen_paket=cfg.cache_ordner+"/../pakete/strassen-de.bin"; // optional local package; P2 must support the format
    if(cfg.cache_ordner.empty()||!cfg.asset)return no("3D wird vorbereitet",false);
    if(!p2::fahrt_start(cfg,w,h))return no("3D-Start fehlgeschlagen");started=true;owner=eglGetCurrentContext();
#if K706_FAHRT_ZIEL_HAELT
    p2::fahrt_ziel_haelt(true);
#endif
 }
 // B4: Wechselt das Design oder Tag/Nacht bei offenem Cockpit, baut die Engine ihre Zellen neu. So lange steht das letzte fertige
 // Weltbild; die Frist beginnt mit dem Wechsel.
 if(oldLook!=look||oldDark!=dark){halten();if(!tex)dropTarget(true);if(haltTex)haltBis=now+(moving?HALT_FAHRT_MS:HALT_MS);}
 if(!targetSize(w,h,msaaWunsch[look]))return no("3D-Puffer fehlt");
 p2::fahrt_groesse(w,h);
 if(oldLook!=look||oldDark!=dark){const char* names[]={"violett","vektor","flutlicht"};if(!p2::fahrt_look(names[look],dark)){haltWeg(true);oldLook=-2-look;oldDark=dark;moving=false;return no(look==1?"3D-Profil Vektor fehlt":"3D-Profil fehlt");}oldLook=look;oldDark=dark;valid=false;gemalt=false;}
#if K706_FAHRT_ZEIT
 p2::fahrt_zeit(now/1000.0);
#endif
 glDisable(GL_STENCIL_TEST);glDisable(GL_SCISSOR_TEST);glDisable(GL_RASTERIZER_DISCARD);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glActiveTexture(GL_TEXTURE0);
 const GLuint ziel=samples?msFb:fb;
 art=p2::fahrt_bild(ziel,{},pose,false,st);lastRender=now;
 gezeichnet=lage;   // die Engine kennt jetzt diese Lage, auch wenn sie nichts neu zeichnen musste
 if(art!=p2::FahrtBild::nichts&&samples){
    // Ein Resolve je neuem Bild; danach braucht niemand mehr die Mehrfachproben (Kachel-GPU: kein Zurueckschreiben).
    glBindFramebuffer(GL_READ_FRAMEBUFFER,msFb);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fb);glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(0,0,width,height,0,0,width,height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    const GLenum weg[]={GL_COLOR_ATTACHMENT0,GL_DEPTH_ATTACHMENT};glInvalidateFramebuffer(GL_READ_FRAMEBUFFER,2,weg);resolved=true;
 }
 }
 const double cpu=cpuMs()-cpu0;   // ganze Weltarbeit dieses Aufrufs einschliesslich Zustandssicherung und Resolve
 bool changed=art!=p2::FahrtBild::nichts;
 if(changed){valid=st.kacheln_cache>0||st.kacheln_netz>0||st.amtliche_gebaeude;gemalt=true;}
 // Abschnitt VOR den Zaehlwerten wechseln, sonst verliert das erste sichtbare Bild seine Weltkosten.
 messung::zustand(moving,valid);
 messung::welt(int(art),st.draws+(resolved?1:0),st.dreiecke,cpu,st.gpu_ms);messung::daten(st.netz_bytes,st.kacheln_netz,st.kacheln_cache);
 if(resolved)messung::welt_resolve(samples);
#if K706_FAHRT_ZELLEN_OFFEN
 offen=st.zellen_offen;
#else
 offen=st.zellen_wartend;
#endif
 // Die Engine versucht eine Kachel 30 s nach ihrem letzten Fehlschlag wieder: Der geplante Versuch rueckt mit jedem weiteren nach.
 if(!nachholen&&!moving&&st.kacheln_fehlend>fehlend){nachPause=NACH_MS;nachAt=now+nachPause;}
 if(offen||changed||st.kacheln_fehlend!=fehlend)nachRuhe=now;
 fehlend=st.kacheln_fehlend;if(fehlend)spaet=true;
 if(changed)leerF=st.dreiecke<=300+2.*st.draws;   // nur Himmel (286 Dreiecke) und leere Bodenplatten (2 je Aufruf)
 // Fortschritt im Stand verlaengert das Ladefenster (nie ueber STAND_LADEN_MAX_MS am Stueck).
 const uint32_t jetzt=st.kacheln_netz+st.kacheln_cache;
 if(jetzt!=geladen){geladen=jetzt;nachRuhe=now;if(!moving)standBis=std::min(standSeit+STAND_LADEN_MAX_MS,now+STAND_LADEN_MS);}
 if(st.amtliche_gebaeude)attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0\n© LGL BW · dl-de/by-2-0 (vereinfacht)";
 else attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0";
 if(!gemalt){reason="3D wird vorbereitet";ersatzF=false;return haltTex&&now<haltBis?Bild{haltTex,haltW,haltH,true,false}:Bild{};}
 ersatzF=false;reason=valid?"":"Keine Kartendaten";   // nur noch Diagnose: das Bild (Himmel, Boden) steht trotzdem
 if(changed)dreieckeZuletzt=st.dreiecke;
 // Die neue Sicht steht: alles geladen, oder ein Bild mit Welt (mehr als Himmel und Boden), dem keine Zelle in Sichtweite
 // fehlt oder das schon den groessten Teil dessen zeigt, was das gehaltene Bild zeigte.
 return zeig(changed,valid&&(offen==0||(changed&&st.draws>1&&(st.zellen_wartend==0||st.dreiecke>=.6*haltDreiecke))));
#endif
}
}
