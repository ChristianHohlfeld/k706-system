#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include "../src/painter.h"
#include <fstream>
#include <iterator>
#include <cassert>
#include <chrono>
#include <algorithm>
#include <ctime>
using namespace k706;
static double cpu(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000.+t.tv_nsec/1e6;}
int main(int argc,char** argv){
 assert(argc==2);EGLDisplay d=eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);assert(eglInitialize(d,nullptr,nullptr));eglBindAPI(EGL_OPENGL_ES_API);
 EGLint att[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE};EGLConfig cfg;EGLint n;assert(eglChooseConfig(d,att,&cfg,1,&n)&&n);
 EGLint ca[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};auto ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,ca);assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,ctx));
 printf("Renderer: %s\n",glGetString(GL_RENDERER));assert(std::string((const char*)glGetString(GL_RENDERER)).find("llvmpipe")!=std::string::npos);
 Gfx g;assert(g.init());Fonts fonts;for(int id=0;id<11;++id){std::ifstream f(std::string(argv[1])+"/"+std::to_string(id)+".ttf",std::ios::binary);assert(f);fonts.setEmbedded(id,std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),{}));}fonts.rebuild();auto target=g.makeTarget(1280,720,4);assert(target);
 for(int f=0;f<3;++f)for(int dark=0;dark<2;++dark){
   Painter p(g,fonts);p.prefs.family=f;p.prefs.theme=dark?2:1;p.prefs.flow=0;p.prefs.garage=p.prefs.garageSeen=MS_ALL;
   CarData v;v.speed=54;v.rpm=2380;v.fuel=41;v.outTemp=6.5;v.volt=14.2;
   std::vector<double> wall,thread;int calls=0,tris=0;
   for(int i=0;i<30;++i){v.lastGroup2=elapsed();car().testInject(v,nullptr,nullptr,0);p.setPreviewClock("06:27");Canvas c(g,1280,720,target.get());auto a=std::chrono::steady_clock::now();double t=cpu();p.draw(c,1280,720,true,0);double dt=cpu()-t,w=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-a).count();if(i>=10){wall.push_back(w);thread.push_back(dt);}calls=c.drawCalls;tris=c.triangles;}
   std::sort(wall.begin(),wall.end());std::sort(thread.begin(),thread.end());
   printf("family=%d dark=%d calls=%d triangles=%d mainCPUmedian=%.4f ms wallMedian=%.4f ms wallP95=%.4f ms (20 frames after 10 warmups; no glFinish)\n",f,dark,calls,tris,thread[10],wall[10],wall[18]);assert(glGetError()==GL_NO_ERROR);
 }
}
