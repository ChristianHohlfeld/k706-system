package local.k706.guard;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.io.File;
import java.io.FileInputStream;
import java.lang.ref.WeakReference;
import java.text.SimpleDateFormat;
import java.util.*;

/**
 * K706-Homescreen v2.5 „OEM-Cockpit“ (logischer Raum 1280 x 720, skaliert). Ein selbst gezeichneter
 * Bildschirm im Prozess des Systemdienstes – kein eigener UI-Prozess, keine Bibliotheken.
 *
 *  Kopfzeile   Uhr · Meldungs-/Bonusplatz (Drehmoment) · Batterie + Spannung · WLAN · VPN · GNSS · Modus
 *  oben        Drehzahlband 0–7.000 U/min (Form fest, nur Fuellung + Marke bewegen sich)
 *  links       Tempolimit-Schild (OSM) · Geschwindigkeit
 *  Mitte       Drehzahl + 30-s-Verlauf aus echten Proben
 *  rechts      Aussentemperatur · Tank
 *  unten       Browser · Grokbot · Navigation · Apps   (einzige Kacheln)
 *
 * Animation am Displaytakt (postInvalidateOnAnimation) nur solange sich etwas bewegt; Daten kommen
 * als unveraenderliche Werte aus Car (Empfang/Zeitstempel im Dienst). Keine IO/Binder in onDraw.
 */
public class DashView extends View implements DashSurface {
    private static volatile WeakReference<DashView> live = new WeakReference<>(null);
    private final Painter p;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private boolean shown, sysBarPersistent;
    /** v2.5.15: genau EIN ausstehender verzoegerter Neuzeichenauftrag (vorher stapelten sich postInvalidateDelayed-Ketten). */
    private final Runnable tick = () -> { if (shown) invalidate(); };
    private int sysTop;
    // Messwerte Renderzeit / Frameabstand (Abnahme Punkt 7)
    private final long[] workNs = new long[600], gapNs = new long[600];
    private int workIdx, workCnt, gapIdx, gapCnt;
    private long lastDrawNs;
    static volatile float workP50 = -1, workP95 = -1, workP99 = -1, gapP50 = -1, gapP95 = -1, missedPct = -1;
    static volatile float drawP95Ms = -1, drawMaxMs = -1, fps = -1;
    static volatile long framesDrawn, framesMissed, framesTimed;
    /** v2.6 (Astra-Fix 1): geplanter Zeitpunkt des naechsten Bildes und Zeit des letzten Bildes (System.nanoTime). */
    private volatile long dueNs = Long.MAX_VALUE, lastFrameNs;
    private volatile boolean dataPending;
    private final Runnable dataTick = () -> { dataPending = false; if (shown) invalidate(); };
    static final long VSYNC_NS = 16_666_667L;
    private long fpsT0; private int fpsN;

    public DashView(Context c) {
        super(c);
        p = new Painter(c);
        p.interactive = true;
        live = new WeakReference<>(this);
        setFocusable(true);
    }

    /**
     * Aus dem Car-Thread: neue Messung -> neu zeichnen (nur wenn sichtbar).
     * v2.6 (Astra-Fix 1): vorher postInvalidateOnAnimation je Messung – das umging den adaptiven Bildtakt
     * (FramePacer) und trieb das Cockpit mit jedem CAN-/GPS-Frame an. Jetzt zieht eine Messung das naechste
     * Bild hoechstens bis zum 4. Displaytakt nach dem letzten Bild vor; steht ohnehin frueher ein Bild an,
     * passiert nichts.
     */
    static void dataChanged() {
        DashView v = live.get();
        if (v == null || !v.shown) return;
        long now = System.nanoTime();
        long target = Math.max(now, v.lastFrameNs + 4 * VSYNC_NS - VSYNC_NS / 2);
        if (v.dueNs <= target || v.dataPending) return;
        v.dataPending = true;
        v.dueNs = target;
        v.ui.postDelayed(v.dataTick, Math.max(0, (target - now) / 1_000_000L));
    }

    @Override public void onShown() {
        shown = true;
        p.onShown();
        lastDrawNs = 0;
        invalidate();
    }

    @Override public void onHidden() { shown = false; ui.removeCallbacks(tick); ui.removeCallbacks(dataTick); dataPending = false; p.release(false); p.clearFade(); }

    @Override public View view() { return this; }

    @Override public void setSystemBarPersistent(boolean b) {
        if (b == sysBarPersistent) return;
        sysBarPersistent = b;
        sysTop = b ? Math.max(24, getRootWindowInsets() == null ? 0 : getRootWindowInsets().getStableInsetTop()) : 0;
        invalidate();
    }

    @Override protected void onDraw(Canvas c) {
        long t0 = System.nanoTime();
        long next;
        if (shown && p.mode == Painter.HOME && UpdateToast.dashStart == 0 && p.toastAllowed()) UpdateToast.takePending(getContext());
        try { next = p.draw(c, getWidth(), getHeight(), true, sysBarPersistent ? sysTop : 0); }
        catch (RuntimeException e) {             // Zeichenfehler duerfen den Waechter nie mitreissen
            android.util.Log.e("K706Dash", "draw", e);
            next = 1000;
        }
        long t1 = System.nanoTime();
        // v2.6 (Astra-Fix 3): jedes Intervall messen – auch gestaffelte Bilder (vorher setzte ein gestaffeltes
        // Bild lastDrawNs = 0, seine Abstaende fielen aus der Statistik und reduzierte Raten wurden falsch gemeldet).
        // Verpasst = mehr als einen halben Displaytakt nach dem Displaytakt, auf den das Bild geplant war.
        long planned = dueNs;
        boolean missed = planned != Long.MAX_VALUE && t0 > planned + VSYNC_NS + VSYNC_NS / 2;
        stat(t1 - t0, lastDrawNs != 0 ? t0 - lastDrawNs : -1, missed);
        lastDrawNs = t0; lastFrameNs = t1;
        ui.removeCallbacks(tick);
        ui.removeCallbacks(dataTick); dataPending = false;
        if (!shown) { dueNs = Long.MAX_VALUE; return; }          // ausgeblendet: keine Render-Schleife
        dueNs = next == 0 ? t1 : t1 + next * 1_000_000L;
        if (next == 0) postInvalidateOnAnimation();
        else ui.postDelayed(tick, next);
    }

    private void stat(long work, long gap, boolean missed) {
        workNs[workIdx] = work; workIdx = (workIdx + 1) % workNs.length; if (workCnt < workNs.length) workCnt++;
        if (gap > 0) {
            gapNs[gapIdx] = gap; gapIdx = (gapIdx + 1) % gapNs.length; if (gapCnt < gapNs.length) gapCnt++;
            framesTimed++;
            if (missed) framesMissed++;
        }
        framesDrawn++;
        long now = System.nanoTime();
        if (fpsT0 == 0) fpsT0 = now;
        fpsN++;
        if (now - fpsT0 >= 5_000_000_000L) { fps = fpsN * 1e9f / (now - fpsT0); fpsT0 = now; fpsN = 0; }
        if (framesDrawn % 30 != 0 && workCnt > 30) return;
        long[] s = Arrays.copyOf(workNs, workCnt); Arrays.sort(s);
        workP50 = pct(s, 0.50); workP95 = pct(s, 0.95); workP99 = pct(s, 0.99);
        drawP95Ms = workP95; drawMaxMs = s[s.length - 1] / 1e6f;
        if (gapCnt > 0) {
            long[] g = Arrays.copyOf(gapNs, gapCnt); Arrays.sort(g);
            gapP50 = pct(g, 0.50); gapP95 = pct(g, 0.95);
            missedPct = framesTimed == 0 ? 0 : 100f * framesMissed / framesTimed;
        }
    }

    private static float pct(long[] s, double q) { return s[(int) Math.min(s.length - 1, Math.max(0, Math.ceil(s.length * q) - 1))] / 1e6f; }

