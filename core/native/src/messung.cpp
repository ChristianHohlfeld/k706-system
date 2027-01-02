// 3D-Fahrt (2.21): bounded counters, no locations, wall clock or GL synchronisation.
#include "messung.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>

namespace messung { namespace {
constexpr double grenzen[] = {1,2,4,8,12,16,20,25,30,33.334,40,50,66.667,100,200,500,1000};
struct H {
    std::array<uint64_t,18> bins{}; uint64_t n=0; double sum=0, max=0;
    void add(double v) { if (!std::isfinite(v) || v<0) return; size_t i=0; while(i<17 && v>grenzen[i]) ++i; ++bins[i]; ++n; sum+=v; max=std::max(max,v); }
    void signedAdd(double v) { if(!std::isfinite(v))return; ++n; sum+=v; max=n==1?v:std::max(max,v); }
    double q(double p) const { if (!n) return -1; uint64_t t=uint64_t(std::ceil(n*p)), k=0; for(size_t i=0;i<18;i++) { k+=bins[i]; if(k>=t) return i<17?std::min(max,grenzen[i]):max; } return max; }
};
struct S {
    int look=-1, thermal=-1; bool dark=false, moving=false, on=false;
    int64_t first=0, last=0, prev=0; uint64_t frames=0, resolves=0, msaa=0, missed=0, gpuUnavailable=0, gpuDiscarded=0, heat=0, net=0, cacheBytes=0, tiles=0, cache=0;
    H gap, frame, worldCpu, cockpitCpu, mapCpu, mapBuildCpu, mapBuildTri, gpu, worldDraw, worldTri, cockpitDraw, cockpitTri, temp, batteryTemp, freq, maxFreq, volts, power;
    double currentSum=0; uint64_t currentN=0;
    uint64_t missedFull=0, halfFrames=0; float hz=-1, latency=-1; int divisor=1;   // 2.22.5 Bildtakt
};
std::mutex mu; S s; std::deque<S> ready; uint64_t lost=0;
uint64_t net0=0, tiles0=0, cache0=0;
float lastTemp=NAN;
double nested=0;   // Welt-/Karten-CPU des laufenden Bildes (cockpit() zieht sie ab)
void close() { if (s.frames) { if(ready.size()==64) { ready.pop_front(); ++lost; } ready.push_back(s); } int l=s.look; bool d=s.dark,m=s.moving,o=s.on; const float hz=s.hz,la=s.latency; const int di=s.divisor; s=S{}; s.hz=hz;s.latency=la;s.divisor=di; s.look=l;s.dark=d;s.moving=m;s.on=o; }
void num(std::ostream& o, double v, bool signedValue=false) { if(std::isfinite(v) && (signedValue||v>=0)) o<<v; else o<<"null"; }
void hist(std::ostream& o,const char* name,const H& h) {
    o<<",\""<<name<<"\":{\"n\":"<<h.n<<",\"bins\":[";
    for(size_t i=0;i<h.bins.size();i++) { if(i) o<<',';o<<h.bins[i]; }
    o<<"],\"p50\":";num(o,h.q(.5));o<<",\"p95\":";num(o,h.q(.95));o<<",\"p99\":";num(o,h.q(.99));
    o<<",\"max\":";num(o,h.n?h.max:-1);o<<",\"mean\":";num(o,h.n?h.sum/h.n:-1);o<<'}';
}
std::string json(const S& a,const std::string& version,uint64_t dropped) {
    std::ostringstream o; o.imbue(std::locale::classic()); o<<std::fixed<<std::setprecision(3);
    o<<"{\"schema\":1,\"app\":\""<<version<<"\",\"look\":"<<a.look<<",\"dark\":"<<a.dark<<",\"moving\":"<<a.moving<<",\"world\":"<<a.on
     <<",\"android_thermal_status_max\":";num(o,a.thermal);o<<",\"duration_ms\":"<<(a.last-a.first)/1000000<<",\"frames\":"<<a.frames<<",\"missed_30hz\":"<<a.missed
     <<",\"missed_display\":"<<a.missedFull<<",\"half_rate_frames\":"<<a.halfFrames<<",\"display_hz\":";num(o,a.hz);o<<",\"display_delay_ms\":";num(o,a.latency);o<<",\"gpu_unavailable\":"<<a.gpuUnavailable<<",\"gpu_discarded\":"<<a.gpuDiscarded<<",\"thermal_stops\":"<<a.heat<<",\"world_resolves\":"<<a.resolves<<",\"world_msaa\":"<<a.msaa
     <<",\"network_bytes\":"<<a.net<<",\"cache_bytes\":"<<a.cacheBytes<<",\"network_tiles\":"<<a.tiles<<",\"cache_tiles\":"<<a.cache
     <<",\"dropped_segments\":"<<dropped<<",\"hist_upper_ms\":[";
    for(size_t i=0;i<17;i++){if(i)o<<',';o<<grenzen[i];} o<<",null]";
    hist(o,"gap_ms",a.gap);hist(o,"frame_ms",a.frame);hist(o,"world_cpu_ms",a.worldCpu);hist(o,"cockpit_cpu_ms",a.cockpitCpu);hist(o,"map_cpu_ms",a.mapCpu);hist(o,"map_build_cpu_ms",a.mapBuildCpu);hist(o,"gpu_ms",a.gpu);
    // Draws/triangles use the same accumulator; only count/mean/max have meaning for these values.
    auto count=[&](const char* n,const H& h,bool signedValue=false){o<<",\""<<n<<"\":{\"n\":"<<h.n<<",\"mean\":";num(o,h.n?h.sum/h.n:NAN,signedValue);o<<",\"max\":";num(o,h.n?h.max:NAN,signedValue);o<<'}';};
    count("world_draws",a.worldDraw);count("world_triangles",a.worldTri);count("cockpit_draws",a.cockpitDraw);count("cockpit_triangles",a.cockpitTri);count("map_build_triangles",a.mapBuildTri);
    count("soc_c",a.temp,true);count("battery_c",a.batteryTemp,true);count("cpu_khz",a.freq);count("cpu_max_khz",a.maxFreq);count("battery_mv",a.volts);count("battery_mw",a.power);
    o<<",\"battery_ma_mean\":";if(a.currentN)o<<a.currentSum/a.currentN;else o<<"null";o<<'}';return o.str();
}
}
void variante(int l,bool d){std::lock_guard<std::mutex> g(mu);if(s.look!=l||s.dark!=d){close();s.look=l;s.dark=d;}}
void zustand(bool m,bool o){std::lock_guard<std::mutex> g(mu);if(s.moving!=m||s.on!=o){close();s.moving=m;s.on=o;}}
void cockpit(int d,int t,float cpu){std::lock_guard<std::mutex> g(mu);s.cockpitDraw.add(d);s.cockpitTri.add(t);if(cpu>=0)s.cockpitCpu.add(std::max(0.0,double(cpu)-nested));nested=0;}
void karte(float cpu){std::lock_guard<std::mutex> g(mu);if(std::isfinite(cpu)&&cpu>=0){s.mapCpu.add(cpu);nested+=cpu;}}
void kartenbild(int t,float cpu){std::lock_guard<std::mutex> g(mu);if(t>=0)s.mapBuildTri.add(t);if(std::isfinite(cpu)&&cpu>=0)s.mapBuildCpu.add(cpu);}
void welt(int art,int d,double t,double cpu,double gpu){std::lock_guard<std::mutex> g(mu);if(std::isfinite(cpu)&&cpu>0)nested+=cpu;s.worldCpu.add(cpu);s.worldDraw.add(d);s.worldTri.add(t);if(art==2){if(gpu<0)++s.gpuUnavailable;}}
void bild(int64_t now,float ms){std::lock_guard<std::mutex> g(mu);nested=0;if(!s.frames)s.first=now;s.last=now;++s.frames;s.frame.add(ms);if(s.prev&&now>s.prev){double gap=(now-s.prev)/1e6;s.gap.add(gap);if(s.moving&&s.hz>0){if(s.divisor>1)++s.halfFrames;else if(gap>1500/s.hz)s.missedFull+=uint64_t(std::max(1.0,std::round(gap*s.hz/1000)-1));}if(s.moving&&gap>50)s.missed+=uint64_t(std::max(0.0,std::round(gap/33.333333)-1));}s.prev=now;}
void takt(float hz,int teiler,float verzug){std::lock_guard<std::mutex> g(mu);s.hz=hz;s.divisor=teiler;s.latency=verzug;}
void daten(uint64_t n,uint32_t t,uint32_t c){std::lock_guard<std::mutex> g(mu);s.net+=n>=net0?n-net0:n;s.tiles+=t>=tiles0?t-tiles0:t;s.cache+=c>=cache0?c-cache0:c;net0=n;tiles0=t;cache0=c;}
void thermal_status(int status){std::lock_guard<std::mutex> g(mu);if(status>=0&&status<=6)s.thermal=std::max(s.thermal,status);}
void gpu_probe(double ms,bool discarded){std::lock_guard<std::mutex> g(mu);if(discarded)++s.gpuDiscarded;else s.gpu.add(ms);}
void cache_bytes(uint64_t bytes){std::lock_guard<std::mutex> g(mu);s.cacheBytes+=bytes;}
void welt_resolve(int n){std::lock_guard<std::mutex> g(mu);++s.resolves;if(n>0)s.msaa=std::max<uint64_t>(s.msaa,uint64_t(n));}
void schutz_ausgeloest(){std::lock_guard<std::mutex> g(mu);++s.heat;}
void geraet(float t,float b,int32_t i,int32_t v,int32_t f,int32_t fm){std::lock_guard<std::mutex> g(mu);lastTemp=t;s.temp.signedAdd(t);s.batteryTemp.signedAdd(b);if(i!=INT32_MIN){s.currentSum+=i;++s.currentN;}if(v!=INT32_MIN)s.volts.add(v);if(f!=INT32_MIN)s.freq.add(f);if(fm!=INT32_MIN)s.maxFreq.add(fm);if(i!=INT32_MIN&&v!=INT32_MIN)s.power.add(std::abs(double(i)*v/1000));}
float temperatur(){std::lock_guard<std::mutex> g(mu);return lastTemp;}
std::string abschluss(const char* appVersion){
    std::deque<S> snapshot; uint64_t dropped;
    {std::lock_guard<std::mutex> g(mu);close();snapshot.swap(ready);dropped=lost;}
    // Serialisation and allocation never hold up frame counters on the render thread.
    std::string version=appVersion?appVersion:"unbekannt";
    if(version.empty()||version.size()>32)version="unbekannt";
    for(char c:version)if(!((c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='.'||c=='-'||c=='_')){version="unbekannt";break;}
    std::string r;for(const S& a:snapshot){r+=json(a,version,dropped);r+='\n';}return r;
}
std::string anzeige(){std::lock_guard<std::mutex> g(mu);std::ostringstream o;o.imbue(std::locale::classic());o<<"3D-Messung: "<<s.frames<<" Bilder, "<<ready.size()<<" Abschnitte\nBildzeit p50/p95/p99: "<<s.frame.q(.5)<<" / "<<s.frame.q(.95)<<" / "<<s.frame.q(.99)<<" ms\nWelt CPU: "<<(s.worldCpu.n?s.worldCpu.sum/s.worldCpu.n:-1)<<" ms; GPU: "<<(s.gpu.n?s.gpu.sum/s.gpu.n:-1)<<" ms\nWelt Draws max: "<<s.worldDraw.max<<"; Dreiecke max: "<<s.worldTri.max<<"\nKartenbild: "<<s.mapBuildTri.n<<" Streifen; Dreiecke max: "<<s.mapBuildTri.max<<"; CPU max: "<<(s.mapBuildCpu.n?s.mapBuildCpu.max:-1)<<" ms"<<"\nNetz: "<<s.net<<" Byte; Wärmepausen: "<<s.heat<<"\n-1 = nicht verfügbar. Histogramm-Quantile sind Klassenobergrenzen.";return o.str();}
void zuruecksetzen(){std::lock_guard<std::mutex> g(mu);s=S{};ready.clear();lost=net0=tiles0=cache0=0;lastTemp=NAN;nested=0;}
}
