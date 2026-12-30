#include "astra_cockpit.h"
#include "k706.h"
#include "cockpit.h"
#include "astra_shapes.h"
#include <cstdio>
namespace k706 {
const AstraLayout& astraLayout(int f) {
    static const AstraLayout p[]={
      {{0,0,1024,576},{731,22,269,167},{785,410,193,23},{152,294,73,14},{{16,468,239,62},{266,468,239,62},{516,468,239,62},{766,468,239,62}},{229,158.5,22,5},640,360,9,972.3,48.7,654,115,240,178,398,54,577,54,106},
      {{312,0,712,352},{20,236,272,205},{798,412,198,21},{340,420,368,12},{{0,461,256,87},{256,461,256,87},{512,461,256,87},{768,461,256,87}},{249,129,26,5},436,216,40,264,264,984,41,262,151,51,44,192,44,103},
      {{0,0,1024,576},{21,350,298,183},{791,59,208,17},{400,60,254,12},{{632,400,186,62},{816,400,186,62},{621,469,186,62},{805,469,186,62}},{281.5,115,25,5},640,360,32,282,379.28,983,119,294,135,699,44,883,43,116}
    }; return p[clampv(f,0,2)];
}
const AstraColors& astraColors(int f,bool dark) {
    static const AstraColors p[3][2]={
      {{0xffffffff,0xff6bf9ff,0xff5143a1,0xff120e34,0xffe7e1ff,0xff100b33,0xff241356,0xff201941,0xff6458a7,0xffc2aeff},
       {0xff211344,0xff511da7,0xfffcfbff,0xff20134a,0xffe7e1ff,0xff100b33,0xff715bde,0xfff2eeff,0xffb7abdd,0xff62558e}},
      {{0xffeffbf3,0xff66ffad,0xff081813,0xff07140f,0xffb6d7c6,0xff051811,0xff051913,0xff09251d,0xff26634c,0xff79c49c},
       {0xff102d24,0xff00673b,0xfff4f9f5,0xffe4efe9,0xff254d3c,0xffffffff,0xffebf5ee,0xffdbede2,0xff83b098,0xff2e7052}},
      {{0xfff9fcff,0xff60edff,0xff051328,0xff061325,0xffdeebf9,0xffffffff,0xff041128,0xff041932,0xff2b5270,0xffa4d9ee},
       {0xff081d36,0xff00627b,0xffecf4fb,0xff0d2034,0xffdeebf9,0xffffffff,0xff416f9f,0xffe0ebf6,0xff94adbf,0xff476988}}
    }; return p[clampv(f,0,2)][dark?0:1];
}
int astraAppAt(int f,float x,float y) {
    const auto& p=astraLayout(f);
    if(f!=2) { for(int i=0;i<4;++i) {const auto& a=p.apps[i];if(x>=a.x&&x<a.x+a.w&&y>=a.y&&y<a.y+a.h)return i;}return -1; }
    // Shared midline splits the slanted row; no overlapping bounding boxes.
    int row=y>=465.5f?1:0;const auto& a=p.apps[row*2];
    if(y<a.y || y>=a.y+a.h) return -1;
    float shear=10*(1-(y-a.y)/a.h),left=a.x+shear,right=p.apps[row*2+1].x+a.w+shear;
    if(x<left || x>=right) return -1;
    return row*2+(x>=(p.apps[row*2+1].x+a.x+a.w)/2+shear?1:0);
}
bool AstraCockpit::load(Gfx& g,int f,bool dark) {
    if(fam==f&&night==dark&&plate&&atlas)return true;
    reset();fam=f;night=dark;meta=&astraAtlas(f);
    plate=astraTexture(g,f*2+(dark?0:1));atlas=astraTexture(g,meta->blob);
    motion=astra::Motion(static_cast<astra::Theme>(f));mesh.reserve(6600);
    values.credits.reserve(512);values.reason.reserve(128);
    for(auto& r:runs){r.value.clear();r.glyph.reserve(240);r.x.reserve(240);}
    return plate&&atlas;
}
void AstraCockpit::begin(){mesh.clear();runIndex=0;}
void AstraCockpit::quad(float l,float t,float r,float b,const AstraRect& uv,uint32_t col,float shear){
    float u=uv.x/meta->w,v=uv.y/meta->h,uu=(uv.x+uv.w)/meta->w,vv=(uv.y+uv.h)/meta->h;
    GfxVertex a{l+shear,t,u,v,col},bb{r+shear,t,uu,v,col},c{r,b,uu,vv,col},d{l,b,u,vv,col};
    mesh.insert(mesh.end(),{a,bb,c,a,c,d});
}
void AstraCockpit::rect(float x,float y,float w,float h,uint32_t col,float sh){quad(x,y,x+w,y+h,{1,1,1,1},col,sh);}
void AstraCockpit::tri(float x,float y,float xx,float yy,float xxx,float yyy,uint32_t a,uint32_t b,uint32_t c){
    float u=1.5f/meta->w,v=1.5f/meta->h;mesh.insert(mesh.end(),{{x,y,u,v,a},{xx,yy,u,v,b},{xxx,yyy,u,v,c}});
}
void AstraCockpit::line(float x,float y,float xx,float yy,float w,uint32_t col){
    float len=std::hypot(xx-x,yy-y);if(len<.001f)return;float dx=(yy-y)*w/2/len,dy=(x-xx)*w/2/len;
    tri(x-dx,y-dy,xx-dx,yy-dy,xx+dx,yy+dy,col,col,col);tri(x-dx,y-dy,xx+dx,yy+dy,x+dx,y+dy,col,col,col);
}
// Clip each pretriangulated reference face against the moving glint. Fixed
// stack storage, including a shear coordinate, keeps this in the one live batch.
void AstraCockpit::shape(const Pt* vertices,int count,uint32_t color,float left,float top,float right,float bottom,float shear){
    for(int t=0;t<count;t+=3){Pt a[12],b[12];int n=3;for(int i=0;i<3;++i)a[i]=vertices[t+i];
        for(int edge=0;edge<4&&n;++edge){auto dist=[&](Pt p){float x=p.x+shear*p.y;return edge==0?x-left:edge==1?p.y-top:edge==2?right-x:bottom-p.y;};int m=0;
            for(int i=0;i<n;++i){Pt p=a[i],q=a[(i+1)%n];float d=dist(p),e=dist(q);if(d>=0)b[m++]=p;if((d>=0)!=(e>=0)){float u=d/(d-e);b[m++]={p.x+(q.x-p.x)*u,p.y+(q.y-p.y)*u};}}
            n=m;for(int i=0;i<n;++i)a[i]=b[i];
        }
        for(int i=1;i+1<n;++i)tri(a[0].x,a[0].y,a[i].x,a[i].y,a[i+1].x,a[i+1].y,color,color,color);
    }
}
AstraCockpit::Run& AstraCockpit::layout(int role,const std::string& value){
    Run& r=runs[runIndex];
    // Layout only when a displayed string changes. Fixed atlas metrics/kerning.
    if(r.value!=value || r.glyph.empty() || r.glyph[0]->role!=role){
        r.value=value;r.glyph.clear();r.x.clear();r.width=0;
        std::vector<uint32_t> cp;utf8Decode(value.c_str(),cp);int prev=0;
        for(unsigned c:cp){
            const AstraGlyph* q=nullptr;
            for(int i=0;i<meta->count;++i)if(meta->glyph[i].role==role&&meta->glyph[i].cp==int(c)){q=&meta->glyph[i];break;}
            if(!q)continue;
            if(prev){r.width+=q->tracking;for(int i=0;i<meta->kernCount;++i){const auto& k=meta->kern[i];if(k.role==role&&k.a==prev&&k.b==int(c)){r.width+=k.value;break;}}}
            r.x.push_back(r.width);r.glyph.push_back(q);r.width+=q->advance;prev=c;
        }
    }
    return r;
}
float AstraCockpit::width(int role,const std::string& value){
    return runIndex<int(runs.size())?layout(role,value).width:0;
}
void AstraCockpit::pill(float cx,float cy,float w,float h,uint32_t col){
    float r=h/2,l=cx-w/2+r,rr=cx+w/2-r;
    quad(l,cy-r,rr,cy+r,{1,1,1,1},col);
    for(int s=0;s<2;++s){float x=s?rr:l,a0=s?-1.57079633f:1.57079633f;
        for(int i=0;i<8;++i){float a=a0+i*3.14159265f/8,b=a0+(i+1)*3.14159265f/8;tri(x,cy,x+r*std::cos(a),cy+r*std::sin(a),x+r*std::cos(b),cy+r*std::sin(b),col,col,col);}}
}
void AstraCockpit::text(int role,const std::string& value,float x,float y,int align,uint32_t col,float maxW){
    if(runIndex>=int(runs.size()))return;
    Run& r=layout(role,value);++runIndex;
    float sx=maxW>0&&r.width>maxW?maxW/r.width:1;
    if(fam==0&&role==0)sx=std::min(1.034f,maxW/r.width);
    // Mittig gesetzte Werte mit Laufweite: die Vorlage rechnet die Laufweite auch hinter dem letzten Zeichen mit
    // (gemessen an Astras Panelbildern: Tempo Vektor/Flutlicht lag sonst 3 px zu weit links).
    float trail=r.glyph.empty()?0:r.glyph.back()->tracking;
    float start=x-(align==1?(r.width+trail)*sx/2:align==2?r.width*sx:0);
    for(size_t i=0;i<r.glyph.size();++i){const auto& q=*r.glyph[i];
        float l=start+(r.x[i]+q.left)*sx,t=y+q.top;
        quad(l,t,l+q.w/1.25f*sx,t+q.h/1.25f,{float(q.x),float(q.y),float(q.w),float(q.h)},col);
    }
}
void AstraCockpit::marker(float x,float y,float angle,bool lost){
    const auto& p=astraColors(fam,night);
    if(lost){for(int i=0;i<32;++i){float a=i*6.2831853f/32,b=(i+1)*6.2831853f/32;line(x+19*std::cos(a),y+19*std::sin(a),x+19*std::cos(b),y+19*std::sin(b),2,p.ink);}return;}
    auto uv=meta->arrow[night?0:1];float co=std::cos(angle*.0174532925f),si=std::sin(angle*.0174532925f);
    auto v=[&](float dx,float dy,float u,float vv){return GfxVertex{x+dx*co-dy*si,y+dx*si+dy*co,u/meta->w,vv/meta->h,0xffffffff};};
    auto a=v(-40,-40,uv.x,uv.y),b=v(40,-40,uv.x+uv.w,uv.y),c=v(40,40,uv.x+uv.w,uv.y+uv.h),d=v(-40,40,uv.x,uv.y+uv.h);
    mesh.insert(mesh.end(),{a,b,c,a,c,d});
}
bool AstraCockpit::instruments(const AstraValues& v){
    const auto& p=astraLayout(fam);const auto& co=astraColors(fam,night);
    astra::Input in;in.dt=v.dt;in.externalPose=true;
    if(v.speed>=0)in.kmh=v.speed;if(v.rpm>=0)in.rpm=v.rpm;
    if(v.fuel>=0&&v.capacity>0)in.fill=std::clamp(double(v.fuel/v.capacity),0.,1.);
    if(std::isfinite(v.ax))in.ax=v.ax;if(std::isfinite(v.ay))in.ay=v.ay;
    const char* gear=v.drive.glyph();if(gear[0]=='R')in.gear=-1;else if(gear[0]>='1'&&gear[0]<='5')in.gear=gear[0]-'0';
    in.shiftConfirmed=v.shift;
    auto f=motion.step(in);
    using namespace astraShapes;
    if(f.accent>0&&fam==0){
        shape(bolt,int(std::size(bolt)),(uint32_t(255*.72*f.accent)<<24)|0x00fff353);
        uint32_t center=(uint32_t(255*.34*f.accent)<<24)|0x00ffe95d,mid=(uint32_t(255*.34*.31*f.accent)<<24)|0x00ffe95d;
        for(int i=0;i<32;++i){float a=i*6.2831853f/32,b=(i+1)*6.2831853f/32;
            float x=std::cos(a),y=std::sin(a),xx=std::cos(b),yy=std::sin(b);
            tri(253,56,253+14.1f*x,56+14.1f*y,253+14.1f*xx,56+14.1f*yy,center,mid,mid);
            tri(253+14.1f*x,56+14.1f*y,253+30*x,56+30*y,253+30*xx,56+30*yy,mid,0x00ffe95d,0x00ffe95d);
            tri(253+14.1f*x,56+14.1f*y,253+30*xx,56+30*yy,253+14.1f*xx,56+14.1f*yy,mid,0x00ffe95d,mid);
        }
    }
    if(f.accent>0&&fam==2)shape(floodAccent,int(std::size(floodAccent)),(uint32_t(255*.86*f.accent)<<24)|(night?0x00ffb476:0x00ff6142));
    // Effects stay under the current glyph, never fade two gear numbers.
    if(f.shineAlpha>0){
        if(fam==1){uint32_t a=(uint32_t(255*f.shineAlpha)<<24)|(co.accent&0xffffff);float q=f.shineAlpha;for(int s:{-1,1})line(262+s*(32+10*q),112+8*q,262+s*(32+10*q),150-8*q,2,a);}
        else if(fam==0){float x=162+142*f.shinePosition,sl=20.f/57;shape(violetGear,int(std::size(violetGear)),(uint32_t(255*f.shineAlpha*.72)<<24)|0x00fffde7,x+20+132*sl,132,x+46+132*sl,189,sl);}
        else{float y=147-70*f.shinePosition;shape(floodGear,int(std::size(floodGear)),(uint32_t(255*f.shineAlpha*.8)<<24)|0x00fff1c8,250,y,344,y+16);}
    }
    {float n=f.rpmBar?std::clamp(float(*f.rpmBar/7000*p.segments),0.f,float(p.segments)):0;
        float sl=fam==0?3.3f:fam==2?3.9f:0,cell=(p.rpm.w-sl)/p.segments;
        uint32_t off=fam==0?(night?0xff292160:0xffad96dc):fam==2?(night?0xff334b62:0xffb6c7d6):co.minor;
        for(int i=0;i<p.segments;++i){
            uint32_t color=i<n?co.accent:(fam==2&&i>=p.segments-5?0xffab3642:off);
            rect(p.rpm.x+i*cell,p.rpm.y,cell-(fam==1?2.55f:1.6f),p.rpm.h,color,sl);
        }
        if(fam==1&&f.rpmBar)rect(p.rpm.x+p.rpm.w*n/p.segments-1,p.rpm.y-4,2,p.rpm.h+8,co.ink);
    }
    {const auto& t=p.tank;
        uint32_t well=fam==0?0xff130e40:fam==1?co.surface:night?0xff0c1626:0xffa1b4c7;
        uint32_t edge=fam==0?(night?0xffa398ed:0xff131144):fam==1?co.accent:night?0xff334b62:0xffb6c7d6;
        // Rounded well and fluid use the same clipped polygon, in the atlas batch.
        float radius=fam==1?0:t.h*.3f;
        auto inset=[&](float x){float d=std::min(x-t.x,t.x+t.w-x);return d>=radius?0.f:radius-std::sqrt(std::max(0.f,radius*radius-(radius-d)*(radius-d)));};
        for(int i=0;i<32;++i){float x=t.x+t.w*i/32,xx=t.x+t.w*(i+1)/32,aa=inset(x),bb=inset(xx);
            tri(x,t.y+aa,xx,t.y+bb,xx,t.y+t.h-bb,well,well,well);tri(x,t.y+aa,xx,t.y+t.h-bb,x,t.y+t.h-aa,well,well,well);
        }
        if(f.fill){uint32_t top=fam==0?0xff76fafc:fam==1?(co.accent&0xffffff)|0x7d000000:night?0xffa1f6ff:0xff00a5c0;
            uint32_t bot=fam==0?0xff2299fc:fam==1?top:night?0xff34baec:0xff007991;
            for(int i=0;i<16;++i){float x=t.x+1.3f+(t.w-2.6f)*i/16,xx=t.x+1.3f+(t.w-2.6f)*(i+1)/16;
                float y=std::clamp<float>(t.y+t.h*f.liquidY[i],t.y+inset(x)+1,t.y+t.h-inset(x)-1),yy=std::clamp<float>(t.y+t.h*f.liquidY[i+1],t.y+inset(xx)+1,t.y+t.h-inset(xx)-1);
                float b=t.y+t.h-inset(x)-1,bb=t.y+t.h-inset(xx)-1;
                tri(x,y,xx,yy,xx,bb,top,top,bot);tri(x,y,xx,bb,x,b,top,bot,bot);line(x,y,xx,yy,fam==1?2.3f:1.6f,co.accent);
            }
        }
        if(fam==0&&f.fill)for(int j=0;j<5;++j){float x=t.x+t.w*(.13f+.18f*j),y=t.y+t.h*(.55f+std::sin(4.f*j)*.11f),r=j%2?1.8f:1.2f;
            if(y-r<t.y+t.h*(1-*f.fill))continue;
            for(int i=0;i<8;++i){float a=i*6.2831853f/8,b=(i+1)*6.2831853f/8;tri(x,y,x+r*std::cos(a),y+r*std::sin(a),x+r*std::cos(b),y+r*std::sin(b),0xbaffffff,0xbaffffff,0xbaffffff);}}
        for(int i=1;i<8;++i){float x=t.x+t.w*i/8;line(x,t.y+t.h-1,x,t.y+t.h*(i%2?.74f:.53f),fam==1?1.7f:1.3f,well);}
        // Closed rounded outline, no scissor-only approximation.
        if(radius==0){line(t.x,t.y,t.x+t.w,t.y,1.3f,edge);line(t.x+t.w,t.y,t.x+t.w,t.y+t.h,1.3f,edge);line(t.x+t.w,t.y+t.h,t.x,t.y+t.h,1.3f,edge);line(t.x,t.y+t.h,t.x,t.y,1.3f,edge);}
        else{float px=0,py=0;for(int i=0;i<=32;++i){int k=(i/8)%4;float a=(i%8)*1.57079633f/8+k*1.57079633f;float cx=t.x+(k==0||k==3?t.w-radius:radius),cy=t.y+(k<2?t.h-radius:radius);float x=cx+radius*std::cos(a),y=cy+radius*std::sin(a);if(i)line(px,py,x,y,1,edge);px=x;py=y;}}
    }
    if(fam==1){float l=.54f*(17+68*f.accent);line(82-l,196,82,196,1.5f,co.accent);line(158,196,158+l,196,1.5f,co.accent);}
    std::string speed=v.speed<0?"—":std::to_string(jround(v.speed));
    text(0,speed,fam==0?145:fam==1?120:speed.size()<3?128:16,fam==0?134:fam==1?174:123,fam==2&&speed.size()>=3?0:1,v.speedColor?v.speedColor:fam==0?0xffffffff:co.ink,fam==0?169:fam==1?204:239);
    if(gear[0]=='R'||(gear[0]>='1'&&gear[0]<='5'))text(1,gear,p.gearX,p.gearY,1,co.gear);
    else rect(p.dash.x,p.dash.y,p.dash.w-(fam==1?0:1),p.dash.h,co.gear,fam==1?0:1);
    text(2,v.rpmShown<0?"—":fmtGroup(v.rpmShown),fam==0?40:fam==1?384:412,fam==0?347:fam==1?402:45,0,co.ink,fam==0?102:fam==1?118:115);
    text(3,(v.fuel<0?"—":std::to_string(jround(v.fuel)))+" L",fam==0?980:fam==1?997:722,fam==0?404:fam==1?402:77,fam==2?0:2,co.ink,fam==0?106:fam==1?112:63);
    text(4,v.clock,p.clockX,p.clockY,0,co.ink);
    text(5,std::isfinite(v.temp)?minusSign(fmtGerman1(v.temp))+" °C":"—",p.tempX,p.tempY,0,co.ink,p.tempMax);
    if(v.drive.hand==DS_ON){
        for(int i=0;i<40;++i){float a=i*6.2831853f/40,b=(i+1)*6.2831853f/40;tri(p.parkX,p.parkY,p.parkX+25*std::cos(a),p.parkY+25*std::sin(a),p.parkX+25*std::cos(b),p.parkY+25*std::sin(b),co.surface,co.surface,co.surface);}
        float h=44*64.f/56/2;quad(p.parkX-h,p.parkY-h,p.parkX+h,p.parkY+h,{meta->park.x+.5f,meta->park.y+.5f,meta->park.w-1,meta->park.h-1},0xffffffff);
    }
    if(fam==1){rect(572,0,192,42,co.world);
        if(std::isfinite(v.heading)){int start=int(std::floor(v.heading/5))*5;for(int d=start-30;d<=start+30;d+=5){float x=668+(d-v.heading)*3.2f;float alpha=std::clamp(std::min(x-572,764-x)/22,0.f,1.f);uint32_t col=(uint32_t(alpha*255)<<24)|(co.accent&0xffffff);if(x<572||x>764)continue;line(x,13,x,d%15==0?22:18,1,col);if(d%90==0){int k=(d%360+360)%360/90;text(7,std::string(1,"NOSW"[k]),x,37,1,co.ink);}}}
        tri(663,0,673,0,668,7,co.accent,co.accent,co.accent);
    }
    // Keep the existing LimitGate semantics. Conditional sign in the free world
    // area; it does not change the approved plate or cover an instrument.
    if(v.limit>0){
        float cx=fam==1?668:512,cy=176;
        auto disc=[&](float radius,uint32_t color){for(int i=0;i<64;++i){float a=i*6.2831853f/64,b=(i+1)*6.2831853f/64;tri(cx,cy,cx+radius*std::cos(a),cy+radius*std::sin(a),cx+radius*std::cos(b),cy+radius*std::sin(b),color,color,color);}};
        if(v.excess>0||v.limitKept)disc(42,v.excess>0?v.limitRing:(night?0xff61dc99:0xff087d45));
        disc(39,co.surface);disc(35.2f,0xffd92832);disc(28.8f,0xffffffff);
        text(2,std::to_string(v.limit),cx,cy+10,1,0xff151515,53);
        text(7,v.excess>0?"+"+std::to_string(v.excess):v.limitHeld?"OSM ·":"OSM",cx,cy+58,1,v.excess>0?v.limitRing:co.ink);
        if(v.limitZone)text(7,"Zone",cx,cy+75,1,co.ink);
    }
    // Meldungsfeld und Tuerflaeche: deckend in den Farben des Themes, nur solange eine Meldung ansteht (wie 2.20).
    if(v.noticeKind&&!v.notice.empty()){
        float cx=noticeX(fam),a=std::clamp(v.noticeAlpha,0.f,1.f);
        auto fade=[&](uint32_t c){return (uint32_t(((c>>24)&255)*a)<<24)|(c&0xffffff);};
        float w=std::min(360.f,width(7,v.notice))+34;
        uint32_t edge=v.noticeKind==1?0xffd92832:co.accent,fill=v.noticeKind==1?0xffd92832:co.surface,ink=v.noticeKind==1?0xffffffff:co.ink;
        pill(cx,NOTICE_Y,w+3,31,fade(edge));pill(cx,NOTICE_Y,w,28,fade(fill));
        text(7,v.notice,cx,NOTICE_Y+5.8f,1,fade(ink),360);
    }
    if(v.door){
        float cx=noticeX(fam)+DOOR_DX,cy=DOOR_Y;
        rect(cx-35.5f,cy-35.5f,71,71,co.accent);rect(cx-34,cy-34,68,68,co.surface);
    }
    if(!v.reason.empty())text(7,v.reason,p.view.x+p.view.w/2,fam==1?300:v.limit>0?286:250,1,co.ink,p.view.w-50);
    if(!v.credits.empty()){
        if(sourceRaw!=v.credits){sourceRaw=v.credits;sourceFirst=v.credits;sourceSecond.clear();
            auto split=sourceFirst.find('\n');
            if(split!=std::string::npos){std::string joined=sourceFirst.substr(0,split)+" · "+sourceFirst.substr(split+1);
                std::vector<uint32_t> cp;utf8Decode(joined.c_str(),cp);float width=0;int prev=0;
                for(int c:cp){for(int i=0;i<meta->count;++i){const auto& g=meta->glyph[i];if(g.role==6&&g.cp==c){width+=g.advance;break;}}
                    for(int i=0;prev&&i<meta->kernCount;++i){const auto& k=meta->kern[i];if(k.role==6&&k.a==prev&&k.b==c){width+=k.value;break;}}prev=c;}
                if(width<=1000)sourceFirst=joined;else{sourceSecond=sourceFirst.substr(split+1);sourceFirst.resize(split);}
            }
        }
        if(sourceSecond.empty())text(6,sourceFirst,512,566.5f,1,co.credit,1000);
        else{rect(0,542,1024,34,co.footer);text(6,sourceFirst,512,555,1,co.credit,1000);text(6,sourceSecond,512,570,1,co.credit,1000);}
    }
    return f.animate;
}
void AstraCockpit::finish(Canvas& c){triangles=mesh.size()/3;c.drawAtlas(atlas.get(),mesh.data(),mesh.size());}
}
