package local.k706.guard;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * v2.5.13: Zeichenprofil fuer die Cockpit-Designs Amethyst, Clubsport und Porzellan (Astra, K706-Theme-Spezifikation).
 * Ein Objekt je (Design, Licht, Schriftgeneration): statischer Layer, Akzent-Layer und dynamische Zeichenbefehle.
 * Keine Datenlogik: alle Messwerte, Warnzustaende und Freigaben kommen fertig aus dem Painter (DashView), genau
 * ein LimitWarn.State je Bild. Im warmen Bild keine neuen Objekte; Texte werden nur bei Wertaenderung formatiert.
 * Eigen (ID 0) wird hier nie gezeichnet – der Bestandspfad im Painter bleibt unveraendert.
 */
final class Cockpit {
    static final String[] NAMES = MyDesigns.ORIGINAL;
    static final float SCALE_MAX = 180f;
    private static final String[] NUM = new String[301];
    static { for (int i = 0; i < NUM.length; i++) NUM[i] = String.valueOf(i); }
    static String num(int v) { return v >= 0 && v < NUM.length ? NUM[v] : String.valueOf(v).replace('-', '−'); }
    static float u(float kmh) { return Math.max(0f, Math.min(1f, kmh / SCALE_MAX)); }

    // ============================================================== Schriften (Abschnitt 8.2)
    static final class Fonts {
        static final Handler UI = new Handler(Looper.getMainLooper());
        static final ExecutorService EXEC = Executors.newSingleThreadExecutor(r -> {
            Thread t = new Thread(r, "k706-cockpit");
            t.setDaemon(true);
            t.setPriority(Thread.NORM_PRIORITY - 1);
            return t;
        });
        private static volatile Typeface[] faces = new Typeface[CockpitTypeData.COUNT];
        static volatile int gen;
        private static final boolean[] requested = new boolean[CockpitTypeData.COUNT];
        private static final boolean[] failed = new boolean[CockpitTypeData.COUNT];
        static final Typeface SYS = Typeface.create("sans-serif", Typeface.NORMAL),
                SYS_B = Typeface.create("sans-serif", Typeface.BOLD),
                COND_B = Typeface.create("sans-serif-condensed", Typeface.BOLD),
                COND_BI = Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC);

        private Fonts() {}

        static int[] idsFor(int style) {
            switch (style) {
                case CockpitStyle.AMETHYST: return new int[]{CockpitTypeData.MANROPE, CockpitTypeData.MANROPE_B, CockpitTypeData.JOST, CockpitTypeData.ROBOTO, CockpitTypeData.ROBOTO_B};
                case CockpitStyle.CLUBSPORT: return new int[]{CockpitTypeData.INTER, CockpitTypeData.INTER_B, CockpitTypeData.BARLOW_B, CockpitTypeData.BARLOW_BI, CockpitTypeData.ROBOTO, CockpitTypeData.ROBOTO_B};
                case CockpitStyle.PORZELLAN: return new int[]{CockpitTypeData.DM, CockpitTypeData.DM_B, CockpitTypeData.ROBOTO, CockpitTypeData.ROBOTO_B};
                case CockpitStyle.MAXIM: return new int[]{CockpitTypeData.INTER, CockpitTypeData.INTER_B, CockpitTypeData.BARLOW_B, CockpitTypeData.BARLOW_BI,
                        CockpitTypeData.DM, CockpitTypeData.DM_B, CockpitTypeData.ROBOTO, CockpitTypeData.ROBOTO_B};
                default: return new int[0];
            }
        }

        /** Fehlende Schnitte eines Designs im Hintergrund entpacken (einmal je Schnitt; Fehler nur einmal). */
        static void need(Context c, int style) {
            request(c, idsFor(style), false);
            if (style == CockpitStyle.MAXIM) needCircuit();
        }

        // v2.9 Maxim: Rennstrecke (einmal dekodiert, ~2 MiB); fehlt sie, zeichnet Maxim die Ersatzflaeche bg
        private static volatile Bitmap circuit;
        private static boolean circuitRequested;
        static Bitmap circuit() { return circuit; }
        static void needCircuit() {
            synchronized (Fonts.class) { if (circuitRequested) return; circuitRequested = true; }
            EXEC.execute(() -> {
                final Bitmap b = decodeCircuit();
                if (b == null) return;
                UI.post(() -> { circuit = b; gen++; DashView.dataChanged(); });
            });
        }
        /** JPEG aus MaximCircuit (Pruefsumme) dekodieren: inScaled=false, ARGB_8888, Groesse geprueft. Nie im UI-Thread. */
        static Bitmap decodeCircuit() {
            try {
                byte[] j = MaximCircuit.jpeg();
                if (j == null) { android.util.Log.w("K706Dash", "Maxim-Strecke: Pruefsumme falsch"); return null; }
                android.graphics.BitmapFactory.Options o = new android.graphics.BitmapFactory.Options();
                o.inScaled = false; o.inPreferredConfig = Bitmap.Config.ARGB_8888;
                Bitmap b = android.graphics.BitmapFactory.decodeByteArray(j, 0, j.length, o);
                if (b == null || b.getWidth() != MaximCircuit.W || b.getHeight() != MaximCircuit.H) {
                    android.util.Log.w("K706Dash", "Maxim-Strecke nicht dekodierbar");
                    if (b != null) b.recycle();
                    return null;
                }
                return b;
            } catch (RuntimeException | OutOfMemoryError e) {
                android.util.Log.w("K706Dash", "Maxim-Strecke", e);
                return null;
            }
        }

        /** Explizite Initialisierung (Designseite): alle Schnitte, fruehere Fehler erneut versuchen. */
        static void needAll(Context c) {
            int[] all = new int[CockpitTypeData.COUNT];
            for (int i = 0; i < all.length; i++) all[i] = i;
            request(c, all, true);
        }

        private static void request(Context c, int[] ids, boolean retry) {
            final Context app = c.getApplicationContext();
            final int[] todo;
            synchronized (Fonts.class) {
                int n = 0; int[] tmp = new int[ids.length];
                for (int id : ids) {
                    if (retry && failed[id]) { failed[id] = false; requested[id] = false; }
                    if (!requested[id] && !failed[id]) { requested[id] = true; tmp[n++] = id; }
                }
                if (n == 0) return;
                todo = java.util.Arrays.copyOf(tmp, n);
            }
            EXEC.execute(() -> {
                final Typeface[] got = new Typeface[CockpitTypeData.COUNT];
                boolean any = false;
                for (int id : todo) {
                    try { got[id] = readFace(app, id); any = true; }
                    catch (java.io.IOException | java.util.zip.DataFormatException | RuntimeException e) {
                        synchronized (Fonts.class) { failed[id] = true; }
                        android.util.Log.w("K706Dash", "Schrift " + id + " nicht ladbar, Systemschrift", e);
                    }
                }
                if (!any) return;
                UI.post(() -> {
                    Typeface[] n = faces.clone();
                    for (int i = 0; i < n.length; i++) if (got[i] != null) n[i] = got[i];
                    faces = n;
                    gen++;
                    DashView.dataChanged();
                });
            });
        }

        static Typeface readFace(Context app, int id) throws java.io.IOException, java.util.zip.DataFormatException {
            byte[] bytes = CockpitTypeData.inflate(id);
            java.io.File dir = app.createDeviceProtectedStorageContext().getCacheDir();
            if (dir == null) throw new java.io.IOException("No app cache");
            java.io.File file = java.io.File.createTempFile("k706-font-", ".ttf", dir);
            try {
                try (java.io.FileOutputStream out = new java.io.FileOutputStream(file)) { out.write(bytes); }
                return Typeface.createFromFile(file);
            } finally {
                if (!file.delete()) android.util.Log.w("K706Dash", "Font cache cleanup pending");
            }
        }

        static Typeface[] snapshot() { return faces; }

