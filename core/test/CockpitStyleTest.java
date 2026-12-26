package local.k706.guard;

import java.awt.Font;
import java.io.ByteArrayInputStream;

/** Host-JVM only. Never copy tests to the Android source directory. */
public final class CockpitStyleTest {
    private static int n;
    private static void test(boolean ok) {
        ++n;
        if(!ok)throw new AssertionError("case "+n);
    }
    public static void main(String[] args) throws Exception {
        for(int mode=0;mode<3;mode++)for(boolean system:new boolean[]{false,true}){
            boolean night=CockpitStyle.night(mode,system);
            test(night==(mode==0?system:mode==2));
            for(int d=-1;d<=4;d++)for(int k=-1;k<=4;k++){
                int id=night?k:d;
                test(CockpitStyle.resolve(night,d,k)==(id<1||id>3?0:id));
            }
        }
        for(int s=1;s<=3;s++) {
            CockpitStyle.Rail r=new CockpitStyle.Rail(s);
            float max=0;
            for(int i=0;i<=18000;i++){
                float u=i/18000f,err=Math.abs(r.atY(u)-CockpitStyle.y(s,u));
                max=Math.max(max,err);
                test(err < .01f);
                test(Math.abs(r.atX(u)-CockpitStyle.x(s,u))<.001f);
            }
            System.out.println("Style "+s+" max. interpolation error "+max+" px");
            test(r.atX(-1)==r.atX(0));test(r.atY(2)==r.atY(1));
            test(CockpitStyle.warningBandAlpha(s,true)==255);
            test(CockpitStyle.warningBandAlpha(s,false)==(s==2?168:150));
            for(int w=1;w<=450;w++) test(w*CockpitStyle.fitSpeedX(s,w)<=350.001);
        }
        float[] b=new float[8];for(int i=0;i<90;i++) {
            CockpitStyle.blade(i,b);test(b[4]>b[2]&&b[6]>b[0]);test(b[1]-b[3]==24);
        }
        float[] f=new float[14]; for(int i=0;i<34;i++){
            float u=i/33f;CockpitStyle.filament(u,f);
            test(f[0]==-50&&f[13]==701);test(CockpitStyle.filamentAlpha(u)<=66);
        }
        test(!CockpitStyle.signVisible(false,true,100));
        test(CockpitStyle.signVisible(true,true,100));
        test(CockpitStyle.signVisible(false,false,100));
        test(!CockpitStyle.signVisible(false,false,-1));
        test(CockpitColors.fromPrimary(1,true,0xFFFCF8FC)==0xFFFCF8FC);
        test(CockpitColors.fromPrimary(1,false,0xFFFCF8FC)==0xFF241D38);
        test(CockpitColors.fromPrimary(2,false,0xFFFFD128)==0xFF985600);
        test(CockpitColors.fromPrimary(3,true,0xFF007D71)==0xFF65DEC3);
        test(CockpitColors.fromPrimary(0,false,0xFF123456)==0xFF123456);
        for(int i=0;i<CockpitTypeData.COUNT;i++) {
            byte[] binary=CockpitTypeData.inflate(i);
            Font face=Font.createFont(Font.TRUETYPE_FONT,new ByteArrayInputStream(binary));
            test(face.getFamily().startsWith("K706"));
            test(face.canDisplayUpTo("0123456789−. ,+°/:kmh")<0);
            System.out.println(i+" "+face.getFontName()+" "+binary.length+" bytes");
        }
        System.out.println("OK — "+n+" checks");
    }
}
