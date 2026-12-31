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
        check(AstraLayout.L.length==3&&AstraLayout.L[0].length==AstraLayout.VOLT+2,"Layouttabelle 2.22 vollstaendig");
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
