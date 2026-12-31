package local.k706.guard;

import android.graphics.*;
import java.util.zip.Inflater;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** P3.2 Canvas fallback uses the same lossless plates and glyph atlas as GLES.
 * It never decodes CAN or invents a road scene. One active plate/atlas only. */
final class AstraFallback {
    private int key=-1;
    private Bitmap plate,atlas;
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.FILTER_BITMAP_FLAG);
    private final Rect source=new Rect();
    private final RectF target=new RectF();
    private final float[][][] metrics=new float[8][][];
    private final PorterDuffColorFilter[] colors=new PorterDuffColorFilter[8];
    private final int[] inks=new int[8];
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
    private static final float[][] BARS={{152,294,73,14,9},{340,420,368,12,40},{400,60,254,12,32}};
    private static final float[][] TANKS={{785,410,193,23},{798,412,198,21},{791,59,208,17}};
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
                Bitmap p=null,a=null;float[][][] m=new float[8][][];
                try{
                    p=load(k);if(generation!=token)return;
                    a=load(6+family);for(int i=0;i<8;i++)m[i]=AstraMetrics.glyphs(family,i);
                }catch(Exception|OutOfMemoryError ex){p=a=null;}
                if(generation==token)ready=new Loaded(k,token,p,a,m);
            });
        }
        Loaded r=ready;
        if(r!=null&&r.key==k&&r.token==generation){
            ready=null;loading=false;key=k;plate=r.plate;atlas=r.atlas;
            for(int i=0;i<8;i++)metrics[i]=r.metrics[i];
        }
    }
    private void plain(Canvas c,String s,float x,float y,float size,int color,Paint.Align align){
        paint.setColor(color);paint.setTextSize(size);paint.setTextAlign(align);c.drawText(s,x,y,paint);
    }
    // Critical values and buttons remain readable even before decoding or if allocation fails.
    private void pending(Canvas c,int f,boolean dark,float speed,float rpm,float fuel,float temp,String clock,String gear,boolean park){
        c.save();c.scale(1.25f,1.25f);int ink=ink(f,dark);float[] l=L[f];
        plain(c,speed>=0?Integer.toString(Math.round(speed)):"—",f==0?145:f==1?120:128,f==0?134:f==1?174:123,90,ink,Paint.Align.CENTER);
        plain(c,gear,l[0],l[1],45,ink,Paint.Align.CENTER);
        plain(c,clock,l[2],l[3],26,ink,Paint.Align.LEFT);
        plain(c,Float.isNaN(temp)?"—":String.format(java.util.Locale.GERMAN,"%.1f °C",temp),l[4],l[5],24,ink,Paint.Align.LEFT);
        plain(c,rpm>=0?Integer.toString(Math.round(rpm)):"—",f==0?40:f==1?384:412,f==0?347:f==1?402:45,30,ink,Paint.Align.LEFT);
        plain(c,(fuel>=0?Integer.toString(Math.round(fuel)):"—")+" L",f==0?980:f==1?997:785,f==0?404:f==1?402:77,28,ink,Paint.Align.RIGHT);
        if(park)plain(c,"(P)",l[10],l[11]+12,32,ink,Paint.Align.CENTER);
        plain(c,loading?"Cockpit wird geladen":"Cockpit nicht verfügbar",f==1?668:512,280,22,ink,Paint.Align.CENTER);
        String[] apps={"Browser","Grokbot","YouTube","Apps"};
        for(int i=0;i<4;i++){float[] r=APPS[f][i];paint.setColor(surface(f,dark));c.drawRect(r[0],r[1],r[0]+r[2],r[1]+r[3],paint);plain(c,apps[i],r[0]+r[2]/2,r[1]+r[3]/2+8,22,ink,Paint.Align.CENTER);}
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
    private static final float[][] L={{240,178,398,54,577,54,106,229,158.5f,22,654,115},{262,151,51,44,192,44,103,249,129,26,984,41},{294,135,699,44,883,43,116,281.5f,115,25,983,119}};
    static final float[][][] APPS={{{16,468,239,62},{266,468,239,62},{516,468,239,62},{766,468,239,62}},{{0,461,256,87},{256,461,256,87},{512,461,256,87},{768,461,256,87}},{{632,400,186,62},{816,400,186,62},{621,469,186,62},{805,469,186,62}}};
    void draw(Canvas c,int f,boolean dark,float speed,float rpm,float fuel,float temp,float capacity,String clock,String gear,boolean park,int speedColor,boolean hasLimit){
        ensure(f,dark);int ink=f==0?(dark?0xffffffff:0xff211344):f==1?(dark?0xffeffbf3:0xff102d24):(dark?0xfff9fcff:0xff081d36);
        int acc=f==0?(dark?0xff6bf9ff:0xff511da7):f==1?(dark?0xff66ffad:0xff00673b):(dark?0xff60edff:0xff00627b);
        int base=f==0?(dark?0xff241356:0xff715bde):f==1?(dark?0xff051913:0xffebf5ee):(dark?0xff041128:0xff416f9f);
        paint.setColor(base);c.drawRect(0,0,1280,720,paint);
        if(plate==null||atlas==null){pending(c,f,dark,speed,rpm,fuel,temp,clock,gear,park);return;}
        c.drawBitmap(plate,0,0,paint);c.save();c.scale(1.25f,1.25f);
        float[] l=L[f];int gi=f==0?0xff100b33:f==1?(dark?0xff051811:0xffffffff):0xffffffff;
        String sp=speed>=0?Integer.toString(Math.round(speed)):"—";
        text(c,0,sp,f==0?145:f==1?120:sp.length()<3?128:16,f==0?134:f==1?174:123,f==2&&sp.length()>=3?0:1,speedColor!=0?speedColor:f==0?0xffffffff:ink,f==0?169:f==1?204:239);
        if(gear.length()==1&&("123456789R".indexOf(gear.charAt(0))>=0))text(c,1,gear,l[0],l[1],1,gi,0);else{paint.setColor(gi);c.drawRect(l[7],l[8],l[7]+l[9],l[8]+5,paint);}
        String rr=rpm>=0?String.format(java.util.Locale.GERMAN,"%,d",Math.round(rpm)):"—";
        text(c,2,rr,f==0?40:f==1?384:412,f==0?347:f==1?402:45,0,ink,f==0?102:f==1?118:115);
        text(c,3,(fuel>=0?Integer.toString(Math.round(fuel)):"—")+" L",f==0?980:f==1?997:722,f==0?404:f==1?402:77,f==2?0:2,ink,f==0?106:f==1?112:63);
        text(c,4,clock,l[2],l[3],0,ink,0);text(c,5,Float.isNaN(temp)?"—":String.format(java.util.Locale.GERMAN,"%.1f °C",temp).replace("-","−"),l[4],l[5],0,ink,l[6]);
        float[] bar=BARS[f];float cell=bar[2]/bar[4];
        for(int i=0;i<bar[4];i++){paint.setColor(rpm>=0&&i<rpm/7000*bar[4]?acc:f==2&&i>=27?0xffab3642:dark?0xff2d5444:0xff9ebcae);c.drawRect(bar[0]+i*cell,bar[1],bar[0]+(i+1)*cell-1.6f,bar[1]+bar[3],paint);}
        float[] tank=TANKS[f];paint.setColor(base);c.drawRect(tank[0],tank[1],tank[0]+tank[2],tank[1]+tank[3],paint);
        if(fuel>=0&&capacity>0){paint.setColor(acc);float level=Math.max(0,Math.min(1,fuel/capacity));c.drawRect(tank[0],tank[1]+tank[3]*(1-level),tank[0]+tank[2],tank[1]+tank[3],paint);}
        // Missing native rendering must never leave the obsolete cockpit visible.
        text(c,7,"3D nicht verfügbar",f==1?668:512,hasLimit?300:250,1,ink,400);
        text(c,7,"Keine Kartendaten",f==0?865:f==1?156:160,f==0?115:f==1?350:450,1,ink,220);
        if(park){paint.setColor(f==0?(dark?0xff5143a1:0xfffcfbff):f==1?(dark?0xff081813:0xfff4f9f5):(dark?0xff051328:0xffecf4fb));c.drawCircle(l[10],l[11],25,paint);int[] p=AstraMetrics.PARK[f];source.set(p[0],p[1],p[0]+p[2],p[1]+p[3]);float half=44*64f/56/2;target.set(l[10]-half,l[11]-half,l[10]+half,l[11]+half);c.drawBitmap(atlas,source,target,paint);}
        c.restore();
    }
}