        static Typeface fallback(int id) {
            switch (id) {
                case CockpitTypeData.BARLOW_BI: return COND_BI;
                case CockpitTypeData.BARLOW_B: return COND_B;
                case CockpitTypeData.INTER_B: case CockpitTypeData.DM_B: case CockpitTypeData.MANROPE_B: case CockpitTypeData.ROBOTO_B: return SYS_B;
                default: return SYS;
            }
        }
    }

    // ============================================================== Profil
    final int style;
    final boolean night;
    final int fontGen;
    final DashView.Painter.Pal pal;
    private final Typeface[] tf = new Typeface[CockpitTypeData.COUNT];
    private final String versionText;
    private final CockpitStyle.Rail rail;

    // Grundfarben (bereits in das aktive Licht uebersetzt)
    final int cText, cSub, cLine, cAcc, cDot, cTrack;
    private final int cNeedle, cNeedleRim, cPorcelainOuter, cPorcelainMid, cPorcelainCore;

    private final Paint fp = new Paint(Paint.ANTI_ALIAS_FLAG), sp = new Paint(Paint.ANTI_ALIAS_FLAG),
            tp = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG), big = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG),
            bmp = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Path tmp = new Path(), warnPath = new Path(), clipPoly = new Path();
    private final Path[] icons = new Path[ICON_SRC.length];
    private final Path videoPlay = new Path(), blades = new Path(), pointerPath = new Path(), blockPath = new Path(), tankBlock = new Path(), tankBlocks = new Path(), needle = new Path(),
            capsule = new Path(), porcelainBar = new Path();
    private final Path[] tilePath = new Path[4];
    private final RectF rf = new RectF();
    private final Rect bounds = new Rect();
    private Shader bandShader, histFill, histStroke, loadShader, tankShader, tankFillShader;
    private final android.graphics.Matrix mx = new android.graphics.Matrix();
    /** Nur die weichen Anteile (Licht bzw. Schatten); die scharfe Zeigerform wird pro Bild als Vektor gezeichnet. */
    private Bitmap pointerSprite; private float spriteCx, spriteCy;
    /** Tankgrundspur normal / gedimmt (ungueltige Liter oder keine Gauge), Amethyst, Clubsport und Porzellan (Kapsel). */
    private int tankTrack, tankTrackDim;
    /** Porzellan: Kapselrand normal / gedimmt. */
    private int tankRim, tankRimDim;
    private final float[] px = new float[512], py = new float[512];
    private final boolean[] brk = new boolean[512];
    private final float[] fil = new float[14], blade = new float[8];

    Cockpit(int style, boolean night, DashView.Painter.Pal pal, String versionText) {
        if (style < 1 || style > 4) throw new IllegalArgumentException("No preset");
        this.style = style; this.night = night; this.pal = pal; this.versionText = versionText;
        this.fontGen = Fonts.gen;
        Typeface[] f = Fonts.snapshot();
        for (int i = 0; i < tf.length; i++) tf[i] = f[i] != null ? f[i] : Fonts.fallback(i);
        rail = new CockpitStyle.Rail(style);
        switch (style) {
            case CockpitStyle.AMETHYST:
                cText = col(0xFFFCF8FC); cSub = col(0xFFCBC3D9); cLine = col(0xFF565067); cAcc = col(0xFFFFD6A8); cDot = col(0xFF251A34); cTrack = col(0xFF4B425E);
                break;
            case CockpitStyle.CLUBSPORT:
                cText = col(0xFFF7F9FA); cSub = col(0xFFB4BCC6); cLine = col(0xFF38404A); cAcc = col(0xFFFFD128); cDot = col(0xFF101215); cTrack = col(0xFF333A41);
                break;
            case CockpitStyle.MAXIM: {
                MaximTok m = night ? MaximTok.NIGHT : MaximTok.DAY;
                cText = m.text; cSub = m.text2; cLine = m.divider; cAcc = m.accent; cDot = m.needleRim; cTrack = m.track;
                break;
            }
            default:
                cText = col(0xFF122D30); cSub = col(0xFF4A6263); cLine = col(0xFFAEBDB8); cAcc = col(0xFF007D71); cDot = col(0xFFFBFCF8); cTrack = col(0xFFBCCFC9);
        }
        cNeedle = col(0xFFFFF0D4); cNeedleRim = col(0xFF2B1939);
        cPorcelainOuter = col(0xFFFFFFFF); cPorcelainMid = col(0xFF006B60); cPorcelainCore = col(0xFFECFBF8);
        sp.setStyle(Paint.Style.STROKE);
        sp.setStrokeJoin(Paint.Join.ROUND);
        for (int i = 0; i < ICON_SRC.length; i++) if (ICON_SRC[i] != null) icons[i] = svg(ICON_SRC[i]);
        svgInto(videoPlay, CockpitIcons.VIDEO_PLAY);
        buildGeometry();
    }

    /** Primaerfarbe aus der Zeichenvorlage in das aktive Licht uebersetzen (Anhang A, genau einmal). */
    int col(int argb) { return style == CockpitStyle.MAXIM ? argb : CockpitColors.fromPrimary(style, night, argb); }

    private Typeface base(boolean bold) {
        switch (style) {
            case CockpitStyle.MAXIM: return tf[bold ? CockpitTypeData.INTER_B : CockpitTypeData.INTER];
            case CockpitStyle.AMETHYST: return tf[bold ? CockpitTypeData.MANROPE_B : CockpitTypeData.MANROPE];
            case CockpitStyle.CLUBSPORT: return tf[bold ? CockpitTypeData.INTER_B : CockpitTypeData.INTER];
            default: return tf[bold ? CockpitTypeData.DM_B : CockpitTypeData.DM];
        }
    }
    private Typeface barlow() { return tf[CockpitTypeData.BARLOW_B]; }

    // -------------------------------------------------------------- Pfade
    private static Path svg(String d) { Path p = new Path(); svgInto(p, d); return p; }
    private static void svgInto(final Path p, String d) {
        SvgPath.parse(d, new SvgPath.Sink() {
            public void moveTo(float x, float y) { p.moveTo(x, y); }
            public void lineTo(float x, float y) { p.lineTo(x, y); }
            public void quadTo(float x1, float y1, float x, float y) { p.quadTo(x1, y1, x, y); }
            public void cubicTo(float x1, float y1, float x2, float y2, float x, float y) { p.cubicTo(x1, y1, x2, y2, x, y); }
            public void close() { p.close(); }
        });
    }

    static final int I_WEB = CockpitIcons.WEB, I_GROK = CockpitIcons.GROK, I_VIDEO = CockpitIcons.VIDEO, I_APPS = CockpitIcons.APPS,
            I_WIFI = CockpitIcons.WIFI, I_LOCK = CockpitIcons.LOCK, I_GPS = CockpitIcons.GPS, I_MODE = CockpitIcons.MODE,
            I_BATTERY = CockpitIcons.BATTERY, I_TEMP = CockpitIcons.TEMP, I_TANK = CockpitIcons.TANK, I_NAV = CockpitIcons.NAV,
            I_RPM = CockpitIcons.RPM, I_LOAD = CockpitIcons.LOAD;
    private static final int[] TILE_ICON = {I_WEB, I_GROK, I_VIDEO, I_APPS};
    private static final String[] TILE_LABEL = DashView.Painter.TILE_LABEL;
    private static final String[] ICON_SRC = CockpitIcons.SRC;

    private void buildGeometry() {
        if (style == CockpitStyle.MAXIM) { maximInit(); return; }
        // Lamellen (Clubsport) als ein gemeinsamer Pfad
        if (style == CockpitStyle.CLUBSPORT) {
            for (int i = 0; i < 90; i++) {
                CockpitStyle.blade(i, blade);
                blades.moveTo(blade[0], blade[1]); blades.lineTo(blade[2], blade[3]);
                blades.lineTo(blade[4], blade[5]); blades.lineTo(blade[6], blade[7]); blades.close();
            }
            pointerPath.moveTo(-7, 18); pointerPath.lineTo(4, -18); pointerPath.lineTo(9, -18); pointerPath.lineTo(-2, 18); pointerPath.close();
            pointerPath.moveTo(0, 23); pointerPath.lineTo(-7, 32); pointerPath.lineTo(7, 32); pointerPath.close();
            blockPath.moveTo(0, 533); blockPath.rLineTo(4, -14); blockPath.rLineTo(5, 0); blockPath.rLineTo(-4, 14); blockPath.close();
            tankBlock.moveTo(0, 431); tankBlock.rLineTo(9, 0); tankBlock.rLineTo(-6, 33); tankBlock.rLineTo(-9, 0); tankBlock.close();
            for (int i = 0; i < 20; i++) tankBlocks.addPath(tankBlock, 993 + 12.1f * i, 0);
            tankTrack = cTrack; tankTrackDim = dim(cTrack);
            bandShader = horizontal(52, 707, col(0xFFDDA820), col(0xFFFFD326), col(0xFFFFE555));
            for (int i = 0; i < 4; i++) {
                float x = 40 + 304 * i;
                Path p = new Path();
                p.moveTo(x, 586); p.lineTo(x + 14, 572); p.lineTo(x + 288, 572); p.lineTo(x + 288, 658); p.lineTo(x + 274, 672); p.lineTo(x, 672); p.close();
                tilePath[i] = p;
            }
            histFill = vertical(390, 88, col(0x60FFCD21), col(0x02FFCD21));
        } else if (style == CockpitStyle.AMETHYST) {
            bandShader = horizontal(44, 740, col(0xFF9786EE), col(0xFFC89BE9), col(0xFFF4BBB1), col(0xFFFFDCAB));
            for (int i = 0; i < 4; i++) {
                Path p = new Path(); float x = 40 + 304 * i;
                rf.set(x, 572, x + 288, 672); p.addRoundRect(rf, 24, 24, Path.Direction.CW); tilePath[i] = p;
            }
            histFill = vertical(375, 88, col(0x55CA93F3), col(0x00C391E9));
            histStroke = horizontal(56, 304, col(0xFF9881D8), col(0xFFC999E4), col(0xFFFFD6A8));
            loadShader = new LinearGradient(0, 0, 1, 0, new int[]{col(0xFFA99DE9), col(0xFFFED6AB)}, null, Shader.TileMode.CLAMP);
            tankShader = new LinearGradient(0, 0, 1, 0, new int[]{col(0xFFA482E2), col(0xFFE7A8C6), col(0xFFFFD6A8)}, null, Shader.TileMode.CLAMP);
            tankTrack = col(0xFF48405F); tankTrackDim = dim(tankTrack);
            // Lokales Licht als kleiner Sprite (84 x 72); das Sechseck selbst bleibt Vektor (scharf in Bewegung)
            pointerSprite = Bitmap.createBitmap(84, 72, Bitmap.Config.ARGB_8888);
            spriteCx = 42; spriteCy = 36;
            Canvas s = new Canvas(pointerSprite);
            haze(s, spriteCx, spriteCy, 35, 29, col(0x6AFFB98E));
            svgInto(needle, CockpitIcons.AMETHYST_NEEDLE);
            mx.setRotate((float) Math.toDegrees(-0.08)); needle.transform(mx); mx.reset();
        } else {
            bandShader = horizontal(48, 725, col(0xFF094A49), col(0xFF006D61), col(0xFF05947C));
            rf.set(40, 572, 1240, 672); porcelainBar.addRoundRect(rf, 35, 35, Path.Direction.CW);
            rf.set(1205, 388, 1225, 499); capsule.addRoundRect(rf, 10, 10, Path.Direction.CW);
            histFill = vertical(380, 94, col(0x60189D85), col(0x02189D85));
            tankFillShader = vertical(388, 112, col(0xFF29AA88), col(0xFF007A6F));
            tankTrack = col(0xFFC6D8D1); tankTrackDim = dim(tankTrack);
            tankRim = col(0xAAFFFFFF); tankRimDim = dim(tankRim);
            pointerSprite = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
            spriteCx = 32; spriteCy = 30;
            Canvas s = new Canvas(pointerSprite);
            fp.setColor(col(0xFFFFFFFF));
            fp.setShadowLayer(3.5f, 0, 3, col(0x5007382F));
            s.drawCircle(spriteCx, spriteCy, 15, fp);
            fp.clearShadowLayer();
            // Nur der Schatten bleibt im Sprite: Scheibe innen freistellen (Rand 14..15 deckt der Vektorkreis ab)
            fp.setXfermode(new android.graphics.PorterDuffXfermode(android.graphics.PorterDuff.Mode.CLEAR));
            s.drawCircle(spriteCx, spriteCy, 14, fp);
            fp.setXfermode(null);
        }
    }

    /** Grundspur abdimmen: gleiche Farbe mit 40 % Deckkraft, laeuft in Tag und Nacht in den Hintergrund aus. */
    static int dim(int argb) { return (Math.round(((argb >>> 24) & 0xFF) * 0.4f) << 24) | (argb & 0x00FFFFFF); }

    // -------------------------------------------------------------- Grundbefehle
    private static Shader vertical(float y, float h, int... c) { return new LinearGradient(0, y, 0, y + h, c, null, Shader.TileMode.CLAMP); }
    private static Shader horizontal(float x, float w, int... c) { return new LinearGradient(x, 0, x + w, 0, c, null, Shader.TileMode.CLAMP); }

    private void fill(Canvas c, Path p, int color, Shader sh) {
        fp.setShader(sh); fp.setColor(sh != null ? 0xFF000000 : color);
        c.drawPath(p, fp); fp.setShader(null);
    }
    private void stroke(Canvas c, Path p, int color, Shader sh, float w, Paint.Cap cap) {
        sp.setShader(sh); sp.setColor(sh != null ? 0xFF000000 : color); sp.setStrokeWidth(w); sp.setStrokeCap(cap);
        c.drawPath(p, sp); sp.setShader(null);
    }
    private void line(Canvas c, float x1, float y1, float x2, float y2, float w, int color, Shader sh, Paint.Cap cap) {
        sp.setShader(sh); sp.setColor(sh != null ? 0xFF000000 : color); sp.setStrokeWidth(w); sp.setStrokeCap(cap);
        c.drawLine(x1, y1, x2, y2, sp); sp.setShader(null);
    }
    private void line(Canvas c, float x1, float y1, float x2, float y2, float w, int color) { line(c, x1, y1, x2, y2, w, color, null, Paint.Cap.BUTT); }
    private void rect(Canvas c, float x, float y, float w, float h, float r, int color, Shader sh) {
        fp.setShader(sh); fp.setColor(sh != null ? 0xFF000000 : color);
        if (r > 0) c.drawRoundRect(x, y, x + w, y + h, r, r, fp); else c.drawRect(x, y, x + w, y + h, fp);
        fp.setShader(null);
    }
    private void rectStroke(Canvas c, float x, float y, float w, float h, float r, int color, Shader sh, float lw) {
        sp.setShader(sh); sp.setColor(sh != null ? 0xFF000000 : color); sp.setStrokeWidth(lw);
        c.drawRoundRect(x, y, x + w, y + h, r, r, sp); sp.setShader(null);
    }
    private void dot(Canvas c, float x, float y, float r, int color) { fp.setShader(null); fp.setColor(color); c.drawCircle(x, y, r, fp); }
    private void ring(Canvas c, float x, float y, float r, int color, float lw) { sp.setShader(null); sp.setColor(color); sp.setStrokeWidth(lw); c.drawCircle(x, y, r, sp); }

    /** Elliptischer Radialverlauf von c nach transparent (kein Weichzeichner). Nur fuer Cache und Sprites. */
    private void haze(Canvas c, float x, float y, float rx, float ry, int color) {
        c.save(); c.translate(x, y); c.scale(1, ry / rx);
        fp.setShader(new RadialGradient(0, 0, rx, color, color & 0x00FFFFFF, Shader.TileMode.CLAMP)); fp.setColor(0xFF000000);
        c.drawRect(-rx, -rx, rx, rx, fp); fp.setShader(null);
        c.restore();
    }

    static final int LEFT = 0, CENTRE = 1, RIGHT = 2;
    private void text(Canvas c, String s, float x, float y, float size, int color, Typeface face, int align, float spacing, float scale) {
        tp.setTypeface(face); tp.setTextSize(size); tp.setColor(color); tp.setTextSkewX(0); tp.setFakeBoldText(false);
        tp.setLetterSpacing(spacing / size);
        tp.setTextAlign(align == LEFT ? Paint.Align.LEFT : align == CENTRE ? Paint.Align.CENTER : Paint.Align.RIGHT);
        if (scale != 1f) { c.save(); c.translate(x, y); c.scale(scale, 1); c.drawText(s, 0, 0, tp); c.restore(); }
        else c.drawText(s, x, y, tp);
    }
    private void text(Canvas c, String s, float x, float y, float size, int color, boolean bold, int align, float spacing) {
        text(c, s, x, y, size, color, base(bold), align, spacing, 1f);
    }
    private float measure(String s, float size, Typeface face, float spacing) {
        tp.setTypeface(face); tp.setTextSize(size); tp.setLetterSpacing(spacing / size);
        return tp.measureText(s);
    }

    /** icon(name,cx,cy,d,c,w): translate(cx-d/2,cy-d/2), scale(d/24), Strich w im 24er-System. */
    void icon(Canvas c, int id, float x, float y, float d, int color, float w) {
        c.save(); c.translate(x - d / 2, y - d / 2); c.scale(d / 24f, d / 24f);
        if (icons[id] != null) stroke(c, icons[id], color, null, w, Paint.Cap.ROUND);
        fp.setShader(null); fp.setColor(color);
        switch (id) {
            case I_APPS:
                sp.setColor(color); sp.setStrokeWidth(w); sp.setShader(null);
                for (int i = 0; i < 4; i++) {
                    float ax = 3.35f + 10.5f * (i % 2), ay = 3.35f + 10.5f * (i / 2);
                    c.drawRoundRect(ax, ay, ax + 6.8f, ay + 6.8f, 1.35f, 1.35f, sp);
                }
                break;
            case I_GROK: for (int i = 0; i < 3; i++) c.drawCircle(8 + 4 * i, 11.7f, 1.05f, fp); break;
            case I_VIDEO: c.drawPath(videoPlay, fp); break;
            case I_WIFI: c.drawCircle(12, 19, 1.6f, fp); break;
            case I_TEMP: c.drawCircle(12, 17.4f, 1.92f, fp); break;
            case I_GPS: c.drawCircle(12, 12, 3, fp); break;
            case I_RPM: case I_LOAD: c.drawCircle(12, 14, 1.75f, fp); break;
            case I_MODE: rf.set(3, 3, 21, 21); c.drawArc(rf, 90, 180, false, fp); break;
            default: break;
        }
        c.restore();
    }

    private void bandStroke(Canvas c, float from, float to, float dy, int color, Shader sh, float w, Paint.Cap cap) {
        tmp.reset();
        for (int i = 0; i <= 200; i++) {
            float uu = from + (to - from) * i / 200f;
            float x = CockpitStyle.x(style, uu), y = CockpitStyle.y(style, uu) + dy;
            if (i == 0) tmp.moveTo(x, y); else tmp.lineTo(x, y);
        }
        stroke(c, tmp, color, sh, w, cap);
    }

    // ============================================================== statischer Layer (9.1 Punkt 1)
    void drawStatic(Canvas c) {
        switch (style) {
            case CockpitStyle.AMETHYST: amethystStatic(c); break;
            case CockpitStyle.CLUBSPORT: clubsportStatic(c); break;
            case CockpitStyle.MAXIM: maximStatic(c); return;          // eigene Signaturzeile mit Version
            default: porzellanStatic(c);
        }
        text(c, versionText, 1240, 705, 17, cSub, false, RIGHT, .15f);
    }

    /** Aktive Skala komplett in finaler Farbe, transparente Zwischenraeume (9.1 Punkt 2). */
    void drawAccent(Canvas c) {
        switch (style) {
            case CockpitStyle.AMETHYST:
                bandStroke(c, 0, 1, 0, 0, bandShader, 9, Paint.Cap.ROUND);
                bandStroke(c, 0, 1, -3.4f, col(0x55FFFFFF), null, 1.25f, Paint.Cap.ROUND);
                for (int i = 0; i <= 90; i++) if (i % 5 != 0) amethystTick(c, i, col(0xFFBFA9D7));
                break;
            case CockpitStyle.CLUBSPORT:
                fill(c, blades, 0, bandShader);
                break;
            case CockpitStyle.MAXIM:
                fill(c, mxRail, 0, bandShader);
                break;
            default:
                bandStroke(c, 0, 1, 0, 0, bandShader, 16, Paint.Cap.ROUND);
        }
    }

    private void amethystTick(Canvas c, int i, int color) {
        float t = i / 90f, x = CockpitStyle.x(style, t), y = CockpitStyle.y(style, t);
        boolean bigT = i % 10 == 0, mid = i % 5 == 0;
        float h = bigT ? 17 : mid ? 11 : 5;
        float off = (float) (48 * Math.PI * Math.sin(t * 2 * Math.PI) / 1172);
        line(c, x + off * 10, y - 10, x + off * (10 + h), y - 10 - h, bigT ? 2.3f : mid ? 1.8f : 1.2f, color);
    }

    private void amethystStatic(Canvas c) {
        rect(c, 0, 0, 1280, 720, 0, 0, vertical(0, 720, col(0xFF0C0B19), col(0xFF151227), col(0xFF111024), col(0xFF0C0B18)));
        haze(c, 640, 170, 690, 305, col(0xA6423461));
        haze(c, 60, 403, 430, 330, col(0x9C382459));
        haze(c, 1260, 352, 460, 370, col(0xA830244A));
        side(c, false); side(c, true);
        haze(c, 88, 522, 208, 76, col(0x319565EE)); haze(c, 1237, 522, 210, 72, col(0x30C46ACA));
        rect(c, 0, 560, 1280, 160, 0, 0, vertical(560, 160, col(0x00100D1C), col(0xCC0D0B19), col(0xFF0D0B19)));
        bandStroke(c, 0, 1, 3, col(0xAB050611), null, 16, Paint.Cap.ROUND);
        bandStroke(c, 0, 1, .5f, col(0x839382A6), null, 12, Paint.Cap.ROUND);
        bandStroke(c, 0, 1, 0, col(0xFF403A58), null, 9, Paint.Cap.ROUND);
        for (int i = 0; i <= 90; i++) amethystTick(c, i, i % 10 == 0 ? cText : i % 5 == 0 ? col(0xFFDDC6E1) : col(0xFF746987));
        Shader rim = vertical(228, 260, col(0x00BC95DF), col(0x7DB1A5DD), col(0x81FBC3A5), col(0x00E69BCC));
        stroke(c, svg(CockpitIcons.AMETHYST_RIM_L), 0, rim, 1.3f, Paint.Cap.ROUND);
        stroke(c, svg(CockpitIcons.AMETHYST_RIM_R), 0, rim, 1.3f, Paint.Cap.ROUND);
        icon(c, I_RPM, 72, 253, 30, cAcc, 1.63f);
        text(c, "Drehzahl", 102, 262, 24, cSub, false, LEFT, .3f);
        for (int i = 0; i < 3; i++) line(c, 56, 386 + i * 35, 355, 386 + i * 35, 1, col(0x27CDBDE5));
        text(c, "−30 s", 53, 491, 18, cSub, false, LEFT, 0);
        text(c, "Jetzt", 360, 491, 18, cSub, false, RIGHT, 0);
        icon(c, I_TEMP, 1015, 250, 31, cAcc, 1.65f);
        text(c, "Außen", 1045, 259, 24, cSub, false, LEFT, 0);
        line(c, 1003, 358, 1239, 358, 1.2f, 0, horizontal(1000, 244, col(0x52EBCEFB), col(0x2DEBCEFB)), Paint.Cap.BUTT);
        icon(c, I_TANK, 1016, 405, 30, cAcc, 1.65f);
        text(c, "Tank", 1045, 413, 24, cSub, false, LEFT, 0);
        text(c, "L", 1213, 419, 25, cSub, false, LEFT, 0);
        for (int i = 0; i < 5; i++) line(c, 1007 + 55 * i, 466, 1007 + 55 * i, i % 2 == 1 ? 471 : 474, 1.6f, cSub);
        loadStatic(c);
        for (int i = 0; i < 4; i++) {
            float x = 40 + 304 * i;
            Shader g = vertical(572, 100, col(0xE6393252), col(0xE625203B), col(0xFA1C192F));
            fp.setShadowLayer(4.5f, 0, 5, col(0x6B050412));
            rect(c, x, 572, 288, 100, 24, 0, g);
            fp.clearShadowLayer();
            rectStroke(c, x, 572, 288, 100, 24, 0, vertical(572, 100, col(0x85B0A0DE), col(0x2B7B6D96), col(0x578B81AA)), 1.4f);
            line(c, x + 44, 573, x + 244, 573, 1.5f, 0, horizontal(x + 44, 200, col(0x00FFDEBA), col(0xB0FFDEBA), col(0x00FFDEBA)), Paint.Cap.BUTT);
            tileFace(c, i);
        }
    }

    private void side(Canvas c, boolean flip) {
        c.save();
        if (flip) { c.translate(1280, 0); c.scale(-1, 1); }
        Path shade = new Path(); ribbon(shade, .33f);
        shade.lineTo(800, 720); shade.lineTo(-60, 720); shade.close();
        fill(c, shade, 0, vertical(380, 312, col(0x105B457C), col(0x28AC83EB), col(0x00090817)));
        Shader g = horizontal(-20, 550, col(0xFFFFC29D), col(0xFFCA91D9), col(0xFFC992FD), col(0x006356C5));
        Path q = new Path();
        for (int i = 0; i < 34; i++) {
            float t = i / 33f;
            q.reset(); ribbon(q, t);
            sp.setShader(g); sp.setColor(0xFF000000); sp.setAlpha(CockpitStyle.filamentAlpha(t));
            sp.setStrokeWidth(i == 0 ? 2 : 1); sp.setStrokeCap(Paint.Cap.ROUND);
            c.drawPath(q, sp);
        }
        sp.setShader(null); sp.setAlpha(255);
        stroke(c, svg(CockpitIcons.AMETHYST_WAVE), 0,
                horizontal(0, 463, col(0x80CBC0FF), col(0x909E75E3), col(0x7DD491C5), col(0x00E4B47F)), 1.3f, Paint.Cap.ROUND);
        c.restore();
    }

    private void ribbon(Path p, float t) {
        CockpitStyle.filament(t, fil);
        p.moveTo(fil[0], fil[1]);
        p.cubicTo(fil[2], fil[3], fil[4], fil[5], fil[6], fil[7]);
        p.cubicTo(fil[8], fil[9], fil[10], fil[11], fil[12], fil[13]);
    }

    private void clubsportStatic(Canvas c) {
        rect(c, 0, 0, 1280, 720, 0, 0, vertical(0, 720, col(0xFF101216), col(0xFF080A0C), col(0xFF0C0D10)));
        Bitmap pat = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
        int pc = col(0x0AFFFFFF);
        for (int j = 0; j < 8; j++) { pat.setPixel(7 - j, j, pc); pat.setPixel((11 - j) % 8, j, pc); }
        c.save();
        Path mask = svg(CockpitIcons.CLUB_MASK);
        fill(c, mask, col(0xFF101317), null);
        c.clipPath(mask);
        rect(c, 0, 0, 1280, 720, 0, 0, new BitmapShader(pat, Shader.TileMode.REPEAT, Shader.TileMode.REPEAT));
        rect(c, 0, 0, 1280, 570, 0, 0, vertical(74, 485, col(0xFF101216), col(0x1C101317), col(0x690D0F11), col(0xFF0B0D10)));
        c.restore();
        rect(c, 0, 72, 1280, 145, 0, 0, vertical(72, 145, col(0xFF101216), col(0x000B0D10)));
        fill(c, blades, col(0xFF373C42), null);
        for (int i = 0; i <= 18; i++) {
            float t = i / 18f, X = CockpitStyle.x(style, t), Y = CockpitStyle.y(style, t);
            boolean bigT = i % 2 == 0;
            line(c, X, Y - 18, X + 2.2f, Y - (bigT ? 29 : 24), bigT ? 2.3f : 1.55f, bigT ? cText : col(0xFF848B92));
        }
        int frame = col(0xFF464C55);
        stroke(c, svg(CockpitIcons.CLUB_FRAME_L), frame, null, 1.25f, Paint.Cap.ROUND);
        stroke(c, svg(CockpitIcons.CLUB_FRAME_R), frame, null, 1.25f, Paint.Cap.ROUND);
        line(c, 55, 233, 192, 233, 3, cAcc, null, Paint.Cap.ROUND);
        line(c, 1104, 193, 1235, 193, 3, cAcc, null, Paint.Cap.ROUND);
        for (int j = 0; j < 3; j++) blip(c, 62 + j * 10, 261, 17, j == 0 ? col(0xFF8D772B) : j == 1 ? col(0xFFCFA91F) : cAcc);
        text(c, "DREHZAHL", 104, 278, 20, cSub, true, LEFT, 1.6f);
        for (int j = 0; j < 4; j++) line(c, 56, 389 + 30 * j, 358, 389 + 30 * j, 1.3f, col(0x14FFFFFF));
        for (int i = 0; i < 7; i++) line(c, 56 + i * 50, 389, 56 + i * 50, 480, 1.2f, col(0x0EFFFFFF));
        for (int j = 0; j < 7; j++) line(c, 56 + j * 50, 479, 56 + j * 50, 485, 1.4f, cSub);
        text(c, "−30 s", 54, 509, 18, cSub, false, LEFT, 0);
        text(c, "Jetzt", 357, 509, 18, cSub, false, RIGHT, 0);
        icon(c, I_TEMP, 1029, 244, 30, cAcc, 1.95f);
        text(c, "AUSSEN", 1056, 251, 20, cSub, true, LEFT, 1.5f);
        line(c, 1002, 352, 1239, 352, 1.2f, cLine);
        icon(c, I_TANK, 1012, 391, 29, cAcc, 1.9f);
        text(c, "TANK", 1042, 398, 20, cSub, true, LEFT, 1.4f);
        text(c, "L", 1214, 404, 24, cSub, false, LEFT, 0);
        text(c, "0", 985, 492, 18, cSub, false, LEFT, 0);
        text(c, "½", 1107, 492, 19, cSub, false, CENTRE, 0);
        text(c, "1", 1231, 492, 18, cSub, false, RIGHT, 0);
        loadStatic(c);
        for (int i = 0; i < 4; i++) {
            float x = 40 + 304 * i;
            fill(c, tilePath[i], 0, vertical(572, 100, col(0xFF252A30), col(0xFF1B1F25), col(0xFF171B1F)));
            stroke(c, tilePath[i], col(0xFF394049), null, 1.25f, Paint.Cap.ROUND);
            line(c, x + 15, 573, x + 287, 573, 1, col(0x26FFFFFF));
            tmp.reset(); tmp.moveTo(x + 2, 599); tmp.lineTo(x + 2, 588); tmp.lineTo(x + 16, 574); tmp.lineTo(x + 30, 574);
            stroke(c, tmp, cAcc, null, 2, Paint.Cap.ROUND);
            line(c, x + 100, 601, x + 100, 643, 1.2f, col(0xFF535B61));
            tileFace(c, i);
        }
    }

    private void blip(Canvas c, float x, float y, float h, int color) {
        tmp.reset(); tmp.moveTo(x, y); tmp.rLineTo(-h * .33f, h); tmp.rLineTo(6, 0); tmp.rLineTo(h * .33f, -h); tmp.close();
        fill(c, tmp, color, null);
    }

    private void porzellanStatic(Canvas c) {
        rect(c, 0, 0, 1280, 720, 0, 0, vertical(0, 720, col(0xFFF7F6F1), col(0xFFF1F1E9), col(0xFFE8E8E0)));
        haze(c, 634, 320, 568, 394, col(0xE0FFFFFF));
        haze(c, 1190, 488, 416, 271, col(0x8ED6E4DC));
        haze(c, 104, 458, 360, 260, col(0x6ED6E4DC));
        bandStroke(c, 0, 1, 2, col(0xFFFFFFFF), null, 19, Paint.Cap.ROUND);
        bandStroke(c, 0, 1, -1, col(0xFFC3CDC7), null, 18, Paint.Cap.ROUND);
        bandStroke(c, 0, 1, 0, col(0xFFD3DFDA), null, 15, Paint.Cap.ROUND);
        for (int i = 0; i <= 36; i++) {
            float t = i / 36f, xx = CockpitStyle.x(style, t), yy = CockpitStyle.y(style, t);
            boolean major = i % 4 == 0, mid = i % 2 == 0;
            line(c, xx, yy - 14, xx, yy - (major ? 25 : mid ? 21 : 17), major ? 2.3f : mid ? 1.9f : 1.55f, major ? cText : col(0xFF667F7B), null, Paint.Cap.ROUND);
            if (major) text(c, num(i * 5), xx, yy - 34, 23, cText, true, CENTRE, -.65f);
        }
        Shader rule = vertical(224, 287, col(0x0094A8A2), col(0x9F94A8A2), col(0x9094A8A2), col(0x0094A8A2));
        line(c, 408, 224, 408, 511, 1.3f, 0, rule, Paint.Cap.BUTT);
        line(c, 952, 224, 952, 511, 1.3f, 0, rule, Paint.Cap.BUTT);
        icon(c, I_RPM, 72, 267, 32, cAcc, 1.85f);
        text(c, "Drehzahl", 101, 276, 24, cSub, true, LEFT, -.7f);
        for (int i = 0; i < 4; i++) line(c, 56, 386 + i * 29, 364, 386 + i * 29, 1.3f, col(0x709EB4AC));
        for (int i = 0; i <= 6; i++) line(c, 56 + i * (304 / 6f), 474, 56 + i * (304 / 6f), 480, 1.5f, cSub);
        text(c, "−30 s", 53, 508, 19, cSub, false, LEFT, 0);
        text(c, "Jetzt", 364, 508, 19, cSub, false, RIGHT, 0);
        icon(c, I_TEMP, 1005, 259, 30, cAcc, 1.85f);
        text(c, "Außen", 1030, 268, 24, cSub, true, LEFT, -.6f);
        line(c, 992, 365, 1229, 365, 1.4f, col(0xFFB4C3BC));
        icon(c, I_TANK, 1005, 405, 30, cAcc, 1.85f);
        text(c, "Tank", 1031, 414, 24, cSub, true, LEFT, -.6f);
        for (int i = 0; i <= 4; i++) line(c, 1205 - 9, 392 + i * 25.5f, 1205 - (i % 2 == 0 ? 22 : 16), 392 + i * 25.5f, 2, col(0xFF58736F), null, Paint.Cap.ROUND);
        text(c, "1", 1173, 398, 16, cSub, true, RIGHT, 0);
        text(c, "0", 1173, 499, 16, cSub, true, RIGHT, 0);
        loadStatic(c);
        fp.setShadowLayer(8.5f, 0, 6, col(0x24163E33));
        rect(c, 40, 572, 1200, 100, 35, col(0xFFFFFFFF), null);
        fp.clearShadowLayer();
        rect(c, 40, 572, 1200, 100, 35, 0, vertical(572, 100, col(0xFFFFFFFF), col(0xFFF8F9F6)));
        rectStroke(c, 40, 572, 1200, 100, 35, col(0xFFFFFFFF), null, 1.3f);
        for (int i = 0; i < 4; i++) {
            float x = 40 + 304 * i;
            if (i > 0) line(c, x - 8, 595, x - 8, 649, 1.5f, col(0xFFD1DCD6));
            dot(c, x + 66, 622, 28, col(0xFFE1F1EB));
            tileFace(c, i);
        }
    }

    /** Icon und Titel einer Kachel (Ruhe und gedrueckt identisch, voll deckend). */
    private void tileFace(Canvas c, int i) {
        float x = 40 + 304 * i;
        switch (style) {
            case CockpitStyle.MAXIM: maximTile(c, i); break;
            case CockpitStyle.AMETHYST:
                icon(c, TILE_ICON[i], x + 144, 603, 36, cAcc, 1.65f);
                text(c, TILE_LABEL[i], x + 144, 650, 23, cText, false, CENTRE, -.1f);
                break;
            case CockpitStyle.CLUBSPORT:
                icon(c, TILE_ICON[i], x + 60, 622, 38, cAcc, 1.8f);
                text(c, TILE_LABEL[i], x + 122, 631, 25, cText, true, LEFT, -.5f);
                break;
            default:
                icon(c, TILE_ICON[i], x + 66, 622, 34, col(0xFF006C61), 1.7f);
                text(c, TILE_LABEL[i], x + 112, 631, 26, cText, true, LEFT, -.5f);
        }
    }

    // -------------------------------------------------------------- Lastzeile (7.4)
    static final float LX = 539, LW = 208, LZ = LX + LW * .22f, LCY = 526;

    private void loadStatic(Canvas c) {
        if (style == CockpitStyle.MAXIM) {
            text(c, "Nm", 485, 537, 23, cSub, tf[CockpitTypeData.BARLOW_B], LEFT, 0, 1f);
            text(c, "kW", 811, 537, 23, cSub, tf[CockpitTypeData.BARLOW_B], LEFT, 0, 1f);
            rect(c, LX, 521.5f, LW, 9, 0, cTrack, null);
            text(c, "Schub", 536, 557, 17, cSub, tf[CockpitTypeData.INTER], LEFT, 0, 1f);
            text(c, "Zug", 750, 557, 17, cSub, tf[CockpitTypeData.INTER], RIGHT, 0, 1f);
            return;
        }
        text(c, "Nm", 485, 536, 21, cSub, false, LEFT, 0);
        text(c, "kW", 811, 536, 21, cSub, false, LEFT, 0);
        if (style == CockpitStyle.CLUBSPORT) {
            for (int i = 0; i < 27; i++) { c.save(); c.translate(LX + i * 7.8f, 0); fill(c, blockPath, cTrack, null); c.restore(); }
        } else {
            line(c, LX, LCY, LX + LW, LCY, style == CockpitStyle.PORZELLAN ? 9 : 6, cTrack, null, Paint.Cap.ROUND);
        }
        text(c, "Schub", LX - 3, LCY + 29, 17, cSub, false, LEFT, 0);
        text(c, "Zug", LX + LW + 3, LCY + 29, 17, cSub, false, RIGHT, 0);
    }

    private int nmShown = Integer.MIN_VALUE, kwShown = Integer.MIN_VALUE;
    private String nmText = "—", kwText = "—";

    /** @param tq sichtbares Drehmoment (gefiltert), bar = Balken zeichnen (Bestandslogik) */
    void load(Canvas c, boolean ok, int nm, int kw, float tq, float maxTq, boolean bar, int schub) {
        if (ok && nm != nmShown) { nmShown = nm; nmText = num(nm); }
        if (ok && kw != kwShown) { kwShown = kw; kwText = num(kw); }
        String n = ok ? nmText : "—", k = ok ? kwText : "—";
        if (style == CockpitStyle.MAXIM) { maximLoad(c, ok, n, k, tq, maxTq, bar, schub); return; }
        int tc = ok ? cText : cSub;
        Typeface b = base(true);
        text(c, n, 478, 536, 32, tc, b, RIGHT, -.8f, 1f);
        float kwW = measure(k, 32, b, -.8f);
        text(c, k, 804, 536, 32, tc, b, RIGHT, -.8f, kwW > 50 ? 50f / kwW : 1f);
        float end = LZ;
        if (bar) end = tq >= 0 ? LZ + (LX + LW - LZ) * Math.min(1f, tq / maxTq) : LZ - (LZ - LX) * Math.min(1f, -tq / 80f);
        boolean push = tq < 0;
        if (style == CockpitStyle.CLUBSPORT) {
            if (bar) {
                float lo = Math.min(LZ, end), hi = Math.max(LZ, end);
                for (int i = 0; i < 27; i++) {
                    float x = LX + i * 7.8f;
                    if (x >= lo && x <= hi) { c.save(); c.translate(x, 0); fill(c, blockPath, push ? schub : cAcc, null); c.restore(); }
                }
            }
            line(c, LZ + 2, 515, LZ + 2, 537, 2.6f, cText);
        } else {
            float h = style == CockpitStyle.PORZELLAN ? 9 : 6;
            int ac = push ? schub : cAcc;
            if (bar && Math.abs(end - LZ) > .5f) {
                Shader sh = null;
                if (!push && style == CockpitStyle.AMETHYST) { mx.setScale(end - LZ, 1); mx.postTranslate(LZ, 0); loadShader.setLocalMatrix(mx); sh = loadShader; }
                line(c, Math.min(LZ, end), LCY, Math.max(LZ, end), LCY, h, ac, sh, Paint.Cap.ROUND);
            }
            line(c, LZ, LCY - 10, LZ, LCY + 10, 2.6f, cText, null, Paint.Cap.ROUND);
            if (bar) dot(c, end, LCY, h * .72f, ac);
        }
    }

    // ============================================================== dynamische Teile
    /** Aktive Skala, Ueberschreitungsabschnitt, Limitmarke, Zeiger – in dieser Reihenfolge (7.1 Punkt 3). */
    void band(Canvas c, Bitmap accent, boolean valid, float kmh, boolean over, int limit, int measured, boolean strong, int warn, int ring) {
        if (style == CockpitStyle.MAXIM) { maximBand(c, accent, valid, kmh, over, limit, measured, strong, warn, ring); return; }
        float uu = valid ? u(kmh) : 0;
        float X = rail.atX(uu), Y = rail.atY(uu);
        if (valid && uu > 0) {
            c.save();
            if (style == CockpitStyle.CLUBSPORT) { slantedClip(X, Y); c.clipPath(clipPoly); }
            else c.clipRect(0, 0, X, 320);
            if (accent != null) c.drawBitmap(accent, 0, 0, null); else drawAccent(c);
            c.restore();
            if (style == CockpitStyle.AMETHYST) { fp.setShader(bandShader); fp.setColor(0xFF000000); c.drawCircle(X, Y, 4.5f, fp); fp.setShader(null); }
        }
        // Ueberschreitung: ausschliesslich u(L) .. u(gemessen), nur bei fr.warning
        if (over && limit > 0 && limit <= SCALE_MAX) {
            float uL = u(limit), uV = u(measured);
            int alpha = CockpitStyle.warningBandAlpha(style, strong);
            if (strong && uV > uL) {   // v2.6.4: Bandabschnitt in Warnfarbe nur noch "Deutlich"
                if (style == CockpitStyle.CLUBSPORT) {
                    c.save();
                    clipPoly.reset();
                    float xl0 = slantX(rail.atX(uL), rail.atY(uL), 0), xl1 = slantX(rail.atX(uL), rail.atY(uL), 320);
                    float xv0 = slantX(rail.atX(uV), rail.atY(uV), 0), xv1 = slantX(rail.atX(uV), rail.atY(uV), 320);
                    clipPoly.moveTo(xl0, 0); clipPoly.lineTo(xv0, 0); clipPoly.lineTo(xv1, 320); clipPoly.lineTo(xl1, 320); clipPoly.close();
                    c.clipPath(clipPoly);
                    fp.setShader(null); fp.setColor(warn); fp.setAlpha(alpha);
                    c.drawPath(blades, fp); fp.setAlpha(255);
                    c.restore();
                } else {
                    warnPath.reset();
                    for (int i = 0; i <= 200; i++) {
                        float q = uL + (uV - uL) * i / 200f;
                        if (i == 0) warnPath.moveTo(rail.atX(q), rail.atY(q)); else warnPath.lineTo(rail.atX(q), rail.atY(q));
                    }
                    sp.setShader(null); sp.setColor(warn); sp.setAlpha(alpha); sp.setStrokeCap(Paint.Cap.BUTT);
                    sp.setStrokeWidth(style == CockpitStyle.AMETHYST ? 9 : 16);
                    c.drawPath(warnPath, sp); sp.setAlpha(255);
                }
            }
            float half = style == CockpitStyle.AMETHYST ? 9.5f : style == CockpitStyle.CLUBSPORT ? 16 : 13;
            float lx = rail.atX(uL), ly = rail.atY(uL);
            line(c, lx, ly - half, lx, ly + half, 3, strong ? ring : cSub);
        }
        if (!valid) return;
        if (style == CockpitStyle.CLUBSPORT) {
            c.save(); c.translate(X, Y); fill(c, pointerPath, cText, null); c.restore();
        } else {
            // Weiches Licht/Schatten darf gefiltert subpixelgenau mitlaufen; die Kontur wird als Vektor
            // an der exakten Position gerastert und bleibt dadurch auch in Bewegung scharf.
            c.drawBitmap(pointerSprite, X - spriteCx, Y - spriteCy, bmp);
            if (style == CockpitStyle.AMETHYST) {
                c.save(); c.translate(X, Y);
                fill(c, needle, cNeedle, null); stroke(c, needle, cNeedleRim, null, 1.65f, Paint.Cap.ROUND);
                c.restore();
            } else {
                dot(c, X, Y, 15, cPorcelainOuter); dot(c, X, Y, 10, cPorcelainMid); dot(c, X, Y, 3.8f, cPorcelainCore);
            }
        }
    }

    private static float slantX(float m, float n, float y) { return m - (7f / 24f) * (y - n); }

    /** Gefuellte Seite der Schraeglage durch (m, n): dx + 7/24 dy <= 0. */
    private void slantedClip(float m, float n) {
        clipPoly.reset();
        clipPoly.moveTo(-20, 0); clipPoly.lineTo(slantX(m, n, 0), 0); clipPoly.lineTo(slantX(m, n, 320), 320); clipPoly.lineTo(-20, 320); clipPoly.close();
    }

    /** Skalenbeschriftung: hervorgehoben bis zur erreichten 20er-Stufe (Amethyst: nur diese, Clubsport: alle bis dorthin). */
    void scaleLabels(Canvas c, int reached) {
        if (style == CockpitStyle.MAXIM) maximScale(c, reached);
        else if (style == CockpitStyle.AMETHYST) {
            for (int i = 0; i <= 90; i += 10) {
                float t = i / 90f, x = CockpitStyle.x(style, t), y = CockpitStyle.y(style, t);
                float off = (float) (48 * Math.PI * Math.sin(t * 2 * Math.PI) / 1172);
                text(c, num(i * 2), x + off * 41, y - 37, 23, i * 2 == reached ? cText : col(0xFFE4DAEF), false, CENTRE, -.4f);
            }
        } else if (style == CockpitStyle.CLUBSPORT) {
            for (int i = 0; i <= 18; i += 2) {
                float t = i / 18f, X = CockpitStyle.x(style, t), Y = CockpitStyle.y(style, t);
                text(c, num(i * 10), X + 3, Y - 38, 25, i * 10 <= reached ? cText : cSub, barlow(), CENTRE, -.35f, 1f);
            }
        }
    }

    // -------------------------------------------------------------- Tempo
    private String spMeasured; private float spInkL, spInkR, spInkW;

    void speed(Canvas c, int v, boolean gps, boolean strongOver, int warn, boolean over) {
        String s = v == LimitGate.MISSING ? "—" : num(v);
        Typeface f; float size, track, base;
        switch (style) {
            case CockpitStyle.AMETHYST: f = tf[CockpitTypeData.JOST]; break;
            case CockpitStyle.CLUBSPORT: case CockpitStyle.MAXIM: f = tf[CockpitTypeData.BARLOW_BI]; break;
            default: f = tf[CockpitTypeData.DM_B];
        }
        size = CockpitStyle.speedTextSize(style); track = CockpitStyle.speedTrackingPx(style); base = CockpitStyle.speedBaseline(style);
        big.setTypeface(f); big.setTextSize(size); big.setLetterSpacing(track / size); big.setTextAlign(Paint.Align.LEFT);
        big.setTextSkewX(0); big.setFakeBoldText(false);
        if (s != spMeasured) {   // Kontur nur bei neuer Zeichenkette messen (Strings aus Tabelle)
            big.getTextBounds(s, 0, s.length(), bounds);
            spInkL = bounds.left; spInkR = bounds.right; spInkW = bounds.width(); spMeasured = s;
        }
        big.setColor(v == LimitGate.MISSING ? cSub : strongOver ? warn : mxTok != null ? mxTok.digit : cText);
        c.save();
        c.translate(640, base);
        c.scale(CockpitStyle.fitSpeedX(style, spInkW), 1);
        c.drawText(s, -(spInkL + spInkR) / 2f, 0, big);
        c.restore();
        String unit = gps ? "km/h · GPS" : "km/h";
        int uc = strongOver ? warn : cSub;
        if (style == CockpitStyle.MAXIM) text(c, unit, 640, 477, 30, uc, tf[CockpitTypeData.BARLOW_BI], CENTRE, .5f, 1f);
        else if (style == CockpitStyle.CLUBSPORT) text(c, unit, 640, 477, 29, uc, true, CENTRE, -.6f);
        else text(c, unit, 640, style == CockpitStyle.PORZELLAN ? 476 : 477, 29, uc, false, CENTRE, -.35f);
        if (over && strongOver) { fp.setShader(null); fp.setColor(warn); c.drawRect(609, 437, 671, 445, fp); }   // v2.6.4: nur "Deutlich"
    }

    private int deltaShown = -1; private String deltaText = "";

    /** Schild (7.2). excess > 0 nur bei fr.warning. ok != 0: Ringfarbe bei eingehaltenem Limit (v2.6.4). */
    void sign(Canvas c, int L, int excess, boolean strong, int warn, boolean held, boolean zone, int ok) {
        boolean over = excess > 0;
        if (over) ring(c, 884, 372, strong ? 54 : 51, warn, strong ? 7 : 3);
        else if (ok != 0) ring(c, 884, 372, 51, ok, 3);
        dot(c, 884, 372, 44, DashView.Painter.SIGN_RING);
        dot(c, 884, 372, 36, DashView.Painter.SIGN_IN);
        boolean three = L >= 100;
        text(c, num(L), 884, three ? 383 : 386, three ? 32 : 40, DashView.Painter.SIGN_NUM, tf[CockpitTypeData.ROBOTO_B], CENTRE, 0, 1f);
        if (over) {
            if (excess != deltaShown) { deltaShown = excess; deltaText = "+" + excess; }
            text(c, deltaText, 884, strong ? 455 : 450, strong ? 26 : 21, strong ? warn : cText, tf[CockpitTypeData.ROBOTO_B], CENTRE, 0, 1f);
        } else text(c, held ? "OSM ·" : "OSM", 884, 445, 18, cSub, tf[CockpitTypeData.ROBOTO], CENTRE, 0, 1f);
        if (zone) text(c, "Zone", 884, over && strong ? 479 : 469, 18, cSub, tf[CockpitTypeData.ROBOTO], CENTRE, 0, 1f);
    }

    // -------------------------------------------------------------- Drehzahl, Temperatur, Tank
    private int rpmShown = Integer.MIN_VALUE; private String rpmText = "";
    void rpm(Canvas c, boolean valid, int rpm) {
        if (valid && rpm != rpmShown) { rpmShown = rpm; rpmText = String.format(Locale.GERMANY, "%,d", rpm).replace('-', '−'); }
        String s = valid ? rpmText : "—";
        int col = valid ? cText : cSub;
        switch (style) {
            case CockpitStyle.MAXIM: maximRpm(c, s, col); break;
            case CockpitStyle.AMETHYST: numberUnit(c, s, 50, 349, 76, col, base(false), -1.6f, "U/min", 253, 347, 24, 0, 394); break;
            case CockpitStyle.CLUBSPORT: numberUnit(c, s, 50, 359, 93, col, barlow(), -.7f, "U/min", 250, 358, 24, 0, 380); break;
            default: numberUnit(c, s, 49, 360, 82, col, base(true), -3.4f, "U/min", 279, 357, 24, -.25f, 396);
        }
    }

    /** Zahl links, Einheit an Sollposition; wird es knapp: unitX = max(Soll, Kontur + 8), dann Zahl einpassen. */
    private void numberUnit(Canvas c, String s, float x, float y, float size, int color, Typeface f, float track,
                            String unit, float ux, float uy, float usize, float utrack, float limit) {
        float w = measure(s, size, f, track);
        float uw = measure(unit, usize, base(false), utrack);
        float scale = 1f;
        float unitX = Math.max(ux, x + w + 8);
        if (unitX + uw > limit && w > 0) {
            scale = Math.max(.5f, (limit - uw - 8 - x) / w);
            unitX = Math.max(ux, x + w * scale + 8);
        }
        text(c, s, x, y, size, color, f, LEFT, track, scale);
        text(c, unit, unitX, uy, usize, cSub, base(false), LEFT, utrack, 1f);
    }

    private int tempShown = Integer.MIN_VALUE; private String tempText = "";
    void temp(Canvas c, boolean ok, float temp) {
        int key = Math.round(temp * 10);
        if (ok && key != tempShown) { tempShown = key; tempText = String.format(Locale.GERMANY, "%.1f", key / 10f).replace('-', '−'); }
        String s = ok ? tempText : "—";
        int col = ok ? cText : cSub;
        switch (style) {
            case CockpitStyle.MAXIM: maximTemp(c, ok, s); break;
            case CockpitStyle.AMETHYST: numberUnit(c, s, 997, 332, 65, col, base(false), -1, "°C", 1102, 331, 30, 0, 1238); break;
            case CockpitStyle.CLUBSPORT: numberUnit(c, s, 1008, 324, 76, col, barlow(), -1, "°C", 1101, 321, 32, 0, 1238); break;
            default: numberUnit(c, s, 990, 335, 67, col, base(true), -2.6f, "°C", 1100, 334, 30, 0, 1230);
        }
    }

    /** @param litres gerundete Liter oder -1 (ungueltig), frac Fuellanteil 0..1 oder -1 (keine Gauge) */
    void tank(Canvas c, int litres, float frac) {
        if (style == CockpitStyle.MAXIM) { maximTank(c, litres, frac); return; }
        String s = litres >= 0 ? num(litres) : "—";
        int col = litres >= 0 ? cText : cSub;
        switch (style) {
            case CockpitStyle.AMETHYST: {
                text(c, s, 1205, 420, 48, col, base(false), RIGHT, -1, 1f);
                // Grundspur: bei ungueltigen Litern bzw. ohne Gauge gedimmt, ohne Marker
                line(c, 1007, 454, 1227, 454, 11, frac >= 0 ? tankTrack : tankTrackDim, null, Paint.Cap.ROUND);
                if (frac > 0) {
                    float fpx = Math.max(1007, Math.min(1227, 1006 + 220 * frac));
                    mx.setScale(Math.max(1f, fpx - 1007), 1); mx.postTranslate(1007, 0); tankShader.setLocalMatrix(mx);
                    line(c, 1007, 454, fpx, 454, 11, 0, tankShader, Paint.Cap.ROUND);
                    dot(c, fpx, 454, 7, col(0xFFFFE0BA));
                    ring(c, fpx, 454, 7, col(0xFF20162F), 1);
                }
                break;
            }
            case CockpitStyle.CLUBSPORT: {
                text(c, s, 1207, 405, 50, col, barlow(), RIGHT, 0, 1f);
                // 20 inaktive Zellen als ein Pfad; bei ungueltigen Litern bzw. ohne Gauge gedimmt, keine aktiven Zellen
                fill(c, tankBlocks, frac >= 0 ? tankTrack : tankTrackDim, null);
                if (frac > 0) {
                    int n = Math.round(20 * frac);
                    for (int i = 0; i < n && i < 20; i++) { c.save(); c.translate(993 + 12.1f * i, 0); fill(c, tankBlock, cAcc, null); c.restore(); }
                }
                break;
            }
            default: {
                numberUnit(c, s, 990, 488, 67, col, base(true), -2.6f, "L", 1081, 487, 30, 0, 1150);
                // Kapsel als Grundspur: bei ungueltigen Litern bzw. ohne Gauge gedimmt, keine Fuellung
                boolean on = frac >= 0;
                rect(c, 1205, 388, 20, 111, 10, on ? tankTrack : tankTrackDim, null);
                rectStroke(c, 1205, 388, 20, 111, 10, on ? tankRim : tankRimDim, null, 1.5f);
                if (frac > 0) {
                    float h = 111 * frac, top = 388 + 111 * (1 - frac), r = Math.min(10, h / 2);
                    c.save(); c.clipPath(capsule);
                    fp.setShader(tankFillShader); fp.setColor(0xFF000000);
                    c.drawRoundRect(1205, top, 1225, top + h, r, r, fp); fp.setShader(null);
                    c.restore();
                }
            }
        }
    }

    // -------------------------------------------------------------- 30-s-Verlauf (7.3)
    float histX() { return 56; }
    float histW() { return style == CockpitStyle.PORZELLAN ? 304 : 300; }
    private float histY() { return style == CockpitStyle.AMETHYST ? 375 : style == CockpitStyle.CLUBSPORT ? 390 : style == CockpitStyle.MAXIM ? 383 : 380; }
    private float histH() { return style == CockpitStyle.PORZELLAN ? 94 : style == CockpitStyle.MAXIM ? 91 : 88; }

    /**
     * Live: zeitbasierte Position, Abschnitte nur ueber echte Probenfolgen (Luecke > gapMax).
     * v2.5.15: nowE kommt in ganzen Pixelschritten; solange Schritt und Proben gleich sind, werden die fertigen
     * Pfade erneut gezeichnet statt pro Bild neu aufgebaut und neu tesselliert.
     */
    void history(Canvas c, long nowE, long[] hT, float[] hV, int n, float gapMax, boolean fresh) {
        n = Math.min(n, px.length);
        if (n <= 0) return;
        if (!hcValid || nowE != hcNow || n != hcN || hT[0] != hcFirst || hT[n - 1] != hcLast || gapMax != hcGap) {
            float x0 = histX(), w = histW(), y0 = histY(), h = histH();
            for (int q = 0; q < n; q++) {
                px[q] = x0 + w * (1f - (nowE - hT[q]) / 30000f);
                py[q] = y0 + h * (1f - Math.max(0f, Math.min(1f, hV[q] / 7000f)));
                brk[q] = q + 1 < n && hT[q + 1] - hT[q] > gapMax;
            }
            buildHistory(n, true);
            hcValid = true; hcNow = nowE; hcN = n; hcFirst = hT[0]; hcLast = hT[n - 1]; hcGap = gapMax;
        }
        paintHistory(c, n, fresh);
    }

    private static final float[] SAMPLES = {1720, 1760, 1830, 1920, 2020, 2250, 2560, 2750, 2890, 3020, 3200, 3440, 3630, 3710, 3490, 2550, 2410, 2450,
            2560, 2700, 2820, 2890, 2970, 3030, 3080, 3180, 3280, 3480, 3660, 3850, 3890, 3680, 2650, 2480, 2590, 2690, 2840, 2960, 3030, 3080, 3120,
            3200, 3260, 3310, 3360, 3420};

    /** Nur Miniatur/Referenzszene: 46 feste Punkte mit gespreizter Darstellung (rpm-1400)/2700. */
    private void historyReference(Canvas c) {
        int n = SAMPLES.length;
        float x0 = histX(), w = histW(), y0 = histY(), h = histH();
        for (int q = 0; q < n; q++) { px[q] = x0 + w * q / (n - 1f); py[q] = y0 + h * (1 - (SAMPLES[q] - 1400) / 2700f); brk[q] = false; }
        hcValid = false;
        buildHistory(n, false);
        paintHistory(c, n, true);
    }

    // v2.5.15: Verlaufs-Cache (Schluessel + Segmentpfade; Pool waechst nur bei mehr Luecken als je zuvor)
    private boolean hcValid; private long hcNow, hcFirst, hcLast; private int hcN, hcSeg; private float hcGap;
    private Path[] hcCurve = new Path[4], hcArea = new Path[4];
    private int[] hcDot = new int[4];

    private void buildHistory(int n, boolean limitCtl) {
        float y0 = histY(), h = histH();
        boolean linear = style == CockpitStyle.CLUBSPORT;
        hcSeg = 0;
        int i = 0;
        while (i < n) {
            int j = i;
            while (j + 1 < n && !brk[j]) j++;
            if (hcSeg == hcCurve.length) {
                hcCurve = java.util.Arrays.copyOf(hcCurve, hcSeg * 2); hcArea = java.util.Arrays.copyOf(hcArea, hcSeg * 2);
                hcDot = java.util.Arrays.copyOf(hcDot, hcSeg * 2);
            }
            int k = hcSeg++;
            if (j > i) {
                if (hcCurve[k] == null) { hcCurve[k] = new Path(); hcArea[k] = new Path(); }
                Path curve = hcCurve[k], area = hcArea[k];
                curve.rewind(); area.rewind();
                curve.moveTo(px[i], py[i]); area.moveTo(px[i], y0 + h); area.lineTo(px[i], py[i]);
                for (int q = i + 1; q <= j; q++) {
                    if (linear) { curve.lineTo(px[q], py[q]); area.lineTo(px[q], py[q]); continue; }
                    int a = Math.max(i, q - 2), b = Math.min(j, q + 1), l = q - 1;
                    float lo = limitCtl ? Math.min(py[l], py[q]) : -1e9f, hi = limitCtl ? Math.max(py[l], py[q]) : 1e9f;
                    float xl = limitCtl ? px[l] : -1e9f, xr = limitCtl ? px[q] : 1e9f;
                    float c1x = clamp(px[l] + (px[q] - px[a]) / 6f, xl, xr), c1y = clamp(py[l] + (py[q] - py[a]) / 6f, lo, hi);
                    float c2x = clamp(px[q] - (px[b] - px[l]) / 6f, xl, xr), c2y = clamp(py[q] - (py[b] - py[l]) / 6f, lo, hi);
                    curve.cubicTo(c1x, c1y, c2x, c2y, px[q], py[q]);
                    area.cubicTo(c1x, c1y, c2x, c2y, px[q], py[q]);
                }
                area.lineTo(px[j], y0 + h); area.close();
                hcDot[k] = -1;
            } else hcDot[k] = i;
            i = j + 1;
        }
    }

    private void paintHistory(Canvas c, int n, boolean fresh) {
        float x0 = histX(), w = histW(), y0 = histY(), h = histH();
        boolean linear = style == CockpitStyle.CLUBSPORT;
        float lw = style == CockpitStyle.PORZELLAN ? 4.5f : style == CockpitStyle.MAXIM ? 3.7f : 3.8f;
        c.save();
        c.clipRect(x0 - lw / 2, y0 - 12, x0 + w + 1, y0 + h + 1);
        for (int k = 0; k < hcSeg; k++) {
            if (hcDot[k] < 0) {
                fill(c, hcArea[k], 0, histFill);
                stroke(c, hcCurve[k], cAcc, histStroke, lw, Paint.Cap.ROUND);
            } else dot(c, px[hcDot[k]], py[hcDot[k]], 1.75f, cAcc);
        }
        c.restore();
        if (!fresh) return;
        float ex = px[n - 1], ey = py[n - 1];
        if (mxTok != null) { dot(c, ex, ey, 7.2f, mxTok.needleRim); dot(c, ex, ey, 5, mxTok.needle); }
        else if (linear) rect(c, ex - 4.5f, ey - 4.5f, 9, 9, 1, cAcc, null);
        else { dot(c, ex, ey, 5.5f, cAcc); ring(c, ex, ey, 5.5f, cDot, 2.4f); }
    }

    private static float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

    // -------------------------------------------------------------- Kopfzeile (5.1)
    void clock(Canvas c, String s) {
        if (style == CockpitStyle.MAXIM) text(c, s, 40, 53, 33, cText, tf[CockpitTypeData.BARLOW_BI], LEFT, -.7f, 1f);
        else text(c, s, 40, 53, 31, cText, true, LEFT, -.7f);
    }

    private int voltShown = Integer.MIN_VALUE; private String voltText = "";
    void status(Canvas c, float volt, int hint, boolean wifi, boolean vpn, boolean gnss) {
        boolean ok = volt > 0;
        boolean odd = ok && (volt < 11.8f || volt > 15.0f);
        int key = Math.round(volt * 10);
        if (ok && key != voltShown) { voltShown = key; voltText = String.format(Locale.GERMANY, "%.1f V", key / 10f); }
        icon(c, I_BATTERY, 920, 42, 29, odd ? hint : cSub, 1.45f);
        text(c, ok ? voltText : "— V", 1021, 51, 24, ok ? (odd ? hint : cText) : cSub,
             style == CockpitStyle.MAXIM ? tf[CockpitTypeData.DM] : base(false), RIGHT, -.35f, 1f);
        icon(c, I_WIFI, 1057, 42, 30, wifi ? cText : cTrack, 1.78f);
        icon(c, I_LOCK, 1110, 42, 26, vpn ? cSub : cTrack, 1.78f);
        icon(c, I_GPS, 1164, 42, 25, gnss ? cSub : cTrack, 1.78f);
        icon(c, I_MODE, 1216, 42, 30, cText, 1.78f);
    }

    private static final String[] DIRS = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
    private int courseShown = -1; private String courseText = "";
    /** GPS-Kurs links (nur bei freiem Slot und gueltigem Kurs; Pruefung im Painter). */
    void course(Canvas c, float bearing) {
        int b = Math.round(bearing) % 360;
        if (b != courseShown) { courseShown = b; courseText = DIRS[Math.round(b / 45f) % 8] + "  " + b + "°"; }
        line(c, 151, 31, 151, 53, 1.3f, cLine);
        c.save(); c.translate(180, 42); c.rotate((float) Math.toDegrees(0.53 + Math.toRadians(bearing - 96)));
        icon(c, I_NAV, 0, 0, 21, cSub, 1.85f);
        c.restore();
        text(c, courseText, 199, 50, 21, cSub, style == CockpitStyle.MAXIM, LEFT, 0);
    }

    // -------------------------------------------------------------- Kacheln: gedrueckt / Rueckblende (6.4)
    void tileOverlay(Canvas c, int i, float a) {
        if (a <= 0) return;
        fp.setShader(null); fp.setColor(pal.accent); fp.setAlpha(Math.round((pal.accent >>> 24) * .16f * Math.min(1f, a)));
        float x = 40 + 304 * i;
        if (style == CockpitStyle.PORZELLAN) {
            c.save(); c.clipPath(porcelainBar); c.clipRect(x, 572, x + 288, 672);
            c.drawRect(x, 572, x + 288, 672, fp);
            c.restore();
        } else c.drawPath(tilePath[i], fp);
        fp.setAlpha(255);
        tileFace(c, i);
    }

    // ============================================================== Miniatur (4.2) – eingefrorene Normalszene
    void preview(Canvas c, boolean logo, VwEmblem emblem) {
        drawStatic(c);
        band(c, null, true, 108, false, -1, 108, false, 0, 0);
        scaleLabels(c, 100);
        clock(c, "17:42");
        course(c, 96);
        if (logo) emblem.draw(c, night, 1f);
        status(c, 14.2f, pal.hint, true, true, true);
        tach(c, true, 3420);                 // Maxim: Bogen vor der grossen Zahl, Vorschau explizit 3420
        speed(c, 108, false, false, 0, false);
        rpm(c, true, 3420);
        historyReference(c);
        load(c, true, 106, 38, .73f * 160f, 160f, true, pal.hint);
        temp(c, true, 8.5f);
        tank(c, 38, 38f / 55f);
    }
    // ============================================================== v2.9 Maxim (Astra, Racing HUD Rev. 02)
    /** Token je Licht explizit (Maxim-Tokens.json und Abschnitt 03); keine automatische Umfaerbung. */
    static final class MaximTok {
        final int text, text2, accent, track, tick, divider, digit, needle, needleRim, inactive, tileIcon, tileInk, edge, inner, gridH, gridV, dockLine;
        final int[] rail, tach, line, dock, ground, mid, side, reserve;
        MaximTok(int[] a, int[] rail, int[] tach, int[] line, int[] dock, int[] ground, int[] mid, int[] side, int[] reserve) {
            text = a[0]; text2 = a[1]; accent = a[2]; track = a[3]; tick = a[4]; divider = a[5]; digit = a[6]; needle = a[7]; needleRim = a[8];
            inactive = a[9]; tileIcon = a[10]; tileInk = a[11]; edge = a[12]; inner = a[13]; gridH = a[14]; gridV = a[15]; dockLine = a[16];
            this.rail = rail; this.tach = tach; this.line = line; this.dock = dock; this.ground = ground; this.mid = mid; this.side = side; this.reserve = reserve;
        }
        static final MaximTok NIGHT = new MaximTok(
                new int[]{0xFFFFFCF8, 0xFFE4D6DF, 0xFFFF5373, 0xFF57323F, 0xFFBC99A9, 0xFF653146, 0xFFFFFDFC, 0xFFEDFF68, 0xFF1C1115, 0xFF57303D,
                          0xFFFF708A, 0xFFFFF6F4, 0x994D3742, 0x40EEE5EE, 0x29FCE2EB, 0x18FCE2EB, 0xFFFF5178},
                new int[]{0xFFC41847, 0xFFFF2856, 0xFFFF8988, 0xFFFF4569}, new int[]{0xFFDE1645, 0xFFFF2B56, 0xFFFFB59D}, new int[]{0xFFFF355F, 0xFFFF9290},
                new int[]{0xD94D1821, 0xF520101A}, new int[]{0xF00D080F, 0xBD1C0710, 0x94160710, 0x83110810, 0xF5110711},
                new int[]{0xF2100911, 0xC7180A13, 0x0014080F}, new int[]{0xE8130B14, 0xBF170C17, 0x00160A14}, null);
        static final MaximTok DAY = new MaximTok(
                new int[]{0xFF220E18, 0xFF503240, 0xFFAA0032, 0xFFC9B6BF, 0xFF7E5F6F, 0xFFC09DA9, 0xFF4D1821, 0xFFDBFF43, 0xFF260814, 0xFFD3BFC7,
                          0xFFFFD5DC, 0xFFFFFAF8, 0x99A26678, 0x4046192F, 0x2549182C, 0x1849182C, 0xFFF0607A},
                new int[]{0xFF4D1821, 0xFFAC002F, 0xFFBE154A, 0xFF780021}, new int[]{0xFF681029, 0xFFBD0137, 0xFFDF2050}, new int[]{0xFF810024, 0xFFBC003A},
                new int[]{0xFF65172A, 0xFF3C0A19}, new int[]{0xFDFDFBFA, 0xEEF7F2F1, 0xD6FBF9F5, 0xCCFCF9F6, 0xEDEEE4E9},
                new int[]{0xFFFFFCFA, 0xCCFFFCFA, 0x00FCF8F5}, new int[]{0xFAFAF8F8, 0xE0F7F3F4, 0x00FCF9F6}, new int[]{0xABFFFFFF, 0x00FFFFFF});
    }

    private MaximTok mxTok;
    private Path mxRail, mxInner, mxSegs, mxPart, mxVessel, mxTicks, mxTab;
    private Path[] mxSeg, mxGroup;
    private Shader mxTachSh, mxLiqSh;
    private Shader[] mxDockSh;
    private final float[][] mxTip = new float[8][4], mxDigit = new float[8][2];
    private final float[] mxLabelW = new float[4];
    private final float[] mxPt = new float[2];
    private String mxRpmS, mxTempS, mxTankS, mxNmS, mxKwS;
    private float mxRpmW, mxTempW, mxDegW, mxTankW, mxNmW, mxKwW;

    /** Drehzahlachse: a(u) = 152 + 178u Grad, Halbachsen 228+d / 184+d um (640,380). */
    private static void at(float u, float d, float[] out) {
        double a = Math.toRadians(152.0 + 178.0 * u);
        out[0] = (float) (640.0 + (228.0 + d) * Math.cos(a));
        out[1] = (float) (380.0 + (184.0 + d) * Math.sin(a));
    }
    private static float xm(float kmh) { return 56f + 1168f * kmh / 180f; }

    private void maximPoly(Path p, float lo, float hi, float inside, float outside) {
        int steps = Math.max(1, (int) Math.ceil((hi - lo) * 240f));
        for (int k = 0; k <= steps; k++) { at(lo + (hi - lo) * k / steps, outside, mxPt); if (k == 0) p.moveTo(mxPt[0], mxPt[1]); else p.lineTo(mxPt[0], mxPt[1]); }
        for (int k = steps; k >= 0; k--) { at(lo + (hi - lo) * k / steps, inside, mxPt); p.lineTo(mxPt[0], mxPt[1]); }
        p.close();
    }

    private void maximInit() {
        MaximTok m = mxTok = night ? MaximTok.NIGHT : MaximTok.DAY;
        mxRail = new Path(); mxRail.moveTo(59, 129); mxRail.lineTo(1227, 129); mxRail.lineTo(1221, 139); mxRail.lineTo(53, 139); mxRail.close();
        bandShader = new LinearGradient(56, 0, 1224, 0, m.rail, new float[]{0, .36f, .62f, 1}, Shader.TileMode.CLAMP);
        mxInner = new Path(); maximPoly(mxInner, 0, 1, -17, -15);
        mxSeg = new Path[70]; mxGroup = new Path[7]; mxSegs = new Path(); mxPart = new Path();
        for (int g = 0; g < 7; g++) mxGroup[g] = new Path();
        for (int i = 0; i < 70; i++) {
            mxSeg[i] = new Path(); maximPoly(mxSeg[i], (i + .10f) / 70f, (i + .90f) / 70f, -8, 8);
            mxSegs.addPath(mxSeg[i]); mxGroup[i / 10].addPath(mxSeg[i]);
        }
        mxTachSh = new LinearGradient(0, 469, 0, 197, m.tach, new float[]{0, .7f, 1}, Shader.TileMode.CLAMP);
        for (int k = 0; k <= 7; k++) {
            at(k / 7f, 12, mxPt); mxTip[k][0] = mxPt[0]; mxTip[k][1] = mxPt[1];
            at(k / 7f, 19, mxPt); mxTip[k][2] = mxPt[0]; mxTip[k][3] = mxPt[1];
            at(k / 7f, 34, mxPt); mxDigit[k][0] = mxPt[0]; mxDigit[k][1] = mxPt[1] + 7;
        }
        histFill = vertical(383, 91, pal.histTop, pal.histBot);
        histStroke = horizontal(56, 300, m.line[0], m.line[1]);
        // v2.14: Tank als schraeger Fluessigkeitsbehaelter wie nativ (cockpit_maxim.cpp); im Canvas-Rueckfall ohne Schwappen
        mxVessel = new Path();
        mxVessel.moveTo(MXV_L + MXV_SK, MXV_T); mxVessel.lineTo(MXV_R, MXV_T); mxVessel.lineTo(MXV_R - MXV_SK, MXV_B); mxVessel.lineTo(MXV_L, MXV_B); mxVessel.close();
        mxTicks = new Path();
        for (int i = 1; i <= 3; i++) {
            float y = MXV_B - (MXV_B - MXV_T) * i / 4f, x = MXV_R - MXV_SK * (y - MXV_T) / (MXV_B - MXV_T), w = i == 2 ? 16f : 9f;
            mxTicks.addRect(x - w - 3, y - 1, x - 3, y + 1, Path.Direction.CW);
        }
        mxLiqSh = vertical(MXV_T, MXV_B - MXV_T, m.line[0], (m.line[0] & 0x00FFFFFF) | 0x8C000000);
        loadShader = new LinearGradient(0, 0, 1, 0, m.line, null, Shader.TileMode.CLAMP);
        mxTab = new Path(); mxTab.moveTo(-3, -14); mxTab.lineTo(3, -14); mxTab.lineTo(3, 5); mxTab.lineTo(10, 15); mxTab.lineTo(-10, 15); mxTab.lineTo(-3, 5); mxTab.close();
        mxDockSh = new Shader[4];
        for (int i = 0; i < 4; i++) {
            float x = 40 + 304 * i;
            Path p = new Path();
            p.moveTo(x + 17, 586); p.lineTo(x + 288, 586); p.lineTo(x + 271, 658); p.lineTo(x, 658); p.close();
            tilePath[i] = p;
            mxDockSh[i] = horizontal(x, 288, m.dock[0], m.dock[1]);
        }
    }

    private void maximGround(Canvas c) {
        MaximTok m = mxTok;
        Bitmap b = Fonts.circuit();
        if (b != null && !b.isRecycled()) { rf.set(0, 0, 1280, 720); c.drawBitmap(b, null, rf, bmp); }
        else rect(c, 0, 0, 1280, 720, 0, pal.bg, null);   // Ersatzflaeche bei fehlender Ressource
        rect(c, 0, 0, 1280, 720, 0, 0, new LinearGradient(0, 0, 0, 720, m.ground, new float[]{0, .21f, .49f, .79f, 1}, Shader.TileMode.CLAMP));
        fp.setShader(new RadialGradient(640, 362, 311, m.mid, new float[]{0, .64f, 1}, Shader.TileMode.CLAMP)); fp.setColor(0xFF000000);
        c.drawRect(0, 0, 1280, 720, fp); fp.setShader(null);
        for (int side = 0; side < 2; side++) {
            c.save(); c.translate(side == 1 ? 1148 : 132, 350); c.scale(1, 240f / 375f);
            fp.setShader(new RadialGradient(0, 0, 375, m.side, new float[]{0, .60f, 1}, Shader.TileMode.CLAMP)); fp.setColor(0xFF000000);
            c.drawRect(-375, -375, 375, 375, fp); fp.setShader(null);
            c.restore();
        }
        if (m.reserve != null) {   // Tag: Leseflaeche unter dem Schild, immer an derselben Stelle
            fp.setShader(new RadialGradient(884, 427, 156, m.reserve, null, Shader.TileMode.CLAMP)); fp.setColor(0xFF000000);
            c.drawRect(720, 267, 1048, 587, fp); fp.setShader(null);
        }
    }

    private void maximStripes(Canvas c, float x, float y, float h) {
        int[] a = {0x59, 0xB0, 0xFF};
        for (int j = 0; j < 3; j++) {
            float xj = x + 8 * j;
            tmp.reset(); tmp.moveTo(xj + 6, y); tmp.lineTo(xj + 11, y); tmp.lineTo(xj + 5, y + h); tmp.lineTo(xj, y + h); tmp.close();
            fp.setShader(null); fp.setColor((cAcc & 0x00FFFFFF) | a[j] << 24); c.drawPath(tmp, fp);
        }
    }

    private void maximStatic(Canvas c) {
        MaximTok m = mxTok;
        Typeface bi = tf[CockpitTypeData.BARLOW_BI], bc = tf[CockpitTypeData.BARLOW_B], ib = tf[CockpitTypeData.INTER_B];
        maximGround(c);
        fill(c, mxRail, m.track, null);
        for (int k = 0; k <= 180; k += 5) {
            boolean big = k % 20 == 0;
            float y = big ? 113 : k % 10 == 0 ? 117 : 120;
            line(c, xm(k), 124, xm(k) + (124 - y) * .34f, y, big ? 2.45f : 1.55f, big ? cSub : m.tick);
        }
        for (int k = 0; k <= 180; k += 20) text(c, num(k), xm(k) + 2, 106, 26, cSub, bi, CENTRE, .4f, 1f);
        maximStripes(c, 53, 231, 15);
        text(c, "DREHZAHL", 92, 247, 20, cSub, ib, LEFT, 1.4f, 1f);
        float x = 56, y = 383, w = 300, h = 91;
        for (int i = 0; i <= 3; i++) line(c, x, y + i * h / 3, x + w, y + i * h / 3, 1, i == 3 ? m.tick : m.gridH);
        for (int i = 0; i <= 6; i++) line(c, x + 50 * i, y, x + 50 * i, y + h, 1, m.gridV);
        text(c, "−30 s", x, 503, 18, cSub, ib, LEFT, 0, 1f);
        text(c, "Jetzt", x + w, 503, 18, cSub, ib, RIGHT, 0, 1f);
        icon(c, I_TEMP, 998, 239, 28, cAcc, 1.85f);
        text(c, "AUSSEN", 1024, 247, 20, cSub, ib, LEFT, 1.4f, 1f);
        icon(c, I_TANK, 998, 399, 28, cAcc, 1.85f);
        text(c, "TANK", 1024, 407, 20, cSub, ib, LEFT, 1.4f, 1f);
        text(c, "L", 1225, 411, 28, cSub, bc, RIGHT, 0, 1f);
        fill(c, mxVessel, m.inner, null);
        fill(c, mxTicks, m.tick, null);
        fill(c, mxInner, m.inner, null);
        fill(c, mxSegs, m.inactive, null);
        for (int k = 0; k <= 7; k++) {
            line(c, mxTip[k][0], mxTip[k][1], mxTip[k][2], mxTip[k][3], 2, cSub);
            text(c, num(k), mxDigit[k][0], mxDigit[k][1], 22, cSub, bc, CENTRE, .25f, 1f);
        }
        text(c, "×1000", 883, 277, 19, cSub, bc, LEFT, .25f, 1f);
        loadStatic(c);
        for (int i = 0; i < 4; i++) {
            float tx = 40 + 304 * i;
            fill(c, tilePath[i], 0, mxDockSh[i]);
            stroke(c, tilePath[i], m.edge, null, 1.2f, Paint.Cap.BUTT);
            line(c, tx + 18, 587, tx + 73, 587, 2.2f, m.dockLine);
            tileFace(c, i);
        }
        maximStripes(c, 40, 688, 13);
        text(c, "MAXIM", 76, 702, 22, cText, bi, LEFT, 3.3f, 1f);
        float vw = measure(versionText, 17, tf[CockpitTypeData.INTER], .15f);
        float end = Math.min(1154f, 1240f - vw - 16f);
        if (end > 170) line(c, 158, 695, end, 695, 1, cLine);
        text(c, versionText, 1240, 702, 17, cSub, tf[CockpitTypeData.INTER], RIGHT, .15f, 1f);
    }

    private void maximTile(Canvas c, int i) {
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        if (mxLabelW[i] <= 0) mxLabelW[i] = measure(TILE_LABEL[i], 29, bi, .4f);
        float x = 40 + 304 * i, ix = x + 144 - (mxLabelW[i] + 16) / 2;
        icon(c, TILE_ICON[i], ix, 622, 33, mxTok.tileIcon, 1.85f);
        text(c, TILE_LABEL[i], ix + 32.5f, 632, 29, mxTok.tileInk, bi, LEFT, .4f, 1f);
    }

    private void maximBand(Canvas c, Bitmap accent, boolean valid, float kmh, boolean over, int limit, int measured, boolean strong, int warn, int ring) {
        float uu = valid ? u(kmh) : 0;
        float X = rail.atX(uu);
        if (valid && uu > 0) {
            c.save(); c.clipRect(0, 0, X, 172);
            if (accent != null) c.drawBitmap(accent, 0, 0, null); else drawAccent(c);
            c.restore();
        }
        if (valid) for (int k = 0; k <= 180 && k <= kmh; k += 20) line(c, xm(k), 124, xm(k) + 11 * .34f, 113, 2.45f, cText);
        if (over && limit > 0 && limit <= SCALE_MAX) {
            float xl = rail.atX(u(limit));
            if (strong) {
                float xv = rail.atX(u(Math.min(measured, 180)));
                if (xv > xl) rect(c, xl, 129, xv - xl, 10, 0, warn, null);
            }
            line(c, xl, 121, xl, 147, 3, strong ? ring : cSub);
        }
        if (!valid) return;
        c.save(); c.translate(X, 134);
        stroke(c, mxTab, mxTok.needleRim, null, 3.8f, Paint.Cap.ROUND);
        fill(c, mxTab, mxTok.needle, null);
        c.restore();
    }

    private void maximScale(Canvas c, int reached) {
        if (reached < 0) return;
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        for (int k = 0; k <= reached && k <= 180; k += 20)
            text(c, num(k), xm(k) + 2, 106, 26, k == reached ? (night ? mxTok.needle : cAcc) : cText, bi, CENTRE, .4f, 1f);
    }

    /** v2.9 Maxim: Drehzahlbogen um die Geschwindigkeit (rpmVis, stetig); andere Designs: nichts. */
    void tach(Canvas c, boolean valid, float r) {
        if (style != CockpitStyle.MAXIM || !valid || r < 0 || Float.isNaN(r)) return;
        float f = Math.max(0f, Math.min(1f, r / 7000f));
        fp.setShader(mxTachSh); fp.setColor(0xFF000000);
        int full = 0;
        while (full < 70 && (full + .90f) / 70f <= f) full++;
        int g = 0;
        for (; (g + 1) * 10 <= full; g++) c.drawPath(mxGroup[g], fp);
        for (int i = g * 10; i < full; i++) c.drawPath(mxSeg[i], fp);
        if (full < 70) {
            float a = (full + .10f) / 70f, b = (full + .90f) / 70f;
            if (f > a) { mxPart.rewind(); maximPoly(mxPart, a, Math.min(b, f), -8, 8); c.drawPath(mxPart, fp); }
        }
        fp.setShader(null);
        Typeface bc = tf[CockpitTypeData.BARLOW_B];
        for (int k = 0; k <= 7 && k / 7f <= f; k++) {
            line(c, mxTip[k][0], mxTip[k][1], mxTip[k][2], mxTip[k][3], 2, cText);
            text(c, num(k), mxDigit[k][0], mxDigit[k][1], 22, cText, bc, CENTRE, .25f, 1f);
        }
        at(f, -17, mxPt); float x0 = mxPt[0], y0 = mxPt[1]; at(f, 15, mxPt); line(c, x0, y0, mxPt[0], mxPt[1], 9, mxTok.needleRim);
        at(f, -16, mxPt); x0 = mxPt[0]; y0 = mxPt[1]; at(f, 14, mxPt); line(c, x0, y0, mxPt[0], mxPt[1], 5, mxTok.needle);
    }

    private void maximRpm(Canvas c, String s, int color) {
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        if (!s.equals(mxRpmS)) { mxRpmS = s; mxRpmW = measure(s, 98, bi, -1); }
        float k = mxRpmW > 213 ? 213 / mxRpmW : 1f;
        text(c, s, 49, 342, 98, color, bi, LEFT, -1, k);
        text(c, "U/min", Math.max(255f, 49 + mxRpmW * k + 11), 340, 25, cSub, tf[CockpitTypeData.BARLOW_B], LEFT, .25f, 1f);
    }

    private void maximTemp(Canvas c, boolean ok, String s) {
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        if (!s.equals(mxTempS)) { mxTempS = s; mxTempW = measure(s, 98, bi, -1); mxDegW = measure("°C", 36, bi, 0); }
        float k = mxTempW > 194 ? 194 / mxTempW : 1f;
        float ux = Math.max(1103f, 982 + mxTempW * k + 12);
        if (ux + mxDegW > 1238 && mxTempW > 0) { k = Math.max(.5f, Math.min(k, (1238 - mxDegW - 12 - 982) / mxTempW)); ux = Math.max(1103f, 982 + mxTempW * k + 12); }
        text(c, s, 982, 342, 98, ok ? cText : cSub, bi, LEFT, -1, k);
        text(c, "°C", ux, 339, 36, cSub, bi, LEFT, 0, 1f);
    }

    private void maximTank(Canvas c, int litres, float frac) {
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        String s = litres >= 0 ? num(litres) : "—";
        if (!s.equals(mxTankS)) { mxTankS = s; mxTankW = measure(s, 58, bi, -.6f); }
        MaximTok m = mxTok;
        text(c, s, 1197, 413, 58, litres >= 0 ? cText : cSub, bi, RIGHT, -.6f, mxTankW > 100 ? 100 / mxTankW : 1f);
        if (frac >= 0) {
            float level = MXV_B - (MXV_B - MXV_T) * Math.min(1f, frac);
            c.save(); c.clipPath(mxVessel);
            c.clipRect(MXV_L, level, MXV_R, MXV_B);
            fill(c, mxVessel, 0, mxLiqSh);
            c.restore();
            c.save(); c.clipPath(mxVessel);
            line(c, MXV_L, level, MXV_R, level, 2.5f, m.line[1]);
            c.restore();
        }
        stroke(c, mxVessel, frac >= 0 ? m.track : m.inactive, null, 2f, Paint.Cap.BUTT);
    }
    private static final float MXV_L = 981, MXV_R = 1229, MXV_T = 428, MXV_B = 484, MXV_SK = 14;

    private void maximLoad(Canvas c, boolean ok, String n, String k, float tq, float maxTq, boolean bar, int schub) {
        Typeface bi = tf[CockpitTypeData.BARLOW_BI];
        int tc = ok ? cText : cSub;
        if (!n.equals(mxNmS)) { mxNmS = n; mxNmW = measure(n, 39, bi, -.4f); }
        if (!k.equals(mxKwS)) { mxKwS = k; mxKwW = measure(k, 39, bi, -.4f); }
        text(c, n, 478, 537, 39, tc, bi, RIGHT, -.4f, mxNmW > 78 ? 78 / mxNmW : 1f);
        text(c, k, 804, 537, 39, tc, bi, RIGHT, -.4f, mxKwW > 50 ? 50 / mxKwW : 1f);
        float end = LZ;
        if (bar && maxTq > 0) end = tq >= 0 ? LZ + (LX + LW - LZ) * Math.min(1f, tq / maxTq) : LZ - (LZ - LX) * Math.min(1f, -tq / 80f);
        if (end > LZ) {
            mx.setScale(end - LZ, 1); mx.postTranslate(LZ, 0); loadShader.setLocalMatrix(mx);
            rect(c, LZ, 521.5f, end - LZ, 9, 0, 0, loadShader);
        } else if (end < LZ) rect(c, end, 521.5f, LZ - end, 9, 0, schub, null);
        line(c, LZ, 516, LZ, 536, 2.4f, cText);
        if (Math.abs(end - LZ) > .5f) line(c, end, 518.5f, end, 533.5f, 3.6f, cText);
    }
}
