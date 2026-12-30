// Instrument the platform adapter, preserving Kern and the imported source byte-for-byte.
#define queryResultMs originalQueryResultMs
#define gpuDisjoint originalGpuDisjoint
#include "../fahrt/gl_gles3.cpp"
#undef queryResultMs
#undef gpuDisjoint
#include "../src/messung.h"
namespace kern::gl { extern "C" {
f64 queryResultMs(u32 q){f64 ms=originalQueryResultMs(q);messung::gpu_probe(ms,false);return ms;}
i32 gpuDisjoint(){i32 disjoint=originalGpuDisjoint();if(disjoint)messung::gpu_probe(-1,true);return disjoint;}
}}
