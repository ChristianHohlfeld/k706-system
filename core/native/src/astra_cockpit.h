#pragma once
#include "astra_assets.h"
#include "astra_motion.h"
#include "drive.h"
#include <array>
namespace k706 {
struct AstraLayout {
    AstraRect view,map,tank,rpm,apps[4],dash;
    int fw,fh,segments;
    float expandX,expandY,parkX,parkY;
    float gearX,gearY,clockX,clockY,tempX,tempY,tempMax;
};
const AstraLayout& astraLayout(int fam);
struct AstraColors { uint32_t ink,accent,surface,footer,credit,gear,world,map,minor,major; };
const AstraColors& astraColors(int fam,bool night);
int astraAppAt(int fam,float x,float y);
struct AstraValues {
    float speed=-1,rpm=-1,fuel=-1,temp=NAN,capacity=0;
    float ax=NAN,ay=NAN,heading=NAN;
    DriveView drive;
    std::string clock,credits,reason;
    bool shift=false;
    int limit=0,excess=0;
    bool limitHeld=false,limitZone=false,limitKept=false;
    uint32_t speedColor=0,limitRing=0;
    double dt=0;
};
class AstraCockpit {
public:
    int fam=-1; bool night=true,moving=false;
    TexRef plate,atlas;
    astra::Motion motion{astra::Theme::V};
    AstraValues values;
    int64_t at=0,seenShift=0; uint32_t worldGen=0;
    int triangles=0,draws=0; double cpuMs=0;
    bool load(Gfx& g,int family,bool dark);
    void reset() { plate.reset();atlas.reset();fam=-1;at=seenShift=0;moving=false; }
    void hidden() { at=0;seenShift=0; }
    void begin();
    bool instruments(const AstraValues& v);
    void marker(float x,float y,float bearing,bool lost);
    void rect(float l,float t,float w,float h,uint32_t color,float shear=0);
    void line(float x,float y,float xx,float yy,float width,uint32_t color);
    void text(int role,const std::string& value,float x,float y,int align,uint32_t color,float maxWidth=0);
    void finish(Canvas& c);
private:
    const AstraAtlas* meta=nullptr;
    std::vector<GfxVertex> mesh;
    struct Run { std::string value; std::vector<const AstraGlyph*> glyph; std::vector<float> x; float width=0; };
    std::array<Run,24> runs;
    int runIndex=0;
    std::string sourceRaw,sourceFirst,sourceSecond;
    void quad(float l,float t,float r,float b,const AstraRect& uv,uint32_t color,float shear=0);
    void shape(const Pt* vertices,int count,uint32_t color,float left=-10000,float top=-10000,float right=10000,float bottom=10000,float shear=0);
    void tri(float x,float y,float xx,float yy,float xxx,float yyy,uint32_t a,uint32_t b,uint32_t c);
};
}
