#pragma once
#include "astra_assets.h"
#include "astra_motion.h"
#include "drive.h"
#include <array>
namespace k706 {
// 2.22: 3D-Fahrt als Fenster in der Bildmitte, Anzeigen ringsum. Alle Masse in logischen Punkten (1024 x 576).
// Die Tabelle erzeugt core/tools/cockpit222-assets.py zusammen mit den Platten (astra_layout_gen.cpp).
struct AstraLayout {
    AstraRect view,map,tank,rpm,apps[4],dash,tape,hist,accel,settings;
    int fw,fh,segments,speedAlign,rpmAlign,fuelAlign,dashShear;
    float expandX,expandY,parkX,parkY;
    float gearX,gearY,clockX,clockY,tempX,tempY,tempMax;
    float speedX,speedY,speedMax,rpmX,rpmY,rpmMax,fuelX,fuelY,fuelMax;
    float voltX,voltY,iconX[3],iconY;
    float fxScale,fxX,fxY;                    // Lage der Originaleffekte (Blitz, Gangglanz) im verkleinerten Tempofeld
    float limitX,limitY,noticeX,noticeY,doorX,doorY;   // Tempolimit, Meldung, Tuer: im 3D-Fenster, nur solange sie anstehen
};
const AstraLayout& astraLayout(int fam);
struct AstraColors { uint32_t ink,accent,surface,footer,credit,gear,world,map,minor,major; };
const AstraColors& astraColors(int fam,bool night);
const uint32_t* astraBackdrop(int fam,bool night);
int astraAppAt(int fam,float x,float y);
struct AstraValues {
    float speed=-1,rpm=-1,fuel=-1,temp=NAN,capacity=0;
    int rpmShown=-1;                 // angezeigte Drehzahl (10er-Stufen mit Hysterese wie 2.20), -1 = fehlt
    // Meldungsfeld (wie 2.20: Oeldruck, Ladekontrolle, Gurt, Hinweis-Toast) und Tuerstatus; Stil offen fuer Astra
    std::string notice; int noticeKind=0; float noticeAlpha=1;   // 0 nichts, 1 kritisch, 2 Hinweis, 3 Toast
    bool door=false;                 // Traegerflaeche fuer das Tuersymbol (offen oder Stand unbekannt)
    float ax=NAN,ay=NAN,heading=NAN;
    // 2.22: Anzeigen des frueheren Dashboards. Nur gemessene Werte: volt < 0 = fehlt, Verlauf = Drehzahlproben der letzten 30 s.
    float volt=-1; bool wifi=false,vpn=false,gps=false;
    bool backdrop=false;             // kein Weltbild: Himmel und Boden des Themes im Fenster (nie leer, nie Text)
    const int64_t* histT=nullptr; const float* histV=nullptr; int histN=0; int64_t histNow=0; float histGap=1500;
    bool histRuht=false;             // volle, ruhende Linie: Weiterruecken aendert das Bild nicht (kein Bildtakt)
    DriveView drive;
    std::string clock,credits;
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
    /** Breite des naechsten Textlaufs (Satz wird fuer das folgende text() mit demselben Wert wiederverwendet). */
    float width(int role,const std::string& value);
    void pill(float cx,float cy,float w,float h,uint32_t color);
    /** 2.22: Kursband, Statussymbole (WLAN, VPN, GPS, Batterie), Drehzahlverlauf und Beschleunigungsbalken im Atlas-Batch. */
    void tape(const AstraRect& r,float heading);
    void icon(int kind,float x,float y,uint32_t color);
    void history(const AstraRect& r,const AstraValues& v);
    void accel(const AstraRect& r,float ax);
    /** Mitte des Meldungsfelds und der Tuerflaeche (logisch): im 3D-Fenster, siehe AstraLayout. */
    static float noticeX(int fam) { return astraLayout(fam).noticeX; }
    static float noticeY(int fam) { return astraLayout(fam).noticeY; }
    static float doorX(int fam) { return astraLayout(fam).doorX; }
    static float doorY(int fam) { return astraLayout(fam).doorY; }
    void finish(Canvas& c);
private:
    const AstraAtlas* meta=nullptr;
    std::vector<GfxVertex> mesh;
    struct Run { std::string value; std::vector<const AstraGlyph*> glyph; std::vector<float> x; float width=0; };
    std::array<Run,24> runs;
    int runIndex=0;
    std::string sourceRaw,sourceFirst,sourceSecond;
    Run& layout(int role,const std::string& value);
    void quad(float l,float t,float r,float b,const AstraRect& uv,uint32_t color,float shear=0);
    void shape(const Pt* vertices,int count,uint32_t color,float left=-10000,float top=-10000,float right=10000,float bottom=10000,float shear=0);
    float fxS=1,fxX=0,fxY=0;                  // Abbildung der Originalformen in das Tempofeld
    void tri(float x,float y,float xx,float yy,float xxx,float yyy,uint32_t a,uint32_t b,uint32_t c);
};
}