    @Override public boolean onTouchEvent(MotionEvent e) {
        float x = p.toLogicalX(e.getX()), y = p.toLogicalY(e.getY());
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                p.down(x, y);
                invalidate();
                return true;
            case MotionEvent.ACTION_MOVE:
                if (p.drag(x, y)) { invalidate(); return true; }
                if (p.pressed >= 0 && p.hitIndex(x, y) != p.pressed) { p.release(false); invalidate(); }
                return true;
            case MotionEvent.ACTION_UP:
                if (p.pressed >= 0 && p.hitIndex(x, y) == p.pressed) { performClick(); p.release(true); }
                else p.release(false);
                invalidate();
                return true;
            case MotionEvent.ACTION_CANCEL:
                p.release(false);
                invalidate();
                return true;
            default:
                return true;
        }
    }

    @Override public boolean performClick() { return super.performClick(); }

    /** Home-Taste (physisch oder Navigationsleiste): immer zurueck aufs Cockpit, Unterseiten/Druck verwerfen. */
    @Override public void goHome() {
        p.mode = Painter.HOME;
        p.pressed = -1;
        p.clearFade();
        invalidate();
    }

    /** Zurueck-Taste: Unterseite schliessen. @return true, wenn etwas geschlossen wurde. */
    @Override public boolean back() {
        if (p.mode == Painter.HOME) return false;
        // v2.5.13: Cockpit-Designs -> Theme-Editor (Entwurf wird verworfen)
        p.mode = p.mode == Painter.DESIGNS ? Painter.THEME
                : p.mode == Painter.DIAG || p.mode == Painter.PICK || p.mode == Painter.THEME ? Painter.SETTINGS : Painter.HOME;
        invalidate();
        return true;
    }

    // ==========================================================================================
    /** Zeichnet den Zustand; auch offscreen nutzbar (Http /dash.png). */
    static final class Painter {
        static final int HOME = 0, APPS = 1, DIAG = 2, SETTINGS = 3, PICK = 4, THEME = 5, DESIGNS = 6, GARAGE = 7, MYDESIGNS = 8;   // GARAGE (v2.7), MYDESIGNS (v2.9): nur nativ

        /** Zentrale, unveraenderliche Palette je Modus (ASTRA v2.5, opak, Alpha FF). */
        static final class Pal {
            final int bg, tile, pressed, toast, text, text2, accent, track, tick, divider, over, hint, crit,
                    histTop, histBot, accent2;
            final boolean night;
            Pal(boolean night, int bg, int tile, int pressed, int toast, int text, int text2, int accent, int track, int tick,
                int divider, int over, int hint, int crit, int histTop, int histBot, int accent2) {
                this.accent2 = accent2;
                this.night = night; this.bg = bg; this.tile = tile; this.pressed = pressed; this.toast = toast; this.text = text;
                this.text2 = text2; this.accent = accent; this.track = track; this.tick = tick; this.divider = divider;
                this.over = over; this.hint = hint; this.crit = crit; this.histTop = histTop; this.histBot = histBot;
            }
        }
        // v2.5.1: CRT-Phosphorgruen nur fuer Drehzahlband, Live-Kurve, Tankfuellung, aktive Regler, Touch-Feedback
        static final Pal NIGHT = new Pal(true, 0xFF20272B, 0xFF2D363B, 0xFF294536, 0xFF334247, 0xFFF6F8F9, 0xFFC0C9CD,
                0xFF69FF76, 0xFF4B595F, 0xFFA4B3B9, 0xFF435157, 0xFFFFE3C0, 0xFFFFC16B, 0xFFFF8686, 0x7069FF76, 0x0069FF76, 0xFF3BD95A);
        static final Pal DAY = new Pal(false, 0xFFEBEFF0, 0xFFFFFFFF, 0xFFD6EBDD, 0xFFFFFFFF, 0xFF142025, 0xFF45575E,
                0xFF087438, 0xFFB8C6C9, 0xFF5D747A, 0xFFC4D0D3, 0xFF462C1B, 0xFF9B4800, 0xFFB32624, 0x70087438, 0x00087438, 0xFF168348);
        static final int SIGN_RING = 0xFFD53339, SIGN_IN = 0xFFFFFFFF, SIGN_NUM = 0xFF14181B;
        /** v2.6.4: gruener Ring ums Schild, solange das gemessene Tempo das Limit einhaelt [0 Nacht, 1 Tag]. */
        static final int[] OK_RING = {0xFF30D158, 0xFF248A3D};
        // v2.5.13 Cockpit-Designs (Astra, Spezifikation 4.3): je Design und Licht eine feste, flache UI-Palette.
        // over/hint/crit aus den Grundpaletten. Index [Design 1..3][0 Tag, 1 Nacht] – nicht die Modus-IDs.
        private static Pal preset(boolean n, int bg, int tile, int pressed, int toast, int text, int text2, int accent, int track,
                                  int tick, int divider, int histTop, int histBot, int accent2) {
            Pal b = n ? NIGHT : DAY;
            return new Pal(n, bg, tile, pressed, toast, text, text2, accent, track, tick, divider, b.over, b.hint, b.crit, histTop, histBot, accent2);
        }
        static final Pal[][] PRESET = {
                null,
                {preset(false, 0xFFF1EDF8, 0xFFFFFFFF, 0xFFE9D9CF, 0xFFFFFCFF, 0xFF241D38, 0xFF534964, 0xFF8B4F2C, 0xFFCBC1D8, 0xFF77558F, 0xFFAF9FB9, 0x55A565D2, 0x00A565D2, 0xFF6850BB),
                 preset(true, 0xFF101020, 0xFF25203B, 0xFF473952, 0xFF312947, 0xFFFCF8FC, 0xFFCBC3D9, 0xFFFFD6A8, 0xFF4B425E, 0xFFBFA9D7, 0xFF565067, 0x55CA93F3, 0x00C391E9, 0xFF9786EE)},
                {preset(false, 0xFFF1F2F1, 0xFFFFFFFF, 0xFFF1E2CA, 0xFFFFFFFF, 0xFF15191F, 0xFF46515B, 0xFF985600, 0xFFB7C1C9, 0xFF596675, 0xFF9FA9B1, 0x60D59013, 0x02D59013, 0xFFE99900),
                 preset(true, 0xFF101216, 0xFF1B1F25, 0xFF3C3420, 0xFF272D34, 0xFFF7F9FA, 0xFFB4BCC6, 0xFFFFD128, 0xFF333A41, 0xFF848B92, 0xFF38404A, 0x60FFCD21, 0x02FFCD21, 0xFFFFE555)},
                {preset(false, 0xFFF1F1E9, 0xFFFFFFFF, 0xFFD9EDE5, 0xFFFFFFFF, 0xFF122D30, 0xFF4A6263, 0xFF007D71, 0xFFBCCFC9, 0xFF667F7B, 0xFFAEBDB8, 0x60189D85, 0x02189D85, 0xFF29AA88),
                 preset(true, 0xFF101E20, 0xFF1C3434, 0xFF284B46, 0xFF223F3E, 0xFFF0F9F6, 0xFFB0CBC5, 0xFF65DEC3, 0xFF36504C, 0xFF91B4AC, 0xFF39554E, 0x604DCEB9, 0x024DCEB9, 0xFF7DFAD3)},
                // v2.9 Maxim (Astra, Racing HUD Rev. 02, Maxim-Tokens.json)
                {preset(false, 0xFFF5F1F1, 0xFFFFFFFF, 0xFFF0D8DD, 0xFFFFF9FA, 0xFF220E18, 0xFF503240, 0xFFAA0032, 0xFFC9B6BF, 0xFF7E5F6F, 0xFFC09DA9, 0x64BB1646, 0x02BB1646, 0xFF7A1530),
                 preset(true, 0xFF100B12, 0xFF4D1821, 0xFF78253B, 0xFF400F20, 0xFFFFFCF8, 0xFFE4D6DF, 0xFFFF5373, 0xFF57323F, 0xFFBC99A9, 0xFF653146, 0x8AFF305B, 0x04FF305B, 0xFFFF93A0)}};
        static final int BG = NIGHT.bg;
        static final String[] THEME_NAMES = {"Auto", "Hell", "Dunkel"};

        // Feste Geometrie (Spec Abschnitt 3 / 8)
        static final float[][] TILES = {{40, 572, 328, 672}, {344, 572, 632, 672}, {648, 572, 936, 672}, {952, 572, 1240, 672}};
        static final String[] TILE_LABEL = {"Browser", "Grokbot", "YouTube", "Apps"};
        static final String[] TARGET_KEY = {"tgt_browser", "tgt_grok", "tgt_youtube"};
        static final String YOUTUBE = "com.google.android.youtube";
        static final String GROK = "ai.x.grok.bot", NAV_FALLBACK = "com.google.android.apps.maps";

        final Context ctx;
        final PackageManager pm;
        final SharedPreferences prefs;
        final Paint big = new Paint(Paint.ANTI_ALIAS_FLAG), txt = new Paint(Paint.ANTI_ALIAS_FLAG),
                fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG),
                histFill = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Typeface regular, bold, medium;
        final SimpleDateFormat clock = new SimpleDateFormat("HH:mm", Locale.GERMANY);
        float k = 1, ox, oy, ly0;
        boolean interactive;
        int mode = HOME, page, pickSlot;
        Pal t = NIGHT;
        private Pal shaderFor;

        // Drehzahlband
        private final Path band = new Path();
        private final RectF r = new RectF();
        private final long[] hT = new long[512];
        private final float[] hV = new float[512];
        // Animationszustand
        private long rpmSampleT = -1, rpmAnimStart; private float rpmFrom = -1, rpmTo = -1, rpmVis = -1, rpmDur = 180;
        private int rpmSession = -1;
        private int spShown = Integer.MIN_VALUE; private String spText = ""; private long spChange; private boolean[] spChanged = new boolean[4];
        private float tankFrom = -1, tankTo = -1, tankVis = -1; private long tankAnim;
        private float tqVis, kwVis, maxTq = 160f; private long tqT;
        // Kacheln: gedrueckt / Rueckblenden
        int pressed = -1; private int fadeTile = -1; private long fadeStart;
        // Touchflaechen der aktuellen Ansicht (logische Koordinaten) -> Aktion
        private final List<float[]> hitBox = new ArrayList<>();
        private final List<Runnable> hitAct = new ArrayList<>();
        // Ziele / Apps (aufgeloest ausserhalb onDraw)
        final String[] target = new String[3];
        volatile List<ResolveInfo> apps;
        final Map<String, Drawable> icons = new HashMap<>();
        final Map<String, String> labels = new HashMap<>();
        String versionText = "";
        private String updateStatus = "";

        Painter(Context c) {
            ctx = c.getApplicationContext();
            pm = ctx.getPackageManager();
            prefs = Prefs.get(ctx);
            regular = Typeface.create("sans-serif", Typeface.NORMAL);
            bold = Typeface.create("sans-serif", Typeface.BOLD);
            medium = Typeface.create("sans-serif-medium", Typeface.NORMAL);
            big.setTypeface(bold);
            big.setFontFeatureSettings("tnum");
            txt.setTypeface(regular);
            txt.setFontFeatureSettings("tnum");
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            buildBand();
            try {
                PackageInfo pi = pm.getPackageInfo(ctx.getPackageName(), 0);
                String vn = pi.versionName == null ? BuildInfo.VERSION : pi.versionName.trim();
                while (vn.startsWith("v") || vn.startsWith("V")) vn = vn.substring(1);
                versionText = "v" + vn;
            } catch (Exception e) { versionText = "v" + BuildInfo.VERSION; }
            resolveTargets();
        }

        void onShown() { resolveTargets(); }

        // ------------------------------------------------------------------ Thema
        static int themeChoice(SharedPreferences p) { return p.getInt("theme", 0); }

        /** Auto folgt dem Android-Nachtmodus (Konfiguration, kein Binder); manuell Hell/Dunkel. */
        // v2.5.5 Theme-Editor: Akzentfarbe waehlbar (Prefs "accent"); Warnfarben/Text/Flaechen bleiben.
        // v2.5.7: Bernstein -> Apple "Cosmic Orange" (iPhone 17 Pro) #F77E2D, neu "Burgunder" (iPhone 18 Pro) #4D1821,
        // beide exakt aus Apples Farbfeldern (store swatch); dazu "Eigene" mit Farbwaehler (Prefs "accent_custom").
        static final String[] ACCENT_NAMES = {"CRT-Grün", "Türkis", "Cosmic Orange", "Blau", "Magenta", "Neutral", "Burgunder", "Eigene"};
        static final int CUSTOM = 7, ORANGE_17 = 0xFFF77E2D, BURGUNDY_18 = 0xFF4D1821;
        static final int[][] ACCENTS = {   // Nacht: Akzent, Akzent 2, gedrueckt | Tag: Akzent, Akzent 2, gedrueckt
                {0xFF69FF76, 0xFF3BD95A, 0xFF294536, 0xFF087438, 0xFF168348, 0xFFD6EBDD},
                {0xFF80CBC4, 0xFF4DB6AC, 0xFF3E5054, 0xFF006F69, 0xFF00897B, 0xFFD2E7E5},
                {ORANGE_17, 0xFFD9661A, 0xFF4A3020, ORANGE_17, 0xFFD9661A, 0xFFFBE0CC},
                {0xFF64B5F6, 0xFF42A5F5, 0xFF2A3F55, 0xFF0B5FA5, 0xFF1976D2, 0xFFD3E3F3},
                {0xFFF48FB1, 0xFFEC6A9A, 0xFF4A2F3B, 0xFFA0285A, 0xFFC2185B, 0xFFF3D6E1},
                {0xFFE8EEF0, 0xFFB0BEC5, 0xFF3E4A50, 0xFF142025, 0xFF37474F, 0xFFD5DDE0},
                // Burgunder: Tag exakt #4D1821; Nacht als Fuellung/gedrueckt exakt, Linienakzent als hellere Tonung
                // desselben Farbtons (exakt #4D1821 waere auf dunklem Grund nicht sichtbar).
                {0xFFC24A60, 0xFF9E3247, BURGUNDY_18, BURGUNDY_18, 0xFF6E2632, 0xFFEBD3D7},
                null};   // CUSTOM: zur Laufzeit aus Prefs
        // v2.5.6 Theme-Editor: Flaechenfarben (Prefs "surface") je Modus: Hintergrund, Kachel, Toast, Bandspur, Trenner.
        static final String[][] SURFACE_NAMES = {{"Graphit", "Schwarz", "Marine", "Burgunder"}, {"Standard", "Warm", "Kühl", "Rosé"}};
        static final int[][][] SURFACES = {
                {{0xFF20272B, 0xFF2D363B, 0xFF334247, 0xFF4B595F, 0xFF435157},
                 {0xFF000000, 0xFF15191C, 0xFF22292D, 0xFF333B40, 0xFF2A3236},
                 {0xFF121A24, 0xFF1E2835, 0xFF2A3747, 0xFF3A4859, 0xFF2E3B4A},
                 {0xFF1C0C10, BURGUNDY_18, 0xFF5C2430, 0xFF5E3038, 0xFF4A2229}},
                {{0xFFEBEFF0, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFB8C6C9, 0xFFC4D0D3},
                 {0xFFF1ECE3, 0xFFFFFCF6, 0xFFFFFCF6, 0xFFCBC1B2, 0xFFD6CDBF},
                 {0xFFE3EAF0, 0xFFF8FBFD, 0xFFF8FBFD, 0xFFB3C3D0, 0xFFC0CEDA},
                 {0xFFF4ECED, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFCDB8BC, 0xFFD9C6CA}}};
        static final int NSURF = 4, DEFAULT_CUSTOM = 0xFF4FC3F7;
        // v2.5.10 Ueberschreitung: eigene Warnfarbe (unabhaengig vom Akzent) + Toleranz, im Theme-Editor waehlbar
        static final String[] OVER_NAMES = {"Rot", "Gelb", "Magenta"};
        static final int[][] OVER_COLORS = {{0xFFFF453A, 0xFFD70015}, {0xFFFFD60A, 0xFF9A7400}, {0xFFFF2D92, 0xFFC2006B}};
        int overColor() { int i = prefs.getInt("over_color", 0); return OVER_COLORS[i < 0 || i > 2 ? 0 : i][t.night ? 0 : 1]; }
        /** v2.5.12: strikte Warnregel ohne Toleranz (alter Wert "over_tol" wird ignoriert). Schild: 0 = immer (Standard), 1 = nur bei Ueberschreitung. */
        boolean signOnlyOver() { return prefs.getInt("limit_sign", 0) == 1; }
        /** v2.5.11: Darstellungsstaerke der Ueberschreitung – 0 = dezent (Standard), 1 = deutlich (wie 2.5.10). */
        boolean overStrong() { return prefs.getInt("over_style", 0) == 1; }
        int okColor() { return OK_RING[t.night ? 0 : 1]; }
        /**
         * v2.6.4: Limit eingehalten = frischer Messwert, freigegebenes Limit (dasselbe, das das Schild zeigt) und
         * Tempo <= Limit. Kein eigener Warnfilter: nur aus demselben LimitGate-Frame wie die Warnung.
         */
        static boolean limitKept(LimitGate.Frame fr, int signLimit) {
            return !fr.warning && fr.speed != LimitGate.MISSING && fr.limit > 0 && fr.limit == signLimit && fr.speed <= fr.limit;
        }
        static int accentColor(int idx, boolean night, int custom) {
            return idx == CUSTOM ? custom | 0xFF000000 : ACCENTS[idx][night ? 0 : 3];
        }
        private static final Pal[] DERIVED = new Pal[ACCENTS.length * NSURF * 2];
        private static Pal customPal; private static long customKey = -1;

        static int[] customAccent(int col, boolean night) {
            float[] hsv = new float[3]; Color.colorToHSV(col, hsv);
            float[] d = {hsv[0], hsv[1], hsv[2] * 0.82f};
            int acc2 = Color.HSVToColor(d);
            int pr = night ? mix(col, 0xFF20272B, 0.28f) : mix(col, 0xFFFFFFFF, 0.22f);
            return new int[]{col | 0xFF000000, acc2, pr};
        }

        static int mix(int a, int b, float wa) {
            int r = Math.round(Color.red(a) * wa + Color.red(b) * (1 - wa)), g = Math.round(Color.green(a) * wa + Color.green(b) * (1 - wa)),
                    bl = Math.round(Color.blue(a) * wa + Color.blue(b) * (1 - wa));
            return Color.rgb(r, g, bl);
        }

        static Pal withAccent(Pal b, int idx) { return derive(b, idx, 0, 0); }

        static Pal derive(Pal b, int idx, int surf, int custom) {
            if (idx < 0 || idx >= ACCENTS.length) idx = 0;
            if (surf < 0 || surf >= NSURF) surf = 0;
            if (idx == 0 && surf == 0) return b;
            int acc, acc2, pr;
            int[] f = SURFACES[b.night ? 0 : 1][surf];
            if (idx == CUSTOM) {
                long key = ((long) custom & 0xFFFFFFFFL) << 8 | surf << 1 | (b.night ? 1 : 0);
                if (customPal != null && customKey == key) return customPal;
                int[] a = customAccent(custom, b.night);
                acc = a[0]; acc2 = a[1]; pr = a[2];
                customKey = key;
                return customPal = new Pal(b.night, f[0], f[1], pr, f[2], b.text, b.text2, acc, f[3], b.tick, f[4],
                        b.over, b.hint, b.crit, (acc & 0x00FFFFFF) | 0x70000000, acc & 0x00FFFFFF, acc2);
            }
            int k = (idx * NSURF + surf) * 2 + (b.night ? 0 : 1);
            if (DERIVED[k] != null) return DERIVED[k];
            int[] a = ACCENTS[idx]; int o = b.night ? 0 : 3;
            acc = a[o]; acc2 = a[o + 1]; pr = a[o + 2];
            return DERIVED[k] = new Pal(b.night, f[0], f[1], pr, f[2], b.text, b.text2, acc, f[3], b.tick, f[4],
                    b.over, b.hint, b.crit, (acc & 0x00FFFFFF) | 0x70000000, acc & 0x00FFFFFF, acc2);
        }

        /** v2.5.13: zentraler Resolver – Helligkeit aus basePalette, dann genau ein Slot (cockpit_day / cockpit_night). */
        static Pal palette(Context c) {
            SharedPreferences p = Prefs.get(c);
            Pal base = basePalette(c);
            int st = styleFor(p, base.night);
            return st == CockpitStyle.CUSTOM ? derive(base, p.getInt("accent", 0), p.getInt("surface", 0), p.getInt("accent_custom", DEFAULT_CUSTOM))
                    : PRESET[st][base.night ? 1 : 0];
        }

        /** Gespeicherte Design-ID eines Slots; fehlend, ungueltig oder falscher Typ -> 0 Eigen (nur dieser Slot). Schreibt nie. */
        static int slotId(SharedPreferences p, String key) {
            try { return CockpitStyle.sanitize(p.getInt(key, CockpitStyle.CUSTOM)); }
            catch (ClassCastException e) { return CockpitStyle.CUSTOM; }
        }

        static int styleFor(SharedPreferences p, boolean night) {
            return CockpitStyle.resolve(night, slotId(p, CockpitStyle.DAY_KEY), slotId(p, CockpitStyle.NIGHT_KEY));
        }

        static Pal basePalette(Context c) {
            int ch = themeChoice(Prefs.get(c));
            if (ch == 1) return DAY;
            if (ch == 2) return NIGHT;
            Configuration cf = c.getApplicationContext().getResources().getConfiguration();
            return (cf.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_NO ? DAY : NIGHT;
        }

        // ------------------------------------------------------------------ Geometrie Drehzahlband
        static float bx(float t) { return 52f + 1176f * t; }
        static float by(float t) { return 152f + 146f * (float) Math.pow(Math.max(0f, 1f - t / 0.52f), 2.8); }
        /** v2.5.7: Band zeigt km/h. Skala beschriftet bis 160, darueber ein weiteres Segment 160–180 als Ueberlaufzone. */
        static final float BAND_MAX = 180f, BAND_LABEL_MAX = 160f;
        static float unit(float kmh) { return Math.max(0f, Math.min(1f, kmh / BAND_MAX)); }

        private void buildBand() {
            band.reset();
            for (int i = 0; i <= 224; i++) {
                float tt = i / 224f;
                if (i == 0) band.moveTo(bx(tt), by(tt) - 9); else band.lineTo(bx(tt), by(tt) - 9);
            }
            for (int i = 224; i >= 0; i--) { float tt = i / 224f; band.lineTo(bx(tt), by(tt) + 9); }
            band.close();
        }

        // ------------------------------------------------------------------ Transformation
        float toLogicalX(float sx) { return (sx - ox) / k; }
        float toLogicalY(float sy) { return (sy - oy) / k + ly0; }

        /**
         * @param sysTop  >0: QF-Systemleiste dauerhaft sichtbar -> eigene Kopfzeile unterdruecken, Rest darunter einpassen
         * @return 0 = naechstes Bild am Displaytakt, sonst Verzoegerung in ms bis zum naechsten noetigen Bild
         */
        /** Nur Offscreen-Vorschau (Http /dash.png?theme=day): erzwungene Palette. */
        Pal forced;
        /** Nur Offscreen-Vorschau (/dash.png?limit=NN): Schild erzwingen, um die Ueberschreitungsdarstellung zu pruefen. */
        int previewLimit;

        /** v2.5.13: wirksames Design dieses Bildes (0 Eigen, 1..3 Preset) – genau einmal je Bild aufgeloest. */
        int style = CockpitStyle.CUSTOM;
        private int gestureKey = Integer.MIN_VALUE;

        long draw(Canvas c, int w, int h, boolean animate, int sysTop) {
            // Eine Aufloesung je Bild: Helligkeit (forced hat Vorrang), dann Slot, dann Palette. Keine Prefs-Schreibvorgaenge.
            Pal base = forced != null ? forced : basePalette(ctx);
            style = styleFor(prefs, base.night);
            t = style == CockpitStyle.CUSTOM
                    ? (forced != null ? forced : derive(base, prefs.getInt("accent", 0), prefs.getInt("surface", 0), prefs.getInt("accent_custom", DEFAULT_CUSTOM)))
                    : PRESET[style][base.night ? 1 : 0];
            boolean headless = sysTop > 0;
            // Wechsel von Seite, Inset oder Helligkeit waehrend einer Geste: Druck verwerfen, keine Aktion aus alter Geometrie
            int gk = mode * 4 + (headless ? 2 : 0) + (t.night ? 1 : 0);
            if (gk != gestureKey) {
                if (gestureKey != Integer.MIN_VALUE && (pressed >= 0 || dragSlider >= 0)) release(false);
                if (gestureKey != Integer.MIN_VALUE) clearFade();
                gestureKey = gk;
            }
            if (mode != DESIGNS && thumbs != null) releaseThumbs();
            ly0 = headless ? 80 : 0;
            float availH = h - sysTop, logH = 720 - ly0;
            k = Math.min(w / 1280f, availH / logH);
            ox = (w - 1280 * k) / 2; oy = sysTop + (availH - logH * k) / 2;
            // v2.5.15: Grundfarbe nur, wenn der opake Vollbild-Layer die Flaeche nicht ohnehin deckt (spart eine
            // komplette Vollbild-Fuellung je Bild). Ohne Layer, mit Systemleiste oder Randstreifen wie bisher.
            boolean covered = animate && mode == HOME && !headless && ox <= 0.5f && oy <= 0.5f
                    && ox + 1280 * k >= w - 0.5f && oy + 720 * k >= h - 0.5f
                    && (style == CockpitStyle.CUSTOM ? staticLayer != null && layerPal == t
                        : psStatic != null && psKey == presetKey(style, t.night));
            if (!covered) c.drawColor(t.bg);
            paceMoving = false; pacePx = 0; paceSteps = 0;
            c.save();
            c.translate(ox, oy);
            c.scale(k, k);
            c.translate(0, -ly0);
            hitBox.clear(); hitAct.clear();
            long now = SystemClock.uptimeMillis();
            long next = 1000 - System.currentTimeMillis() % 1000 + 5;   // Uhr / Gueltigkeiten
            boolean anim = false;
            if (mode == HOME && style != CockpitStyle.CUSTOM) {
                anim |= presetHome(c, now, animate, headless);
                next = Math.min(next, presetNext);
            } else if (mode == HOME) {
                if (psStatic != null || ck != null || psWanted != -1) { psStatic = null; psAccent = null; psKey = -1; psWanted = -1; psBuild++; ck = null; }
                if (animate) { ensureLayers(); c.drawBitmap(staticLayer, 0, 0, null); }
                else drawStatic(c);
                if (!headless) anim |= header(c, now);
                // v2.5.12: Tempowarnung genau einmal je Bild lesen und an Bogen, Zahl und Schild weiterreichen
                long nowE = SystemClock.elapsedRealtime();
                LimitWarn.State ls = limitState(nowE);
                anim |= rpmBand(c, now, animate, ls);
                anim |= speed(c, now, animate, ls);
                if (ls.until > nowE) next = Math.min(next, ls.until - nowE + 5);   // Ablauf ohne Callback neu zeichnen
                anim |= load(c, now, animate);
                boolean histLive = history(c);
                // Verlauf: 364 px / 30 s -> genau 1 px je 82 ms; gleichmaessig ohne Dauer-60-fps
                if (histLive) next = Math.min(next, HIST_STEP_MS - SystemClock.elapsedRealtime() % HIST_STEP_MS + 1);
                anim |= right(c, now, animate);
                anim |= tiles(c, now);
            } else {
                fadeTile = -1;      // v2.5.13: Rueckblende einer HOME-Kachel endet mit dem Seitenwechsel (kein Dauer-Animationszweig)
                if (!headless && mode != DESIGNS) header(c, now);
                if (mode == APPS || mode == PICK) appGrid(c, now);
                else if (mode == SETTINGS) settings(c);
                else if (mode == THEME) themeEditor(c);
                else if (mode == DESIGNS) designs(c, headless);
                else diag(c);
                anim |= pressed >= 0;
            }
            if (mode == HOME && !headless) {   // v2.9 Tuerstatus (Astra Rev. 2): Endlage, Ablauf der 10-s-Frist neu zeichnen
                DoorSignal ds = DoorSignal.read(Car.doors, Car.lastDoors, Car.lastDoor24, SystemClock.elapsedRealtime());
                doorGlyph.draw(c, t.text, t.text2, t.bg, t.hint, ds.open, ds.stale());
                if (ds.nextMs > 0) next = Math.min(next, ds.nextMs + 1);
            }
            c.restore();
            if (anim && animate) return 0;
            // v2.5.15: Messwert-Bewegung (Live-Interpolation, Last, Schwappen) im bewegungsabhaengigen Takt
            if (paceMoving && animate) next = Math.min(next, FramePacer.delay(pacePx, paceSteps));
            return next;
        }

        /** v2.5.15: Bewegung dieses Bildes fuer den Bildtakt (siehe FramePacer). */
        private boolean paceMoving;
        private float pacePx, paceSteps;
        /** Groesste Bandbewegung je km/h (Eigen 6,5 px, Designs bis ~7 px); Drehzahlzahl springt in 10er-Stufen. */
        static final float PX_PER_KMH = 7f, RPM_STEP = 10f;
        static final float MAXIM_PX_PER_RPM = (float) (178.0 * Math.PI / 180.0 * 244.0 / 7000.0);   // ~0.1083 px je U/min

        private void pace(float pxPerMs, float stepsPerMs) {
            paceMoving = true;
            if (pxPerMs > pacePx) pacePx = pxPerMs;
            if (stepsPerMs > paceSteps) paceSteps = stepsPerMs;
        }

        /** Live-Signal: bewegt es sich, mit seiner sichtbaren Rate takten (statt pauschal 60 Bilder/s). */
        private void paceLive(Live.Track tr, long nowE, float pxPerUnit, float stepsPerUnit) {
            if (!tr.moving(nowE)) return;
            float r = tr.rate(nowE);
            pace(r * pxPerUnit, r * stepsPerUnit);
        }

        // ------------------------------------------------------------------ Kopfzeile
        private boolean header(Canvas c, long now) {
            txt.setLetterSpacing(0);
            txt.setTypeface(bold); txt.setColor(t.text); txt.setTextSize(32); txt.setTextAlign(Paint.Align.LEFT);
            long min = System.currentTimeMillis() / 60_000;
            if (min != clockMin) { clockText = clock.format(new Date()); clockMin = min; }
            c.drawText(clockText, 40, 53, txt);
            txt.setTypeface(regular);
            boolean anim = false;
            if (mode == HOME) anim = slot(c, now);
            else {
                // Unterseiten: Zurueckflaeche [24, 8, 96, 80) + Titel x112 y54
            }
            // Batterie + Spannung
            float v = Car.displayVolt();
            int vc = v > 0 && (v < 11.8f || v > 15.0f) ? t.hint : t.text;
            battery(c, 920, 42, vc);
            txt.setTextSize(25); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(v > 0 ? vc : t.text2);
            c.drawText(v > 0 ? voltText(v) : "— V", 1021, 51, txt);
            // WLAN / VPN / GNSS / Modus
            parseStatus();
            boolean gnssOk = Car.fixFresh(5_000);
            wifi(c, 1057, 42, stWifi || stPaused ? t.text : t.track);
            lock(c, 1110, 42, stVpn ? t.text : t.track);
            gnss(c, 1164, 42, gnssOk ? t.text : t.track);
            modeIcon(c, 1216, 42, t.text);
            hit(880, 0, 1280, 80, () -> mode = mode == SETTINGS ? HOME : SETTINGS);
            return anim;
        }

        // v2.5.15: Waechterstatus nur bei neuem Text auswerten (vorher drei String-Suchen je Bild)
        private String stFor; private boolean stPaused, stWifi, stVpn;
        private void parseStatus() {
            String g = GuardService.status();
            if (g == stFor) return;
            stFor = g;
            stPaused = g.startsWith("Pause");
            stWifi = g.contains("WLAN: verbunden") || g.contains("eigener Hotspot");
            stVpn = g.contains("Tailscale: an");
        }

        // v2.5.15: Texte nur bei Wertaenderung formatieren (String.format je Bild erzeugte Formatter-Muell)
        private int voltKey = Integer.MIN_VALUE, rpmKey = Integer.MIN_VALUE, tempKey = Integer.MIN_VALUE, fuelKey = Integer.MIN_VALUE;
        private String voltStr = "", rpmStr = "", tempStr = "", fuelStr = "";
        private String voltText(float v) {
            int key = Math.round(v * 10);
            if (key != voltKey) { voltKey = key; voltStr = fmt1(key / 10f) + " V"; }
            return voltStr;
        }

        /** Gemeinsamer Platz [464, 14, 816, 70): kritisch > Update-Hinweis > Hinweis > Bonus (Drehmoment / GPS-Kurs). */
        private boolean slot(Canvas c, long now) {
            List<String> crit = slotCrit, hint = slotHint;      // v2.5.15: wiederverwendet statt 2 Listen je Bild
            crit.clear(); hint.clear();
            if (Car.g3() && Car.oilWarn) crit.add("Öldruck");
            if (Car.g3() && Car.battWarn) crit.add("Ladekontrolle");
            if (Car.mcuReverse == 1) hint.add("Rückwärtsgang");
            // v2.9: offene Tueren/Klappen zeigt das Symbol links vom VW-Zeichen (DoorGlyph), nicht mehr das Meldungsfeld
            if (Car.g1() && Car.handbrake) hint.add("Handbremse");
            // v2.8: Gurt je Sitz (Beifahrer nur mit Zuordnung k706_beifahrer und nicht freiem Sitz)
            boolean drv = Car.g1() && Car.belt, pas = Kombi.passengerWarn(Car.passengerBelt(), Car.passengerSeat());
            if (drv && pas) hint.add("Gurt Fahrer + Beifahrer");
            else if (drv) hint.add("Gurt Fahrer");
            else if (pas) hint.add("Gurt Beifahrer");
            // Wischwasser: bewusst KEINE Anzeige auf HOME (Rohsignal bleibt in der Diagnose)
            float a = UpdateToast.alpha(now);
            // v2.5.8 Herstelleremblem: blendet bei temporaeren Statusmeldungen sanft aus und danach wieder ein
            boolean busy = !crit.isEmpty() || a >= 0 || !hint.isEmpty();
            boolean fading = logo(c, now, busy ? 0f : 1f);
            if (!crit.isEmpty()) { pill(c, crit, t.crit, 1); return fading; }
            if (a >= 0) { toast(c, a); return true; }
            if (!hint.isEmpty()) { pill(c, hint, t.hint, 1); return fading; }
            bonus(c);
            return fading;
        }

        private final List<String> slotCrit = new ArrayList<>(4), slotHint = new ArrayList<>(8);

        // ------------------------------------------------------------------ VW-Emblem (Astra, Neugestaltung v2.5.12)
        // VwEmblem: flaches Abzeichen 48 x 48 um (640, 42), Nacht #F6F8F9 @80 %, Tag #142025 @70 %; immer monochrom,
        // kein Chrom/Schatten/Glow/Hintergrund, keine Animation ausser sanftem Ausblenden bei Statusmeldungen.
        private final VwEmblem emblem = new VwEmblem();
        private float logoVis = -1; private long logoT;

        static boolean logoOn(SharedPreferences p) { return p.getBoolean("oem_logo", true); }

        private boolean logo(Canvas c, long now, float target) {
            if (!logoOn(prefs)) { logoVis = -1; return false; }
            if (logoVis < 0) { logoVis = target; logoT = now; }
            float dt = Math.max(0, Math.min(100, now - logoT)); logoT = now;
            float step = dt / 220f;
            if (logoVis < target) logoVis = Math.min(target, logoVis + step); else if (logoVis > target) logoVis = Math.max(target, logoVis - step);
            if (logoVis > 0.001f) emblem.draw(c, t.night, logoVis);
            return logoVis != target;
        }

        private void pill(Canvas c, List<String> s, int color, float alpha) {
            fill.setColor(t.toast);
            c.drawRoundRect(464, 14, 816, 70, 28, 28, fill);
            txt.setTypeface(bold); txt.setTextSize(22); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(color);
            String m = s.get(0) + (s.size() > 1 ? "  · +" + (s.size() - 1) : "");
            c.drawText(cut(m, 320), 640, 50, txt);
            txt.setTypeface(regular);
        }

        private void toast(Canvas c, float a) {
            int al = Math.round(255 * a);
            fill.setColor(t.toast); fill.setAlpha(al);
            c.drawRoundRect(464, 14, 816, 70, 28, 28, fill);
            fill.setAlpha(255);
            stroke.setColor(t.text); stroke.setAlpha(al); stroke.setStrokeWidth(3.2f);
            // Haken 25 px um (504, 42)
            c.drawLine(493, 43, 501, 51, stroke);
            c.drawLine(501, 51, 516, 34, stroke);
            stroke.setAlpha(255);
            txt.setTextSize(22); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text); txt.setAlpha(al);
            c.drawText(cut(UpdateToast.dashText, 280), 658, 50, txt);
            txt.setAlpha(255);
        }

        /** Bonus: ruhiger GPS-Kurs (v2.5.4: Drehmoment/Leistung sitzt jetzt als Lastanzeige unter dem Tempo). */
        private void bonus(Canvas c) {
            // GPS-Kurs nur bei hasBearing, Fix <= 2 s, >= 10 km/h, Kursgenauigkeit <= 20 Grad
            boolean course = Car.fixFresh(2_000) && Car.gpsBearing >= 0 && Car.gpsSpeed >= 10 && Car.gpsBearingAcc >= 0 && Car.gpsBearingAcc <= 20;
            if (mode == HOME && style != CockpitStyle.CUSTOM && ck != null) {   // v2.5.13: Presets zeigen den Kurs links
                if (course) ck.course(c, Car.gpsBearing);
                return;
            }
            if (course) {
                String[] dirs = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
                int b = Math.round(Car.gpsBearing) % 360;
                txt.setTextAlign(Paint.Align.CENTER); txt.setTextSize(24); txt.setColor(t.text2);
                // v2.5.8: Mitte gehoert dem Emblem; Kurs rechts daneben (bei ausgeschaltetem Logo weiter mittig)
                c.drawText(dirs[Math.round(b / 45f) % 8] + " " + b + "°", logoOn(prefs) ? 770 : 640, 50, txt);
            }
        }
        private final DoorGlyph doorGlyph = new DoorGlyph();

        boolean toastAllowed() {
            if (Car.mcuReverse == 1) return false;
            if (Car.g3() && (Car.oilWarn || Car.battWarn)) return false;
            return !(Car.g2show() && Car.speed > 5);       // Fahrt (CAN-Tempo): nachholen
        }

        // ------------------------------------------------------------------ statische Ebene
        private Bitmap staticLayer, accentLayer;
        private Pal layerPal;

        /** Statische Teile einmal je Thema in Bitmaps: spart Pfad-Tessellierung und Text in jedem Bild. */
        private void ensureLayers() {
            if (staticLayer != null && layerPal == t) return;
            if (staticLayer == null) {
                staticLayer = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
                accentLayer = Bitmap.createBitmap(1280, 320, Bitmap.Config.ARGB_8888);
            }
            staticLayer.setHasAlpha(true);
            staticLayer.eraseColor(t.bg);
            drawStatic(new Canvas(staticLayer));
            staticLayer.setHasAlpha((t.bg >>> 24) != 0xFF);   // v2.5.15: opak -> ohne Mischen zeichnen
            accentLayer.eraseColor(0);
            Canvas a = new Canvas(accentLayer);
            fill.setColor(t.accent);
            a.drawPath(band, fill);
            separators(a);
            layerPal = t;
        }

        private void separators(Canvas c) {
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(t.bg); stroke.setStrokeWidth(3);
            for (int k = 20; k < BAND_MAX; k += 20) { float tt = unit(k); c.drawLine(bx(tt), by(tt) - 10, bx(tt), by(tt) + 10, stroke); }
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        private void drawStatic(Canvas c) {
            txt.setLetterSpacing(0);
            txt.setTypeface(regular); txt.setTextSize(21); txt.setColor(t.text2); txt.setTextAlign(Paint.Align.LEFT);
            c.drawText("km/h", 40, 112, txt);
            fill.setColor(t.track);
            c.drawPath(band, fill);
            // Ueberlaufzone 160–180: dunklere Spur, ohne Beschriftung
            c.save();
            c.clipRect(bx(unit(BAND_LABEL_MAX)), 0, 1280, 320);
            fill.setColor(t.divider);
            c.drawPath(band, fill);
            c.restore();
            separators(c);
            // Teilstriche alle 10 km/h, alle 20 km/h lang + Zahl (bis 160)
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(t.tick);
            txt.setTextSize(25); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text);
            for (int k = 0; k <= BAND_MAX; k += 10) {
                float tt = unit(k), x = bx(tt), y = by(tt);
                boolean major = k % 20 == 0 && k <= BAND_LABEL_MAX;
                stroke.setStrokeWidth(major ? 2f : 1.6f);
                c.drawLine(x, y - 15, x, y - (major ? 30 : 22), stroke);
                if (major) c.drawText(String.valueOf(k), x, y - 41, txt);
            }
            // v2.5.4: Drehzahl + 30-s-Verlauf links, Tempo in der Mitte
            txt.setTextSize(26); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("U/min", RPM_X + 14, RPM_Y, txt);
            // Verlaufsachse
            stroke.setColor(t.tick); stroke.setStrokeWidth(1.5f);
            c.drawLine(HX0, HY0, HX1, HY0, stroke);
            for (int i = 0; i <= 6; i++) { float x = HX0 + (HX1 - HX0) * i / 6f; c.drawLine(x, HY0, x, HY0 + 6, stroke); }
            txt.setTextSize(20); txt.setColor(t.text2);
            txt.setTextAlign(Paint.Align.LEFT); c.drawText("−30 s", HX0, HY0 + 31, txt);
            txt.setTextAlign(Paint.Align.RIGHT); c.drawText("Jetzt", HX1, HY0 + 31, txt);
            // Lastanzeige ("Gaspedal"): Spur, Nullstrich, Zonen
            torqueIcon(c, LD_ICON, LD_Y - 9, t.text2);
            fill.setColor(t.track);
            c.drawRoundRect(LB0, LD_Y - 14, LB1, LD_Y - 4, 5, 5, fill);
            fill.setColor(t.text2);
            c.drawRect(LBZ - 1.5f, LD_Y - 20, LBZ + 1.5f, LD_Y + 2, fill);
            txt.setTextSize(16); txt.setColor(t.text2);
            txt.setTextAlign(Paint.Align.CENTER); c.drawText("Schub", (LB0 + LBZ) / 2, LD_Y + 18, txt);
            txt.setTextAlign(Paint.Align.RIGHT); c.drawText("Zug", LB1, LD_Y + 18, txt);
            // rechte Spalte: Trenner, Symbole, Beschriftungen
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f);
            c.drawLine(955, 239, 955, 466, stroke);
            stroke.setStrokeCap(Paint.Cap.ROUND);
            thermo(c, 1012, 254, t.text2);
            pump(c, 1012, 397, t.text2);
            txt.setTextSize(23); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("Außen", 1040, 262, txt);
            c.drawText("Tank", 1040, 405, txt);
            // Startkacheln im Ruhezustand
            for (int i = 0; i < 4; i++) tile(c, i, t.tile, t.text);
            txt.setTextSize(18); txt.setColor(t.text2); txt.setTextAlign(Paint.Align.RIGHT);
            c.drawText(versionText, 1240, 705, txt);
        }

        private void tile(Canvas c, int i, int bgc, int ic) {
            float[] b = TILES[i];
            fill.setColor(bgc);
            c.drawRoundRect(b[0], b[1], b[2], b[3], 16, 16, fill);
            float cx = (b[0] + b[2]) / 2;
            c.save();
            c.scale(36f / 44f, 36f / 44f, cx, 605);          // Zeichenflaeche 44 -> Icon 36 x 36
            tileIcon(c, i, cx, 605, ic, bgc);
            c.restore();
            txt.setTypeface(regular); txt.setTextSize(23); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text);
            c.drawText(TILE_LABEL[i], cx, 653, txt);
        }

        // ------------------------------------------------------------------ Cockpit-Designs (v2.5.13, Astra)
        /** Zeichenprofil des aktiven Presets (nur UI- bzw. Offscreen-Painter, nie geteilt). */
        private Cockpit ck;
        /** Aktives Layerpaar des Presets und Schluessel (Design, Licht, Schriftgeneration, Version). */
        private Bitmap psStatic, psAccent;
        private int psKey = -1, psWanted = -1, psBuild;
        private long presetNext;
        private boolean fontsAsked;

        private int presetKey(int st, boolean night) { return (Cockpit.Fonts.gen * 10 + st * 2 + (night ? 1 : 0)) * 31 + versionText.hashCode(); }   // v2.9: 5 Designs

        /** Layer fuer das aktive Preset im Hintergrund aufbauen; nur vollstaendige, aktuelle Paare werden uebernommen. */
        private void requestPresetLayers(final int key) {
            if (psWanted == key) return;
            psWanted = key;
            final int gen = ++psBuild, st = style; final boolean n = t.night; final Pal pal = t; final String ver = versionText;
            Cockpit.Fonts.EXEC.execute(() -> {
                try {
                    Cockpit b = new Cockpit(st, n, pal, ver);
                    final Bitmap s = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
                    final Bitmap a = Bitmap.createBitmap(1280, 320, Bitmap.Config.ARGB_8888);
                    b.drawStatic(new Canvas(s));
                    s.setHasAlpha(false);        // v2.5.15: voll deckend -> GPU zeichnet ohne Mischen (kein Lesen des Ziels)
                    b.drawAccent(new Canvas(a));
                    Cockpit.Fonts.UI.post(() -> {
                        if (gen != psBuild) return;          // veraltet (Design, Licht oder Schrift inzwischen anders)
                        psStatic = s; psAccent = a; psKey = key;
                        DashView.dataChanged();
                    });
                } catch (RuntimeException | OutOfMemoryError e) {
                    android.util.Log.w("K706Dash", "Cockpit-Layer", e);
                }
            });
        }

        private boolean presetHome(Canvas c, long now, boolean animate, boolean headless) {
            if (staticLayer != null) { staticLayer = null; accentLayer = null; layerPal = null; }   // nur ein aktives Paar
            if (!fontsAsked || ck == null || ck.style != style) { Cockpit.Fonts.need(ctx, style); fontsAsked = true; }
            if (ck == null || ck.style != style || ck.night != t.night || ck.fontGen != Cockpit.Fonts.gen || ck.pal != t)
                ck = new Cockpit(style, t.night, t, versionText);
            int key = presetKey(style, t.night);
            boolean layered = false;
            if (animate) {
                if (psKey == key && psStatic != null) { c.drawBitmap(psStatic, 0, 0, null); layered = true; }
                else requestPresetLayers(key);        // bis dahin: leichte Grundflaeche mit Live-Daten
            } else ck.drawStatic(c);
            boolean anim = false;
            presetNext = Long.MAX_VALUE;
            if (!headless) anim |= presetHeader(c, now);
            // Genau ein Warnzustand je Bild (7.1)
            long nowE = SystemClock.elapsedRealtime();
            LimitWarn.State ls = limitState(nowE);
            LimitGate.Frame fr = ls.frame;
            boolean over = fr.warning;
            int signLimit = over ? fr.limit : ls.sign;
            boolean showSign = CockpitStyle.signVisible(over, signOnlyOver(), signLimit) && !(Car.kombiOff && !over);   // v2.8
            boolean strong = over && overStrong();
            int warnArgb = overColor();
            if (ls.until > nowE) presetNext = Math.min(presetNext, ls.until - nowE + 5);
            // Drehzahl (wie Bestand)
            boolean rpmValid = Car.g2show() && Car.rpm >= 0;
            float lv = animate ? Live.rpm.at(nowE) : Car.rpm;
            if (Float.isNaN(lv)) lv = Car.rpm;
            rpmVis = rpmValid ? lv : -1;
            // v2.9 Maxim: der Drehzahlbogen bewegt sich raeumlich (hoechstens 178 Grad * 244 px / 7000 U/min)
            if (rpmValid && animate) paceLive(Live.rpm, nowE, style == CockpitStyle.MAXIM ? MAXIM_PX_PER_RPM : 0, 1f / RPM_STEP);
            rpmHyst = rpmValid ? hyst(rpmHyst, rpmVis, 10f, 6f) : Integer.MIN_VALUE;
            // Tempo: Animation rein visuell; Warnung ausschliesslich aus fr
            float sp = Car.displaySpeed();
            boolean gps = Car.displaySpeedGps();
            boolean spValid = sp >= 0;
            if (spValid && !gps && animate) {
                float lsp = Live.speed.at(nowE);
                if (!Float.isNaN(lsp)) { sp = lsp; paceLive(Live.speed, nowE, PX_PER_KMH, 1f); }
            }
            spHyst = spValid ? hyst(spHyst, sp, 1f, 0.3f) : Integer.MIN_VALUE;
            int v = spHyst; float bandSp = sp;
            if (v != Integer.MIN_VALUE && fr.speed != LimitGate.MISSING) {
                if (over) { v = fr.speed; bandSp = fr.speed; }
                else if (fr.limit > 0 && fr.speed <= fr.limit) { if (v > fr.limit) v = fr.limit; if (bandSp > fr.limit) bandSp = fr.limit; }
            }
            int mark = overColorIdx() == 0 ? SIGN_RING : warnArgb;
            ck.band(c, layered ? psAccent : null, spValid, bandSp, over, fr.limit, fr.speed, strong, warnArgb, mark);
            ck.scaleLabels(c, spValid ? 20 * (int) (Math.min(Cockpit.SCALE_MAX, Math.max(0f, bandSp)) / 20f) : -1);
            ck.tach(c, rpmValid, rpmVis);         // v2.9 Maxim (andere Designs: nichts)
            ck.speed(c, v == Integer.MIN_VALUE ? LimitGate.MISSING : v, gps, strong, warnArgb, over);
            if (showSign) ck.sign(c, signLimit, over ? fr.excess : 0, strong, warnArgb, !over && ls.signHeld, ls.zone,
                    limitKept(fr, signLimit) ? okColor() : 0);
            // links: Drehzahl + 30 s
            ck.rpm(c, rpmValid, rpmHyst);
            int n = histCopy(nowE);
            if (n > 0) {
                // v2.5.15: Zeitachse in ganzen Pixelschritten (Cockpit baut die Pfade nur bei neuem Schritt neu auf)
                long step = Math.round(30000.0 / ck.histW());
                ck.history(c, nowE - nowE % step, hT, hV, n, gapMaxCached, nowE - hT[n - 1] <= Car.SHOW_1HZ);
                presetNext = Math.min(presetNext, step - nowE % step + 1);
            }
            // Mitte: Last
            anim |= loadStep(now, animate);
            ck.load(c, loadOk, nmHyst, kwHyst, tqVis, maxTq, loadOk || Math.abs(tqVis) > 0.5f, t.hint);
            // rechts: Aussentemperatur, Tank (Liter nur bei gueltigem G2, Gauge nur mit Kapazitaet)
            boolean g2 = Car.g2show();
            boolean tOk = g2 && !Float.isNaN(Car.outTemp) && Car.outTemp > -60 && Car.outTemp < 80;
            ck.temp(c, tOk, tOk ? Car.outTemp : 0);
            float fuel = g2 && Car.fuel >= 0 && Car.fuel < 120 ? Car.fuel : -1;
            float frac = tankStep(fuel, tankCapacity(), now, animate);
            anim |= tankMoving;
            ck.tank(c, fuel >= 0 ? Math.round(fuel) : -1, frac);
            anim |= presetTiles(c, now);
            return anim;
        }

        private int overColorIdx() { int i = prefs.getInt("over_color", 0); return i < 0 || i > 2 ? 0 : i; }

        private boolean presetHeader(Canvas c, long now) {
            long min = System.currentTimeMillis() / 60_000;
            if (min != clockMin) { clockText = clock.format(new Date()); clockMin = min; }
            ck.clock(c, clockText);
            boolean anim = slot(c, now);                  // Meldungen > Update > Hinweise > Logo/Kurs (Bestand)
            parseStatus();
            ck.status(c, Car.displayVolt(), t.hint, stWifi || stPaused, stVpn, Car.fixFresh(5_000));
            hit(880, 0, 1280, 80, () -> mode = mode == SETTINGS ? HOME : SETTINGS);
            return anim;
        }

        /** Vier unveraenderte Treffer; gedrueckt Akzent 16 %, Rueckblende 120 ms linear. */
        private boolean presetTiles(Canvas c, long now) {
            boolean anim = false;
            for (int i = 0; i < 4; i++) {
                float[] b = TILES[i];
                if (pressed >= 0 && pressed == hitBox.size()) ck.tileOverlay(c, i, 1f);
                else if (fadeTile == i) {
                    float u = Math.min(1f, (now - fadeStart) / 120f);
                    ck.tileOverlay(c, i, 1f - u);
                    if (u >= 1f) fadeTile = -1; else anim = true;
                }
                final int idx = i;
                hit(b[0], b[1], b[2], b[3], () -> openTile(idx));
            }
            return anim;
        }

        /**
         * Proben der letzten 31,5 s; Lueckenstatistik nur je neuer Probe (wie Bestand).
         * v2.6 (Astra-Fix 2): inkrementell – nur neue Proben (Versionszaehler in Car.Samples) werden angehaengt,
         * veraltete vorn verworfen. Vorher wurde je Bild die ganze Historie (bis 31,5 s) neu kopiert.
         */
        private int hN; private long hVer = -1;
        private final long[] nT = new long[512]; private final float[] nV = new float[512];
        private int histCopy(long nowE) {
            long from = nowE - 31_500;
            long ver = Car.rpmLog.version();
            if (ver < hVer) hN = 0;
            if (ver != hVer) {
                long after = hN > 0 ? hT[hN - 1] : from - 1;
                int m = Car.rpmLog.copyAfter(after, nT, nV);
                hVer = ver;
                if (hN + m > hT.length) {
                    int drop = Math.min(hN, hN + m - hT.length);
                    System.arraycopy(hT, drop, hT, 0, hN - drop); System.arraycopy(hV, drop, hV, 0, hN - drop); hN -= drop;
                    if (hN + m > hT.length) { int skip = hN + m - hT.length; System.arraycopy(nT, skip, nT, 0, m - skip); System.arraycopy(nV, skip, nV, 0, m - skip); m -= skip; }
                }
                System.arraycopy(nT, 0, hT, hN, m); System.arraycopy(nV, 0, hV, hN, m); hN += m;
            }
            int drop = 0;
            while (drop < hN && hT[drop] < from) drop++;
            if (drop > 0) { System.arraycopy(hT, drop, hT, 0, hN - drop); System.arraycopy(hV, drop, hV, 0, hN - drop); hN -= drop; }
            int n = hN;
            long lastT = n == 0 ? -1 : hT[n - 1];
            // v2.5.15: Abstandsstatistik (Sortierung ~300 Werte) hoechstens einmal je Sekunde statt je Probe
            if (lastT != gapStatsFor && (nowE - gapStatsAt >= 1000 || gapStatsAt == 0 || n < 2)) {
                float[] st = Car.rpmLog.stats(30_000);
                gapMaxCached = Math.max(1500f, st == null ? 1500f : st[1] * 1.5f);
                gapStatsFor = lastT; gapStatsAt = nowE;
            }
            return n;
        }

        // ------------------------------------------------------------------ Drehzahlband
        /**
         * v2.5.12: Live-Zustand oder – nur in der Offscreen-Vorschau (/dash.png?limit=NN) – ein lokaler Zustand,
         * der den Live-Filter weder aendert noch fortschreibt.
         */
        private LimitWarn.State limitState(long nowE) {
            if (previewLimit <= 0) return LimitWarn.current(nowE);
            float sp = Car.displaySpeed();
            LimitGate.Frame f = new LimitGate.Frame(sp >= 0 ? Math.round(sp) : LimitGate.MISSING, previewLimit, true);
            return new LimitWarn.State(f, previewLimit, false, false, -1, LimitGate.NONE, "Vorschau");
        }

        private boolean rpmBand(Canvas c, long now, boolean animate, LimitWarn.State ls) {
            long nowE = SystemClock.elapsedRealtime();
            // Drehzahl (Zahl Mitte): Spiel-Interpolation
            boolean valid = Car.g2show() && Car.rpm >= 0;
            float lv = animate ? Live.rpm.at(nowE) : Car.rpm;
            if (Float.isNaN(lv)) lv = Car.rpm;
            rpmVis = valid ? lv : -1;
            boolean anim = false;
            if (valid && animate) paceLive(Live.rpm, nowE, 0, 1f / RPM_STEP);
            // Band oben = Geschwindigkeit (v2.5.3), gleiche Interpolation wie die Tempozahl
            float sp = Car.displaySpeed();
            boolean spValid = sp >= 0;
            if (spValid && !Car.displaySpeedGps() && animate) {
                float lsp = Live.speed.at(nowE);
                if (!Float.isNaN(lsp)) { sp = lsp; paceLive(Live.speed, nowE, PX_PER_KMH, 1f); }
            }
            float tv = spValid ? unit(sp) : 0;
            if (spValid) {
                c.save();
                c.clipRect(0, 0, bx(tv), 320);
                if (animate && accentLayer != null) c.drawBitmap(accentLayer, 0, 0, null);
                else { fill.setColor(t.accent); c.drawPath(band, fill); separators(c); }
                c.restore();
            }
            // Tempolimit-Marke auf dem Band: v2.5.12 nur bei aktiver Warnung (und nur innerhalb der Skala);
            // v2.6.4: Warnfarbe nur noch "Deutlich", "Dezent" neutral grau
            int L = ls.frame.limit;
            if (ls.frame.warning && L <= BAND_MAX) {
                float tl = unit(L), x = bx(tl), y = by(tl);
                stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(overStrong() ? overColor() : t.text2); stroke.setStrokeWidth(3);
                c.drawLine(x, y - 12, x, y + 12, stroke);
                stroke.setStrokeCap(Paint.Cap.ROUND);
            }
            // Abschlussmarke 5 x 28, Radius 2
            if (spValid) {
                float x = bx(tv), y = by(tv);
                fill.setColor(t.text);
                c.drawRoundRect(x - 2.5f, y - 14, x + 2.5f, y + 14, 2, 2, fill);
            }
            // Drehzahl als Zahl: laeuft mit dem Band (10er-Schritte, ruhig lesbar)
            big.setTypeface(regular); big.setTextSize(80); big.setLetterSpacing(-2f / 80f);
            big.setTextAlign(Paint.Align.RIGHT); big.setColor(valid ? t.text : t.text2);
            rpmHyst = valid ? hyst(rpmHyst, rpmVis, 10f, 6f) : Integer.MIN_VALUE;
            if (valid && rpmHyst != rpmKey) { rpmKey = rpmHyst; rpmStr = fmtInt(rpmHyst); }
            c.drawText(valid ? rpmStr : "—", RPM_X, RPM_Y, big);
            big.setLetterSpacing(0);
            return anim;
        }

        // ------------------------------------------------------------------ Tempo + Limit
        private boolean speed(Canvas c, long now, boolean animate, LimitWarn.State ls) {
            float sp = Car.displaySpeed();
            boolean gps = Car.displaySpeedGps();
            long nowE = SystemClock.elapsedRealtime();
            if (sp >= 0 && !gps && animate) {
                float lv = Live.speed.at(nowE);      // nur Animation, nie Grundlage der Warnung
                if (!Float.isNaN(lv)) { sp = lv; paceLive(Live.speed, nowE, PX_PER_KMH, 1f); }
            }
            spHyst = sp < 0 ? Integer.MIN_VALUE : hyst(spHyst, sp, 1f, 0.3f);
            int v = spHyst;
            // v2.5.12 (Astra): eine Zahl. Bei aktiver Warnung zeigt die Ziffer den gemessenen Wert (= Limit + Delta);
            // ohne Warnung darf die Animation nie ueber ein Limit laufen, das der Messwert nicht ueberschreitet.
            LimitGate.Frame fr = ls.frame;
            boolean over = fr.warning;
            if (v != Integer.MIN_VALUE && fr.speed != LimitGate.MISSING) {
                if (over) v = fr.speed;
                else if (fr.limit > 0 && fr.speed <= fr.limit && v > fr.limit) v = fr.limit;
            }
            int L = over ? fr.limit : ls.sign;
            boolean showSign = L > 0 && (over || !signOnlyOver()) && !(Car.kombiOff && !over);   // v2.8: Elektronik aus -> kein Schild
            String s = v == Integer.MIN_VALUE ? "—" : String.valueOf(v);
            if (v != spShown) {
                boolean fast = now - spChange < 300 || spShown == Integer.MIN_VALUE || !animate;
                Arrays.fill(spChanged, false);
                for (int i = 0; i < s.length() && i < 4; i++)
                    spChanged[i] = !fast && (s.length() != spText.length() || s.charAt(i) != spText.charAt(i));
                spShown = v; spText = s; spChange = now;
            }
            float e = 1f;                       // v2.5.1: sofort, ohne Aufhellung (Wert laeuft bereits weich)
            boolean anim = false;
            int warn = overColor();
            boolean strong = overStrong();
            // v2.6.4 dezent (Standard): Mitte bleibt weiss (Zahl, Band, "+N"); Warnfarbe nur noch als Ring ums Schild.
            // Deutlich: wie bisher Zahl, Einheit, Bandabschnitt und Strich in Warnfarbe.
            int numColor = v == Integer.MIN_VALUE ? t.text2 : over && strong ? warn : t.text;
            if (over && strong && fr.limit <= BAND_MAX) {   // Band zwischen Limit und Tempo in Warnfarbe
                c.save();
                c.clipRect(bx(unit(fr.limit)), 0, bx(unit(fr.speed)) - 3, 320);
                fill.setColor(warn);
                c.drawPath(band, fill);
                fill.setAlpha(255);
                c.restore();
            }
            big.setTypeface(bold); big.setTextSize(198); big.setLetterSpacing(-6f / 198f); big.setTextAlign(Paint.Align.LEFT);
            if (s.length() > wds.length) wds = new float[s.length()];
            big.getTextWidths(s, wds);
            float tw = 0; for (int i = 0; i < s.length(); i++) tw += wds[i];
            float x = SPX - tw / 2;
            for (int i = 0; i < s.length(); i++) {
                big.setColor(numColor);
                if (i < 4 && spChanged[i] && e < 1f) big.setAlpha(Math.round(255 * (0.88f + 0.12f * e)));
                c.drawText(s, i, i + 1, x, 424, big);
                x += wds[i];
            }
            big.setAlpha(255); big.setLetterSpacing(0);
            txt.setTypeface(regular); txt.setTextSize(30); txt.setTextAlign(Paint.Align.CENTER);
            txt.setColor(over && strong ? warn : t.text2);
            c.drawText(gps ? "km/h · GPS" : "km/h", SPX, 479, txt);
            if (over && strong) {   // Warnstrich unter der Zahl nur bei Ueberschreitung und "Deutlich"
                fill.setColor(warn);
                c.drawRect(SPX - 31, 437, SPX + 31, 445, fill);
            }
            if (showSign) sign(c, L, fr.excess, warn, strong, !over && ls.signHeld, ls.zone, limitKept(fr, L) ? okColor() : 0);
            return anim;
        }

        private float[] wds = new float[8];

        /** ok != 0: Farbe des Rings bei eingehaltenem Limit (v2.6.4, gruen), 0 = kein Ring. */
        private void sign(Canvas c, int L, int overBy, int warn, boolean strong, boolean held, boolean zone, int ok) {
            if (overBy > 0) {   // Ueberschreitung: Warnring um das Schild (statisch, kein Blinken; dezent = fein)
                stroke.setColor(warn); stroke.setStrokeWidth(strong ? 7 : 3); c.drawCircle(SGX, 372, strong ? 54 : 51, stroke);
            } else if (ok != 0) {   // Limit eingehalten: feiner gruener Ring (gleiche Lage wie der dezente Warnring)
                stroke.setColor(ok); stroke.setStrokeWidth(3); c.drawCircle(SGX, 372, 51, stroke);
            }
            fill.setColor(SIGN_RING); c.drawCircle(SGX, 372, 44, fill);
            fill.setColor(SIGN_IN); c.drawCircle(SGX, 372, 36, fill);
            big.setTypeface(bold); big.setColor(SIGN_NUM); big.setTextAlign(Paint.Align.CENTER); big.setLetterSpacing(0);
            boolean three = L >= 100;
            big.setTextSize(three ? 32 : 40);
            c.drawText(String.valueOf(L), SGX, three ? 383 : 386, big);
            txt.setTypeface(regular); txt.setTextSize(18); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text2);
            if (overBy > 0) {
                txt.setTypeface(bold); txt.setTextSize(strong ? 26 : 21); txt.setColor(strong ? warn : t.text);
                c.drawText("+" + overBy, SGX, strong ? 455 : 450, txt);
                txt.setTypeface(regular); txt.setTextSize(18); txt.setColor(t.text2);
            } else c.drawText(held ? "OSM ·" : "OSM", SGX, 445, txt);
            if (zone) c.drawText("Zone", SGX, 469, txt);
        }

        static final long HIST_STEP_MS = 82;
        private long gapStatsFor = -1, gapStatsAt; private float gapMaxCached = 1500f;
        private long clockMin = -1; private String clockText = "";

        // ------------------------------------------------------------------ 30-s-Verlauf
        /** @return true, solange echte Proben im Fenster liegen (Zeitachse wandert). */
        private boolean history(Canvas c) {
            long nowE = SystemClock.elapsedRealtime();
            int n = histCopy(nowE);
            if (n == 0) return false;
            if (shaderFor != t) {
                histFill.setShader(new LinearGradient(0, HY0 - HH, 0, HY0, t.histTop, t.histBot, Shader.TileMode.CLAMP));
                shaderFor = t;
            }
            // v2.5.15: Zeitachse in ganzen Pixelschritten (1 px = 82 ms, wie der Neuzeichentakt). Die Pfade werden nur
            // neu aufgebaut, wenn sich Schritt oder Probenmenge aendern; sonst zeichnen dieselben Path-Objekte erneut
            // (keine Neu-Tessellierung, die GPU-Pfadmasken bleiben gueltig).
            long q = nowE - nowE % HIST_STEP_MS;
            float gapMax = gapMaxCached;
            if (q != hcNow || n != hcN || hT[0] != hcFirst || hT[n - 1] != hcLast || gapMax != hcGap) {
                hcNow = q; hcN = n; hcFirst = hT[0]; hcLast = hT[n - 1]; hcGap = gapMax;
                hcSeg = 0;
                int i = 0;
                while (i < n) {
                    int j = i;
                    while (j + 1 < n && hT[j + 1] - hT[j] <= gapMax) j++;
                    if (hcSeg == hcLine.length) {
                        hcLine = Arrays.copyOf(hcLine, hcSeg * 2); hcArea = Arrays.copyOf(hcArea, hcSeg * 2);
                        hcDot = Arrays.copyOf(hcDot, hcSeg * 4);
                    }
                    int k = hcSeg++;
                    if (j > i) {
                        if (hcLine[k] == null) { hcLine[k] = new Path(); hcArea[k] = new Path(); }
                        Path hist = hcLine[k], histArea = hcArea[k];
                        hist.rewind(); histArea.rewind();
                        for (int r = i; r <= j; r++) {
                            float x = hx(q - hT[r]), y = hy(hV[r]);
                            if (r == i) { hist.moveTo(x, y); histArea.moveTo(x, HY0); histArea.lineTo(x, y); }
                            else { hist.lineTo(x, y); histArea.lineTo(x, y); }
                        }
                        histArea.lineTo(hx(q - hT[j]), HY0); histArea.close();
                        hcDot[2 * k] = Float.NaN;
                    } else {
                        hcDot[2 * k] = hx(q - hT[i]); hcDot[2 * k + 1] = hy(hV[i]);
                    }
                    i = j + 1;
                }
            }
            c.save();
            c.clipRect(HX0, HY0 - HH - 12, HX1 + 1, HY0 + 1);
            stroke.setColor(t.accent); stroke.setStrokeWidth(3.5f);
            fill.setColor(t.accent);
            for (int k = 0; k < hcSeg; k++) {
                if (Float.isNaN(hcDot[2 * k])) { c.drawPath(hcArea[k], histFill); c.drawPath(hcLine[k], stroke); }
                else c.drawCircle(hcDot[2 * k], hcDot[2 * k + 1], 1.75f, fill);
            }
            c.restore();
            // letzter frischer Punkt mit Freistellung
            long age = nowE - hT[n - 1];
            if (age <= Car.SHOW_1HZ) {
                float x = hx(q - hT[n - 1]), y = hy(hV[n - 1]);
                fill.setColor(t.bg); c.drawCircle(x, y, 8, fill);
                fill.setColor(t.accent); c.drawCircle(x, y, 5.5f, fill);
            }
            return true;
        }

        // v2.5.15: Verlaufs-Cache (Eigen): Schluessel und Segmentpfade
        private long hcNow = Long.MIN_VALUE, hcFirst, hcLast; private int hcN = -1, hcSeg; private float hcGap = -1;
        private Path[] hcLine = new Path[4], hcArea = new Path[4];
        private float[] hcDot = new float[8];

        private static float hx(long ageMs) { return HX1 - (HX1 - HX0) * ageMs / 30000f; }
        private static float hy(float rpm) { return HY0 - HH * Math.max(0f, Math.min(1f, rpm / 7000f)); }

        // v2.5.4 Geometrie: links Drehzahl + Verlauf, Mitte Tempo + Lastanzeige, rechts Klima/Tank
        static final float RPM_X = 262, RPM_Y = 372;                 // Drehzahl rechtsbuendig, "U/min" daneben
        static final float HX0 = 56, HX1 = 420, HY0 = 492, HH = 96;  // 30-s-Verlauf (364 px = 30 s)
        static final float SPX = 640, SGX = 884;                     // Tempo Mitte, Limit-Schild rechts davon
        static final float LD_ICON = 446, LD_NM = 532, LD_KW = 626, LD_Y = 540, LB0 = 676, LB1 = 920;
        static final float NEG_NM = 80f;                             // Schubbereich links vom Nullstrich
        static final float LBZ = LB0 + (LB1 - LB0) * 0.22f;          // Nullstrich

        // ------------------------------------------------------------------ Lastanzeige (Nm / kW)
        /**
         * Echtzeit-"Gaspedal": berechnetes Drehmoment (Torque, 10 Hz) als Balken um einen Nullstrich, dazu
         * Nm und kW. Zwischen den Proben exponentiell nachgefuehrt (tau 90 ms), damit es wie ein Zeiger laeuft.
         * Links vom Nullstrich = Schub (Motorbremse, Schubabschaltung), rechts = Zug.
         */
        private boolean load(Canvas c, long now, boolean animate) {
            boolean anim = loadStep(now, animate);
            boolean ok = loadOk;
            String n = ok ? String.valueOf(nmHyst).replace('-', '−') : "—";
            String kw = ok ? String.valueOf(kwHyst).replace('-', '−') : "—";
            txt.setTypeface(bold); txt.setTextSize(30); txt.setColor(ok ? t.text : t.text2); txt.setTextAlign(Paint.Align.RIGHT);
            c.drawText(n, LD_NM, LD_Y, txt);
            c.drawText(kw, LD_KW, LD_Y, txt);
            txt.setTypeface(regular); txt.setTextSize(20); txt.setColor(t.text2); txt.setTextAlign(Paint.Align.LEFT);
            c.drawText("Nm", LD_NM + 5, LD_Y, txt);
            c.drawText("kW", LD_KW + 5, LD_Y, txt);
            // Balken
            if (ok || Math.abs(tqVis) > 0.5f) {
                float xv;
                if (tqVis >= 0) xv = LBZ + (LB1 - LBZ) * Math.min(1f, tqVis / maxTq);
                else xv = LBZ - (LBZ - LB0) * Math.min(1f, -tqVis / NEG_NM);
                fill.setColor(tqVis >= 0 ? t.accent : t.hint);
                if (Math.abs(xv - LBZ) > 1) c.drawRoundRect(Math.min(xv, LBZ), LD_Y - 14, Math.max(xv, LBZ), LD_Y - 4, 5, 5, fill);
                fill.setColor(t.text);
                c.drawRoundRect(xv - 2.5f, LD_Y - 20, xv + 2.5f, LD_Y + 2, 2, 2, fill);
            }
            return anim;
        }

        private boolean loadOk;

        /** v2.5.13: Datenschritt der Lastanzeige (einmal je Bild, fuer Eigen und Presets gemeinsam). */
        private boolean loadStep(long now, boolean animate) {
            boolean ok = Torque.valid();
            float tgt = ok ? Torque.nm : 0, tgtKw = ok ? Torque.kw : 0;
            if (Float.isNaN(tgt)) { tgt = 0; tgtKw = 0; }
            float dt = tqT == 0 || !animate ? 1f : Math.min(0.25f, (now - tqT) / 1000f);
            tqT = now;
            float u = 1f - (float) Math.exp(-dt / 0.22f);   // v2.5.5: ruhiger (vorher 90 ms)
            tqVis += (tgt - tqVis) * u; kwVis += (tgtKw - kwVis) * u;
            float dNm = Math.abs(tgt - tqVis), dKw = Math.abs(tgtKw - kwVis);
            if (ok && Torque.nm > maxTq) maxTq = Torque.nm;
            // v2.5.15: Nachfuehrung (tau 220 ms) im bewegungsabhaengigen Takt statt pauschal am Displaytakt.
            // Rate = Restabstand / tau; Balken <= 190 px auf maxTq (Schub 54 px auf 80 Nm), Zahlen in 1er-Stufen.
            if (animate && (dNm > 0.4f || dKw > 0.2f))
                pace(dNm / 220f * Math.max(190f / Math.max(1f, maxTq), 0.7f), Math.max(dNm, dKw) / 220f);
            boolean anim = false;
            // Zahlen in festen Spalten (rechtsbuendig), damit nichts springt
            nmHyst = ok ? hyst(nmHyst, tqVis, 1f, 3f) : Integer.MIN_VALUE;
            kwHyst = ok ? hyst(kwHyst, kwVis, 1f, 0.8f) : Integer.MIN_VALUE;
            loadOk = ok;
            return anim;
        }

        // ------------------------------------------------------------------ rechte Spalte
        private boolean right(Canvas c, long now, boolean animate) {
            boolean g2 = Car.g2show();
            big.setTypeface(regular); big.setTextSize(57); big.setLetterSpacing(-1f / 57f); big.setTextAlign(Paint.Align.LEFT);
            boolean tOk = g2 && !Float.isNaN(Car.outTemp) && Car.outTemp > -60 && Car.outTemp < 80;
            big.setColor(tOk ? t.text : t.text2);
            if (tOk) { int key = Math.round(Car.outTemp * 10); if (key != tempKey) { tempKey = key; tempStr = fmt1(key / 10f).replace('-', '−') + " °C"; } }
            c.drawText(tOk ? tempStr : "— °C", 1000, 325, big);
            big.setLetterSpacing(0);
            float fuel = g2 && Car.fuel >= 0 && Car.fuel < 120 ? Car.fuel : -1;
            // Literwert klein neben "Tank" (die Hauptanzeige ist die Fluessigkeit)
            txt.setTypeface(regular); txt.setTextSize(23); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(fuel >= 0 ? t.text : t.text2);
            if (fuel >= 0 && Math.round(fuel) != fuelKey) { fuelKey = Math.round(fuel); fuelStr = fuelKey + " L"; }
            c.drawText(fuel >= 0 ? fuelStr : "— L", 1228, 405, txt);
            float cap = tankCapacity();
            float frac = tankStep(fuel, cap, now, animate);
            boolean anim = tankMoving;
            if (frac >= 0) anim |= tank(c, frac, now, animate);
            else tank(c, -1, now, false);
            return anim;
        }

        private boolean tankMoving;

        /** v2.5.13: Fuellstands-Interpolation (450 ms, e = 1-(1-u)^2), gemeinsam fuer Eigen und Presets. @return Anteil oder -1 */
        private float tankStep(float fuel, float cap, long now, boolean animate) {
            tankMoving = false;
            if (fuel >= 0 && cap > 0 && fuel <= cap + 3) {
                if (fuel != tankTo) {
                    tankFrom = tankVis < 0 || !animate ? fuel : tankVis; tankTo = fuel; tankAnim = now;
                }
                float u = Math.min(1f, (now - tankAnim) / 450f);
                float e = 1f - (1f - u) * (1f - u);
                tankVis = tankFrom + (tankTo - tankFrom) * e;
                tankMoving = u < 1f;
                return Math.min(1f, tankVis / cap);
            }
            tankVis = -1; tankTo = -1;
            return -1;
        }

        // ------------------------------------------------------------------ Tank mit Schwapp-Physik
        // Seitenansicht, Fahrtrichtung nach rechts. Kein Lagesensor im K706 (nur Magnetometer): Laengs-
        // beschleunigung aus der geschaetzten Tempo-Dynamik (CAN), Querbeschleunigung aus GPS-Gierrate.
        // Zwei Moden als gedaempfte Feder: Neigung (Grundmode) und Welle (zweite Mode).
        static final float TK_L = 1000, TK_T = 424, TK_R = 1228, TK_B = 500;
        private float slTheta, slThetaV, slWave, slWaveV, slPhase, slLastAcc, slLastLat;
        private long slLastT;
        private final Path liquid = new Path(), surface = new Path();
        private Shader liquidShader; private Pal liquidFor;

        private boolean tank(Canvas c, float frac, long now, boolean animate) {
            // v2.5.15: bis 70 ms je Schritt (bewegungsabhaengiger Takt zeichnet ruhige Phasen mit bis zu 58 ms Abstand)
            float dt = slLastT == 0 || !animate ? 0 : Math.min(0.07f, (now - slLastT) / 1000f);
            slLastT = now;
            long nowE = SystemClock.elapsedRealtime();
            float aLong = 0;
            if (Car.g2show()) { float sl = Live.speed.slopePerS(); if (!Float.isNaN(sl)) aLong = sl / 3.6f; }
            float aLat = Car.fixFresh(3_000) && nowE - Car.latAt < 3_000 ? Car.latAcc : 0;
            boolean moving = false;
            if (dt > 0) {
                // Grundmode: Traegheit -> beim Beschleunigen steigt die Fluessigkeit hinten (links), beim Bremsen
                // vorne (rechts); Neigung visuell 2,5-fach, ~0,8 Hz. y waechst nach unten: k > 0 hebt die linke Seite.
                float target = (float) Math.atan(aLong / 9.81f * 2.5f);
                float w1 = (float) (2 * Math.PI * 0.8), z1 = 0.16f;
                float acc1 = -w1 * w1 * (slTheta - target) - 2 * z1 * w1 * slThetaV;
                slThetaV += acc1 * dt; slTheta += slThetaV * dt;
                slTheta = Math.max(-0.38f, Math.min(0.38f, slTheta));
                // zweite Mode: angeregt durch Ruck (Laengs) und Aenderung der Querbeschleunigung
                float jerk = (aLong - slLastAcc) / dt, dLat = (aLat - slLastLat) / dt;
                slLastAcc = aLong; slLastLat = aLat;
                float w2 = (float) (2 * Math.PI * 1.7), z2 = 0.07f;
                float force = Math.max(-40, Math.min(40, jerk * 0.6f + dLat * 0.9f));
                float acc2 = -w2 * w2 * slWave - 2 * z2 * w2 * slWaveV + force;
                slWaveV += acc2 * dt; slWave += slWaveV * dt;
                slWave = Math.max(-9, Math.min(9, slWave));
                slPhase += dt * w2;
                moving = Math.abs(slThetaV) > 0.002f || Math.abs(slTheta - target) > 0.002f
                        || Math.abs(slWave) > 0.15f || Math.abs(slWaveV) > 0.3f;
                // sichtbare Geschwindigkeit an der Behaelterkante (halbe Breite ~111 px) fuer den Bildtakt
                if (moving && animate) pace((Math.abs(slThetaV) + Math.abs(slTheta - target) * w1) * 0.111f
                        + (Math.abs(slWaveV) + Math.abs(slWave) * w2) / 1000f, 0);
            } else { slLastAcc = aLong; slLastLat = aLat; }
            // Behaelter
            float r = 14;
            fill.setColor(t.tile);
            c.drawRoundRect(TK_L, TK_T, TK_R, TK_B, r, r, fill);
            if (frac >= 0) {
                if (liquidFor != t) {
                    liquidShader = new LinearGradient(0, TK_T, 0, TK_B, t.accent2, (t.accent2 & 0x00FFFFFF) | 0x8C000000, Shader.TileMode.CLAMP);
                    liquidFor = t;
                }
                float in = 3, l = TK_L + in, rr = TK_R - in, tp = TK_T + in, b = TK_B - in, cx = (l + rr) / 2, wdt = rr - l;
                float level = b - (b - tp) * frac;
                float k = (float) Math.tan(slTheta);
                liquid.reset(); surface.reset();
                int seg = 24;
                for (int i = 0; i <= seg; i++) {
                    float x = l + wdt * i / seg;
                    float y = level + k * (x - cx) + slWave * (float) Math.cos(Math.PI * 2 * (x - l) / wdt) * (float) Math.cos(slPhase);
                    y = Math.max(tp, Math.min(b, y));
                    if (i == 0) { liquid.moveTo(x, y); surface.moveTo(x, y); } else { liquid.lineTo(x, y); surface.lineTo(x, y); }
                }
                liquid.lineTo(rr, b); liquid.lineTo(l, b); liquid.close();
                // Rundung per Path.op auf der CPU statt teurem AA-clipPath im RenderThread
                if (clipPath.isEmpty()) { r2.set(l, tp, rr, b); clipPath.addRoundRect(r2, r - in, r - in, Path.Direction.CW); }
                liquid.op(clipPath, Path.Op.INTERSECT);
                fill.setShader(liquidShader);
                c.drawPath(liquid, fill);
                fill.setShader(null);
                stroke.setColor(t.accent); stroke.setStrokeWidth(2.5f);
                c.save();
                c.clipRect(l + 4, tp, rr - 4, b);
                c.drawPath(surface, stroke);
                c.restore();
            }
            stroke.setColor(t.track); stroke.setStrokeWidth(2);
            c.drawRoundRect(TK_L + 1, TK_T + 1, TK_R - 1, TK_B - 1, r - 1, r - 1, stroke);
            return false;                 // v2.5.15: Bewegung laeuft ueber pace()
        }
        private final RectF r2 = new RectF();
        private final Path clipPath = new Path();

        /** Tankkapazitaet (Prefs "tankCap"): Standard Golf V 55 L (Werksangabe Fronttriebler). 0 = Balken aus. */
        private float tankCapacity() {
            return prefs.getFloat("tankCap", 55f);
        }

        // ------------------------------------------------------------------ Startkacheln
        private boolean tiles(Canvas c, long now) {
            boolean anim = false;
            for (int i = 0; i < 4; i++) {
                float[] b = TILES[i];
                if (pressed >= 0 && pressed == hitBox.size()) tile(c, i, t.pressed, t.accent);
                else if (fadeTile == i) {
                    float u = Math.min(1f, (now - fadeStart) / 120f);
                    tile(c, i, blend(t.pressed, t.tile, u), blend(t.accent, t.text, u));
                    if (u >= 1f) fadeTile = -1; else anim = true;
                }
                final int idx = i;
                hit(b[0], b[1], b[2], b[3], () -> openTile(idx));
            }
            return anim;
        }

        private void openTile(int i) {
            if (i == 3) { mode = APPS; page = 0; loadApps(); return; }
            String pkg = target[i];
            if (MAG_PKG.equals(pkg)) { openMag(); return; }
            if (pkg == null || pkg.isEmpty() || pm.getLaunchIntentForPackage(pkg) == null) {
                // fehlendes Ziel: Kachel bleibt, Zuordnung im Raster
                pickSlot = i; mode = PICK; page = 0; loadApps(); return;
            }
            if (i == 1) {
                String url = prefs.getString("grokUrl", "");
                if (!url.isEmpty()) {
                    try {
                        ctx.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)).setPackage(pkg)
                                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                        return;
                    } catch (RuntimeException ignored) {}
                }
            }
            launch(pkg, null);
        }

        void resolveTargets() {
            for (int i = 0; i < 3; i++) {
                String p = prefs.getString(TARGET_KEY[i], "");
                if (!p.isEmpty() && (MAG_PKG.equals(p) || pm.getLaunchIntentForPackage(p) != null)) { target[i] = p; continue; }
                target[i] = i == 0 ? findBrowser() : i == 1 ? (pm.getLaunchIntentForPackage(GROK) != null ? GROK : "")
                        : (pm.getLaunchIntentForPackage(YOUTUBE) != null ? YOUTUBE : "");
            }
            for (String p : target) if (p != null && !p.isEmpty() && !labels.containsKey(p)) labels.put(p, label(p));
        }

        // ------------------------------------------------------------------ App-Raster (5 x 3)
        private void appGrid(Canvas c, long now) {
            subHeader(c, mode == PICK ? "Ziel für " + TILE_LABEL[pickSlot] : "Apps", () -> mode = mode == PICK ? SETTINGS : HOME);
            List<ResolveInfo> l = apps;
            if (l == null) {
                txt.setTextSize(24); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text2);
                c.drawText("Apps werden geladen …", 640, 360, txt);
                return;
            }
            int per = 15, pages = Math.max(1, (l.size() + per - 1) / per);
            page = Math.min(page, pages - 1);
            for (int i = 0; i < per; i++) {
                int idx = page * per + i;
                if (idx >= l.size()) break;
                final ResolveInfo ri = l.get(idx);
                float x = 40 + (i % 5) * 244, y = 108 + (i / 5) * 176;
                int hb = hitBox.size();
                boolean pr = pressed == hb;
                fill.setColor(pr ? t.pressed : t.tile);
                c.drawRoundRect(x, y, x + 224, y + 160, 21, 21, fill);
                String key = ri.activityInfo.packageName + "/" + ri.activityInfo.name;
                Drawable d = icons.get(key);
                if (d != null) { d.setBounds((int) x + 84, (int) y + 30, (int) x + 140, (int) y + 86); d.draw(c); }
                else if (MAG_PKG.equals(ri.activityInfo.packageName)) {
                    fill.setColor(0xFF121212); c.drawRoundRect(x + 84, y + 30, x + 140, y + 86, 14, 14, fill);
                    txt.setTypeface(bold); txt.setTextSize(30); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.accent);
                    c.drawText("M", x + 112, y + 69, txt);
                }
                txt.setTypeface(regular); txt.setTextSize(22); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text);
                String lab = labels.get(key);
                c.drawText(cut(lab == null ? ri.activityInfo.packageName : lab, 200), x + 112, y + 128, txt);
                hit(x, y, x + 224, y + 160, () -> {
                    if (mode == PICK) {
                        prefs.edit().putString(TARGET_KEY[pickSlot], ri.activityInfo.packageName).apply();
                        resolveTargets();
                        mode = SETTINGS;
                    } else {
                        mode = HOME;
                        launch(ri.activityInfo.packageName, ri.activityInfo.name);
                    }
                });
            }
            if (pages > 1) {
                navBtn(c, 520, "‹", page > 0, () -> page = Math.max(0, page - 1));
                txt.setTextSize(24); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text2);
                c.drawText((page + 1) + " / " + pages, 640, 681, txt);
                final int last = pages - 1;
                navBtn(c, 680, "›", page < last, () -> page = Math.min(last, page + 1));
            }
        }

        private void navBtn(Canvas c, float x, String s, boolean on, Runnable a) {
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.tile);
            c.drawRoundRect(x, 636, x + 80, 712, 21, 21, fill);
            stroke.setColor(on ? t.text : t.track); stroke.setStrokeWidth(3.5f);
            float cx = x + 40, d = s.equals("‹") ? 1 : -1;
            c.drawLine(cx + 6 * d, 662, cx - 6 * d, 674, stroke);
            c.drawLine(cx - 6 * d, 674, cx + 6 * d, 686, stroke);
            hit(x, 636, x + 80, 712, on ? a : () -> {});
        }

        private void subHeader(Canvas c, String title, Runnable back) {
            // Unterseiten verdecken den Meldungsplatz: Zurueckflaeche + Titel
            fill.setColor(t.bg); c.drawRect(24, 0, 860, 80, fill);
            int hb = hitBox.size();
            if (pressed == hb) { fill.setColor(t.pressed); c.drawRoundRect(24, 8, 96, 80, 21, 21, fill); }
            stroke.setColor(t.text); stroke.setStrokeWidth(3.5f);
            c.drawLine(66, 30, 54, 44, stroke); c.drawLine(54, 44, 66, 58, stroke);
            hit(24, 8, 96, 80, back);
            txt.setTypeface(bold); txt.setTextSize(28); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
            c.drawText(title, 112, 54, txt);
            txt.setTypeface(regular);
        }

        // ------------------------------------------------------------------ Einstellungen
        private void settings(Canvas c) {
            subHeader(c, "Einstellungen", () -> mode = HOME);
            // links: Anzeige + Startziele
            int acc = Math.max(0, Math.min(ACCENTS.length - 1, prefs.getInt("accent", 0)));
            int surf = Math.max(0, Math.min(NSURF - 1, prefs.getInt("surface", 0)));
            group(c, 40, 108, 632, 356, "Anzeige");
            int ch = themeChoice(prefs);
            String[] opts = {"Auto", "Dunkel", "Hell"}; int[] val = {0, 2, 1};
            for (int i = 0; i < 3; i++) {
                float x = 64 + i * 184;
                final int v = val[i];
                boolean on = ch == v;
                fill.setColor(on ? t.accent : t.bg);
                c.drawRoundRect(x, 160, x + 168, 224, 18, 18, fill);
                txt.setTextSize(28); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(on ? t.bg : t.text);
                c.drawText(opts[i], x + 84, 202, txt);
                hit(x, 160, x + 168, 224, () -> prefs.edit().putInt("theme", v).apply());
            }
            // Theme-Editor (eigene Seite): aktuelle Auswahl als Vorschau, Tippen oeffnet den Editor
            fill.setColor(t.bg); c.drawRoundRect(64, 248, 608, 328, 18, 18, fill);
            fill.setColor(t.accent); c.drawRoundRect(84, 266, 128, 310, 12, 12, fill);
            fill.setColor(t.tile); c.drawRoundRect(140, 266, 184, 310, 12, 12, fill);
            txt.setTextSize(26); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
            c.drawText("Theme-Editor", 204, 284, txt);
            txt.setTextSize(20); txt.setColor(t.text2);
            c.drawText(style != CockpitStyle.CUSTOM ? MyDesigns.styleName(MyDesignsUi.names(prefs), style) + " · " + (t.night ? "Nacht" : "Tag")
                    : ACCENT_NAMES[acc] + " · " + SURFACE_NAMES[t.night ? 0 : 1][surf], 204, 312, txt);
            txt.setTextSize(36); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.accent);
            c.drawText("›", 584, 302, txt);
            hit(64, 248, 608, 328, () -> mode = THEME);
            group(c, 40, 372, 632, 620, "Startziele");
            for (int i = 0; i < 3; i++) {
                float y = 422 + i * 66;
                final int slot = i;
                fill.setColor(t.bg); c.drawRoundRect(64, y, 608, y + 60, 16, 16, fill);
                txt.setTextSize(24); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
                c.drawText(TILE_LABEL[i], 88, y + 39, txt);
                String p = target[i];
                txt.setTextSize(26); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(p == null || p.isEmpty() ? t.hint : t.text);
                String lab = p == null || p.isEmpty() ? "nicht zugeordnet" : labels.containsKey(p) ? labels.get(p) : p;
                c.drawText(cut(lab, 300), 584, y + 40, txt);
                hit(64, y, 608, y + 60, () -> { pickSlot = slot; mode = PICK; page = 0; loadApps(); });
            }
            // rechts: Fahrzeugdaten + Datenquellen + Aktionen
            group(c, 648, 108, 1240, 360, "Fahrzeugdaten");
            float y = 196;
            String[] sl = settingsLines();
            line(c, 672, y, "Drehmoment", sl[0]);
            line(c, 672, y + 48, "Modell", sl[1]);
            line(c, 672, y + 96, "Tank", String.format(Locale.GERMANY, "Kapazität %.0f L", tankCapacity()));
            {   // v2.8: Displayhelligkeit folgt dem Kombi-Dimmer (CAN 0x14)
                float by = y + 144, cy = by - 8, x1 = 1216, x0 = 1148;
                boolean v = prefs.getBoolean(Brightness.PREF, true);
                if (pressed == hitBox.size()) { fill.setColor(t.pressed); c.drawRoundRect(660, by - 34, 1232, by + 14, 14, 14, fill); }
                txt.setTypeface(regular); txt.setTextSize(22); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
                c.drawText("Helligkeit", 672, by, txt);
                txt.setTextSize(26); txt.setColor(v ? t.text : t.text2);
                c.drawText(cut(v ? sl[3] : "Android (nicht gekoppelt)", 316), 816, by, txt);
                fill.setColor(v ? t.accent : t.track);
                c.drawRoundRect(x0, cy - 16, x1, cy + 16, 16, 16, fill);
                fill.setColor(v ? t.bg : t.text2);
                c.drawCircle(v ? x1 - 16 : x0 + 16, cy, 12, fill);
                hit(660, by - 34, 1232, by + 14, () -> prefs.edit().putBoolean(Brightness.PREF, !v).apply());
            }
            group(c, 648, 376, 1240, 620, "Datenquellen");
            line(c, 672, 464, "Karte", "© OpenStreetMap contributors");
            line(c, 672, 512, "Stand", sl[2]);
            txt.setTextSize(20); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("openstreetmap.org/copyright · Lizenz ODbL 1.0", 672, 560, txt);
            c.drawText("Tempolimit = Kartenschätzung, Verkehrszeichen gelten.", 672, 594, txt);
            button(c, 648, 636, 1236, 712, "Diagnose", () -> { mode = DIAG; readUpdateStatus(); });
            button(c, 40, 636, 632, 712, "Android-Einstellungen", () -> { mode = HOME; launch("com.android.settings", null); });
        }

        /** v2.6: Einstellungszeilen {Drehmoment, Modell, Stand} fuer beide Renderer. */
        static String[] settingsLines() {
            return new String[]{
                    Torque.valid() ? String.format(Locale.GERMANY, "%d Nm · %d kW", Math.round(Torque.nm), Math.round(Torque.kw)) : "— (" + Torque.why + ")",
                    String.format(Locale.GERMANY, "%.0f kg · cw %.2f · A %.2f m²", Torque.mass + Torque.load, Torque.cw, Torque.area),
                    SpeedLimit.datenstand.isEmpty() ? "kein Index" : SpeedLimit.datenstand + " · " + SpeedLimit.abdeckung,
                    Brightness.shortText()};
        }

        // ------------------------------------------------------------------ Farbwaehler (v2.5.7)
        static final float SL_X0 = 800, SL_X1 = 1212, SL_Y0 = 428, SL_DY = 62;

        private int sliderAt(float x, float y) {
            if (x < SL_X0 - 24 || x > SL_X1 + 24) return -1;
            for (int i = 0; i < 3; i++) { float sy = SL_Y0 + i * SL_DY; if (y >= sy - 6 && y < sy + 46) return i; }
            return -1;
        }

        private void setSlider(int i, float x) {
            float f = Math.max(0f, Math.min(1f, (x - SL_X0) / (SL_X1 - SL_X0)));
            float[] hsv = new float[3]; Color.colorToHSV(prefs.getInt("accent_custom", DEFAULT_CUSTOM), hsv);
            if (i == 0) hsv[0] = f * 359.9f; else hsv[i] = f;
            SharedPreferences.Editor ed = prefs.edit().putInt("accent_custom", Color.HSVToColor(hsv)).putInt("accent", CUSTOM);
            if (dragSlot != null) ed.putInt(dragSlot, CockpitStyle.CUSTOM);   // v2.5.13: bedienter Slot wird Eigen
            ed.apply();
        }

        /** Ziehen auf einem Farbregler; true = behandelt. */
        boolean drag(float x, float y) {
            if (dragSlider < 0 || mode != THEME) return false;
            tapX = x; setSlider(dragSlider, x);
            return true;
        }

        // ------------------------------------------------------------------ Theme-Editor (v2.5.6)
        private void themeEditor(Canvas c) {
            subHeader(c, "Theme-Editor", () -> mode = SETTINGS);
            int acc = Math.max(0, Math.min(ACCENTS.length - 1, prefs.getInt("accent", 0)));
            int surf = Math.max(0, Math.min(NSURF - 1, prefs.getInt("surface", 0)));
            int ni = t.night ? 0 : 1;
            // v2.5.13: aktives Cockpit-Design; Flaeche/Akzent/HSV stellen den gerade wirksamen Slot auf Eigen
            final boolean preset = style != CockpitStyle.CUSTOM;
            final String slotKey = t.night ? CockpitStyle.NIGHT_KEY : CockpitStyle.DAY_KEY;
            // Modus
            group(c, 40, 108, 632, 252, "Modus");
            txt.setTypeface(medium); txt.setTextSize(21); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(preset ? t.accent : t.text2);
            c.drawText(MyDesigns.styleName(MyDesignsUi.names(prefs), style), 605, 148, txt);
            txt.setTypeface(regular);
            int ch = themeChoice(prefs);
            String[] opts = {"Auto", "Dunkel", "Hell"}; int[] val = {0, 2, 1};
            for (int i = 0; i < 3; i++) {
                float x = 64 + i * 184;
                final int v = val[i];
                boolean on = ch == v;
                fill.setColor(on ? t.accent : t.bg);
                c.drawRoundRect(x, 164, x + 168, 228, 18, 18, fill);
                txt.setTextSize(28); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(on ? t.bg : t.text);
                c.drawText(opts[i], x + 84, 206, txt);
                hit(x, 164, x + 168, 228, () -> prefs.edit().putInt("theme", v).apply());
            }
            // Flaeche
            group(c, 40, 268, 632, 620, preset ? "Fläche · Auswahl aktiviert Eigen" : "Fläche (" + (t.night ? "Dunkel" : "Hell") + ")");
            for (int i = 0; i < NSURF; i++) {
                float y = 322 + i * 55;
                final int sv = i;
                int[] f = SURFACES[ni][i];
                boolean on = i == surf && !preset;
                fill.setColor(f[0]); c.drawRoundRect(64, y, 608, y + 48, 14, 14, fill);
                fill.setColor(f[1]); c.drawRoundRect(80, y + 8, 220, y + 40, 9, 9, fill);
                fill.setColor(t.accent); c.drawRoundRect(96, y + 21, 184, y + 29, 4, 4, fill);
                txt.setTextSize(24); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.night ? 0xFFF6F8F9 : 0xFF142025);
                c.drawText(SURFACE_NAMES[ni][i], 248, y + 33, txt);
                if (on) {
                    stroke.setColor(t.accent); stroke.setStrokeWidth(4); c.drawRoundRect(62, y - 2, 610, y + 50, 16, 16, stroke);
                    txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.accent); c.drawText("✓", 584, y + 35, txt);
                }
                hit(64, y, 608, y + 48, () -> prefs.edit().putInt("surface", sv).putInt(slotKey, CockpitStyle.CUSTOM).apply());
            }
            // Ueberschreitung: Warnfarbe + Toleranz (eigene Farbe, nie Akzent)
            txt.setTextSize(20); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("Über Limit", 64, 576, txt);
            int oc = Math.max(0, Math.min(2, prefs.getInt("over_color", 0)));
            for (int i = 0; i < 3; i++) {
                float x = 176 + i * 58; final int ov = i;
                fill.setColor(OVER_COLORS[i][t.night ? 0 : 1]); c.drawCircle(x + 22, 570, 18, fill);
                if (i == oc) { stroke.setColor(t.text); stroke.setStrokeWidth(3); c.drawCircle(x + 22, 570, 24, stroke); }
                hit(x - 4, 544, x + 48, 598, () -> prefs.edit().putInt("over_color", ov).apply());
            }
            // v2.5.12: keine Toleranz mehr (Warnung immer ab sichtbarem Limit + 1); stattdessen Schildmodus
            fill.setColor(t.bg); c.drawRoundRect(356, 548, 476, 594, 14, 14, fill);
            txt.setTextAlign(Paint.Align.CENTER); txt.setTextSize(20); txt.setColor(t.text);
            c.drawText(signOnlyOver() ? "Nur drüber" : "Schild ein", 416, 578, txt);
            hit(356, 548, 476, 594, () -> prefs.edit().putInt("limit_sign", signOnlyOver() ? 0 : 1).apply());
            fill.setColor(t.bg); c.drawRoundRect(488, 548, 608, 594, 14, 14, fill);
            txt.setColor(t.text);
            c.drawText(overStrong() ? "Deutlich" : "Dezent", 548, 578, txt);
            hit(488, 548, 608, 594, () -> prefs.edit().putInt("over_style", overStrong() ? 0 : 1).apply());
            // Akzentfarbe: 8 Felder (4 x 2) + Farbwaehler fuer "Eigene"
            int custom = prefs.getInt("accent_custom", DEFAULT_CUSTOM);
            group(c, 648, 108, 1240, 620, preset ? "Akzentfarbe · Auswahl aktiviert Eigen" : "Akzentfarbe · Band, Kurve, Tank, Regler");
            for (int i = 0; i < ACCENTS.length; i++) {
                int col = i % 4, row = i / 4;
                float x = 672 + col * 140, y = 164 + row * 108;
                final int a = i;
                boolean on = i == acc && !preset;
                fill.setColor(t.bg); c.drawRoundRect(x, y, x + 128, y + 98, 16, 16, fill);
                fill.setColor(accentColor(i, t.night, custom)); c.drawRoundRect(x + 14, y + 14, x + 114, y + 52, 12, 12, fill);
                txt.setTextSize(ACCENT_NAMES[i].length() > 10 ? 16 : 18); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(on ? t.text : t.text2);
                c.drawText(cut(ACCENT_NAMES[i], 122), x + 64, y + 82, txt);
                if (on) { stroke.setColor(t.text); stroke.setStrokeWidth(4); c.drawRoundRect(x - 2, y - 2, x + 130, y + 100, 18, 18, stroke); }
                hit(x, y, x + 128, y + 98, () -> prefs.edit().putInt("accent", a).putInt(slotKey, CockpitStyle.CUSTOM).apply());
            }
            // Farbwaehler (HSV): Farbton, Saettigung, Helligkeit – Tippen oder Ziehen, setzt "Eigene"
            float[] hsv = new float[3]; Color.colorToHSV(custom, hsv);
            txt.setTextSize(20); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("Eigene Farbe", 672, 410, txt);
            fill.setColor(custom | 0xFF000000); c.drawRoundRect(1112, 388, 1216, 418, 10, 10, fill);
            txt.setTextAlign(Paint.Align.RIGHT); txt.setTextSize(18);
            c.drawText(String.format(Locale.ROOT, "#%06X", custom & 0xFFFFFF), 1100, 410, txt);
            String[] sl = {"Farbton", "Sättigung", "Helligkeit"};
            for (int i = 0; i < 3; i++) {
                float y = SL_Y0 + i * SL_DY;
                txt.setTextAlign(Paint.Align.LEFT); txt.setTextSize(20); txt.setColor(t.text2);
                c.drawText(sl[i], 672, y + 27, txt);
                int n = i == 0 ? 7 : 2; int[] cols = new int[n];
                for (int j = 0; j < n; j++) {
                    float f = n == 1 ? 0 : j / (float) (n - 1);
                    cols[j] = i == 0 ? Color.HSVToColor(new float[]{f * 360f, 1f, 1f})
                            : i == 1 ? Color.HSVToColor(new float[]{hsv[0], f, Math.max(hsv[2], 0.35f)})
                            : Color.HSVToColor(new float[]{hsv[0], hsv[1], f});
                }
                fill.setShader(new LinearGradient(SL_X0, 0, SL_X1, 0, cols, null, Shader.TileMode.CLAMP));
                c.drawRoundRect(SL_X0, y + 6, SL_X1, y + 34, 14, 14, fill);
                fill.setShader(null);
                float v = i == 0 ? hsv[0] / 360f : hsv[i];
                float kx = SL_X0 + (SL_X1 - SL_X0) * v;
                fill.setColor(0xFFFFFFFF); c.drawCircle(kx, y + 20, 17, fill);
                stroke.setColor(0xFF142025); stroke.setStrokeWidth(3); c.drawCircle(kx, y + 20, 17, stroke);
            }
            button(c, 40, 636, 232, 712, "Standard", 24,
                    () -> prefs.edit().putInt("accent", 0).putInt("surface", 0).putInt("theme", 0).remove("accent_custom").remove("oem_logo").remove("over_color").remove("over_tol").remove("over_style").remove("limit_sign")
                            .remove(CockpitStyle.DAY_KEY).remove(CockpitStyle.NIGHT_KEY).apply());
            button(c, 248, 636, 440, 712, "Designs", 24, this::openDesigns);
            // Herstellerlogo ein/aus (Standard: an)
            boolean lg = logoOn(prefs);
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.tile);
            c.drawRoundRect(456, 636, 840, 712, 21, 21, fill);
            emblem.draw(c, 494, 674, 40, t.night ? 0xF6F8F9 : 0x142025, lg ? (t.night ? 0.80f : 0.70f) : 0.25f);
            txt.setTypeface(regular); txt.setTextSize(26); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
            c.drawText("Herstellerlogo", 528, 683, txt);
            fill.setColor(lg ? t.accent : t.track); c.drawRoundRect(740, 656, 812, 692, 18, 18, fill);
            fill.setColor(lg ? t.bg : t.text2); c.drawCircle(lg ? 794 : 758, 674, 13, fill);
            hit(456, 636, 840, 712, () -> prefs.edit().putBoolean("oem_logo", !logoOn(prefs)).apply());
            button(c, 856, 636, 1236, 712, "Fertig", () -> mode = SETTINGS);
        }

        // ------------------------------------------------------------------ Cockpit-Designs (v2.5.13, Spezifikation 4.2)
        private Bitmap[] thumbs;                 // 208 x 117 (v2.9), nur bei geoeffneter Seite; Index Design*2 + Nacht, 8/9 Maxim
        private volatile int thumbGen;
        private int thumbFor = -1;
        private int draftDay, draftNight;        // Entwurf: erst "Uebernehmen" schreibt
        private final Path cardClip = new Path();
        private final RectF cardRect = new RectF();

        void openDesigns() {
            draftDay = slotId(prefs, CockpitStyle.DAY_KEY);
            draftNight = slotId(prefs, CockpitStyle.NIGHT_KEY);
            Cockpit.Fonts.needAll(ctx);
            Cockpit.Fonts.needCircuit();
            mode = DESIGNS;
        }

        private void releaseThumbs() { thumbs = null; thumbFor = -1; thumbGen++; }

        /** Miniaturen der Normalszene je Design und Licht im Hintergrund (eingefrorene Werte, keine Live-Daten). */
        private void ensureThumbs() {
            final boolean logo = logoOn(prefs);
            int key = Cockpit.Fonts.gen * 2 + (logo ? 1 : 0);
            if (thumbs == null) thumbs = new Bitmap[10];
            if (thumbFor == key) return;
            thumbFor = key;
            final int gen = ++thumbGen;
            final Bitmap[] target = thumbs;
            final String ver = versionText;
            Cockpit.Fonts.EXEC.execute(() -> {
                VwEmblem em = new VwEmblem();
                for (int st = 1; st <= 4; st++) for (int n = 0; n < 2; n++) {
                    if (gen != thumbGen) return;
                    try {
                        final Bitmap bm = Bitmap.createBitmap(208, 117, Bitmap.Config.ARGB_8888);
                        Canvas cv = new Canvas(bm);
                        cv.scale(0.1625f, 0.1625f);
                        new Cockpit(st, n == 1, PRESET[st][n], ver).preview(cv, logo, em);
                        final int idx = st * 2 + n;
                        Cockpit.Fonts.UI.post(() -> {
                            if (gen == thumbGen && thumbs == target) { target[idx] = bm; DashView.dataChanged(); }
                        });
                    } catch (RuntimeException | OutOfMemoryError e) {
                        android.util.Log.w("K706Dash", "Miniatur", e);
                        return;
                    }
                }
            });
        }

        private void designs(Canvas c, boolean headless) {
            ensureThumbs();
            if (!headless) {   // eigene Kopfzeile; bei eingeblendeter QF-Leiste samt Treffern weglassen
                int hb = hitBox.size();
                if (pressed == hb) { fill.setColor(t.pressed); c.drawRoundRect(24, 8, 96, 80, 21, 21, fill); }
                stroke.setColor(t.text); stroke.setStrokeWidth(3.5f);
                c.drawLine(66, 30, 54, 44, stroke); c.drawLine(54, 44, 66, 58, stroke);
                hit(24, 8, 96, 80, () -> mode = THEME);
                txt.setTypeface(bold); txt.setTextSize(28); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
                c.drawText("Cockpit-Designs", 112, 54, txt);
                txt.setTypeface(regular); txt.setTextSize(22); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.text2);
                int th = themeChoice(prefs);
                c.drawText(THEME_NAMES[th < 0 || th > 2 ? 0 : th] + " · Vorschau", 1236, 52, txt);
            }
            designRow(c, 136, false);
            designRow(c, 410, true);
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.tile);
            c.drawRoundRect(40, 636, 632, 712, 21, 21, fill);
            txt.setTypeface(regular); txt.setTextSize(26); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text);
            c.drawText("Abbrechen", 336, 684, txt);
            hit(40, 636, 632, 712, () -> mode = THEME);
            hb = hitBox.size();
            fill.setColor(pressed == hb ? blend(t.accent, t.bg, 0.25f) : t.accent);
            c.drawRoundRect(648, 636, 1240, 712, 21, 21, fill);
            txt.setTypeface(bold); txt.setColor(t.bg);
            c.drawText("Übernehmen", 944, 684, txt);
            txt.setTypeface(regular);
            hit(648, 636, 1240, 712, () -> {
                prefs.edit().putInt(CockpitStyle.DAY_KEY, draftDay).putInt(CockpitStyle.NIGHT_KEY, draftNight).apply();
                mode = THEME;
            });
        }

        /** v2.9 (Astra Rev. 02): fuenf Karten 228 x 196 je Reihe, x = 40 + 243 i, Miniatur 208 x 117 bei (x+10, y+12). */
        private void designRow(Canvas c, float y, final boolean night) {
            txt.setTypeface(bold); txt.setTextSize(24); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
            c.drawText(night ? "Nacht" : "Tag", 40, y - 15, txt);
            txt.setTypeface(regular); txt.setTextSize(20); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.text2);
            c.drawText(night ? "Dunkel" : "Hell", 1240, y - 15, txt);
            int sel = night ? draftNight : draftDay;
            String[] names = MyDesignsUi.names(prefs);
            for (int i = 0; i < 5; i++) {
                final int id = i;
                float x = 40 + 243 * i;
                int hb = hitBox.size();
                fill.setColor(pressed == hb ? t.pressed : t.tile);
                c.drawRoundRect(x, y, x + 228, y + 196, 18, 18, fill);
                float px = x + 10, py = y + 12;
                Bitmap th = i == 0 || thumbs == null ? null : thumbs[i * 2 + (night ? 1 : 0)];
                if (th != null) {
                    cardRect.set(px, py, px + 208, py + 117);
                    cardClip.reset(); cardClip.addRoundRect(cardRect, 10, 10, Path.Direction.CW);
                    c.save(); c.clipPath(cardClip); c.drawBitmap(th, px, py, null); c.restore();
                } else {
                    Pal e = i == 0 ? derive(night ? NIGHT : DAY, prefs.getInt("accent", 0), prefs.getInt("surface", 0), prefs.getInt("accent_custom", DEFAULT_CUSTOM))
                            : PRESET[i][night ? 1 : 0];
                    c.save(); c.translate(px, py); c.scale(208f / 256f, 208f / 256f); miniature(c, 0, 0, e); c.restore();
                }
                txt.setTypeface(bold); txt.setTextSize(22); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(i == sel ? t.accent : t.text);
                c.drawText(cut(MyDesigns.styleName(names, i), 170), x + 14, y + 170, txt);
                txt.setTypeface(regular);
                if (i == sel) {
                    stroke.setColor(t.accent); stroke.setStrokeWidth(4);
                    c.drawRoundRect(x + 2, y + 2, x + 226, y + 194, 16, 16, stroke);
                    stroke.setStrokeWidth(3);
                    c.drawLine(x + 188, y + 161, x + 194, y + 167, stroke);
                    c.drawLine(x + 194, y + 167, x + 206, y + 154, stroke);
                }
                hit(x, y, x + 228, y + 196, () -> { if (night) draftNight = id; else draftDay = id; });
            }
        }

        /** Vereinfachte Vorschau (Eigen bzw. Platzhalter bis die Miniatur fertig ist): Hintergrund, Spur, Akzent, Kachel, 108. */
        private void miniature(Canvas c, float px, float py, Pal e) {
            fill.setColor(e.bg); c.drawRoundRect(px, py, px + 256, py + 144, 10, 10, fill);
            fill.setColor(e.tile); c.drawRoundRect(px + 12, py + 112, px + 244, py + 134, 6, 6, fill);
            stroke.setStrokeWidth(8); stroke.setColor(e.track); c.drawLine(px + 20, py + 30, px + 236, py + 30, stroke);
            stroke.setColor(e.accent); c.drawLine(px + 20, py + 30, px + 20 + 216 * 0.6f, py + 30, stroke);
            txt.setTypeface(bold); txt.setTextSize(50); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(e.text);
            c.drawText("108", px + 128, py + 94, txt);
            txt.setTypeface(regular);
        }

        private void group(Canvas c, float l, float tp, float rt, float b, String title) {
            fill.setColor(t.tile);
            c.drawRoundRect(l, tp, rt, b, 21, 21, fill);
            txt.setTypeface(regular); txt.setTextSize(24); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText(title, l + 24, tp + 40, txt);
        }

        private void line(Canvas c, float x, float y, String k, String v) {
            txt.setTextSize(22); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText(k, x, y, txt);
            txt.setTextSize(26); txt.setColor(t.text);
            c.drawText(cut(v, 400), x + 144, y, txt);
        }

        private void button(Canvas c, float l, float tp, float rt, float b, String label, Runnable a) { button(c, l, tp, rt, b, label, 26, a); }

        private void button(Canvas c, float l, float tp, float rt, float b, String label, float size, Runnable a) {
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.tile);
            c.drawRoundRect(l, tp, rt, b, 21, 21, fill);
            txt.setTypeface(regular); txt.setTextSize(size); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text);
            c.drawText(label, (l + rt) / 2, (tp + b) / 2 + 9, txt);
            hit(l, tp, rt, b, a);
        }

        // ------------------------------------------------------------------ Diagnose
        private void diag(Canvas c) {
            subHeader(c, "Diagnose", () -> mode = SETTINGS);
            List<String> l = diagLines(prefs, versionText, updateStatus);
            txt.setTypeface(regular); txt.setTextAlign(Paint.Align.LEFT); txt.setTextSize(20);
            float y = 120;
            for (String s : l) {
                txt.setColor(t.text);
                c.drawText(cut(s, 1200), 40, y, txt);
                y += 38;
            }
        }

        /** v2.6: Diagnosezeilen fuer beide Renderer (Canvas und nativ). */
        static List<String> diagLines(SharedPreferences prefs, String versionText, String updateStatus) {
            List<String> l = new ArrayList<>();
            l.add("Wächter: " + GuardService.status());
            l.add("Systemschicht: " + GuardService.rootStatus + " · Firewall " + GuardService.fwAt() + " · Werks-Tür-Popup " + GuardService.doorPopup);
            l.add(String.format(Locale.GERMANY, "CAN: %s · Alter %s · %d Frames · Box %s · Sitzung %d",
                    Car.canLive() ? "live" : "still", ms(Car.age(Car.lastCan)), Car.canFrames, Car.canVersion.isEmpty() ? "?" : Car.canVersion, Car.session));
            l.add("41/02 Drehzahl/Tempo/Werte: Alter " + ms(Car.age(Car.lastGroup2)) + " · " + rate(Car.rpmLog) + (Car.g2show() ? " · gültig" : " · ungültig"));
            l.add("0x16 Tempo (nur Diagnose): " + (Car.lastSpeed16 == 0 ? "–" : String.format(Locale.GERMANY, "%.1f km/h, Alter %s", Car.speed16, ms(Car.age(Car.lastSpeed16)))));
            l.add(String.format(Locale.GERMANY, "0x26 Lenkung (unkalibriert, Skala angenommen): %.1f° · %s", Car.steerDeg, rate(Car.steerLog)));
            l.add("Spannung: " + Car.voltSource() + String.format(Locale.GERMANY, " · CAN %.2f V · MCU %.1f V (Alter %s)", Car.volt, Car.mcuVolt, ms(Car.age(Car.lastMcuVolt))));
            l.add("Türen " + ms(Car.age(Car.lastGroup1)) + " · Warnlampen " + ms(Car.age(Car.lastGroup3))
                    + " · Wischwasser roh: " + (Car.g1() ? (Car.washer ? "niedrig" : "ok") : "–")
                    + " · Gurt F " + (Car.g1() ? (Car.belt ? "offen" : "ok") : "–")
                    + " · Beifahrer " + (Car.pbeltCode == 0 ? "nicht zugeordnet" : "Gurt " + Car.passengerBelt() + " Sitz " + Car.passengerSeat())
                    + " · 41/01 " + (Car.body1Ok ? String.format(Locale.ROOT, "%08x", Car.body1Extra) : "–"));
            // v2.8: Elektronik aus, Kombi-Dimmer -> Helligkeit, Fahrtenbuch
            l.add("Kombi: " + (Car.kombiOff ? "Elektronik aus (Platzhalter verworfen)" : "an") + " · Licht " + (Car.lightsNow() < 0 ? "–" : Car.lightsNow() == 1 ? "an" : "aus")
                    + " · 0x14 " + (Car.lastDim == 0 ? "nie empfangen" : Integer.toHexString(Car.dimmer) + ", Alter " + ms(Car.age(Car.lastDim))
                    + (Car.dimmerNow() >= 0 ? " (gültig)" : " (verfallen)"))                     // v2.13
                    + " · Helligkeit " + Brightness.describe() + " · Fahrtenbuch " + Fahrdaten.describe());
            l.add("Wetter: " + Weather.describe());                                                      // v2.13
            l.add(String.format(Locale.GERMANY, "GPS: %s · Alter %s · ±%.0f m · Kurs ±%.0f° · %d/%d Sat · %s",
                    Car.fixFresh(5000) ? "Fix" : "kein Fix", ms(Car.fixTime == 0 ? -1 : SystemClock.elapsedRealtime() - Car.fixTime),
                    Car.gpsAcc, Car.gpsBearingAcc, Car.satsUsed, Car.satsSeen, rate(Car.fixLog)));
            // v2.5.9: Rueckfahrkamera-Umschaltung (QF persist.sys.backcar_func) – aus, bis eine Kamera verbaut ist
            l.add("Rückfahrkamera-Umschaltung: " + ("false".equals(GuardService.prop("persist.sys.backcar_func")) ? "aus (Anzeige bleibt)" : "an")
                    + " · R-Gang " + (Car.mcuReverse == 1 ? "ja" : Car.mcuReverse == 0 ? "nein" : "–") + " · ändern: QF › Rückwärts › Backcar-Funktion");
            l.add("Tempolimit: " + SpeedLimit.status + " · Schild " + (SpeedLimit.shown() > 0 ? SpeedLimit.shown() + " km/h" : "aus")
                    + " · Index " + (SpeedLimit.indexOk ? SpeedLimit.datenstand : "fehlt") + " · " + SpeedLimit.matches + " Zuordnungen, " + SpeedLimit.ambiguous + " mehrdeutig");
            l.add("Tempowarnung: " + LimitWarn.describe(SystemClock.elapsedRealtime()));
            l.add("Drehmoment: " + Torque.describe());
            if (Native.active) {
                float[] f = Native.stats();
                l.add(String.format(Locale.GERMANY, "Render nativ (GL, MSAA %.0fx): p50 %.2f · p95 %.2f · p99 %.2f ms · Abstand p50 %.1f / p95 %.1f ms · verpasst %.2f %% · %.1f B/s · %.0f Bilder",
                        f[11], f[0], f[1], f[2], f[4], f[5], f[6], f[7], f[8]));
            } else l.add(String.format(Locale.GERMANY, "Render Canvas: p50 %.2f · p95 %.2f · p99 %.2f ms · Abstand p50 %.1f / p95 %.1f ms · verpasst %.2f %% · %.1f B/s · %d Bilder",
                    workP50, workP95, workP99, gapP50, gapP95, missedPct, fps, framesDrawn));
            l.add("NDK-Kern: " + Native.why + (Native.fft ? " · FFT nativ" : " · FFT Java") + (Native.bans().isEmpty() ? "" : " · Sperren " + Native.bans()));
            l.add("Motorgeräusch (FFT): " + EngineSound.state + (EngineSound.result.isEmpty() ? "" : " · " + EngineSound.result));
            l.add("Update: " + (updateStatus.isEmpty() ? "–" : updateStatus) + " · Hinweis " + (UpdateToast.last.isEmpty() ? "–" : UpdateToast.last));
            l.add("Startbildschirm: " + GuardService.prop("persist.sys.qf.launcher") + " · " + versionText + " (" + BuildInfo.CODE + ")"
                    + " · Abstürze 10 min: " + Prefs.recentCrashes(prefs));
            return l;
        }

        private void readUpdateStatus() { updateStatus = updateStatus(ctx); }

        /** Kurzstatus aus files/update/status.txt (SelfUpdate). */
        static String updateStatus(Context ctx) {
            String updateStatus;
            try {
                File f = new File(ctx.createDeviceProtectedStorageContext().getFilesDir(), "update/status.txt");
                if (!f.isFile()) return "kein Status";
                try (FileInputStream in = new FileInputStream(f)) {
                    byte[] b = new byte[512]; int n = in.read(b);
                    String s = new String(b, 0, Math.max(0, n), "UTF-8").trim();
                    int sp = s.indexOf(' ');
                    updateStatus = sp > 0 ? s.substring(sp + 1) : s;
                }
            } catch (Exception e) { updateStatus = "Status unlesbar"; }
            return updateStatus;
        }

        private static String rate(Car.Samples s) {
            float[] st = s.stats(60_000);
            if (st == null) return "keine Rate";
            return String.format(Locale.GERMANY, "%.2f Hz · Abstand p50 %.0f / p95 %.0f ms", st[2], st[0], st[1]);
        }

        private static String ms(long v) { return v < 0 ? "–" : v < 10_000 ? v + " ms" : (v / 1000) + " s"; }

        // ------------------------------------------------------------------ Symbole (monochrom, Canvas)
        private void tileIcon(Canvas c, int i, float cx, float cy, int col, int bgc) {
            stroke.setColor(col); stroke.setStrokeWidth(3); fill.setColor(col);
            switch (i) {
                case 0:   // Globus
                    c.drawCircle(cx, cy, 17, stroke);
                    r.set(cx - 7.5f, cy - 17, cx + 7.5f, cy + 17); c.drawOval(r, stroke);
                    c.drawLine(cx - 17, cy, cx + 17, cy, stroke);
                    break;
                case 1:   // Sprechblase mit drei Punkten
                    c.drawCircle(cx, cy, 16.5f, stroke);
                    tmpPath.reset(); tmpPath.moveTo(cx - 11.7f, cy + 11.7f); tmpPath.lineTo(cx - 18, cy + 18); tmpPath.lineTo(cx - 7, cy + 15.5f);
                    stroke.setColor(col); c.drawPath(tmpPath, stroke);
                    fill.setColor(col);
                    for (int k2 = -1; k2 <= 1; k2++) c.drawCircle(cx + k2 * 7, cy, 2.2f, fill);
                    break;
                case 2:   // YouTube: abgerundeter Bildschirm + Play-Dreieck (monochrom)
                    c.drawRoundRect(cx - 19, cy - 13, cx + 19, cy + 13, 8, 8, stroke);
                    tmpPath.reset();
                    tmpPath.moveTo(cx - 5, cy - 7); tmpPath.lineTo(cx + 8, cy); tmpPath.lineTo(cx - 5, cy + 7); tmpPath.close();
                    c.drawPath(tmpPath, fill);
                    break;
                default:  // 2x2-Raster
                    for (int a = 0; a < 2; a++) for (int b = 0; b < 2; b++) {
                        float x = cx - 15 + a * 19, y = cy - 15 + b * 19;
                        c.drawRoundRect(x, y, x + 11, y + 11, 2, 2, stroke);
                    }
            }
        }
        private final Path tmpPath = new Path();

        private void battery(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.2f); fill.setColor(col);
            c.drawRoundRect(cx - 13, cy - 8, cx + 13, cy + 10, 2, 2, stroke);
            c.drawRect(cx - 9, cy - 12, cx - 5, cy - 8, fill);
            c.drawRect(cx + 5, cy - 12, cx + 9, cy - 8, fill);
            c.drawLine(cx - 9.5f, cy + 1, cx - 4.5f, cy + 1, stroke);
            c.drawLine(cx + 4.5f, cy + 1, cx + 9.5f, cy + 1, stroke);
            c.drawLine(cx + 7, cy - 1.5f, cx + 7, cy + 3.5f, stroke);
        }

        private void wifi(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.6f); fill.setColor(col);
            float y = cy + 10;
            for (int i = 1; i <= 3; i++) {
                float rr = i * 7f;
                r.set(cx - rr, y - rr, cx + rr, y + rr);
                c.drawArc(r, 225, 90, false, stroke);
            }
            c.drawCircle(cx, y - 1, 2.4f, fill);
        }

        private void lock(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.2f);
            r.set(cx - 5.5f, cy - 12, cx + 5.5f, cy - 1);
            c.drawArc(r, 180, 180, false, stroke);
            c.drawLine(cx - 5.5f, cy - 6.5f, cx - 5.5f, cy - 2, stroke);
            c.drawLine(cx + 5.5f, cy - 6.5f, cx + 5.5f, cy - 2, stroke);
            c.drawRoundRect(cx - 8.5f, cy - 2, cx + 8.5f, cy + 11, 2, 2, stroke);
            fill.setColor(col); c.drawCircle(cx, cy + 4.5f, 1.6f, fill);
        }

        private void gnss(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.2f); fill.setColor(col);
            c.drawCircle(cx, cy, 8, stroke);
            c.drawCircle(cx, cy, 3, fill);
            c.drawLine(cx, cy - 13, cx, cy - 8, stroke); c.drawLine(cx, cy + 8, cx, cy + 13, stroke);
            c.drawLine(cx - 13, cy, cx - 8, cy, stroke); c.drawLine(cx + 8, cy, cx + 13, cy, stroke);
        }

        private void modeIcon(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.4f); fill.setColor(col);
            c.drawCircle(cx, cy, 12.5f, stroke);
            r.set(cx - 12.5f, cy - 12.5f, cx + 12.5f, cy + 12.5f);
            c.drawArc(r, 270, 180, true, fill);
        }

        private void thermo(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.2f); fill.setColor(col);
            c.drawRoundRect(cx - 4, cy - 15, cx + 4, cy + 4, 4, 4, stroke);
            c.drawCircle(cx, cy + 8, 6, stroke);
            c.drawCircle(cx, cy + 8, 2.5f, fill);
            c.drawLine(cx, cy + 5, cx, cy - 4, stroke);
            c.drawLine(cx + 8, cy - 12, cx + 12, cy - 12, stroke);
            c.drawLine(cx + 8, cy - 7, cx + 12, cy - 7, stroke);
        }

        private void pump(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.2f);
            c.drawRoundRect(cx - 11, cy - 13, cx + 3, cy + 14, 2, 2, stroke);
            c.drawLine(cx - 8, cy - 4, cx, cy - 4, stroke);
            tmpPath.reset();
            tmpPath.moveTo(cx + 3, cy - 2); tmpPath.lineTo(cx + 8, cy - 2); tmpPath.lineTo(cx + 8, cy + 9);
            tmpPath.lineTo(cx + 11, cy + 9); tmpPath.lineTo(cx + 11, cy - 7); tmpPath.lineTo(cx + 7, cy - 12);
            c.drawPath(tmpPath, stroke);
        }

        private void torqueIcon(Canvas c, float cx, float cy, int col) {
            stroke.setColor(col); stroke.setStrokeWidth(2.4f);
            r.set(cx - 12, cy - 12, cx + 12, cy + 12);
            c.drawArc(r, 140, 260, false, stroke);
            c.drawLine(cx, cy, cx + 7, cy - 8, stroke);
            fill.setColor(col); c.drawCircle(cx, cy, 2.6f, fill);
        }

        // ------------------------------------------------------------------ Touch
        private void hit(float l, float tp, float rt, float b, Runnable a) {
            if (!interactive) return;
            hitBox.add(new float[]{l, tp, rt, b});
            hitAct.add(a);
        }

        int hitIndex(float x, float y) {
            for (int i = hitBox.size() - 1; i >= 0; i--) {
                float[] b = hitBox.get(i);
                if (x >= b[0] && x < b[2] && y >= b[1] && y < b[3]) return i;
            }
            return -1;
        }

        /** HOME-Kacheln: Index 0..3 der Kacheln; sonst Index der Trefferflaeche. */
        /** Letzte Touch-Position (logisch) – fuer Schieberegler im Farbwaehler. */
        float tapX, tapY;
        private int dragSlider = -1;
        private String dragSlot;

        void down(float x, float y) {
            tapX = x; tapY = y;
            pressed = hitIndex(x, y);
            dragSlider = mode == THEME ? sliderAt(x, y) : -1;
            dragSlot = t.night ? CockpitStyle.NIGHT_KEY : CockpitStyle.DAY_KEY;   // beim Druecken aktiver Slot
            if (dragSlider >= 0) { setSlider(dragSlider, x); pressed = -1; }
            fadeTile = -1;
        }

        void clearFade() { fadeTile = -1; }

        void release(boolean fire) {
            dragSlider = -1;
            int i = pressed;
            pressed = -1;
            if (i < 0) return;
            if (mode == HOME) {
                int tile = tileOf(i);
                if (tile >= 0) { fadeTile = tile; fadeStart = SystemClock.uptimeMillis(); }
            }
            if (fire && i < hitAct.size()) {
                try { hitAct.get(i).run(); } catch (RuntimeException e) { android.util.Log.w("K706Dash", "tap", e); }
            }
        }

        private int tileOf(int hitIdx) {
            if (hitIdx < 0 || hitIdx >= hitBox.size()) return -1;
            float[] b = hitBox.get(hitIdx);
            for (int i = 0; i < 4; i++) if (TILES[i][0] == b[0] && TILES[i][1] == b[1]) return i;
            return -1;
        }

        // ------------------------------------------------------------------ Hilfen
        // v2.5.7: MAG (PWA des eigenen Servers) als Eintrag im App-Raster. Die URL steht nur auf dem Geraet
        // (files/mag_url bzw. Prefs "mag_url"), nie im Repo. Installierte WebAPK fuer die URL wird bevorzugt.
        static final String MAG_PKG = "k706.mag";

        String magUrl() {
            String u = prefs.getString("mag_url", "");
            try {
                File f = new File(ctx.getExternalFilesDir(null), "mag_url");
                if (f.isFile()) {
                    byte[] b = new byte[512];
                    int n; try (FileInputStream in = new FileInputStream(f)) { n = in.read(b); }
                    String s = n > 0 ? new String(b, 0, n, "UTF-8").trim() : "";
                    if (s.startsWith("https://") || s.startsWith("http://")) u = s;
                }
            } catch (Exception ignored) {}
            return u;
        }

        void openMag() {
            String u = magUrl();
            if (u.isEmpty()) { android.util.Log.w("K706Dash", "MAG-URL fehlt (files/mag_url)"); return; }
            try {
                Intent i = new Intent(Intent.ACTION_VIEW, Uri.parse(u)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                String pkg = null;
                for (ResolveInfo q : pm.queryIntentActivities(i, 0))
                    if (q.activityInfo.packageName.startsWith("org.chromium.webapk")) { pkg = q.activityInfo.packageName; break; }
                if (pkg == null && pm.getLaunchIntentForPackage("com.android.chrome") != null) pkg = "com.android.chrome";
                if (pkg != null) i.setPackage(pkg);
                ctx.startActivity(i);
            } catch (RuntimeException e) { android.util.Log.w("K706Dash", "MAG", e); }
        }

        void launch(String pkg, String act) {
            if (MAG_PKG.equals(pkg)) { openMag(); return; }
            try {
                Intent i = act == null ? pm.getLaunchIntentForPackage(pkg)
                        : new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(new ComponentName(pkg, act));
                if (i == null) return;
                ctx.startActivity(i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED));
            } catch (RuntimeException e) { android.util.Log.w("K706Dash", "launch " + pkg, e); }
        }

        String findBrowser() {
            try {
                ResolveInfo ri = pm.resolveActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.openstreetmap.org")), 0);
                if (ri != null && ri.activityInfo != null && !"android".equals(ri.activityInfo.packageName)
                        && pm.getLaunchIntentForPackage(ri.activityInfo.packageName) != null) return ri.activityInfo.packageName;
                for (ResolveInfo q : pm.queryIntentActivities(new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.openstreetmap.org")), 0))
                    if (pm.getLaunchIntentForPackage(q.activityInfo.packageName) != null) return q.activityInfo.packageName;
            } catch (RuntimeException ignored) {}
            return "";
        }

        private String findNav() {
            try {
                ResolveInfo ri = pm.resolveActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("geo:0,0?q=")), 0);
                if (ri != null && ri.activityInfo != null && !"android".equals(ri.activityInfo.packageName)
                        && pm.getLaunchIntentForPackage(ri.activityInfo.packageName) != null) return ri.activityInfo.packageName;
            } catch (RuntimeException ignored) {}
            return pm.getLaunchIntentForPackage(NAV_FALLBACK) != null ? NAV_FALLBACK : "";
        }

        /** Offscreen-Vorschau: synchron laden (Http-Thread, nicht UI). */
        void loadAppsNow() { apps = null; appsWorker().run(); }

        /** Startbare Apps samt Icons/Labels im Hintergrund laden (nie in onDraw). Feste Sortierung. */
        private void loadApps() {
            if (apps != null) return;
            new Thread(appsWorker(), "apps").start();
        }

        private Runnable appsWorker() {
            return () -> {
                try {
                    List<ResolveInfo> l = pm.queryIntentActivities(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0);
                    List<ResolveInfo> out = new ArrayList<>();
                    final Map<ResolveInfo, String> lab = new HashMap<>();
                    for (ResolveInfo ri : l) {
                        if (ri.activityInfo.packageName.equals(ctx.getPackageName())) continue;
                        out.add(ri);
                        String s = String.valueOf(ri.loadLabel(pm));
                        lab.put(ri, s.toLowerCase(Locale.GERMANY));
                        String key = ri.activityInfo.packageName + "/" + ri.activityInfo.name;
                        Drawable d;
                        try { d = ri.loadIcon(pm); } catch (RuntimeException e) { d = null; }
                        synchronized (Painter.this) { labels.put(key, s); if (d != null) icons.put(key, d); }
                    }
                    Collections.sort(out, (a, b) -> lab.get(a).compareTo(lab.get(b)));
                    // MAG-PWA vorn einreihen
                    ResolveInfo mag = new ResolveInfo();
                    mag.activityInfo = new android.content.pm.ActivityInfo();
                    mag.activityInfo.packageName = MAG_PKG; mag.activityInfo.name = "pwa";
                    synchronized (Painter.this) { labels.put(MAG_PKG + "/pwa", "MAG"); labels.put(MAG_PKG, "MAG"); }
                    out.add(0, mag);
                    apps = out;
                    DashView.dataChanged();
                } catch (RuntimeException e) { android.util.Log.w("K706Dash", "apps", e); }
            };
        }

        String label(String pkg) {
            if (MAG_PKG.equals(pkg)) return "MAG";
            try { return String.valueOf(pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0))); }
            catch (Exception e) { return pkg; }
        }

        /**
         * v2.5.5 Hysterese: die angezeigte Stufe wechselt erst, wenn der Wert die Stufengrenze um "band"
         * ueberschreitet -> kein Flackern 121/122 bei 10 Hz, aber jede echte Aenderung sofort.
         */
        static int hyst(int shown, float v, float step, float band) {
            int n = Math.round(v / step) * Math.round(step);
            if (shown == Integer.MIN_VALUE) return n;
            return Math.abs(v - shown) > step * 0.5f + band ? n : shown;
        }
        private int spHyst = Integer.MIN_VALUE, rpmHyst = Integer.MIN_VALUE, nmHyst = Integer.MIN_VALUE, kwHyst = Integer.MIN_VALUE;

        private static String fmt1(float v) { return String.format(Locale.GERMANY, "%.1f", v); }
        private static String fmtInt(int v) { return String.format(Locale.GERMANY, "%,d", v); }

        private static int blend(int a, int b, float u) {
            int ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
            int br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
            return 0xFF000000 | (Math.round(ar + (br - ar) * u) << 16) | (Math.round(ag + (bg - ag) * u) << 8) | Math.round(ab + (bb - ab) * u);
        }

        private String cut(String s, float max) {
            if (txt.measureText(s) <= max) return s;
            int n = txt.breakText(s, true, max - txt.measureText("…"), null);
            return s.substring(0, Math.max(0, n)) + "…";
        }
    }
}
