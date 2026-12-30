// Actual production Painter + world adapter, private external poses and offline tiles only.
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
 std::vector<Pose> checks;std::ifstream checkpoints(root+"/checkpoints.txt");while(checkpoints>>pos.lon>>pos.lat>>pos.course>>pos.speed)checks.push_back(pos);assert(!checks.empty());
 int failures=0,missing=0;
 for(int look=0;look<3;++look)for(bool dark:{false,true}){
  const char* names[]={"violett","vektor","flutlicht"};std::string theme=std::string(names[look])+ (dark?"-d":"-h");
  if(!std::filesystem::exists(root+"/assets/themes/astra-"+names[look]+(dark?"-nacht.theme":"-tag.theme"))){std::cout<<"MISSING "<<theme<<"\n";++missing;continue;}
  std::filesystem::create_directories(out+"/"+theme);welt3d_app::beenden();welt3d::pause(false);
  Painter p(g,fonts);p.prefs.family=look;p.prefs.theme=dark?2:1;p.prefs.flow=0;p.hasPreviewDrive=true;p.setPreviewClock("06:27");
  const auto& layout=astraLayout(look);welt3d::Bild b;
  auto draw=[&](){Canvas c(g,1280,720,target.get());double t=cpu();p.draw(c,1280,720,true,0);messung::bild(source.now_ms*1000000,float(cpu()-t));b=welt3d::bild(look,dark,layout.fw,layout.fh);return c.drawCalls;};
  auto settled=[&](const Pose& at){
   signal(at,30,1100);draw();signal(at,30,1100);draw();
   for(int k=0;k<500;++k){signal(at,0,34);draw();if(b.da&&!welt3d::bewegt())return pixels(b.tex,b.w,b.h);std::this_thread::sleep_for(std::chrono::milliseconds(10));}
   std::cout<<"FAIL settle "<<theme<<" "<<welt3d::grund()<<"\n";++failures;return std::vector<uint8_t>{};
  };
  std::vector<std::vector<uint8_t>> ref;
  for(size_t i=0;i<checks.size();++i){auto im=settled(checks[i]);ref.push_back(im);if(!im.empty())save(out+"/"+theme+"/ref-"+std::to_string(i)+".ppm",im,b.w,b.h);}
  int different=0,compared=0;
  for(int restart=0;restart<2;++restart){if(restart)welt3d_app::beenden();for(int k=int(checks.size())-1;k>=0;--k){auto im=settled(checks[k]);++compared;if(im.empty()||im!=ref[k]){++different;if(!im.empty())save(out+"/"+theme+"/diff-"+std::to_string(restart)+"-"+std::to_string(k)+".ppm",im,b.w,b.h);}}}
  failures+=different;std::cout<<"POSE "<<theme<<" comparisons="<<compared<<" different="<<different<<"\n";
  settled(poses[0]);messung::zuruecksetzen();std::ofstream timing(out+"/"+theme+"/cpu.csv");timing<<"frame,thread_ms,wall_ms,cockpit_draws,cockpit_triangles,total_draws,total_triangles,total_blits\n";
  for(size_t i=0;i<poses.size();++i){signal(poses[i],poses[i].speed,34);Canvas c(g,1280,720,target.get());host_count::value={};double t=cpu();auto wall=std::chrono::steady_clock::now();p.draw(c,1280,720,true,0);double dt=cpu()-t;timing<<i<<","<<dt<<","<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-wall).count()<<","<<c.drawCalls<<","<<c.triangles<<","<<host_count::value.draws<<","<<host_count::value.triangles<<","<<host_count::value.blits<<"\n";messung::bild(source.now_ms*1000000,float(dt));save(out+"/"+theme+"/frame-"+std::to_string(i)+".ppm",pixels(target->id,1280,720),1280,720);}
  auto still=settled(poses.back());int redraws=0;for(int k=0;k<20;++k){signal(poses.back(),0,34);b=welt3d::bild(look,dark,layout.fw,layout.fh);if(b.neu)++redraws;assert(b.da);assert(pixels(b.tex,b.w,b.h)==still);}failures+=redraws;std::cout<<"STAND "<<theme<<" new_world_frames="<<redraws<<" (20 requests; not display swaps)\n";
  std::ofstream(out+"/"+theme+"/measurement.jsonl")<<messung::abschluss("2.21.0");assert(glGetError()==GL_NO_ERROR);
 }
 welt3d_app::beenden();welt3d_app::test_quelle({});std::cout<<"LOCAL_TRANSPORT tile_reads="<<reads<<" (network counters below are simulated file bytes)\n";std::cout<<"RESULT failures="<<failures<<" missing="<<missing<<"\n";return failures?1:missing?3:0;
}
