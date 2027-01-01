package local.k706.guard;
import android.graphics.*;
import java.lang.reflect.Field;

public final class FallbackTest {
    static void check(boolean b,String m){if(!b)throw new AssertionError(m);}
    static Canvas draw(AstraFallback a,int f,boolean dark){Canvas c=new Canvas();a.draw(c,f,dark,54,2380,41,6.5f,55,"06:27","R",true,0,false);return c;}
    static void loaded(AstraFallback a,int f,boolean dark)throws Exception {
        long end=System.nanoTime()+10_000_000_000L;
        do {draw(a,f,dark);if(!a.loading())break;Thread.sleep(10);}while(System.nanoTime()<end);
        Field key=AstraFallback.class.getDeclaredField("key");key.setAccessible(true);
        Field plate=AstraFallback.class.getDeclaredField("plate");plate.setAccessible(true);
        check((int)key.get(a)==f*2+(dark?0:1)&&plate.get(a)!=null,"latest theme loaded");
    }
    public static void main(String[] args)throws Exception {
        for(int f=0;f<3;f++)for(int role=0;role<AstraMetrics.ROLES;role++)for(float[] g:AstraMetrics.glyphs(f,role))
            check(g.length==9&&g[7]>=0,"Java glyph schema: advance at 7, tracking at 8");
        AstraFallback a=new AstraFallback();
        Canvas first=draw(a,0,true);
        check(first.texts.contains("54")&&first.texts.contains("R")&&first.texts.contains("(P)")&&first.texts.contains("41 L")&&first.texts.contains("06:27"),"essential values during decoding");
        check(first.texts.contains("Browser")&&first.texts.contains("Apps"),"buttons during decoding");
        // 2.22 (Vorgabe 31.12.): nie ein Hinweistext im Fenster oder in der Karte, auch nicht im Rueckfall
        for(String t:first.texts)check(!t.contains("3D")&&!t.contains("Karten")&&!t.contains("GPS")&&!t.contains("geladen")&&!t.contains("verf"),"kein Hinweistext: "+t);
        check(AstraLayout.L.length==3&&AstraLayout.L[0].length==AstraLayout.N&&AstraLayout.ICONS+4==AstraLayout.N,"Layouttabelle 2.22.1 vollstaendig");
        // 2.22.1 (H4): die Anzeigen von 2.22 tragen im Rueckfall ihre Werte
        for(int f=0;f<3;f++){float[] l=AstraLayout.L[f];
            for(int k:new int[]{AstraLayout.TAPE,AstraLayout.HIST,AstraLayout.ACCEL})check(l[k]>=0&&l[k+1]>=0&&l[k+2]>20&&l[k+3]>5&&l[k]+l[k+2]<=1024&&l[k+1]+l[k+3]<=576,"Feld im Bild: "+k);
            check(l[AstraLayout.ICONS]<l[AstraLayout.ICONS+1]&&l[AstraLayout.ICONS+1]<l[AstraLayout.ICONS+2]&&l[AstraLayout.ICONS+2]<1024,"Symbole nebeneinander");}
        {AstraFallback e=new AstraFallback();Canvas leer=draw(e,0,true);
            check(leer.texts.contains("— V")&&leer.texts.contains("—"),"ohne Messwert: Strich statt Zahl");
            long[] ht=new long[40];float[] hv=new float[40];for(int i=0;i<40;i++){ht[i]=100_000+i*500;hv[i]=900+i*40;}
            e.extras(12.4f,true,false,true,48f,1.8f,ht,hv,40,120_000,1500);Canvas voll=draw(e,0,true);
            check(voll.texts.contains("12,4 V"),"Bordspannung mit Wert: "+voll.texts);
            check(voll.texts.contains("NO")&&!voll.texts.contains("— V"),"Kursband mit Himmelsrichtung");
            check(voll.lines>leer.lines+20&&voll.rects>leer.rects,"Verlauf als Linie, Beschleunigung als Balken ("+(voll.lines-leer.lines)+" Striche)");
            e.extras(12.4f,true,false,true,Float.NaN,Float.NaN,ht,hv,0,120_000,1500);Canvas ohne=draw(e,0,true);
            check(ohne.rects==leer.rects&&ohne.lines<voll.lines,"ohne Proben kein Verlauf, ohne Aussage kein Balken");
            for(String t:voll.texts)check(!t.contains("≈")&&!t.contains("~"),"kein Schaetzzeichen: "+t);
        }
        {   // Beschleunigung wie der native Zeichner: Regression ueber 1,2 s
            long[] t={1000,1200,1400,1600,1800,2000};float[] v={50,50.72f,51.44f,52.16f,52.88f,53.6f};   // +3,6 km/h je s = 1 m/s²
            check(Math.abs(AstraFallback.accel(t,v,6,2000)-1f)<.01f,"Beschleunigung 1 m/s²: "+AstraFallback.accel(t,v,6,2000));
            check(Float.isNaN(AstraFallback.accel(t,v,6,3600)),"Proben aelter als 1,5 s: keine Aussage");
            check(Float.isNaN(AstraFallback.accel(t,v,1,1000))&&Float.isNaN(AstraFallback.accel(new long[]{1000,1100},new float[]{50,51},2,1100)),"zu wenige Proben oder unter 300 ms: keine Aussage");
            check(Float.isNaN(AstraFallback.accel(new long[]{1000,1400},new float[]{0,60},2,1400)),"ueber 8 m/s²: keine Aussage");
            float[] b={60,58.2f,56.4f,54.6f,52.8f,51f};check(Math.abs(AstraFallback.accel(t,b,6,2000)+2.5f)<.01f,"Bremsen -2,5 m/s²");
        }
        for(int f=0;f<3;f++){float[] l=AstraLayout.L[f];check(l[AstraLayout.VIEW]==256&&l[AstraLayout.VIEW+2]==512&&l[AstraLayout.VIEW]+l[AstraLayout.VIEW+2]<=l[AstraLayout.MAP],"3D-Fenster in der Bildmitte, Karte rechts daneben");}
        android.util.Base64.release.countDown();
        // Rapid changes and hide/reopen must not publish the abandoned plate.
        draw(a,1,false);a.release();draw(a,2,true);loaded(a,2,true);
        for(int f=0;f<3;f++)for(boolean d:new boolean[]{false,true})loaded(a,f,d);
        check(Bitmap.uiDecodes==0,"no bitmap decode on caller/UI thread");
        a.release();loaded(a,1,true);
        check(Bitmap.uiDecodes==0,"resume also decodes in worker");
        System.out.println("OK Canvas loader: 6 variants, pending values/buttons, theme race, hide/resume, 0 UI decodes (recording stubs; no pixel test)");
    }
}
