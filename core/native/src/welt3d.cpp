// 3D-Fahrt (2.21): owns an isolated target; the engine knows no application/UI state.
#include "welt3d.h"
#include "welt3d_app.h"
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
#endif
namespace {
std::atomic<bool> enabled{false}, netAllowed{false};
std::mutex configMutex;
std::string cachePath;
welt3d_app::Asset assets;
welt3d_app::Get httpGet;
const char* reason="3D-Fahrt aus";
bool paused=false, warm=false, moving=false;
std::string attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0";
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
GLuint fb=0,tex=0,depth=0; int width=0,height=0,oldLook=-1;bool oldDark=false,started=false,valid=false;
int64_t lastRender=0; EGLContext owner=EGL_NO_CONTEXT;
p2::FahrtLage pose,from,target; uint64_t seq=0; int64_t poseStart=0,poseDuration=0,lastFix=0;
void dropTarget(bool erase){if(erase){glDeleteFramebuffers(1,&fb);glDeleteTextures(1,&tex);glDeleteRenderbuffers(1,&depth);}fb=tex=depth=0;width=height=0;valid=false;}
bool targetSize(int w,int h){
 if(fb&&width==w&&height==h)return true;
 dropTarget(true);width=w;height=h;glActiveTexture(GL_TEXTURE0);glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);
 glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,w,h);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
 glGenRenderbuffers(1,&depth);glBindRenderbuffer(GL_RENDERBUFFER,depth);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);
 glGenFramebuffers(1,&fb);glBindFramebuffer(GL_FRAMEBUFFER,fb);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
 if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){dropTarget(true);return false;}return true;
}
double cpuMs(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000.0+t.tv_nsec/1e6;}
#endif
}
namespace welt3d_app {
void einrichten(const std::string& c,Asset a,Get g){std::lock_guard<std::mutex> l(configMutex);cachePath=c;assets=std::move(a);httpGet=std::move(g);}
void aktiviert(bool an){enabled.store(an);if(!an)netAllowed.store(false);}
bool ist_aktiviert(){return enabled.load();}
bool netz_erlaubt(){return netAllowed.load()&&enabled.load();}
void beenden(){netAllowed=false;
#ifdef K706_FAHRT
 if(started)p2::fahrt_stop();started=false;dropTarget(true);oldLook=-1;pose={};seq=0;lastRender=0;owner=EGL_NO_CONTEXT;
#endif
}
}
namespace welt3d {
const char* grund(){return reason;}
const char* quellen(){return attribution.c_str();}
bool bewegt(){return enabled.load()&&!paused&&!warm&&moving;}
void pause(bool an){paused=an;if(an){netAllowed=false;moving=false;}}
void gl_verloren(){
 netAllowed=false;
#ifdef K706_FAHRT
 // Discard engine names without deleting objects in a replacement context.
 fahrt_gl::lost=true;
 if(started)p2::fahrt_stop();started=false;dropTarget(false);oldLook=-1;pose={};seq=0;lastRender=0;owner=EGL_NO_CONTEXT;
 fahrt_gl::lost=false;
#endif
 reason="3D wird vorbereitet";
}
Bild bild(int look,bool dark,int w,int h){
 messung::variante(look,dark);
 const auto car=k706::car().snapshot(); const int64_t now=k706::elapsed();
 moving=car.g2show(now)&&car.speed>0;
 auto no=[&](const char* why){reason=why;netAllowed=false;messung::zustand(moving,false);return Bild{};};
 if(!enabled)return no("3D-Fahrt aus");if(paused)return no("3D pausiert");
 float temperature=messung::temperatur();
 if(!warm&&std::isfinite(temperature)&&temperature>=85){warm=true;messung::schutz_ausgeloest();}
 if(warm&&std::isfinite(temperature)&&temperature<=78)warm=false;
 if(warm)return no("3D pausiert: Gerät warm");
#ifndef K706_FAHRT
 return no("3D-Engine nicht eingebunden");
#else
 const auto hp=k706::homePos();
 if(!hp.at||now<hp.at||now-hp.at>3000||!std::isfinite(hp.lat)||!std::isfinite(hp.lon)||hp.acc<0||hp.acc>50||hp.course<0)return no("Kein GPS-Kurs");
 if(w<=0||h<=0||w>2048||h>2048)return no("3D-Größe ungültig");
 if(eglGetCurrentContext()==EGL_NO_CONTEXT)return no("Kein GLES 3");
 if(owner!=EGL_NO_CONTEXT&&owner!=eglGetCurrentContext())return no("3D-Kontext nicht freigegeben");
 if(!started){const char* version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
 if(!version||!std::strstr(version,"OpenGL ES 3"))return no("Kein GLES 3");}
 if(look<0||look>2)return no("3D-Profil fehlt");
 // Source positions are only interpolated, never additionally displaced using speed.
 if(!pose.gueltig){pose={true,hp.lon,hp.lat,hp.course,0};target=from=pose;seq=hp.seq;lastFix=hp.at;}
 bool stationary=car.g2show(now)&&car.speed==0;
 auto advance=[&](){double t=poseDuration?std::clamp(double(now-poseStart)/poseDuration,0.0,1.0):1;pose.lat=from.lat+(target.lat-from.lat)*t;pose.lon=from.lon+(target.lon-from.lon)*t;float d=std::remainder(target.kurs_grad-from.kurs_grad,360.f);pose.kurs_grad=from.kurs_grad+d*t;return t;};
 // Finish the elapsed part of the old interpolation BEFORE accepting a new sample.
 // Otherwise a fresh sample on every render frame could keep restarting at t=0 forever.
 if(!stationary)advance();
 if(hp.seq!=seq){seq=hp.seq;from=pose;target={true,hp.lon,hp.lat,hp.course,std::max(0.f,car.g2show(now)?car.speed:hp.kmh)};poseStart=now;poseDuration=std::clamp<int64_t>(hp.at-lastFix,100,1000);lastFix=hp.at;}
 if(!stationary){moving=moving||(advance()<1);}
 else {pose.kmh=0;from=target=pose;poseDuration=0;}
 pose.kmh=stationary?0:std::max(0.f,car.g2show(now)?car.speed:hp.kmh);
 netAllowed=moving;
 if(valid&&look==oldLook&&dark==oldDark&&w==width&&h==height&&(!moving||now-lastRender<34)){reason="";messung::zustand(moving,true);return {tex,width,height,true,false};}
 if(oldLook==-2-look&&oldDark==dark){moving=false;return no(look==1?"3D-Profil Vektor fehlt":"3D-Profil fehlt");}
 State restore;
 for(int i=0;i<16;i++)glBindSampler(i,0);glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
 glPixelStorei(GL_UNPACK_ALIGNMENT,4);glPixelStorei(GL_UNPACK_ROW_LENGTH,0);glPixelStorei(GL_UNPACK_SKIP_ROWS,0);glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);glPixelStorei(GL_UNPACK_IMAGE_HEIGHT,0);
 if(!started){
    p2::FahrtStart cfg;{std::lock_guard<std::mutex> l(configMutex);cfg.cache_ordner=cachePath;cfg.asset=assets;}cfg.netz=&transport;
    cfg.strassen_paket=cfg.cache_ordner+"/../pakete/strassen-de.bin"; // optional local package; P2 must support the format
    if(cfg.cache_ordner.empty()||!cfg.asset)return no("3D wird vorbereitet");
    if(!p2::fahrt_start(cfg,w,h))return no("3D-Start fehlgeschlagen");started=true;owner=eglGetCurrentContext();
#if K706_FAHRT_ZIEL_HAELT
    p2::fahrt_ziel_haelt(true);
#endif
 }
 if(!targetSize(w,h))return no("3D-Puffer fehlt");
 p2::fahrt_groesse(w,h);
 if(oldLook!=look||oldDark!=dark){const char* names[]={"violett","vektor","flutlicht"};if(!p2::fahrt_look(names[look],dark)){oldLook=-2-look;oldDark=dark;moving=false;return no(look==1?"3D-Profil Vektor fehlt":"3D-Profil fehlt");}oldLook=look;oldDark=dark;valid=false;}
#if K706_FAHRT_ZEIT
 p2::fahrt_zeit(now/1000.0);
#endif
 glDisable(GL_STENCIL_TEST);glDisable(GL_SCISSOR_TEST);glDisable(GL_RASTERIZER_DISCARD);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glActiveTexture(GL_TEXTURE0);
 p2::FahrtStat st;double t0=cpuMs();auto art=p2::fahrt_bild(fb,{},pose,false,st);double cpu=cpuMs()-t0;lastRender=now;
 messung::welt(int(art),st.draws,st.dreiecke,cpu,st.gpu_ms);messung::daten(st.netz_bytes,st.kacheln_netz,st.kacheln_cache);
 bool changed=art!=p2::FahrtBild::nichts;
 if(changed)valid=st.kacheln_cache>0||st.kacheln_netz>0||st.amtliche_gebaeude;
 if(st.amtliche_gebaeude)attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0\n© LGL BW · dl-de/by-2-0 (vereinfacht)";
 else attribution="OpenFreeMap · © OpenMapTiles · © OpenStreetMap contributors · ODbL 1.0";
 // A bounded initial load is polled only while moving; stand never schedules a world loop.
 if(!valid){reason="Keine Kartendaten";messung::zustand(moving,false);return {}; }reason="";messung::zustand(moving,true);return {tex,width,height,true,changed};
#endif
}
}
