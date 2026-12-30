#include "astra_assets.h"
#include <dlfcn.h>
#include <cstring>
namespace k706 {
#define B(n) const AstraBlob& astraBlob##n();
B(0) B(1) B(2) B(3) B(4) B(5) B(6) B(7) B(8)
#undef B
const AstraBlob& astraBlob(int id) {
    using F=const AstraBlob& (*)();
    static F f[]={astraBlob0,astraBlob1,astraBlob2,astraBlob3,astraBlob4,astraBlob5,astraBlob6,astraBlob7,astraBlob8};
    return f[id>=0 && id<9 ? id:0]();
}
TexRef astraTexture(Gfx& g,int id) {
    // Android and Linux both supply zlib. Dynamic lookup avoids changing the
    // pinned host and Android link commands; no downloaded decoder or PNG path.
    using Inflate=int (*)(unsigned char*,unsigned long*,const unsigned char*,unsigned long);
    static void* lib=[] { void* p=dlopen("libz.so",RTLD_NOW|RTLD_LOCAL); return p?p:dlopen("libz.so.1",RTLD_NOW|RTLD_LOCAL); }();
    static Inflate inflate=lib?reinterpret_cast<Inflate>(dlsym(lib,"uncompress")):nullptr;
    if (!inflate) return {};
    const auto& b=astraBlob(id);
    std::vector<unsigned char> packed;
    size_t bytes=0; for(int i=0;i<b.count;++i) bytes+=std::strlen(b.chunks[i]);
    packed.reserve(bytes*3/4);
    unsigned acc=0;int bits=0;
    for(int i=0;i<b.count;++i) for(const char* p=b.chunks[i];*p;++p) {
        char c=*p; int v=c>='A'&&c<='Z'?c-'A':c>='a'&&c<='z'?c-'a'+26:c>='0'&&c<='9'?c-'0'+52:c=='+'?62:c=='/'?63:-1;
        if(v<0) continue;
        acc=(acc<<6)|unsigned(v);bits+=6;
        if(bits>=8) {bits-=8;packed.push_back((acc>>bits)&255);}
    }
    unsigned long n=static_cast<unsigned long>(b.w)*b.h*4;
    std::vector<unsigned char> raw(n);
    if(inflate(raw.data(),&n,packed.data(),packed.size()) || n!=raw.size()) return {};
    std::vector<uint32_t> argb(n/4);
    for(size_t i=0;i<argb.size();++i) {
        auto p=&raw[i*4];argb[i]=(uint32_t(p[3])<<24)|(uint32_t(p[0])<<16)|(uint32_t(p[1])<<8)|p[2];
    }
    // makeTexture premultiplies exactly once. No other copy is retained.
    return g.makeTexture(b.w,b.h,argb.data(),false,true);
}
}
