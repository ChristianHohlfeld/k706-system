#include "astra_cockpit.h"
#include "k706.h"
#include "cockpit.h"
#include "astra_shapes.h"
#include <cstdio>
namespace k706 {
// 2.22: Himmel oben/unten, Horizont, Boden oben/unten fuer das Fenster ohne Weltbild (Farben der Weltprofile).
const uint32_t* astraBackdrop(int f,bool dark) {
    static const uint32_t p[3][2][5]={
      {{0xff241356,0xff853ed5,0xffff8656,0xff393073,0xff261d58},{0xff715bde,0xffc697ff,0xffffe4c3,0xff817ca8,0xff625987}},
      {{0xff051913,0xff051913,0xff63ffac,0xff051913,0xff051913},{0xffebf5ee,0xffebf5ee,0xff006339,0xffebf5ee,0xffebf5ee}},
      {{0xff041128,0xff1a3964,0xffff9569,0xff10233c,0xff07182e},{0xff416f9f,0xffadcde7,0xffffe6bb,0xff8ea6bd,0xff6f8aa3}}
    }; return p[clampv(f,0,2)][dark?0:1];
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
    // 2.22: vier Tasten in einer Reihe; Flutlicht ist schraeg (oben 9,6 nach rechts), die Tasten ueberlappen nicht.
    for(int i=0;i<4;++i){const auto& a=p.apps[i];
        if(y<a.y||y>=a.y+a.h)continue;
        float shear=f==2?9.6f*(1-(y-a.y)/a.h):0;
        if(x>=a.x+shear&&x<a.x+a.w+shear)return i;
    }
    return -1;
}
bool AstraCockpit::load(Gfx& g,int f,bool dark) {
    if(fam==f&&night==dark&&plate&&atlas)return true;
    reset();fam=f;night=dark;meta=&astraAtlas(f);
    plate=astraTexture(g,f*2+(dark?0:1));atlas=astraTexture(g,meta->blob);
    motion=astra::Motion(static_cast<astra::Theme>(f));mesh.reserve(9000);
    {const auto& l=astraLayout(f);fxS=l.fxScale;fxX=l.fxX;fxY=l.fxY;}
    values.credits.reserve(512);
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
        for(int i=1;i+1<n;++i)tri(fxX+a[0].x*fxS,fxY+a[0].y*fxS,fxX+a[i].x*fxS,fxY+a[i].y*fxS,fxX+a[i+1].x*fxS,fxY+a[i+1].y*fxS,color,color,color);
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
// ---- 2.22: Anzeigen des frueheren Dashboards im selben Atlas-Batch (kein zusaetzlicher Zeichenaufruf)
void AstraCockpit::tape(const AstraRect& r,float heading){
    const auto& co=astraColors(fam,night);const float cx=r.x+r.w/2,top=r.y+r.h*.16f,base=r.y+r.h*.86f;
    if(!std::isfinite(heading)){text(8,"—",cx,base-2,1,co.ink);return;}   // kein Kurs ohne echte Fahrt
    static const char* const names[8]={"N","NO","O","SO","S","SW","W","NW"};
    const float perDeg=3.2f,half=r.w/2-6;int start=int(std::floor(heading/5))*5,span=int(half/perDeg/5)*5+5;
    for(int d=start-span;d<=start+span;d+=5){
        float x=cx+(d-heading)*perDeg;if(x<cx-half||x>cx+half)continue;
        float alpha=std::clamp((half-std::abs(x-cx))/36,0.f,1.f);uint32_t ink=(uint32_t(alpha*255)<<24)|(co.ink&0xffffff),acc=(uint32_t(alpha*255)<<24)|(co.accent&0xffffff);
        int k=((d%360)+360)%360;
        line(x,top,x,top+(k%45==0?11:k%15==0?8:5),k%45==0?1.6f:1,k%45==0?acc:ink);
        if(k%45==0)text(8,names[k/45],x,base,1,k%90==0?ink:acc);
    }
    tri(cx-6,r.y+r.h*.02f,cx+6,r.y+r.h*.02f,cx,r.y+r.h*.02f+8,co.accent,co.accent,co.accent);
}
void AstraCockpit::icon(int kind,float x,float y,uint32_t col){
    auto arc=[&](float cx,float cy,float rad,float a0,float a1,int n,float w){float px=0,py=0;for(int i=0;i<=n;++i){float a=(a0+(a1-a0)*i/n)*.0174532925f,xx=cx+rad*std::cos(a),yy=cy+rad*std::sin(a);if(i)line(px,py,xx,yy,w,col);px=xx;py=yy;}};
    auto dot=[&](float cx,float cy,float rad){for(int i=0;i<8;++i){float a=i*.785398163f,b=(i+1)*.785398163f;tri(cx,cy,cx+rad*std::cos(a),cy+rad*std::sin(a),cx+rad*std::cos(b),cy+rad*std::sin(b),col,col,col);}};
    auto box=[&](float l,float t,float rr,float b,float w){line(l,t,rr,t,w,col);line(rr,t,rr,b,w,col);line(rr,b,l,b,w,col);line(l,b,l,t,w,col);};
    if(kind==0){box(x-10,y-5,x+10,y+7,1.6f);line(x-6,y-8,x-2,y-8,2.2f,col);line(x+2,y-8,x+6,y-8,2.2f,col);line(x-6.5f,y+1,x-2.5f,y+1,1.4f,col);line(x+2.5f,y+1,x+6.5f,y+1,1.4f,col);line(x+4.5f,y-1,x+4.5f,y+3,1.4f,col);}
    else if(kind==1){for(int i=0;i<3;++i)arc(x,y+7,4.5f+4.3f*i,-135,-45,6+2*i,1.7f);dot(x,y+7,1.9f);}
    else if(kind==2){box(x-6.5f,y-1,x+6.5f,y+8,1.7f);arc(x,y-1,4.2f,-180,0,8,1.7f);dot(x,y+3.5f,1.5f);}
    else{arc(x,y-2.5f,6.2f,-215,35,12,1.7f);line(x-5.1f,y+1.1f,x,y+9,1.7f,col);line(x+5.1f,y+1.1f,x,y+9,1.7f,col);dot(x,y-2.5f,2);}
}
void AstraCockpit::history(const AstraRect& r,const AstraValues& v){
    const auto& co=astraColors(fam,night);
    line(r.x,r.y+r.h,r.x+r.w,r.y+r.h,1,(co.minor&0xffffff)|0xb0000000);
    if(v.histN<2||!v.histT||!v.histV)return;
    // Zeit laeuft nach links ab (rechts = jetzt), 0 … 7000 U/min. Luecken bleiben offen; hoechstens ein Strich je 2 Punkte.
    auto X=[&](int64_t t){return r.x+r.w*(1-std::clamp(float(v.histNow-t)/30000.f,0.f,1.f));};
    auto Y=[&](float rpm){return r.y+r.h*(1-std::clamp(rpm/7000.f,0.f,1.f));};
    float px=X(v.histT[0]),py=Y(v.histV[0]);int64_t pt=v.histT[0];
    for(int i=1;i<v.histN;++i){
        float x=X(v.histT[i]),y=Y(v.histV[i]);bool gap=v.histT[i]-pt>v.histGap;
        if(!gap&&x-px<2&&i+1<v.histN)continue;
        if(!gap&&x>px)line(px,py,x,y,fam==1?2:1.8f,co.accent);
        px=x;py=y;pt=v.histT[i];
    }
}
void AstraCockpit::accel(const AstraRect& r,float ax){
    const auto& co=astraColors(fam,night);const float cx=r.x+r.w/2;
    // Gemessen: Aenderung des Fahrzeugtempos je Sekunde. Voller Ausschlag 5 m/s² je Seite, unter 0,15 m/s² kein Balken.
    if(std::isfinite(ax)&&std::abs(ax)>=.15f){
        float w=std::clamp(ax/5.f,-1.f,1.f)*(r.w/2-2);
        uint32_t brake=fam==0?0xffffc43a:fam==1?co.ink:0xffff4055;
        if(w>0)rect(cx,r.y+2,w,r.h-4,co.accent);else rect(cx+w,r.y+2,-w,r.h-4,brake);
    }
    rect(cx-1,r.y-2,2,r.h+4,co.ink);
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
    // Ohne Weltbild (3D abgeschaltet, Waermepause, Vorbereitung): Himmel und Boden des Themes statt einer leeren Flaeche, kein Text.
    if(v.backdrop){const auto& w=p.view;const uint32_t* b=astraBackdrop(fam,night);float hy=w.y+w.h*.56f;
        tri(w.x,w.y,w.x+w.w,w.y,w.x+w.w,hy,b[0],b[0],b[1]);tri(w.x,w.y,w.x+w.w,hy,w.x,hy,b[0],b[1],b[1]);
        rect(w.x,hy-1.5f,w.w,3,b[2]);
        tri(w.x,hy+1.5f,w.x+w.w,hy+1.5f,w.x+w.w,w.y+w.h,b[3],b[3],b[4]);tri(w.x,hy+1.5f,w.x+w.w,w.y+w.h,w.x,w.y+w.h,b[3],b[4],b[4]);
        if(fam==1)for(int i=-6;i<=6;++i)line(w.x+w.w/2+i*14,hy+1.5f,w.x+w.w/2+i*(w.w/12-.5f),w.y+w.h,1,(co.accent&0xffffff)|0x70000000);   // Fluchtlinien bleiben im Fenster
    }
    if(f.accent>0&&fam==0){
        shape(bolt,int(std::size(bolt)),(uint32_t(255*.72*f.accent)<<24)|0x00fff353);
        uint32_t center=(uint32_t(255*.34*f.accent)<<24)|0x00ffe95d,mid=(uint32_t(255*.34*.31*f.accent)<<24)|0x00ffe95d;
        const float gx=fxX+253*fxS,gy=fxY+56*fxS,r0=14.1f*fxS,r1=30*fxS;
        for(int i=0;i<32;++i){float a=i*6.2831853f/32,b=(i+1)*6.2831853f/32;
            float x=std::cos(a),y=std::sin(a),xx=std::cos(b),yy=std::sin(b);
            tri(gx,gy,gx+r0*x,gy+r0*y,gx+r0*xx,gy+r0*yy,center,mid,mid);
            tri(gx+r0*x,gy+r0*y,gx+r1*x,gy+r1*y,gx+r1*xx,gy+r1*yy,mid,0x00ffe95d,0x00ffe95d);
            tri(gx+r0*x,gy+r0*y,gx+r1*xx,gy+r1*yy,gx+r0*xx,gy+r0*yy,mid,0x00ffe95d,mid);
        }
    }
    if(f.accent>0&&fam==2){uint32_t glow=(uint32_t(255*.86*f.accent)<<24)|(night?0x00ffb476:0x00ff6142);   // rote Kante des Tempoblocks
        line(251.4f,66,211.2f,236.8f,5.6f,glow);line(211.2f,236.8f,32.8f,236.8f,5.6f,glow);line(32.8f,236.8f,23.2f,246.4f,5.6f,glow);line(23.2f,246.4f,0,246.4f,5.6f,glow);}
    // Effects stay under the current glyph, never fade two gear numbers.
    if(f.shineAlpha>0){
        if(fam==1){uint32_t a=(uint32_t(255*f.shineAlpha)<<24)|(co.accent&0xffffff);float q=f.shineAlpha;for(int s:{-1,1})line(p.gearX+s*(30+8*q),p.gearY-38+8*q,p.gearX+s*(30+8*q),p.gearY-2-8*q,2,a);}
        else if(fam==0){float x=162+142*f.shinePosition,sl=20.f/57;shape(violetGear,int(std::size(violetGear)),(uint32_t(255*f.shineAlpha*.72)<<24)|0x00fffde7,x+20+132*sl,132,x+46+132*sl,189,sl);}
        else{float y=228-50*f.shinePosition;shape(floodGear222,int(std::size(floodGear222)),(uint32_t(255*f.shineAlpha*.8)<<24)|0x00fff1c8,150,y,225,y+12);}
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
    if(fam==1){float l=.54f*(14+52*f.accent),y=p.speedY+26;line(p.speedX-34-l,y,p.speedX-34,y,1.5f,co.accent);line(p.speedX+34,y,p.speedX+34+l,y,1.5f,co.accent);}
    std::string speed=v.speed<0?"—":std::to_string(jround(v.speed));
    text(0,speed,p.speedX,p.speedY,p.speedAlign,v.speedColor?v.speedColor:fam==0?0xffffffff:co.ink,p.speedMax);
    if(gear[0]=='R'||(gear[0]>='1'&&gear[0]<='5'))text(1,gear,p.gearX,p.gearY,1,co.gear);
    else rect(p.dash.x,p.dash.y,p.dash.w,p.dash.h,co.gear,float(p.dashShear));
    text(2,v.rpmShown<0?"—":fmtGroup(v.rpmShown),p.rpmX,p.rpmY,p.rpmAlign,co.ink,p.rpmMax);
    text(3,(v.fuel<0?"—":std::to_string(jround(v.fuel)))+" L",p.fuelX,p.fuelY,p.fuelAlign,co.ink,p.fuelMax);
    text(4,v.clock,p.clockX,p.clockY,0,co.ink);
    text(5,std::isfinite(v.temp)?minusSign(fmtGerman1(v.temp))+" °C":"—",p.tempX,p.tempY,0,co.ink,p.tempMax);
    // 2.22: Kurs, Bordspannung, Verbindungen, Drehzahlverlauf, Beschleunigung
    tape(p.tape,v.heading);
    {const uint32_t off=(co.ink&0xffffff)|0x52000000;
        icon(0,p.voltX-17,p.iconY,v.volt>0?co.accent:off);
        text(8,v.volt>0?fmtGerman1(v.volt)+" V":"— V",p.voltX,p.voltY,0,v.volt>0?co.ink:off);
        icon(1,p.iconX[0],p.iconY,v.wifi?co.ink:off);icon(2,p.iconX[1],p.iconY,v.vpn?co.ink:off);icon(3,p.iconX[2],p.iconY,v.gps?co.ink:off);
    }
    history(p.hist,v);
    accel(p.accel,v.ax);
    if(v.drive.hand==DS_ON){
        for(int i=0;i<40;++i){float a=i*6.2831853f/40,b=(i+1)*6.2831853f/40;tri(p.parkX,p.parkY,p.parkX+25*std::cos(a),p.parkY+25*std::sin(a),p.parkX+25*std::cos(b),p.parkY+25*std::sin(b),co.surface,co.surface,co.surface);}
        float h=44*64.f/56/2;quad(p.parkX-h,p.parkY-h,p.parkX+h,p.parkY+h,{meta->park.x+.5f,meta->park.y+.5f,meta->park.w-1,meta->park.h-1},0xffffffff);
    }
    // Keep the existing LimitGate semantics. 2.22: Schild, Meldung und Tuer stehen im 3D-Fenster, nur solange sie anstehen.
    if(v.limit>0){
        float cx=p.limitX,cy=p.limitY;
        auto disc=[&](float radius,uint32_t color){for(int i=0;i<64;++i){float a=i*6.2831853f/64,b=(i+1)*6.2831853f/64;tri(cx,cy,cx+radius*std::cos(a),cy+radius*std::sin(a),cx+radius*std::cos(b),cy+radius*std::sin(b),color,color,color);}};
        if(v.excess>0||v.limitKept)disc(42,v.excess>0?v.limitRing:(night?0xff61dc99:0xff087d45));
        disc(39,co.surface);disc(35.2f,0xffd92832);disc(28.8f,0xffffffff);
        text(2,std::to_string(v.limit),cx,cy+(fam==0?10:8),1,0xff151515,53);
        const std::string sub=v.excess>0?"+"+std::to_string(v.excess):v.limitHeld?"OSM ·":"OSM";
        pill(cx,cy+53,width(7,sub)+18,20,co.surface);text(7,sub,cx,cy+58,1,v.excess>0?v.limitRing:co.ink);
        if(v.limitZone){pill(cx,cy+73,width(7,"Zone")+18,20,co.surface);text(7,"Zone",cx,cy+78,1,co.ink);}
    }
    // Meldungsfeld und Tuerflaeche: deckend in den Farben des Themes, nur solange eine Meldung ansteht (wie 2.20).
    if(v.noticeKind&&!v.notice.empty()){
        float cx=p.noticeX,a=std::clamp(v.noticeAlpha,0.f,1.f);
        auto fade=[&](uint32_t c){return (uint32_t(((c>>24)&255)*a)<<24)|(c&0xffffff);};
        float w=std::min(360.f,width(7,v.notice))+34;
        uint32_t edge=v.noticeKind==1?0xffd92832:co.accent,fill=v.noticeKind==1?0xffd92832:co.surface,ink=v.noticeKind==1?0xffffffff:co.ink;
        pill(cx,p.noticeY,w+3,31,fade(edge));pill(cx,p.noticeY,w,28,fade(fill));
        text(7,v.notice,cx,p.noticeY+5.8f,1,fade(ink),360);
    }
    if(v.door){
        float cx=p.doorX,cy=p.doorY;
        rect(cx-35.5f,cy-35.5f,71,71,co.accent);rect(cx-34,cy-34,68,68,co.surface);
    }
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
        else{rect(0,548,1024,28,co.footer);text(6,sourceFirst,512,558.5f,1,co.credit,1000);text(6,sourceSecond,512,571.5f,1,co.credit,1000);}
    }
    return f.animate;
}
void AstraCockpit::finish(Canvas& c){triangles=mesh.size()/3;c.drawAtlas(atlas.get(),mesh.data(),mesh.size());}
}
