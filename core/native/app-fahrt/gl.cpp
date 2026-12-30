// Instrument the platform adapter, preserving Kern and the imported source byte-for-byte.
#define queryResultMs originalQueryResultMs
#define gpuDisjoint originalGpuDisjoint
#define beginQuery originalBeginQuery
#define deleteQuery originalDeleteQuery
#include "../fahrt/gl_gles3.cpp"
#undef queryResultMs
#undef gpuDisjoint
#undef beginQuery
#undef deleteQuery
#include "../src/messung.h"
#include "timing.h"
#include <array>
#include <chrono>
namespace {
struct QueryStamp { unsigned id=0; double begin=0; };
thread_local std::array<QueryStamp,16> stamps{};
double monotonicMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
QueryStamp* stamp(unsigned id){for(auto& s:stamps)if(s.id==id)return &s;return nullptr;}
}
namespace kern::gl { extern "C" {
void beginQuery(u32 target,u32 q){
    auto* s=stamp(q);if(!s)for(auto& free:stamps)if(!free.id){s=&free;break;}
    if(s)*s={q,monotonicMs()};originalBeginQuery(target,q);
}
void deleteQuery(u32 q){if(auto* s=stamp(q))*s={};originalDeleteQuery(q);}
f64 queryResultMs(u32 q){
    f64 ms=originalQueryResultMs(q);auto* s=stamp(q);
    bool valid=s&&fahrt_gl::query_plausible(ms,monotonicMs()-s->begin);
    messung::gpu_probe(valid?ms:-1,!valid);return valid?ms:-1;
}
i32 gpuDisjoint(){i32 disjoint=originalGpuDisjoint();if(disjoint)messung::gpu_probe(-1,true);return disjoint;}
}}
