package local.k706.guard;

import android.graphics.*;
import java.util.zip.Inflater;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** P3.2 Canvas fallback uses the same lossless plates and glyph atlas as GLES.
 * It never decodes CAN or invents a road scene. One active plate/atlas only.
 * 2.22: Layout aus AstraLayout (3D-Fenster in der Mitte). Ohne GLES gibt es keine 3D-Welt und keine Karte: Das Fenster zeigt
 * Himmel und Boden des Themes, das Kartenfenster seinen Grund – nie einen Hinweistext, nie eine leere Flaeche.
 * 2.22.1 (H4): Bordspannung, Verbindungen, Kursband, Drehzahlverlauf und Beschleunigung stehen jetzt auch hier mit ihren
 * Werten (extras), nicht nur als Beschriftung der Platte. Nur Gemessenes; fehlt ein Wert, steht ein Strich bzw. nichts. */
final class AstraFallback {
    private int key=-1;
    private Bitmap plate,atlas;
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final Rect source=new Rect();
    private final RectF target=new RectF();
    private final float[][][] metrics=new float[AstraMetrics.ROLES][][];
    private final PorterDuffColorFilter[] colors=new PorterDuffColorFilter[AstraMetrics.ROLES];
    private final int[] inks=new int[AstraMetrics.ROLES];
    private int fam;
    // Decode away from Canvas/UI. Results are immutable; superseded jobs never publish.
    private static final ExecutorService LOADER=Executors.newSingleThreadExecutor(r->{
        Thread t=new Thread(r,"K706-Cockpit-Assets");t.setDaemon(true);t.setPriority(Thread.MIN_PRIORITY);return t;
    });
    private static final class Loaded {
        final int key; final long token; final Bitmap plate,atlas; final float[][][] metrics;
        Loaded(int k,long t,Bitmap p,Bitmap a,float[][][] m){key=k;token=t;plate=p;atlas=a;metrics=m;}
    }
    private volatile Loaded ready;
    private volatile long generation;
    private int requested=-1;
    private boolean loading;
    boolean loading(){return loading;}
    // Himmel oben/unten, Horizont, Boden oben/unten wie astraBackdrop (C++); Kartengrund wie astraColors().map
    private static final int[][][] BACKDROP={
        {{0xff241356,0xff853ed5,0xffff8656,0xff393073,0xff261d58},{0xff715bde,0xffc697ff,0xffffe4c3,0xff817ca8,0xff625987}},
        {{0xff051913,0xff051913,0xff63ffac,0xff051913,0xff051913},{0xffebf5ee,0xffebf5ee,0xff006339,0xffebf5ee,0xffebf5ee}},
        {{0xff041128,0xff1a3964,0xffff9569,0xff10233c,0xff07182e},{0xff416f9f,0xffadcde7,0xffffe6bb,0xff8ea6bd,0xff6f8aa3}}};
    private static final int[][] MAPBASE={{0xff201941,0xfff2eeff},{0xff09251d,0xffdbede2},{0xff041932,0xffe0ebf6}};
    private static int mix(int a,int b,float t){int r=0;for(int s=0;s<32;s+=8){int x=(a>>>s)&255,y=(b>>>s)&255;r|=(Math.round(x+(y-x)*t)&255)<<s;}return r;}
    /** Fenster ohne Weltbild und Kartenfenster ohne Karte (logische Punkte). */
    private void windows(Canvas c,int f,boolean dark){
        float[] l=AstraLayout.L[f];int[] b=BACKDROP[f][dark?0:1];
        float x=l[AstraLayout.VIEW],y=l[AstraLayout.VIEW+1],w=l[AstraLayout.VIEW+2],h=l[AstraLayout.VIEW+3],hy=y+h*.56f;
        for(int i=0;i<8;i++){paint.setColor(mix(b[0],b[1],(i+.5f)/8));c.drawRect(x,y+(hy-y)*i/8,x+w,y+(hy-y)*(i+1)/8+.5f,paint);}
        for(int i=0;i<4;i++){paint.setColor(mix(b[3],b[4],(i+.5f)/4));c.drawRect(x,hy+(y+h-hy)*i/4,x+w,hy+(y+h-hy)*(i+1)/4,paint);}
        paint.setColor(b[2]);c.drawRect(x,hy-1.5f,x+w,hy+1.5f,paint);
        paint.setColor(MAPBASE[f][dark?0:1]);c.drawRect(l[AstraLayout.MAP],l[AstraLayout.MAP+1],l[AstraLayout.MAP]+l[AstraLayout.MAP+2],l[AstraLayout.MAP+1]+l[AstraLayout.MAP+3],paint);
    }
    // ---- 2.22.1 (H4): Werte der Anzeigen von 2.22
    private float xVolt=-1,xHeading=Float.NaN,xAx=Float.NaN,xGap=1500;private boolean xWifi,xVpn,xGps;
    private long[] xT;private float[] xV;private int xN;private long xNow;
    /** Vor draw(): volt <= 0 = fehlt, heading NaN = kein echter Fahrkurs, ax NaN = keine Aussage; Verlauf = Drehzahlproben
     *  (Zeit aufsteigend, elapsedRealtime) der letzten 30 s bis now, Luecken ueber gap ms bleiben offen. */
    void extras(float volt,boolean wifi,boolean vpn,boolean gps,float heading,float ax,long[] histT,float[] histV,int histN,long now,float gap){
        xVolt=volt;xWifi=wifi;xVpn=vpn;xGps=gps;xHeading=heading;xAx=ax;xT=histT;xV=histV;xN=histT==null||histV==null?0:histN;xNow=now;xGap=gap;
    }
    /** Beschleunigung (m/s²) aus Fahrzeugtempo-Proben wie der native Zeichner: lineare Regression ueber 1,2 s, mindestens zwei
     *  Proben ueber 300 ms, juengste Probe hoechstens 1,5 s alt, ueber 8 m/s² keine Aussage. NaN = keine Aussage. */
    static float accel(long[] t,float[] kmh,int n,long now){
        if(n<2||now-t[n-1]>1500)return Float.NaN;
        long newest=t[n-1],oldest=newest;double st=0,sv=0;int m=0;
        for(int i=n-1;i>=0;i--){if(newest-t[i]>1200)break;if(!(kmh[i]>=0)||kmh[i]>400)continue;st+=t[i]-newest;sv+=kmh[i];m++;oldest=t[i];}
        if(m<2||newest-oldest<300)return Float.NaN;
        double mt=st/m,mv=sv/m,num=0,den=0;
        for(int i=n-1;i>=0;i--){if(newest-t[i]>1200)break;if(!(kmh[i]>=0)||kmh[i]>400)continue;double dt=(t[i]-newest)-mt;num+=dt*(kmh[i]-mv);den+=dt*dt;}
        if(den<=0)return Float.NaN;
        float a=(float)(num/den*1000.0/3.6);
        return Math.abs(a)>8?Float.NaN:a;
    }
    private void line(Canvas c,float x,float y,float xx,float yy,float w,int col){paint.setColor(col);paint.setStrokeWidth(w);c.drawLine(x,y,xx,yy,paint);}
    private void arc(Canvas c,float cx,float cy,float rad,float a0,float a1,int n,float w,int col){
        float px=0,py=0;for(int i=0;i<=n;i++){double a=Math.toRadians(a0+(a1-a0)*i/n);float xx=cx+rad*(float)Math.cos(a),yy=cy+rad*(float)Math.sin(a);if(i>0)line(c,px,py,xx,yy,w,col);px=xx;py=yy;}
    }
    private void box(Canvas c,float l,float t,float r,float b,float w,int col){line(c,l,t,r,t,w,col);line(c,r,t,r,b,w,col);line(c,r,b,l,b,w,col);line(c,l,b,l,t,w,col);}
    private void dot(Canvas c,float x,float y,float rad,int col){paint.setColor(col);c.drawCircle(x,y,rad,paint);}
    /** Symbole wie der native Zeichner: 0 Batterie, 1 WLAN, 2 VPN (Schloss), 3 GPS. */
    private void icon(Canvas c,int kind,float x,float y,int col){
        if(kind==0){box(c,x-10,y-5,x+10,y+7,1.6f,col);line(c,x-6,y-8,x-2,y-8,2.2f,col);line(c,x+2,y-8,x+6,y-8,2.2f,col);line(c,x-6.5f,y+1,x-2.5f,y+1,1.4f,col);line(c,x+2.5f,y+1,x+6.5f,y+1,1.4f,col);line(c,x+4.5f,y-1,x+4.5f,y+3,1.4f,col);}
        else if(kind==1){for(int i=0;i<3;i++)arc(c,x,y+7,4.5f+4.3f*i,-135,-45,6+2*i,1.7f,col);dot(c,x,y+7,1.9f,col);}
        else if(kind==2){box(c,x-6.5f,y-1,x+6.5f,y+8,1.7f,col);arc(c,x,y-1,4.2f,-180,0,8,1.7f,col);dot(c,x,y+3.5f,1.5f,col);}
        else{arc(c,x,y-2.5f,6.2f,-215,35,12,1.7f,col);line(c,x-5.1f,y+1.1f,x,y+9,1.7f,col);line(c,x+5.1f,y+1.1f,x,y+9,1.7f,col);dot(c,x,y-2.5f,2,col);}
    }
    private static final String[] WIND={"N","NO","O","SO","S","SW","W","NW"};
    /** Kursband, Bordspannung, Verbindungen, Drehzahlverlauf, Beschleunigung (logische Punkte). atlasText: Schrift aus dem Atlas,
     *  sonst Systemschrift (solange die Platte noch dekodiert wird). */
    private void extras(Canvas c,int f,boolean dark,int ink,int acc,boolean atlasText){
        float[] l=AstraLayout.L[f];int off=(ink&0xffffff)|0x52000000,minor=(ink&0xffffff)|0x70000000;
        // Kursband: ohne echten Fahrkurs ein Strich
        float tx=l[AstraLayout.TAPE],ty=l[AstraLayout.TAPE+1],tw=l[AstraLayout.TAPE+2],th=l[AstraLayout.TAPE+3],cx=tx+tw/2,top=ty+th*.16f,base=ty+th*.86f;
        if(Float.isNaN(xHeading))label(c,"—",cx,base-2,1,ink,atlasText);
        else{
            float perDeg=3.2f,half=tw/2-6;int start=(int)Math.floor(xHeading/5)*5,span=(int)(half/perDeg/5)*5+5;
            for(int d=start-span;d<=start+span;d+=5){
                float x=cx+(d-xHeading)*perDeg;if(x<cx-half||x>cx+half)continue;
                int a=Math.round(Math.max(0,Math.min(1,(half-Math.abs(x-cx))/36))*255),ki=(a<<24)|(ink&0xffffff),ka=(a<<24)|(acc&0xffffff),k=((d%360)+360)%360;
                line(c,x,top,x,top+(k%45==0?11:k%15==0?8:5),k%45==0?1.6f:1,k%45==0?ka:ki);
                if(k%45==0)label(c,WIND[k/45],x,base,1,k%90==0?ki:ka,atlasText);
            }
            for(int i=0;i<4;i++)line(c,cx-6+i*1.5f,ty+th*.02f+i*2,cx+6-i*1.5f,ty+th*.02f+i*2,2,acc);   // Marke in der Mitte
        }
        // Bordspannung und Verbindungen: hell = aktiv, blass = fehlt
        float vx=l[AstraLayout.VOLT],vy=l[AstraLayout.VOLT+1],iy=l[AstraLayout.ICONS+3];
        icon(c,0,vx-17,iy,xVolt>0?acc:off);
        label(c,xVolt>0?String.format(java.util.Locale.GERMAN,"%.1f V",xVolt):"— V",vx,vy,0,xVolt>0?ink:off,atlasText);
        icon(c,1,l[AstraLayout.ICONS],iy,xWifi?ink:off);icon(c,2,l[AstraLayout.ICONS+1],iy,xVpn?ink:off);icon(c,3,l[AstraLayout.ICONS+2],iy,xGps?ink:off);
        // Drehzahlverlauf der letzten 30 s (rechts = jetzt, 0 … 7000 U/min); Luecken bleiben offen
        float hx=l[AstraLayout.HIST],hy=l[AstraLayout.HIST+1],hw=l[AstraLayout.HIST+2],hh=l[AstraLayout.HIST+3];
        line(c,hx,hy+hh,hx+hw,hy+hh,1,minor);
        if(xN>=2){
            float px=0,py=0;long pt=0;boolean first=true;
            for(int i=0;i<xN;i++){
                if(xNow-xT[i]>30000)continue;
                float x=hx+hw*(1-Math.max(0,Math.min(1,(xNow-xT[i])/30000f))),y=hy+hh*(1-Math.max(0,Math.min(1,xV[i]/7000f)));
                if(first){px=x;py=y;pt=xT[i];first=false;continue;}
                boolean gap=xT[i]-pt>xGap;
                if(!gap&&x-px<2&&i+1<xN)continue;
                if(!gap&&x>px)line(c,px,py,x,y,f==1?2:1.8f,acc);
                px=x;py=y;pt=xT[i];
            }
        }
        // Beschleunigung: Mitte = 0, voller Ausschlag 5 m/s² je Seite, unter 0,15 m/s² kein Balken
        float ax=l[AstraLayout.ACCEL],ay=l[AstraLayout.ACCEL+1],aw=l[AstraLayout.ACCEL+2],ah=l[AstraLayout.ACCEL+3],mx=ax+aw/2;
        if(!Float.isNaN(xAx)&&Math.abs(xAx)>=.15f){
            float w=Math.max(-1,Math.min(1,xAx/5f))*(aw/2-2);
            paint.setColor(w>0?acc:f==0?0xffffc43a:f==1?ink:0xffff4055);
            if(w>0)c.drawRect(mx,ay+2,mx+w,ay+ah-2,paint);else c.drawRect(mx+w,ay+2,mx,ay+ah-2,paint);
        }
        paint.setColor(ink);c.drawRect(mx-1,ay-2,mx+1,ay+ah+2,paint);
    }
    private void label(Canvas c,String s,float x,float y,int align,int color,boolean atlasText){
        if(atlasText)text(c,8,s,x,y,align,color,0);
        else plain(c,s,x,y,14,color,align==1?Paint.Align.CENTER:align==2?Paint.Align.RIGHT:Paint.Align.LEFT);
    }
    static int accent(int f,boolean dark){return f==0?(dark?0xff6bf9ff:0xff511da7):f==1?(dark?0xff66ffad:0xff00673b):(dark?0xff60edff:0xff00627b);}
    static int surface(int f,boolean dark){return f==0?(dark?0xff5143a1:0xfffcfbff):f==1?(dark?0xff081813:0xfff4f9f5):(dark?0xff051328:0xffecf4fb);}
    static int ink(int f,boolean dark){return f==0?(dark?0xffffffff:0xff211344):f==1?(dark?0xffeffbf3:0xff102d24):(dark?0xfff9fcff:0xff081d36);}

