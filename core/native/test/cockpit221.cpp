// Actual app painter on llvmpipe; test inputs are entirely synthetic.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include "../src/painter.h"
#include <fstream>
#include <iterator>
#include <cstdio>
#include <cassert>
#include <chrono>
#include <thread>
using namespace k706;
// Test-only colour surfaces. They never enter src/ or an Android artifact.
static Texture* background=nullptr;
// Nach dem Zusammenfuehren liefert src/welt3d.cpp die Naht; die Testflaeche kommt ueber deren Testhaken.
#include "../src/welt3d_app.h"
static struct WeltFlaeche { WeltFlaeche& operator=(Texture* t){welt3d_app::test_textur(t?t->id:0);return *this;} } weltFlaeche;
// Attrappe ueber den Testhaken des Cockpits (keine eigenen welt3d-Symbole: bindet auch gegen die echte Engine).
static welt3d::Bild attrappe(int,bool,int w,int h){return background?welt3d::Bild{background->id,w,h,true,true}:welt3d::Bild{};}

static void save(const std::string& path,Texture* t){
 glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);std::vector<unsigned char> data(t->w*t->h*4);glReadPixels(0,0,t->w,t->h,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
 FILE* f=fopen(path.c_str(),"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",t->w,t->h);for(int y=t->h-1;y>=0;--y)for(int x=0;x<t->w;++x)fwrite(&data[(y*t->w+x)*4],1,3,f);fclose(f);
}
int main(int argc,char** argv){
 if(argc<3)return 2;
 EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(d,nullptr,nullptr));eglBindAPI(EGL_OPENGL_ES_API);
 EGLint att[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE};EGLConfig cfg;EGLint n;assert(eglChooseConfig(d,att,&cfg,1,&n)&&n);
 EGLint ca[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
 printf("Renderer: %s\n",glGetString(GL_RENDERER));assert(std::string((const char*)glGetString(GL_RENDERER)).find("llvmpipe")!=std::string::npos);
 Gfx g;assert(g.init());Fonts fonts;astraWeltAttrappe=attrappe;
 for(int id:{F_INTER,F_INTER_B}){std::ifstream f(std::string(argv[1])+"/Fonts/inter/Inter_700Bold.ttf",std::ios::binary);fonts.setEmbedded(id,std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),{}));}
 fonts.rebuild();
 auto target=g.makeTarget(1280,720,4);assert(target);
 for(int f=0;f<3;++f)for(int dark=0;dark<2;++dark){
   Painter p(g,fonts);p.prefs.family=f;p.prefs.theme=dark?2:1;p.prefs.flow=0;
   p.hasPreviewDrive=true;p.previewDrive.gearKind=GK_GEAR;p.previewDrive.gear=5;p.previewDrive.stable=true;
   CarData v;int64_t now=elapsed();v.speed=108;v.rpm=3390;v.fuel=41;v.outTemp=6.5;v.lastGroup2=now;car().testInject(v,nullptr,nullptr,0);
   p.setPreviewClock("06:27");
   // Warm both caches; static references use neutral world, real production fallback.
   for(int i=0;i<2;++i){Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);}
   for(int sp:{0,8,68,108,188,888,-1}){
     v.speed=sp;v.lastGroup2=elapsed();v.rpm=sp==888?12000:3390;car().testInject(v,nullptr,nullptr,0);
     Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     save(std::string(argv[2])+"/cockpit-"+std::to_string(f)+(dark?"-d-":"-h-")+std::to_string(sp)+".ppm",target.get());
   }
   // Current approved v5 reference is frame 232: 54 km/h, 2380 rpm, fourth.
   p.astraHud.at=0;p.setPreviewClock("06:27");
   v.speed=54;v.rpm=2380;v.lastGroup2=elapsed();p.previewDrive.gear=4;car().testInject(v,nullptr,nullptr,0);
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);}
   save(std::string(argv[2])+"/reference-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   for(int bg=0;bg<3;++bg){
     const auto& l=astraLayout(f);std::vector<uint32_t> px(l.fw*l.fh);
     for(int y=0;y<l.fh;++y)for(int x=0;x<l.fw;++x)px[y*l.fw+x]=bg==0?0xffffffff:bg==1?0xff000000:((x^y)&1)?0xffffffff:0xff000000;
     auto surface=g.makeTexture(l.fw,l.fh,px.data(),false,true);background=surface.get();weltFlaeche=background;
     v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     save(std::string(argv[2])+"/background-"+std::to_string(f)+(dark?"-d-":"-h-")+std::to_string(bg)+".ppm",target.get());background=nullptr;weltFlaeche=nullptr;
   }
   for(int extreme=0;extreme<3;++extreme){
     v.rpm=extreme==0?-1:extreme==1?9999:12000;v.fuel=extreme==0?-1:99;v.outTemp=extreme==0?NAN:-28.5f;
     v.lastGroup2=elapsed();p.setPreviewClock("23:59");p.previewDrive.hand=extreme?DS_ON:DS_UNK;
     car().testInject(v,nullptr,nullptr,0);Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     save(std::string(argv[2])+"/extreme-"+std::to_string(f)+(dark?"-d-":"-h-")+std::to_string(extreme)+".ppm",target.get());
   }
   v.fuel=41;v.outTemp=6.5;v.rpm=2380;p.previewDrive.hand=DS_UNK;
   p.previewDrive.gearAt=elapsed();
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(p.astraHud.values.shift);}
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(!p.astraHud.values.shift);}
   p.hidden();p.previewDrive.gearAt=elapsed();
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(!p.astraHud.values.shift);}
   p.mode=Painter::SETTINGS;{Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);}
   p.mode=Painter::HOME;p.previewDrive.gearAt=elapsed();
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(!p.astraHud.values.shift);}
   p.previewLimit=50;p.prefs.overStyle=1;v.speed=68;v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     assert(p.astraHud.values.limit==50&&p.astraHud.values.excess==18&&p.astraHud.values.speedColor);
     assert(c.drawCalls<=5&&c.triangles<=2600);}
   save(std::string(argv[2])+"/warning-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   p.previewLimit=0;
   // 2.21 (P2): Warnfunktionen von 2.20 auf HOME – Meldungsfeld (kritisch vor Hinweis) und Tuerstatus, im Budget
   v.doors=1|4;v.lastDoors=elapsed();v.oilWarn=true;v.lastGroup3=elapsed();v.belt=true;v.lastGroup1=elapsed();v.lastGroup2=elapsed();
   p.previewLimit=50;car().testInject(v,nullptr,nullptr,0);
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     assert(p.astraHud.values.noticeKind==1&&p.astraHud.values.notice.find("ldruck")!=std::string::npos&&p.astraHud.values.door);
     assert(c.triangles<=2600);printf("meldung family=%d dark=%d calls=%d triangles=%d\n",f,dark,c.drawCalls,c.triangles);}
   save(std::string(argv[2])+"/meldung-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   {Canvas c(g,1280,720,target.get());v.lastGroup1=v.lastGroup2=v.lastGroup3=v.lastDoors=elapsed();car().testInject(v,nullptr,nullptr,0);
    p.draw(c,1280,720,true,32);assert(p.astraHud.values.door&&p.astraHud.values.noticeKind==1);}
   save(std::string(argv[2])+"/systemleiste-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   v.oilWarn=false;v.doors=0;v.lastDoors=elapsed();v.lastGroup1=elapsed();v.lastGroup2=elapsed();v.lastGroup3=elapsed();p.previewLimit=0;car().testInject(v,nullptr,nullptr,0);
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);
     assert(p.astraHud.values.noticeKind==2&&p.astraHud.values.notice=="Gurt Fahrer"&&!p.astraHud.values.door);assert(c.drawCalls<=5&&c.triangles<=2600);}
   save(std::string(argv[2])+"/hinweis-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   v.belt=false;v.lastGroup1=elapsed();v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(p.astraHud.values.noticeKind==0&&!p.astraHud.values.door);}
   // 2.21 (P2): Kartenwechsel 150 ms – Bild in der Mitte des Wechsels (nur zur Ansicht), danach zurueck auf HOME
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);}
   p.openMap();std::this_thread::sleep_for(std::chrono::milliseconds(75));
   {Canvas c(g,1280,720,target.get());v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);p.draw(c,1280,720,true,0);assert(p.mapSwitching);
    printf("wechsel family=%d dark=%d calls=%d triangles=%d\n",f,dark,c.drawCalls,c.triangles);}
   save(std::string(argv[2])+"/wechsel-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   std::this_thread::sleep_for(std::chrono::milliseconds(160));
   {Canvas c(g,1280,720,target.get());p.draw(c,1280,720,true,0);assert(!p.mapSwitching&&p.mode==Painter::MAP);}
   save(std::string(argv[2])+"/karte-"+std::to_string(f)+(dark?"-d":"-h")+".ppm",target.get());
   p.closeMap();std::this_thread::sleep_for(std::chrono::milliseconds(160));
   {Canvas c(g,1280,720,target.get());v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);p.draw(c,1280,720,true,0);assert(p.mode==Painter::HOME&&!p.mapSwitching);}
   double total=0;int calls=0,tris=0;
   for(int i=0;i<20;++i){v.speed=54;v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);Canvas c(g,1280,720,target.get());auto a=std::chrono::steady_clock::now();p.draw(c,1280,720,true,0);total+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-a).count();calls=c.drawCalls;tris=c.triangles;}
   printf("family=%d dark=%d calls=%d triangles=%d hostWallMean=%.4f ms (20 frames, excludes GPU finish)\n",f,dark,calls,tris,total/20);
   assert(glGetError()==GL_NO_ERROR);
   const auto& l=astraLayout(f);for(int i=0;i<4;++i){auto a=l.apps[i];assert(astraAppAt(f,a.x+a.w/2,a.y+a.h/2)==i);}
   MiniFrame m=miniFrame(f,false);assert(miniInside(m,m.px,m.py));assert(!miniInside(m,m.l-1,m.py));
 }
 puts("OK cockpit221: six variants (layout 2.22), seven speed cases, actual GLES, hit centers, clipping, GL errors");
}
