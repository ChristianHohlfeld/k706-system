package local.k706.guard;

/** Ergänzung für den Painter. Keine Android-Abhängigkeit, kein Zugriff auf Messwerte. */
final class CockpitStyle {
    static final int CUSTOM = 0, AMETHYST = 1, CLUBSPORT = 2, PORZELLAN = 3, MAXIM = 4;   // MAXIM: v2.9, Astra Rev. 02
    static final String DAY_KEY = "cockpit_day", NIGHT_KEY = "cockpit_night";
    static final int AUTO = 0, LIGHT = 1, DARK = 2;
    private CockpitStyle() {}

    static int sanitize(int value) { return value >= 1 && value <= 4 ? value : CUSTOM; }

    /** systemNight = (uiMode & UI_MODE_NIGHT_MASK) != UI_MODE_NIGHT_NO */
    static boolean night(int mode, boolean systemNight) {
        return mode == LIGHT ? false : mode == DARK || systemNight;
    }
    static int resolve(boolean night, int dayStyle, int nightStyle) {
        return sanitize(night ? nightStyle : dayStyle);
    }
    static boolean primary(int style, boolean night) {
        return style == PORZELLAN ? !night : (style == CLUBSPORT || style == AMETHYST || style == MAXIM) && night;
    }

    /** Nur zum Bauen des Zeichen-Caches. Der Altpfad behält seine eigenen Funktionen. */
    static float x(int style, float u) {
        switch (style) {
            case CLUBSPORT: return 53f + 1174f * u;
            case PORZELLAN: return 55f + 1170f * u;
            case AMETHYST: return 54f + 1172f * u;
            case MAXIM: return 56f + 1168f * u;
            default: throw new IllegalArgumentException("No preset");
        }
    }
    static float y(int style, float u) {
        switch (style) {
            case CLUBSPORT: return 147f + 54f * (float)Math.pow(Math.max(0.0,1.0-u/.39),2.1);
            case PORZELLAN: return 140f + 51f*(2f*u-1f)*(2f*u-1f);
            case AMETHYST: return 137f + 24f*(1f-(float)Math.cos(2.0*Math.PI*u));
            case MAXIM: return 134f;
            default: throw new IllegalArgumentException("No preset");
        }
    }

    /** 201 Höhen je Stil. Nur nach erfolgreicher Gültigkeitsprüfung zeichnen. */
    static final class Rail {
        private final float[] heights = new float[201];
        private final float left, span;
        Rail(int style) {
            left=x(style,0f);
            span=x(style,1f)-left;
            for (int i=0; i<=200; ++i) heights[i]=y(style,i/200f);
        }
        float atX(float u) {return left+span*Math.min(1f,Math.max(0f,u));}
        float atY(float u) {
            float t=200f*Math.min(1f,Math.max(0f,u));
            int k=Math.min(199,(int)t);
            return heights[k]+(heights[k+1]-heights[k])*(t-k);
        }
    }

    /** Ausgabe in das Feld des Aufrufers. Zuerst moveTo, danach zweimal cubicTo. */
    static void filament(float t, float[] out) {
        out[0]=-50f; out[1]=402f+159f*t;
        out[2]=72f; out[3]=601f+104f*t;
        out[4]=277f-132f*t; out[5]=475f+116f*t;
        out[6]=467f+62f*t; out[7]=609f-43f*t;
        out[8]=565f; out[9]=654f; out[10]=618f; out[11]=657f; out[12]=809f; out[13]=701f;
    }
    static int filamentAlpha(float t) {
        float s=1f-t;
        return Math.round(255f*(.075f+.18f*s*s*s+.15f*t*t*t));
    }
    /** x/y-Paare, umlaufend. Keine Pfade oder Arrays im Livebild anlegen. */
    static void blade(int i,float[] xy) {
        float a=i/90f,b=(i+.78f)/90f;
        float ax=x(CLUBSPORT,a),ay=y(CLUBSPORT,a),bx=x(CLUBSPORT,b),by=y(CLUBSPORT,b);
        xy[0]=ax-3;xy[1]=ay+12;xy[2]=ax+4;xy[3]=ay-12;
        xy[4]=bx+4;xy[5]=by-12;xy[6]=bx-3;xy[7]=by+12;
    }

    // Only consume the precomputed flags. Never infer a new speed warning here.
    static boolean signVisible(boolean warning, boolean onlyOver, int limitToDraw) {
        return limitToDraw>0 && (warning || !onlyOver);
    }
    static int warningBandAlpha(int style, boolean strong) {
        return strong ? 255 : (style == CLUBSPORT ? 168 : 150);
    }
    static float speedTextSize(int s) {
        switch(s) {case AMETHYST:return 241;case CLUBSPORT:return 258;case PORZELLAN:return 224;case MAXIM:return 239;default:return 198;}
    }
    static float speedBaseline(int s) {
        return s==PORZELLAN?408f:s==CLUBSPORT||s==AMETHYST?417f:s==MAXIM?423f:424f;
    }
    static float speedTrackingPx(int s){return s==CLUBSPORT||s==MAXIM?-4f:s==PORZELLAN?-11f:-6f;}
    static float scaleX(int s){return s==MAXIM?1.10f:s==CLUBSPORT?1.08f:s==AMETHYST||s==PORZELLAN?.97f:1f;}
    /** Maxim: maximale Tintenbreite 318 px (Astra Rev. 02, Abschnitt 05), sonst 350 px. */
    static float maxInk(int s){return s==MAXIM?318f:350f;}
    static float fitSpeedX(int s, float naturalInkWidth) {
        return naturalInkWidth>0 ? Math.min(scaleX(s),maxInk(s)/naturalInkWidth) : scaleX(s);
    }
}