    static Bitmap load(int id) throws Exception {
        StringBuilder text=new StringBuilder();for(String chunk:AstraData.chunks(id))text.append(chunk);
        byte[] packed=android.util.Base64.decode(text.toString(),android.util.Base64.DEFAULT);
        byte[] raw=new byte[AstraData.WIDTH[id]*AstraData.HEIGHT[id]*4];
        Inflater z=new Inflater();z.setInput(packed);int n=0;
        try {while(n<raw.length){int k=z.inflate(raw,n,raw.length-n);if(k==0)break;n+=k;}if(n!=raw.length||!z.finished())throw new IllegalStateException("atlas");}
        finally {z.end();}
        int[] argb=new int[n/4];for(int i=0;i<argb.length;i++){int p=i*4;argb[i]=(raw[p+3]&255)<<24|(raw[p]&255)<<16|(raw[p+1]&255)<<8|(raw[p+2]&255);}
        return Bitmap.createBitmap(argb,AstraData.WIDTH[id],AstraData.HEIGHT[id],Bitmap.Config.ARGB_8888);
    }
    void release(){generation++;ready=null;requested=-1;loading=false;plate=atlas=null;key=-1;}
    private void ensure(int family,boolean dark){
        int k=family*2+(dark?0:1);fam=family;
        if(k==key&&plate!=null&&atlas!=null)return;
        if(requested!=k){
            final long token=++generation;requested=k;ready=null;plate=atlas=null;key=-1;loading=true;
            LOADER.execute(()->{
                if(generation!=token)return;
                Bitmap p=null,a=null;float[][][] m=new float[AstraMetrics.ROLES][][];
                try{
                    p=load(k);if(generation!=token)return;
                    a=load(6+family);for(int i=0;i<AstraMetrics.ROLES;i++)m[i]=AstraMetrics.glyphs(family,i);
                }catch(Exception|OutOfMemoryError ex){p=a=null;}
                if(generation==token)ready=new Loaded(k,token,p,a,m);
            });
        }
        Loaded r=ready;
        if(r!=null&&r.key==k&&r.token==generation){
            ready=null;loading=false;key=k;plate=r.plate;atlas=r.atlas;
            for(int i=0;i<AstraMetrics.ROLES;i++)metrics[i]=r.metrics[i];
        }
    }
    private void plain(Canvas c,String s,float x,float y,float size,int color,Paint.Align align){
        paint.setColor(color);paint.setTextSize(size);paint.setTextAlign(align);c.drawText(s,x,y,paint);
    }
    // Critical values and buttons remain readable even before decoding or if allocation fails.
    private void pending(Canvas c,int f,boolean dark,float speed,float rpm,float fuel,float temp,String clock,String gear,boolean park){
        c.save();c.scale(1.25f,1.25f);int ink=ink(f,dark);float[] l=AstraLayout.L[f];
        windows(c,f,dark);
        plain(c,speed>=0?Integer.toString(Math.round(speed)):"—",l[AstraLayout.SPEED],l[AstraLayout.SPEED+1],78,ink,Paint.Align.CENTER);
        plain(c,gear,l[AstraLayout.GEAR],l[AstraLayout.GEAR+1],36,ink,Paint.Align.CENTER);
        plain(c,clock,l[AstraLayout.CLOCK],l[AstraLayout.CLOCK+1],24,ink,Paint.Align.LEFT);
        plain(c,Float.isNaN(temp)?"—":String.format(java.util.Locale.GERMAN,"%.1f °C",temp),l[AstraLayout.TEMP],l[AstraLayout.TEMP+1],22,ink,Paint.Align.LEFT);
        plain(c,rpm>=0?Integer.toString(Math.round(rpm)):"—",l[AstraLayout.RPMV],l[AstraLayout.RPMV+1],28,ink,l[AstraLayout.RPMV+3]==2?Paint.Align.RIGHT:Paint.Align.LEFT);
        plain(c,(fuel>=0?Integer.toString(Math.round(fuel)):"—")+" L",l[AstraLayout.FUEL],l[AstraLayout.FUEL+1],26,ink,Paint.Align.RIGHT);
        if(park)plain(c,"(P)",l[AstraLayout.PARK],l[AstraLayout.PARK+1]+12,32,ink,Paint.Align.CENTER);
        String[] apps={"Browser","Grokbot","YouTube","Apps"};
        for(int i=0;i<4;i++){float[] r=APPS[f][i];paint.setColor(surface(f,dark));c.drawRect(r[0],r[1],r[0]+r[2],r[1]+r[3],paint);plain(c,apps[i],r[0]+r[2]/2,r[1]+r[3]/2+8,22,ink,Paint.Align.CENTER);}
        extras(c,f,dark,ink,accent(f,dark),false);
        c.restore();
    }
    // Java rows omit the native role column: cp,x,y,w,h,left,top,advance,tracking.
    private static final int ADVANCE=7,TRACKING=8;
    private float[] glyph(int role,int cp){for(float[] g:metrics[role])if((int)g[0]==cp)return g;return null;}
    private void text(Canvas c,int role,String text,float x,float y,int align,int color,float max){
        float width=0;boolean first=true;
        for(int p=0;p<text.length();){int cp=text.codePointAt(p);p+=Character.charCount(cp);float[] g=glyph(role,cp);if(g!=null){if(!first)width+=g[TRACKING];width+=g[ADVANCE];first=false;}}
        float sx=max>0?Math.min(1,max/Math.max(1,width)):1;if(fam==0&&role==0)sx=Math.min(1.034f,max/Math.max(1,width));
        float trail=0;for(int p=0;p<text.length();){int cp=text.codePointAt(p);p+=Character.charCount(cp);float[] g=glyph(role,cp);if(g!=null)trail=g[TRACKING];}
        float xx=x-(align==1?(width+trail)*sx/2:align==2?width*sx:0);first=true;
        if(colors[role]==null||inks[role]!=color){inks[role]=color;colors[role]=new PorterDuffColorFilter(color,PorterDuff.Mode.MULTIPLY);}
        paint.setColorFilter(colors[role]);
        for(int p=0;p<text.length();){int cp=text.codePointAt(p);p+=Character.charCount(cp);float[] g=glyph(role,cp);if(g==null)continue;
            if(!first)xx+=g[TRACKING]*sx;source.set((int)g[1],(int)g[2],(int)(g[1]+g[3]),(int)(g[2]+g[4]));
            target.set(xx+g[5]*sx,y+g[6],xx+(g[5]+g[3]/1.25f)*sx,y+g[6]+g[4]/1.25f);c.drawBitmap(atlas,source,target,paint);xx+=g[ADVANCE]*sx;first=false;
        }paint.setColorFilter(null);
    }
    static final float[][][] APPS=new float[3][4][4];
    static { for(int f=0;f<3;f++)for(int i=0;i<4;i++)for(int k=0;k<4;k++)APPS[f][i][k]=AstraLayout.L[f][AstraLayout.APPS+i*4+k]; }
    void draw(Canvas c,int f,boolean dark,float speed,float rpm,float fuel,float temp,float capacity,String clock,String gear,boolean park,int speedColor,boolean hasLimit){
        ensure(f,dark);int ink=ink(f,dark);
        int acc=accent(f,dark);
        int base=f==0?(dark?0xff241356:0xff715bde):f==1?(dark?0xff051913:0xffebf5ee):(dark?0xff041128:0xff416f9f);
        paint.setColor(base);c.drawRect(0,0,1280,720,paint);
        if(plate==null||atlas==null){pending(c,f,dark,speed,rpm,fuel,temp,clock,gear,park);return;}
        float[] l=AstraLayout.L[f];
        c.save();c.scale(1.25f,1.25f);windows(c,f,dark);c.restore();
        c.drawBitmap(plate,0,0,paint);c.save();c.scale(1.25f,1.25f);
        int gi=f==0?0xff100b33:f==1?(dark?0xff051811:0xffffffff):0xffffffff;
        String sp=speed>=0?Integer.toString(Math.round(speed)):"—";
        text(c,0,sp,l[AstraLayout.SPEED],l[AstraLayout.SPEED+1],(int)l[AstraLayout.SPEED+3],speedColor!=0?speedColor:f==0?0xffffffff:ink,l[AstraLayout.SPEED+2]);
        if(gear.length()==1&&("123456789R".indexOf(gear.charAt(0))>=0))text(c,1,gear,l[AstraLayout.GEAR],l[AstraLayout.GEAR+1],1,gi,0);
        else{paint.setColor(gi);c.drawRect(l[AstraLayout.DASH],l[AstraLayout.DASH+1],l[AstraLayout.DASH]+l[AstraLayout.DASH+2],l[AstraLayout.DASH+1]+l[AstraLayout.DASH+3],paint);}
        String rr=rpm>=0?String.format(java.util.Locale.GERMAN,"%,d",Math.round(rpm)):"—";
        text(c,2,rr,l[AstraLayout.RPMV],l[AstraLayout.RPMV+1],(int)l[AstraLayout.RPMV+3],ink,l[AstraLayout.RPMV+2]);
        text(c,3,(fuel>=0?Integer.toString(Math.round(fuel)):"—")+" L",l[AstraLayout.FUEL],l[AstraLayout.FUEL+1],(int)l[AstraLayout.FUEL+3],ink,l[AstraLayout.FUEL+2]);
        text(c,4,clock,l[AstraLayout.CLOCK],l[AstraLayout.CLOCK+1],0,ink,0);
        text(c,5,Float.isNaN(temp)?"—":String.format(java.util.Locale.GERMAN,"%.1f °C",temp).replace("-","−"),l[AstraLayout.TEMP],l[AstraLayout.TEMP+1],0,ink,l[AstraLayout.TEMP+2]);
        float bx=l[AstraLayout.RPM],by=l[AstraLayout.RPM+1],bw=l[AstraLayout.RPM+2],bh=l[AstraLayout.RPM+3];int seg=(int)l[AstraLayout.RPM+4];float cell=bw/seg;
        for(int i=0;i<seg;i++){paint.setColor(rpm>=0&&i<rpm/7000*seg?acc:f==2&&i>=seg-5?0xffab3642:dark?0xff2d5444:0xff9ebcae);c.drawRect(bx+i*cell,by,bx+(i+1)*cell-1.6f,by+bh,paint);}
        float tx=l[AstraLayout.TANK],ty=l[AstraLayout.TANK+1],tw=l[AstraLayout.TANK+2],th=l[AstraLayout.TANK+3];
        paint.setColor(base);c.drawRect(tx,ty,tx+tw,ty+th,paint);
        if(fuel>=0&&capacity>0){paint.setColor(acc);float level=Math.max(0,Math.min(1,fuel/capacity));c.drawRect(tx,ty+th*(1-level),tx+tw,ty+th,paint);}
        extras(c,f,dark,ink,acc,true);
        if(park){paint.setColor(surface(f,dark));c.drawCircle(l[AstraLayout.PARK],l[AstraLayout.PARK+1],25,paint);int[] p=AstraMetrics.PARK[f];source.set(p[0],p[1],p[0]+p[2],p[1]+p[3]);float half=44*64f/56/2;target.set(l[AstraLayout.PARK]-half,l[AstraLayout.PARK+1]-half,l[AstraLayout.PARK]+half,l[AstraLayout.PARK+1]+half);c.drawBitmap(atlas,source,target,paint);}
        c.restore();
    }
}
