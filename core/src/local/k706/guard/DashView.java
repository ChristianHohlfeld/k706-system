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
 * K706-Homescreen, Canvas-Rueckfall (logischer Raum 1280 x 720, skaliert). Ein selbst gezeichneter Bildschirm im
 * Prozess des Systemdienstes – kein eigener UI-Prozess, keine Bibliotheken. Gezeichnet wird nur, wenn der native
 * GL-Renderer nicht startet oder ausfaellt (GlDashView/RenderWatch -> DashActivity).
 *
 * v2.15 (Astra Rev. 3): dieselben drei Familien Apex, Maxim und Nitro wie nativ, je Hell und Dunkel, mit denselben
 * Daten und Bedienelementen und vereinfachten statischen Effekten: kein Fluss, keine Partikel, kein Schwappen,
 * keine aufpoppenden Werte. Statische Teile liegen je Familie/Palette in einer Bitmap; Messwerte kommen als
 * unveraenderliche Werte aus Car (Empfang/Zeitstempel im Dienst). Keine IO/Binder in onDraw.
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

    @Override public void onHidden() { shown = false; ui.removeCallbacks(tick); ui.removeCallbacks(dataTick); dataPending = false; p.release(false); p.clearFade(); p.astra.release(); }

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
        p.colorPage = false;
        p.pressed = -1;
        p.clearFade();
        invalidate();
    }

    /** Zurueck-Taste: Unterseite schliessen. @return true, wenn etwas geschlossen wurde. */
    @Override public boolean back() {
        if (p.mode == Painter.HOME) return false;
        // v2.15: Farben -> Design-Seite; Design-Seite -> Einstellungen (Entwurf wird verworfen)
        if (p.mode == Painter.THEME && p.colorPage) { p.colorPage = false; invalidate(); return true; }
        p.mode = p.mode == Painter.DIAG || p.mode == Painter.PICK || p.mode == Painter.THEME || p.mode == Painter.DESIGNS ? Painter.SETTINGS : Painter.HOME;
        invalidate();
        return true;
    }

    // ==========================================================================================
    /** Zeichnet den Zustand; auch offscreen nutzbar (Http /dash.png). */
    static final class Painter {
        static final int HOME = 0, APPS = 1, DIAG = 2, SETTINGS = 3, PICK = 4, THEME = 5, DESIGNS = 6, GARAGE = 7, MYDESIGNS = 8;   // GARAGE (v2.7), MYDESIGNS (v2.9): nur nativ; DESIGNS zeigt im Canvas ab v2.15 die Design-Seite

        /**
         * v2.15 (Astra Rev. 3, Abschnitt 2): unveraenderliche UI-Palette einer Familie in einer Helligkeit, opak.
         * Zuordnung der Rollen: bg -> bg, panel -> tile/toast, press -> pressed, ink -> text, sub -> text2/tick,
         * a -> accent, b -> accent2, rail -> track, edge -> divider, caution -> hint, danger -> crit.
         */
        static final class Pal {
            final int fam;
            final boolean night;
            final int bg, tile, pressed, toast, text, text2, accent, accent2, track, tick, divider, hint, crit, histTop, histBot,
                    tip, key, sky, trail;
            Pal(int fam, boolean night, int[] r) {
                this.fam = fam; this.night = night;
                bg = r[Family.R_BG]; tile = r[Family.R_PANEL]; pressed = r[Family.R_PRESS]; toast = r[Family.R_PANEL];
                text = r[Family.R_INK]; text2 = r[Family.R_SUB]; tick = r[Family.R_SUB]; accent = r[Family.R_A]; accent2 = r[Family.R_B];
                track = r[Family.R_RAIL]; divider = r[Family.R_EDGE]; hint = r[Family.R_CAUTION]; crit = r[Family.R_DANGER];
                tip = r[Family.R_TIP]; key = r[Family.R_KEY]; sky = r[Family.R_SKY]; trail = r[Family.R_TRAIL];
                histTop = (accent & 0x00FFFFFF) | 0x60000000; histBot = accent & 0x00FFFFFF;
            }
        }
        private static final Pal[] PALS = new Pal[2 * Family.COUNT];
        private static final long[] PAL_KEY = new long[2 * Family.COUNT];

        /** Palette je Familie, Helligkeit und Farboverride; gleiches Objekt = gleiche Farben (Schluessel der statischen Ebene). */
        static synchronized Pal pal(int fam, boolean night, boolean colorOn, int color) {
            if (!Family.valid(fam)) fam = Family.APEX;
            int i = fam * 2 + (night ? 1 : 0);
            long key = colorOn ? (1L << 32) | (color & 0xFFFFFFFFL) : 0;
            if (PALS[i] == null || PAL_KEY[i] != key) { PALS[i] = new Pal(fam, night, Family.palette(fam, night, colorOn, color)); PAL_KEY[i] = key; }
            return PALS[i];
        }
        static Pal resolve(SharedPreferences p, int fam, boolean night) {
            boolean on = Family.colorOn(p, fam);
            return pal(fam, night, on, on ? Family.color(p, fam) : 0);
        }
        /** Apex Dunkel/Hell ohne Override; die Http-Vorschau (theme=day|night) erzwingt damit nur die Helligkeit. */
        static final Pal NIGHT = new Pal(Family.APEX, true, Family.palette(Family.APEX, true)),
                DAY = new Pal(Family.APEX, false, Family.palette(Family.APEX, false));
        static final int SIGN_RING = 0xFFD53339, SIGN_IN = 0xFFFFFFFF, SIGN_NUM = 0xFF14181B;
        /** v2.6.4: gruener Ring ums Schild, solange das gemessene Tempo das Limit einhaelt [0 Nacht, 1 Tag]. */
        static final int[] OK_RING = {0xFF30D158, 0xFF248A3D};
        static final int BG = NIGHT.bg;
        static final String[] THEME_NAMES = {"Auto", "Hell", "Dunkel"};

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
        /** Wirksame Familie dieses Bildes (genau einmal je Bild aufgeloest). */
        int fam = Family.APEX;
        private boolean famColorOn;
        private final RectF r = new RectF();
        private final long[] hT = new long[512];
        private final float[] hV = new float[512];
        int pressed = -1;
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
            try {
                PackageInfo pi = pm.getPackageInfo(ctx.getPackageName(), 0);
                String vn = pi.versionName == null ? BuildInfo.VERSION : pi.versionName.trim();
                while (vn.startsWith("v") || vn.startsWith("V")) vn = vn.substring(1);
                versionText = "v" + vn;
            } catch (Exception e) { versionText = "v" + BuildInfo.VERSION; }
            resolveTargets();
        }

        void onShown() { resolveTargets(); }

        // ------------------------------------------------------------------ Familie und Helligkeit (v2.15)
        /** "theme": 0 Auto (folgt dem Android-Nachtmodus), 1 Hell, 2 Dunkel. */
        static int themeChoice(SharedPreferences p) { return Family.theme(p); }

        static boolean systemNight(Context c) {
            Configuration cf = c.getApplicationContext().getResources().getConfiguration();
            return (cf.uiMode & Configuration.UI_MODE_NIGHT_MASK) != Configuration.UI_MODE_NIGHT_NO;
        }

        /** Nur die Helligkeit (Apex-Grundpalette Hell oder Dunkel). */
        static Pal basePalette(Context c) { return Family.night(Prefs.get(c), systemNight(c)) ? NIGHT : DAY; }

        /** Wirksame Palette (Familie, Helligkeit, Farboverride) – auch fuer Fenster- und Systemleistenfarbe (DashActivity). */
        static Pal palette(Context c) {
            SharedPreferences p = Prefs.get(c);
            return resolve(p, Family.get(p), basePalette(c).night);
        }

        static final int DEFAULT_CUSTOM = 0xFF4FC3F7;
        /** Bis v2.14 Eigen-Akzent/Flaeche; seit v2.15 gibt es nur die drei Familien, die Vorschau erzwingt nur die Helligkeit. */
        static Pal derive(Pal b, int idx, int surf, int custom) { return b; }

        /** Gespeicherte Alt-ID eines Slots; fehlend, ungueltig oder falscher Typ -> 0 Eigen (nur dieser Slot). Schreibt nie. */
        static int slotId(SharedPreferences p, String key) { return Family.legacySlot(p, key); }

        // v2.5.10 Ueberschreitung: eigene Warnfarbe (unabhaengig vom Akzent und von der Familie)
        static final String[] OVER_NAMES = {"Rot", "Gelb", "Magenta"};
        static final int[][] OVER_COLORS = {{0xFFFF453A, 0xFFD70015}, {0xFFFFD60A, 0xFF9A7400}, {0xFFFF2D92, 0xFFC2006B}};
        private int pi(String k, int d) { try { return prefs.getInt(k, d); } catch (ClassCastException e) { return d; } }
        int overColor() { int i = pi("over_color", 0); return OVER_COLORS[i < 0 || i > 2 ? 0 : i][t.night ? 0 : 1]; }
        /** v2.5.12: strikte Warnregel ohne Toleranz (alter Wert "over_tol" wird ignoriert). Schild: 0 = immer (Standard), 1 = nur bei Ueberschreitung. */
        boolean signOnlyOver() { return pi("limit_sign", 0) == 1; }
        /** v2.5.11: Darstellungsstaerke der Ueberschreitung – 0 = dezent (Standard), 1 = deutlich (wie 2.5.10). */
        boolean overStrong() { return pi("over_style", 0) == 1; }
        int okColor() { return OK_RING[t.night ? 0 : 1]; }
        /**
         * v2.6.4: Limit eingehalten = frischer Messwert, freigegebenes Limit (dasselbe, das das Schild zeigt) und
         * Tempo <= Limit. Kein eigener Warnfilter: nur aus demselben LimitGate-Frame wie die Warnung.
         */
        static boolean limitKept(LimitGate.Frame fr, int signLimit) {
            return !fr.warning && fr.speed != LimitGate.MISSING && fr.limit > 0 && fr.limit == signLimit && fr.speed <= fr.limit;
        }

        // ------------------------------------------------------------------ Transformation
        float toLogicalX(float sx) { return (sx - ox) / k; }
        float toLogicalY(float sy) { return (sy - oy) / k + ly0; }

        /** Nur Offscreen-Vorschau (Http /dash.png?theme=day): erzwungene Helligkeit. */
        Pal forced;
        /** Nur Offscreen-Vorschau (/dash.png?limit=NN): Schild erzwingen, um die Ueberschreitungsdarstellung zu pruefen. */
        int previewLimit;
        private int gestureKey = Integer.MIN_VALUE;

        /**
         * @param sysTop  >0: QF-Systemleiste dauerhaft sichtbar -> eigene Kopfzeile unterdruecken, Rest darunter einpassen
         * @return 0 = naechstes Bild am Displaytakt, sonst Verzoegerung in ms bis zum naechsten noetigen Bild
         */
        long draw(Canvas c, int w, int h, boolean animate, int sysTop) {
            // Eine Aufloesung je Bild: Helligkeit (forced hat Vorrang), Familie, Palette. Schreibt nur die einmalige Migration.
            boolean night = forced != null ? forced.night : basePalette(ctx).night;
            fam = Family.get(prefs);
            famColorOn = Family.colorOn(prefs, fam);
            t = resolve(prefs, fam, night);
            boolean headless = sysTop > 0;
            // Wechsel von Seite, Inset, Helligkeit oder Familie waehrend einer Geste: Druck verwerfen
            int gk = (((mode * 2 + (colorPage ? 1 : 0)) * 2 + (headless ? 1 : 0)) * 2 + (night ? 1 : 0)) * 4 + fam;
            if (gk != gestureKey) {
                if (gestureKey != Integer.MIN_VALUE && (pressed >= 0 || dragSlider >= 0)) release(false);
                gestureKey = gk;
            }
            if (mode != THEME && mode != DESIGNS) { if (thumbs != null) releaseThumbs(); draftFam = -1; colorPage = false; }
            ly0 = headless && mode != HOME ? 80 : 0;
            float availH = h - sysTop, logH = 720 - ly0;
            k = Math.min(w / 1280f, availH / logH);
            ox = (w - 1280 * k) / 2; oy = sysTop + (availH - logH * k) / 2;
            // Grundfarbe nur, wenn der opake Vollbild-Layer die Flaeche nicht ohnehin deckt
            boolean covered = animate && mode == HOME && !headless && ox <= 0.5f && oy <= 0.5f
                    && ox + 1280 * k >= w - 0.5f && oy + 720 * k >= h - 0.5f && layerCurrent();
            if (!covered) c.drawColor(t.bg);
            c.save();
            c.translate(ox, oy);
            c.scale(k, k);
            c.translate(0, -ly0);
            hitBox.clear(); hitAct.clear();
            long now = SystemClock.uptimeMillis();
            long next = 1000 - System.currentTimeMillis() % 1000 + 5;   // Uhr / Gueltigkeiten
            boolean anim = false;
            if (mode == HOME) {
                anim |= home(c, now, animate, headless);
                next = Math.min(next, homeNext);
            } else {
                if (!headless) header(c, now);
                if (mode == APPS || mode == PICK) appGrid(c, now);
                else if (mode == SETTINGS) settings(c);
                else if (mode == THEME || mode == DESIGNS) anim |= themeEditor(c);
                else diag(c);
                anim |= pressed >= 0;
            }
            c.restore();
            if (anim && animate) return 0;
            return next;
        }

        // ------------------------------------------------------------------ HOME (drei Familien, statische Effekte)
        private long homeNext;
        private boolean fontsAsked;
        private Bitmap layer;
        private Pal layerFor;
        private int layerGen = -1;
        private String layerVer;

        private boolean layerCurrent() { return layer != null && layerFor == t && layerGen == Cockpit.Fonts.gen && versionText.equals(layerVer); }

        private Typeface face(int id) {
            Typeface[] f = Cockpit.Fonts.snapshot();
            return f[id] != null ? f[id] : Cockpit.Fonts.fallback(id);
        }

        /** Statische Teile einmal je Familie, Palette und Schriftgeneration in eine Bitmap (keine Pfade/Texte je Bild). */
        private void buildLayer() {
            if (layer == null) layer = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
            layer.eraseColor(t.bg);
            drawStatic(new Canvas(layer), fam);
            layer.setHasAlpha(false);
            layerFor = t; layerGen = Cockpit.Fonts.gen; layerVer = versionText;
        }

        private void drawStatic(Canvas c, int f) {
            if (f == Family.MAXIM) maximStatic(c);
            else if (f == Family.NITRO) nitroStatic(c);
            else apexStatic(c);
        }

        private final AstraFallback astra = new AstraFallback();
        private final long[] accT = new long[512]; private final float[] accV = new float[512]; private float lastCourse = -1;
        private boolean home(Canvas c, long now, boolean animate, boolean headless) {
            long at=SystemClock.elapsedRealtime();
            boolean valid=Car.g2show() && !Car.kombiOff;
            String gear="—";
            if(Native.active)try { gear=Native.driveGlyph(); } catch(Throwable ignored) {}
            homeNext=251; // same native freshness deadline also while GLES has failed
            frame(SystemClock.elapsedRealtime());
            // 2.22.1 (H4): dieselben Messwerte wie im GLES-Cockpit – Bordspannung, Verbindungen, Fahrkurs, Drehzahlverlauf,
            // Beschleunigung aus dem Fahrzeugtempo. Nichts davon wird geschaetzt.
            parseStatus();
            int hist=valid?histCopy(at):0,sp=valid?Car.speedLog.copyAfter(at-1300,accT,accV):0;
            // Fahrkurs wie im GLES-Cockpit: gilt ab 5 km/h, im Stand bleibt der letzte stehen, ohne frischen Standort ein Strich
            if(Car.fixFresh(3_000)&&Car.gpsBearing>=0&&Car.gpsSpeed>=5)lastCourse=Car.gpsBearing;
            astra.extras(Car.displayVolt(),stWifi||stPaused,stVpn,Car.fixFresh(5_000),
                Car.fixFresh(3_000)&&lastCourse>=0?lastCourse:Float.NaN,
                valid?AstraFallback.accel(accT,accV,sp,at):Float.NaN,hT,hV,hist,at,gapMaxCached);
            astra.draw(c,fam,t.night,v==Integer.MIN_VALUE?-1:v,valid&&rpmHyst!=Integer.MIN_VALUE?rpmHyst:-1,valid?Car.fuel:-1,
                valid?Car.outTemp:Float.NaN,tankCapacity(),clockText(),gear,Car.g1()&&Car.handbrake&&!Car.kombiOff,strong?warn:0,showSign);
            if(astra.loading())homeNext=50;
            homeWarnings(c,now);
            if(showSign)sign(c,512*1.25f,176*1.25f);   // 2.22: im Fenster (Mitte), in allen Themes
            for(int i=0;i<4;i++) {
                final int action=i;float[] a=AstraFallback.APPS[fam][i];
                hit(a[0]*1.25f,a[1]*1.25f,(a[0]+a[2])*1.25f,(a[1]+a[3])*1.25f,()->openTile(action));
            }
            hit(772*1.25f,0,1280,80,()->mode=SETTINGS);   // 2.22: Statusfeld oben rechts
            return false;
        }

        /** HOME warning parity: critical > update toast > belt/voltage; door stays independent. */
        private void homeWarnings(Canvas c,long now){
            int ink=AstraFallback.ink(fam,t.night), surface=AstraFallback.surface(fam,t.night);
            float cx=512;   // 2.22: Meldungen stehen im Fenster in der Bildmitte
            DoorSignal ds=Car.doorSignal();
            c.save();c.scale(1.25f,1.25f);
            if(ds.open!=0||ds.stale()){
                fill.setColor(t.accent);c.drawRect(cx-131.5f,140.5f,cx-60.5f,211.5f,fill);
                fill.setColor(surface);c.drawRect(cx-130,142,cx-62,210,fill);
                c.save();c.translate(cx-96-32-368,176-32-10);
                doorGlyph.draw(c,ink,alpha(ink,.7f),surface,t.hint,ds.open,ds.stale());c.restore();
            }
            if(ds.nextMs>0)homeNext=Math.min(homeNext,ds.nextMs+1);
            List<String> crit=slotCrit,hint=slotHint;crit.clear();hint.clear();
            if(Car.g3()&&Car.oilWarn)crit.add("Öldruck");
            if(Car.g3()&&Car.battWarn)crit.add("Ladekontrolle");
            boolean drv=Car.g1()&&Car.belt,pas=Kombi.passengerWarn(Car.passengerBelt(),Car.passengerSeat());
            if(drv||pas)hint.add(drv?(pas?"Gurt Fahrer + Beifahrer":"Gurt Fahrer"):"Gurt Beifahrer");
            float volt=Car.displayVolt();
            if(volt>0&&(volt<11.8f||volt>15)&&Car.g2show()&&Car.rpm>=500)hint.add("Bordspannung "+fmt1(volt)+" V");
            float a=UpdateToast.alpha(now);String msg="";int color=ink;
            if(!crit.isEmpty()){msg=crit.get(0)+(crit.size()>1?" · +1":"");color=0xffffffff;}
            else if(a>=0){msg=UpdateToast.dashText;homeNext=Math.min(homeNext,33);}
            else if(!hint.isEmpty())msg=hint.get(0)+(hint.size()>1?" · +1":"");
            if(!msg.isEmpty()){
                txt.setTypeface(face(CockpitTypeData.INTER_B));txt.setTextSize(20);
                float w=Math.min(490,txt.measureText(msg)+32);
                fill.setColor(crit.isEmpty()?surface:0xffd92832);r.set(cx-w/2,87,cx+w/2,123);c.drawRoundRect(r,18,18,fill);
                text(c,msg,cx,113,20,color,face(CockpitTypeData.INTER_B),Paint.Align.CENTER);
            }
            c.restore();
        }

        // ------------------------------------------------------------------ Messwerte dieses Bildes (genau ein Warnzustand)
        private LimitGate.Frame fr;
        private LimitWarn.State ls;
        private boolean over, strong, showSign, spValid, gps, rpmValid, tOk, course, loadOk;
        private int warn, signLimit, v = Integer.MIN_VALUE, kept;
        private float bandSp, fuel = -1, tqNow, maxTq = 160f;
        private int spHyst = Integer.MIN_VALUE, rpmHyst = Integer.MIN_VALUE, nmHyst = Integer.MIN_VALUE, kwHyst = Integer.MIN_VALUE;

        private void frame(long nowE) {
            ls = limitState(nowE);
            fr = ls.frame;
            over = fr.warning;
            signLimit = over ? fr.limit : ls.sign;
            showSign = CockpitStyle.signVisible(over, signOnlyOver(), signLimit) && !(Car.kombiOff && !over);   // v2.8
            strong = over && overStrong();
            warn = overColor();
            if (ls.until > nowE) homeNext = Math.min(homeNext, ls.until - nowE + 5);   // Ablauf ohne Callback neu zeichnen
            // Tempo: Anzeige ohne Interpolation; Warnung ausschliesslich aus fr
            float sp = Car.displaySpeed();
            gps = Car.displaySpeedGps();
            spValid = sp >= 0;
            spHyst = spValid ? hyst(spHyst, sp, 1f, 0.3f) : Integer.MIN_VALUE;
            v = spHyst; bandSp = spValid ? sp : 0;
            if (v != Integer.MIN_VALUE && fr.speed != LimitGate.MISSING) {
                if (over) { v = fr.speed; bandSp = fr.speed; }
                else if (fr.limit > 0 && fr.speed <= fr.limit) { if (v > fr.limit) v = fr.limit; if (bandSp > fr.limit) bandSp = fr.limit; }
            }
            kept = showSign && limitKept(fr, signLimit) ? okColor() : 0;
            rpmValid = Car.g2show() && Car.rpm >= 0;
            rpmHyst = rpmValid ? hyst(rpmHyst, Car.rpm, 10f, 6f) : Integer.MIN_VALUE;
            float nm = Torque.nm, kw = Torque.kw;
            loadOk = Torque.valid() && !Float.isNaN(nm) && !Float.isNaN(kw);
            nmHyst = loadOk ? hyst(nmHyst, nm, 1f, 3f) : Integer.MIN_VALUE;
            kwHyst = loadOk ? hyst(kwHyst, kw, 1f, 0.8f) : Integer.MIN_VALUE;
            tqNow = loadOk ? nm : 0;
            if (loadOk && nm > maxTq) maxTq = nm;
            boolean g2 = Car.g2show();
            tOk = g2 && !Float.isNaN(Car.outTemp) && Car.outTemp > -60 && Car.outTemp < 80;
            fuel = g2 && Car.fuel >= 0 && Car.fuel < 120 ? Car.fuel : -1;
            // GPS-Kurs nur bei hasBearing, Fix <= 2 s, >= 10 km/h, Kursgenauigkeit <= 20 Grad
            course = Car.fixFresh(2_000) && Car.gpsBearing >= 0 && Car.gpsSpeed >= 10 && Car.gpsBearingAcc >= 0 && Car.gpsBearingAcc <= 20;
        }

        private int numColor() { return v == Integer.MIN_VALUE ? t.text2 : strong ? warn : t.text; }

        // v2.5.15: Texte nur bei Wertaenderung formatieren
        private int spKey = Integer.MIN_VALUE, nmKey = Integer.MIN_VALUE, kwKey = Integer.MIN_VALUE, courseKey = -1;
        private String spStr = "", nmStr = "", kwStr = "", courseStr = "";
        private String speedText() {
            if (v == Integer.MIN_VALUE) return "—";
            if (v != spKey) { spKey = v; spStr = String.valueOf(v); }
            return spStr;
        }
        private String rpmText() {
            if (!rpmValid) return "—";
            if (rpmHyst != rpmKey) { rpmKey = rpmHyst; rpmStr = fmtInt(rpmHyst); }
            return rpmStr;
        }
        private String tempText() {
            if (!tOk) return "—";
            int key = Math.round(Car.outTemp * 10);
            if (key != tempKey) { tempKey = key; tempStr = fmt1(key / 10f).replace('-', '−'); }
            return tempStr;
        }
        private String fuelText() {
            if (fuel < 0) return "—";
            if (Math.round(fuel) != fuelKey) { fuelKey = Math.round(fuel); fuelStr = String.valueOf(fuelKey); }
            return fuelStr;
        }
        private String nmText() {
            if (!loadOk) return "—";
            if (nmHyst != nmKey) { nmKey = nmHyst; nmStr = String.valueOf(nmHyst).replace('-', '−'); }
            return nmStr;
        }
        private String kwText() {
            if (!loadOk) return "—";
            if (kwHyst != kwKey) { kwKey = kwHyst; kwStr = String.valueOf(kwHyst).replace('-', '−'); }
            return kwStr;
        }
        private static final String[] DIRS = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
        private String courseText() {
            int b = Math.round(Car.gpsBearing) % 360;
            if (b != courseKey) { courseKey = b; courseStr = DIRS[Math.round(b / 45f) % 8] + " " + b + "°"; }
            return courseStr;
        }
        private long clockMin = -1; private String clockText = "";
        private String clockText() {
            long min = System.currentTimeMillis() / 60_000;
            if (min != clockMin) { clockText = clock.format(new Date()); clockMin = min; }
            return clockText;
        }

        // ------------------------------------------------------------------ Kopfzeile
        private boolean header(Canvas c, long now) {
            parseStatus();
            if (mode != HOME) {   // Unterseiten: Uhr links, Status rechts, Zurueckflaeche + Titel ueber subHeader
                txt.setLetterSpacing(0);
                txt.setTypeface(bold); txt.setColor(t.text); txt.setTextSize(32); txt.setTextAlign(Paint.Align.LEFT);
                c.drawText(clockText(), 40, 53, txt);
                txt.setTypeface(regular);
                status(c, 920, 42, 28, 137, 190, 244, 296);
                hit(880, 0, 1280, 80, () -> mode = mode == SETTINGS ? HOME : SETTINGS);
                return false;
            }
            if (fam == Family.APEX) text(c, clockText(), 45, 52, 30, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            else if (fam == Family.NITRO) text(c, clockText(), 40, 52, 30, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            boolean anim = slot(c, now);                  // Meldungen > Update > Hinweise > VW-Emblem (Bestand)
            if (fam == Family.MAXIM) status(c, 850, 38, 25, 120, 171, 220, -1);
            else if (fam == Family.APEX) status(c, 993, 42, 25, 122, 171, 221, -1);
            else status(c, 922, 42, 28, 139, 193, 244, 300);
            if (fam == Family.MAXIM) hit(820, 0, 1108, 71, () -> mode = SETTINGS);
            else hit(880, 0, 1280, 80, () -> mode = SETTINGS);
            return anim;
        }

        /** Batterie + Spannung unmittelbar beim WLAN, VPN, GNSS, optional Modus (Abstaende relativ zur Batterie). */
        private void status(Canvas c, float xb, float y, float dv, float dw, float dl, float dg, float dm) {
            float v = Car.displayVolt();
            int vc = v > 0 && (v < 11.8f || v > 15.0f) ? t.hint : t.text;
            battery(c, xb, y, vc);
            text(c, v > 0 ? voltText(v) : "— V", xb + dv, y + 9, 23, v > 0 ? vc : t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            boolean gnssOk = Car.fixFresh(5_000);
            wifi(c, xb + dw, y, stWifi || stPaused ? t.text : t.track);
            lock(c, xb + dl, y, stVpn ? t.text : t.track);
            gnss(c, xb + dg, y, gnssOk ? t.text : t.track);
            if (dm > 0) modeIcon(c, xb + dm, y, t.text);
        }

        // ------------------------------------------------------------------ Textwerkzeuge
        private void text(Canvas c, String s, float x, float y, float size, int col, Typeface tf, Paint.Align al) {
            textT(c, s, x, y, size, col, tf, al, 0, 1f);
        }

        private void textT(Canvas c, String s, float x, float y, float size, int col, Typeface tf, Paint.Align al, float trackPx, float sx) {
            setText(size, col, tf, al, trackPx, sx);
            c.drawText(s, x, y, txt);
            txt.setLetterSpacing(0); txt.setTextScaleX(1f);
        }

        private void setText(float size, int col, Typeface tf, Paint.Align al, float trackPx, float sx) {
            txt.setTypeface(tf); txt.setTextSize(size); txt.setColor(col); txt.setTextAlign(al);
            txt.setLetterSpacing(trackPx / size); txt.setTextScaleX(sx);
        }

        /** Breite bis zur Einheit messen und die Ziffern hoechstens auf maxW stauchen (Abschnitt 3, lange Zahlen). */
        private float fitX(String s, float size, Typeface tf, float trackPx, float sx, float maxW) {
            setText(size, 0, tf, Paint.Align.LEFT, trackPx, sx);
            float w = txt.measureText(s);
            txt.setLetterSpacing(0); txt.setTextScaleX(1f);
            return w > maxW && w > 0 ? sx * maxW / w : sx;
        }

        /** Zahl mit Einheit: LEFT = Zahl ab x, Einheit dahinter; RIGHT = Einheit endet bei x. */
        private void numUnit(Canvas c, String num, String unit, float x, float y, float size, int col, int ucol, Typeface tf, Paint.Align al) {
            setText(size, col, tf, Paint.Align.LEFT, 0, 1f);
            float nw = txt.measureText(num), uw = txt.measureText(unit), gap = size * 0.25f;
            float x0 = al == Paint.Align.RIGHT ? x - uw - gap - nw : x;
            c.drawText(num, x0, y, txt);
            txt.setColor(ucol);
            c.drawText(unit, x0 + nw + gap, y, txt);
        }

        private static int alpha(int c, float a) { return (c & 0x00FFFFFF) | (Math.round(255 * Math.max(0f, Math.min(1f, a))) << 24); }

        private static Path poly(float... xy) {
            Path p = new Path();
            p.moveTo(xy[0], xy[1]);
            for (int i = 2; i + 1 < xy.length; i += 2) p.lineTo(xy[i], xy[i + 1]);
            p.close();
            return p;
        }

        private void vGradient(Canvas c, Path p, float y0, float y1, int... cols) {
            fill.setShader(new LinearGradient(0, y0, 0, y1, cols, null, Shader.TileMode.CLAMP));
            c.drawPath(p, fill);
            fill.setShader(null);
        }

        private void vGradientRect(Canvas c, float l, float tp, float rt, float b, int... cols) {
            fill.setShader(new LinearGradient(0, tp, 0, b, cols, null, Shader.TileMode.CLAMP));
            c.drawRect(l, tp, rt, b, fill);
            fill.setShader(null);
        }

        /** Monochrome Dock-Symbole (Zeichenflaeche 44 px) in beliebiger Groesse. */
        private void icon(Canvas c, int i, float cx, float cy, float size, int col, int bgc) {
            c.save();
            c.scale(size / 44f, size / 44f, cx, cy);
            tileIcon(c, i, cx, cy, col, bgc);
            c.restore();
        }

        /** n schraege Balken (Logozeichen ///). */
        private void slashes(Canvas c, float x, float y, int n, float w, float h, float skew, float step, int... cols) {
            for (int i = 0; i < n; i++) {
                float l = x + i * step;
                fill.setColor(cols[i % cols.length]);
                c.drawPath(poly(l + skew, y, l + skew + w, y, l + w, y + h, l, y + h), fill);
            }
        }

        private void star(Canvas c, float cx, float cy, float rr, int col) {
            float q = rr * 0.28f;
            fill.setColor(col);
            c.drawPath(poly(cx, cy - rr, cx + q, cy - q, cx + rr, cy, cx + q, cy + q, cx, cy + rr, cx - q, cy + q, cx - rr, cy, cx - q, cy - q), fill);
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

        /** Gemeinsamer Platz [464, 14, 816, 70): kritisch > Update-Hinweis > Hinweis > VW-Emblem. */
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
            return fading;
        }

        private final List<String> slotCrit = new ArrayList<>(4), slotHint = new ArrayList<>(8);

        // ------------------------------------------------------------------ VW-Emblem (Astra, Neugestaltung v2.5.12)
        // VwEmblem: flaches Abzeichen 48 x 48 oben mittig (Apex/Nitro y39, Maxim y36), in ink; immer monochrom,
        // kein Chrom/Schatten/Glow/Hintergrund, keine Animation ausser sanftem Ausblenden bei Statusmeldungen.
        private final VwEmblem emblem = new VwEmblem();
        private float logoVis = -1; private long logoT;

        static boolean logoOn(SharedPreferences p) {
            try { return p.getBoolean("oem_logo", true); } catch (ClassCastException e) { return true; }
        }

        private boolean logo(Canvas c, long now, float target) {
            if (!logoOn(prefs)) { logoVis = -1; return false; }
            if (logoVis < 0) { logoVis = target; logoT = now; }
            float dt = Math.max(0, Math.min(100, now - logoT)); logoT = now;
            float step = dt / 220f;
            if (logoVis < target) logoVis = Math.min(target, logoVis + step); else if (logoVis > target) logoVis = Math.max(target, logoVis - step);
            if (logoVis > 0.001f) emblem.draw(c, 640, fam == Family.MAXIM ? 36 : 39, 48, t.text & 0x00FFFFFF, logoVis * (t.night ? 0.9f : 0.85f));
            return logoVis != target;
        }

        // ================================================================== Apex · Rundinstrument (Abschnitt 3)
        static final float AX = 640, AY = 344;
        private static float apexDeg(float kmh) { return 145f + 250f * Math.max(0f, Math.min(1f, kmh / 180f)); }
        private final Path apexTip = poly(200, 0, 260, -6, 258, 6);

        private void apexStatic(Canvas c) {
            boolean n = t.night;
            vGradientRect(c, 0, 0, 1280, 720, t.sky, t.bg, t.bg);
            // obere Flanken: 2-px-Schraffur auf 8-px-Raster, 32 Grad, ink 8 % (ohne Kreis)
            Path fl = poly(0, 66, 1280, 66, 1280, 136, 880, 213, 400, 213, 0, 136);
            Path ring = new Path(); ring.addCircle(AX, AY, 272, Path.Direction.CW);
            fl.op(ring, Path.Op.DIFFERENCE);
            c.save(); c.clipPath(fl);
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setStrokeWidth(2); stroke.setColor(alpha(t.text, 0.08f));
            float dx = (float) (154 / Math.tan(Math.toRadians(32)));
            for (float x = -dx; x < 1280; x += 8) c.drawLine(x, 220, x + dx, 66, stroke);
            c.restore();
            // seitliche Linien symmetrisch aus dem Kreis hinaus, ruhende Lichtstreifen
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f);
            c.drawLine(0, 136, 400, 213, stroke); c.drawLine(1280, 136, 880, 213, stroke);
            c.drawLine(0, 535, 420, 500, stroke); c.drawLine(1280, 535, 860, 500, stroke);
            stroke.setColor(alpha(t.accent, 0.7f)); stroke.setStrokeWidth(2.5f);
            float[][] st = {{20, 80, 90}, {190, 93, 72}, {95, 113, 75}, {300, 104, 70}, {180, 156, 80}, {255, 183, 140}};
            for (float[] s : st) {
                float y1 = s[1] + s[2] * 0.19f;
                c.drawLine(s[0], s[1], s[0] + s[2], y1, stroke);
                c.drawLine(1280 - s[0], s[1], 1280 - s[0] - s[2], y1, stroke);
            }
            stroke.setStrokeWidth(3);
            c.drawLine(255, 512, 400, 500, stroke); c.drawLine(1025, 512, 880, 500, stroke);
            // Kopf: Trenner, APEX ///
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f); c.drawLine(151, 28, 151, 56, stroke);
            textT(c, "APEX", 177, 50, 22, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT, 5f, 1f);
            slashes(c, 270, 36, 3, 5, 14, 6, 9, t.accent);
            // Instrument: Fassung 3 px, Metallkante 2 px, radiales Zifferblatt
            fill.setColor(t.key); c.drawCircle(AX, AY, 269, fill);
            int[] metal = n ? new int[]{0xFF899BA6, 0xFF222E38, 0xFF566471, 0xFF151C24, 0xFF3D4853, 0xFF899BA6}
                    : new int[]{0xFFFBFDFE, 0xFF7B898D, 0xFFE5EBEC, 0xFF909B9F, 0xFFEFF3F5, 0xFFFBFDFE};
            stroke.setShader(new SweepGradient(AX, AY, metal, null)); stroke.setStrokeWidth(2); stroke.setColor(0xFFFFFFFF);
            c.drawCircle(AX, AY, 265, stroke);
            stroke.setShader(null);
            int[] dial = n ? new int[]{0xFF182128, 0xFF12191E, 0xFF0C1115, 0xFF020508} : new int[]{0xFFFFFFFF, 0xFFF7F9F9, 0xFFE0E6E7, 0xFFB1BCBE};
            fill.setShader(new RadialGradient(AX, AY, 264, dial, new float[]{0f, 0.45f, 0.8f, 1f}, Shader.TileMode.CLAMP));
            c.drawCircle(AX, AY, 264, fill);
            fill.setShader(null);
            stroke.setColor(alpha(t.divider, 0.6f)); stroke.setStrokeWidth(1.5f);
            r.set(AX - 152, AY - 152, AX + 152, AY + 152); c.drawArc(r, 200, 140, false, stroke);
            // Bahn r245, 12 px
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(t.track); stroke.setStrokeWidth(12);
            r.set(AX - 245, AY - 245, AX + 245, AY + 245); c.drawArc(r, 145, 250, false, stroke);
            // 91 Striche alle 2 km/h: aussen r235, innen r224/214/206, Breiten 1,35/2,2/3,5
            for (int kv = 0; kv <= 180; kv += 2) {
                double a = Math.toRadians(apexDeg(kv));
                float ri = kv % 20 == 0 ? 206 : kv % 10 == 0 ? 214 : 224;
                stroke.setStrokeWidth(kv % 20 == 0 ? 3.5f : kv % 10 == 0 ? 2.2f : 1.35f);
                stroke.setColor(kv % 10 == 0 ? t.text : t.text2);
                float cs = (float) Math.cos(a), sn = (float) Math.sin(a);
                c.drawLine(AX + ri * cs, AY + ri * sn, AX + 235 * cs, AY + 235 * sn, stroke);
            }
            for (int kv = 0; kv <= 180; kv += 20) {
                double a = Math.toRadians(apexDeg(kv));
                text(c, String.valueOf(kv), AX + 180 * (float) Math.cos(a), AY + 180 * (float) Math.sin(a) + 10, 29, t.text,
                        face(CockpitTypeData.BARLOW_B), Paint.Align.CENTER);
            }
            stroke.setStrokeCap(Paint.Cap.ROUND);
            // links: Drehzahl, 35 Segmente, Verlauf
            textT(c, "DREHZAHL", 48, 229, 16, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT, 1.6f, 1f);
            text(c, "U/min", 346, 305, 20, t.text2, face(CockpitTypeData.INTER), Paint.Align.RIGHT);
            fill.setColor(t.track);
            for (int i = 0; i < 35; i++) c.drawRect(49 + 8.6f * i, 333, 55.1f + 8.6f * i, 350, fill);
            stroke.setColor(alpha(t.divider, 0.5f)); stroke.setStrokeWidth(1);
            for (int i = 0; i <= 3; i++) { float y = 388 + 67 * i / 3f; c.drawLine(48, y, 346, y, stroke); }
            text(c, "−30 s", 48, 482, 17, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            text(c, "Jetzt", 346, 482, 17, t.text2, face(CockpitTypeData.INTER), Paint.Align.RIGHT);
            // rechts: rundes Tankschauglas um (1104,296), 41 gravierte (passive) Striche im Ring r88–99
            fill.setColor(t.key); c.drawCircle(1104, 296, 106, fill);
            stroke.setColor(t.divider); stroke.setStrokeWidth(2); c.drawCircle(1104, 296, 104, stroke);
            stroke.setColor(alpha(t.text2, 0.7f)); stroke.setStrokeWidth(2); stroke.setStrokeCap(Paint.Cap.BUTT);
            for (int i = 0; i < 41; i++) {
                double a = Math.toRadians(90 + 360.0 * i / 41);
                float cs = (float) Math.cos(a), sn = (float) Math.sin(a), ro = i % 5 == 0 ? 99 : 95;
                c.drawLine(1104 + 88 * cs, 296 + 88 * sn, 1104 + ro * cs, 296 + ro * sn, stroke);
            }
            stroke.setStrokeCap(Paint.Cap.ROUND);
            fill.setColor(n ? 0xFF0A1216 : 0xFFE9EEEF); c.drawCircle(1104, 296, 79, fill);
            stroke.setColor(t.divider); stroke.setStrokeWidth(2); c.drawCircle(1104, 296, 80, stroke);
            pump(c, 1054, 441, t.accent);
            textT(c, "KRAFTSTOFF", 1105, 495, 14, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.CENTER, 2.5f, 1f);
            thermo(c, 983, 577, t.accent);
            text(c, "Außen", 1007, 585, 20, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            // Dock: durchlaufende Linie y620, vier Felder (40+300i,621,300,91), Trennung 1,5 px
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f);
            c.drawLine(40, 620, 1240, 620, stroke);
            for (int i = 1; i < 4; i++) c.drawLine(40 + 300 * i, 646, 40 + 300 * i, 686, stroke);
            for (int i = 0; i < 4; i++) {
                icon(c, i, 40 + 300 * i + 75, 666, 30, t.accent, t.bg);
                text(c, TILE_LABEL[i], 40 + 300 * i + 109, 674, 23, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            }
            text(c, versionText, 640, 713, 16, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
        }

        private void apex(Canvas c, long nowE) {
            float u = spValid ? Math.max(0f, Math.min(1f, bandSp / 180f)) : 0;
            r.set(AX - 245, AY - 245, AX + 245, AY + 245);
            stroke.setStrokeCap(Paint.Cap.BUTT);
            if (spValid && u > 0) {
                int core = famColorOn ? t.accent : t.night ? 0xFF83FF32 : 0xFF3A9810;
                int glow = famColorOn ? t.accent : t.night ? 0xFF58FB35 : 0xFF5FD82D;
                stroke.setColor(alpha(glow, 0.22f)); stroke.setStrokeWidth(13); c.drawArc(r, 145, 250 * u, false, stroke);
                stroke.setColor(core); stroke.setStrokeWidth(6); c.drawArc(r, 145, 250 * u, false, stroke);
                if (strong && fr.limit > 0 && fr.limit < bandSp) {   // Deutlich: Bogen zwischen Limit und Tempo in Warnfarbe
                    float a0 = apexDeg(fr.limit);
                    stroke.setColor(warn); c.drawArc(r, a0, apexDeg(bandSp) - a0, false, stroke);
                }
            }
            if (over && fr.limit <= 180) {   // Limitmarke nur bei aktiver Warnung; Dezent neutral, Deutlich Warnfarbe
                double a = Math.toRadians(apexDeg(fr.limit));
                stroke.setColor(strong ? warn : t.text2); stroke.setStrokeWidth(3);
                c.drawLine(AX + 236 * (float) Math.cos(a), AY + 236 * (float) Math.sin(a), AX + 254 * (float) Math.cos(a), AY + 254 * (float) Math.sin(a), stroke);
            }
            stroke.setStrokeCap(Paint.Cap.ROUND);
            if (spValid) {   // Spitze im gedrehten Lokalsystem, weisse Fase 2 px
                c.save(); c.translate(AX, AY); c.rotate(apexDeg(bandSp));
                fill.setColor(famColorOn ? t.tip : t.night ? 0xFFBAFF4C : 0xFF0B5A2D); c.drawPath(apexTip, fill);
                stroke.setColor(0xFFFFFFFF); stroke.setStrokeWidth(2); stroke.setStrokeJoin(Paint.Join.MITER); c.drawPath(apexTip, stroke);
                stroke.setStrokeJoin(Paint.Join.ROUND);
                c.restore();
            }
            String s = speedText();
            textT(c, s, 640, 398, 158, numColor(), face(CockpitTypeData.INTER_B), Paint.Align.CENTER, -8f, s.length() >= 3 ? 0.81f : 0.96f);
            fill.setColor(strong ? warn : t.accent);
            if (strong) c.drawRect(577, 423, 703, 431, fill); else c.drawRect(577, 427, 703, 430, fill);
            textT(c, gps ? "KM/H · GPS" : "KM/H", 640, 267, 18, strong ? warn : t.text2, face(CockpitTypeData.INTER_B), Paint.Align.CENTER, 3.8f, 1f);
            if (course && !showSign && !over) text(c, courseText(), 640, 472, 22, t.text, face(CockpitTypeData.INTER_B), Paint.Align.CENTER);
            if (showSign) sign(c, 640, 515);
            // links
            String rs = rpmText();
            textT(c, rs, 44, 309, 83, rpmValid ? t.text : t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT, -3f,
                    fitX(rs, 83, face(CockpitTypeData.INTER_B), -3f, 1f, 228));
            int lit = rpmValid ? Math.max(0, Math.min(35, Math.round(rpmHyst / 200f))) : 0;
            fill.setColor(t.accent);
            for (int i = 0; i < lit; i++) c.drawRect(49 + 8.6f * i, 333, 55.1f + 8.6f * i, 350, fill);
            history(c, 48, 388, 298, 67, t.accent, 3.5f, t.bg, nowE);
            int lc = loadOk ? t.text : t.text2;
            numUnit(c, nmText(), "Nm", 48, 585, 26, lc, lc, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            numUnit(c, kwText(), "kW", 346, 585, 26, lc, lc, face(CockpitTypeData.INTER_B), Paint.Align.RIGHT);
            numUnit(c, tempText(), "°C", 1233, 585, 26, tOk ? t.text : t.text2, tOk ? t.text : t.text2, face(CockpitTypeData.INTER_B), Paint.Align.RIGHT);
            numUnit(c, fuelText(), "L", 1082, 456, 44, fuel >= 0 ? t.text : t.text2, fuel >= 0 ? t.text : t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            tank(c, Family.APEX);
        }

        // ================================================================== Maxim · Blick aus der Boxengasse
        /** Diagonale (757,0) -> (500,543). */
        private static float mdx(float y) { return 757f - 257f * y / 543f; }
        /** Boxengasse ist auch bei Tag dunkel: eigene helle Schrift. */
        static final int PIT_INK = 0xFFFFF5EC, PIT_SUB = 0xFFEBCEDC;
        private static final int[] MAXIM_KEY = {0xFF59142E, 0xFF3E1026};

        private static float fieldY(float x) { return x <= 545 ? 523 : x >= 617 ? 489 : 523 - 34 * (x - 545) / 72f; }

        private void maximStatic(Canvas c) {
            boolean n = t.night;
            fill.setColor(t.bg); c.drawRect(0, 0, 1280, 720, fill);
            // Perspektive rechts hinter der Diagonale: Himmel, Sonne mit sechs Schnittlinien, Berge, Fahrbahn
            Path right = poly(mdx(71), 71, 1110, 71, 1110, 471, 617, 471, 545, 505, mdx(505), 505);
            c.save(); c.clipPath(right);
            vGradientRect(c, 480, 71, 1110, 338, n ? new int[]{0xFF360E38, 0xFFA21D47, 0xFFFF9866} : new int[]{0xFFFFA2A0, 0xFFFFD5BA, 0xFFFFF7D8});
            fill.setShader(new LinearGradient(0, 187, 0, 338, n ? 0xFFFFE9A6 : 0xFFFFF6CF, n ? 0xFFFFA46E : 0xFFFFCDA0, Shader.TileMode.CLAMP));
            c.drawCircle(826, 276, 89, fill);
            fill.setShader(null);
            fill.setColor(n ? 0xFFE0566A : 0xFFFFD9BE);
            for (int i = 0; i < 6; i++) { float y = 292 + i * 8; c.drawRect(730, y, 925, y + 1.5f + i * 0.7f, fill); }
            fill.setColor(n ? 0xFF8C2F4E : 0xFFE6A4A4);
            c.drawPath(poly(480, 338, 560, 296, 620, 312, 690, 270, 760, 322, 800, 338), fill);
            c.drawPath(poly(860, 338, 930, 300, 990, 318, 1060, 262, 1110, 250, 1110, 338), fill);
            fill.setColor(n ? 0xFF5A1F3C : 0xFFD08A92);
            c.drawPath(poly(480, 338, 520, 318, 580, 330, 640, 312, 700, 338), fill);
            c.drawPath(poly(930, 338, 1000, 306, 1060, 322, 1110, 300, 1110, 338), fill);
            fill.setColor(n ? 0xFF2B0E26 : 0xFFB57F8C); c.drawRect(480, 338, 1110, 505, fill);
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setStrokeWidth(1.5f); stroke.setColor(alpha(t.trail, 0.35f));
            for (int i = 0; i < 6; i++) {
                c.drawLine(837, 338, 1110, 150 + 36 * i, stroke);
                c.drawLine(837, 338, 520, 230 + 22 * i, stroke);
            }
            fill.setColor(n ? 0xFF3A2236 : 0xFF8A6776);
            c.drawPath(poly(808, 337, 854, 337, 1214, 550, 88, 550), fill);
            // Randbaender #FA3054 mit hellen Feldern, Mittellinie
            fill.setColor(0xFFFA3054);
            c.drawPath(poly(806, 337, 810, 337, 118, 550, 58, 550), fill);
            c.drawPath(poly(852, 337, 856, 337, 1244, 550, 1184, 550), fill);
            fill.setColor(0xFFFFF5F0);
            for (int j = 0; j < 12; j += 2) {
                float a0 = (float) Math.pow(j / 12f, 1.6), a1 = (float) Math.pow((j + 1) / 12f, 1.6);
                float yy0 = 337 + 213 * a0, yy1 = 337 + 213 * a1;
                c.drawPath(poly(808 - 720 * a0 - 1.5f, yy0, 808 - 720 * a0 + 1.5f + 6 * a0, yy0, 808 - 720 * a1 + 1.5f + 6 * a1, yy1, 808 - 720 * a1 - 1.5f - 20 * a1, yy1), fill);
                c.drawPath(poly(854 + 360 * a0 - 1.5f - 6 * a0, yy0, 854 + 360 * a0 + 1.5f, yy0, 854 + 360 * a1 + 1.5f + 20 * a1, yy1, 854 + 360 * a1 - 1.5f - 6 * a1, yy1), fill);
            }
            stroke.setColor(alpha(0xFFFFFFFF, 0.7f));
            for (int j = 1; j < 14; j += 2) {
                float a0 = (float) Math.pow(j / 14f, 1.5), a1 = (float) Math.pow((j + 0.6f) / 14f, 1.5);
                stroke.setStrokeWidth(1 + 3 * a0);
                c.drawLine(831 - 180 * a0, 337 + 213 * a0, 831 - 180 * a1, 337 + 213 * a1, stroke);
            }
            c.restore();
            // linke Haelfte, diagonal begrenzt
            Path left = poly(0, 71, mdx(71), 71, mdx(505), 505, 0, 505);
            fill.setShader(new LinearGradient(0, 71, 520, 505, n ? new int[]{0xFF12091F, 0xFF420D2C, 0xFF8F0D38} : new int[]{0xFFFFF9ED, 0xFFFFECD9, 0xFFFFD2BD}, null, Shader.TileMode.CLAMP));
            c.drawPath(left, fill);
            fill.setShader(null);
            // Schneide M485 531 L740 0 H765 L508 531 Z, horizontaler Verlauf
            fill.setShader(new LinearGradient(485, 0, 765, 0, new int[]{0xFF630029, 0xFFDD0F43, 0xFFFF5C60, 0xFFFFAA74}, null, Shader.TileMode.CLAMP));
            c.drawPath(poly(485, 531, 740, 0, 765, 0, 508, 531), fill);
            fill.setShader(null);
            // Kopf bis y71
            fill.setColor(t.bg); c.drawRect(0, 0, 1110, 71, fill);
            stroke.setColor(t.accent2); stroke.setStrokeWidth(2); c.drawLine(0, 71, 1110, 71, stroke);
            slashes(c, 36, 24, 3, 9, 26, 9, 15, t.accent, t.accent2, t.accent);
            textT(c, "MAXIM", 92, 49, 34, t.text, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 3f, 1f);
            fill.setColor(t.accent); c.drawRect(44, 159, 530, 163, fill);
            slashes(c, 200, 458, 3, 64, 17, 8, 78, t.accent, alpha(t.text, 0.7f), alpha(t.text2, 0.55f));
            // Drehzahl auf eigener schraeger Flaeche M730 91 H1104 V159 H698 Z
            fill.setColor(t.key); c.drawPath(poly(730, 91, 1104, 91, 1104, 159, 698, 159), fill);
            text(c, "U/min", 866, 138, 20, PIT_INK, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            fill.setColor(0x40FFFFFF);
            for (int i = 0; i < 7; i++) { float x = 942 + 22.5f * i; c.drawPath(poly(x + 8, 113, x + 28, 113, x + 20, 137, x, 137), fill); }
            // untere Boxengasse (auch bei Tag dunkel), Rand #F44064 4 px
            vGradient(c, poly(0, 505, 545, 505, 617, 471, 1110, 471, 1110, 720, 0, 720), 471, 720, 0xFF590C26, 0xFF260719, 0xFF11081B);
            Path edge = new Path(); edge.moveTo(0, 505); edge.lineTo(545, 505); edge.lineTo(617, 471); edge.lineTo(1110, 471);
            stroke.setColor(0xFFF44064); stroke.setStrokeWidth(4); stroke.setStrokeJoin(Paint.Join.MITER); c.drawPath(edge, stroke);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            fill.setColor(0xFF4A1A33);
            for (int i = 0; i < 38; i++) maximField(c, i);
            textT(c, "DREHZAHL", 40, 582, 17, PIT_SUB, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 1.5f, 1f);
            text(c, "30 s", 279, 582, 16, PIT_SUB, face(CockpitTypeData.INTER), Paint.Align.RIGHT);
            stroke.setColor(0x26FFFFFF); stroke.setStrokeWidth(1);
            for (int i = 0; i <= 3; i++) { float y = 607 + 76 * i / 3f; c.drawLine(43, y, 281, y, stroke); }
            stroke.setColor(alpha(PIT_SUB, 0.4f)); stroke.setStrokeWidth(1.5f); c.drawLine(318, 572, 292, 690, stroke);
            textT(c, "MOMENT", 350, 582, 18, PIT_SUB, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 1.5f, 1f);
            textT(c, "LEISTUNG", 514, 582, 18, PIT_SUB, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 1.5f, 1f);
            textT(c, "AUSSEN", 689, 582, 18, PIT_SUB, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 1.5f, 1f);
            text(c, "Nm", 422, 665, 22, PIT_SUB, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            text(c, "kW", 592, 665, 22, PIT_SUB, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            text(c, "°C", 765, 665, 22, PIT_SUB, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            pump(c, 863, 566, PIT_SUB);
            textT(c, "TANK", 888, 574, 20, PIT_SUB, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 1.5f, 1f);
            fill.setColor(0xFF2A0A1E); c.drawPath(mask(Family.MAXIM), fill);
            stroke.setColor(alpha(0xFFFFE8C5, 0.8f)); stroke.setStrokeWidth(2); c.drawPath(mask(Family.MAXIM), stroke);
            stroke.setColor(alpha(PIT_INK, 0.8f));
            c.drawLine(1050, 617, 1062, 617, stroke); c.drawLine(1044, 640, 1056, 640, stroke); c.drawLine(1038, 663, 1050, 663, stroke);
            text(c, versionText, 40, 712, 16, PIT_SUB, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            // Dock rechts x1110…1280: Startflagge 26 px, vier schraege Tasten 166 x 166 ab y27+169i, Lippe 8 px
            fill.setColor(0xFF1A0716); c.drawRect(1110, 0, 1280, 720, fill);
            for (int col = 0; col < 14; col++) for (int row = 0; row < 2; row++) {
                fill.setColor((col + row) % 2 == 0 ? 0xFFFFFFFF : 0xFF120610);
                c.drawRect(1110 + 13 * col, 13 * row, Math.min(1280, 1123 + 13 * col), 13 + 13 * row, fill);
            }
            for (int i = 0; i < 4; i++) {
                float y = 27 + 169 * i;
                fill.setColor(MAXIM_KEY[i % 2]); c.drawPath(poly(1114, y, 1280, y, 1280, y + 142, 1114, y + 166), fill);
                fill.setColor(0xFF9C2048); c.drawPath(poly(1114, y + 158, 1280, y + 134, 1280, y + 142, 1114, y + 166), fill);
                icon(c, i, 1196, y + 58, 39, i == 3 ? t.tip : PIT_INK, MAXIM_KEY[i % 2]);
                text(c, TILE_LABEL[i], 1196, y + 115, 29, PIT_INK, face(CockpitTypeData.BARLOW_BI), Paint.Align.CENTER);
            }
            stroke.setColor(0xFF9C2048); stroke.setStrokeWidth(2); c.drawLine(1111, 0, 1111, 720, stroke);
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        /** Schraeges Tempofeld i (38 Felder, Start x40, Schritt 27,1, y523 bis y489) in der aktuellen Fuellfarbe. */
        private void maximField(Canvas c, int i) {
            float x = 40 + 27.1f * i, y = fieldY(x + 11);
            c.drawPath(poly(x + 6, y, x + 28, y, x + 22, y + 12, x, y + 12), fill);
        }

        private void maxim(Canvas c, long nowE) {
            text(c, clockText(), 44, 134, 28, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            if (course) text(c, courseText(), 175, 134, 22, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            // Drehzahl: Wert und 7 Zellen je 1000 U/min, letzte anteilig
            String rs = rpmText();
            textT(c, rs, 744, 140, 47, rpmValid ? 0xFFFFFFF9 : 0x99FFFFF9, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 0,
                    fitX(rs, 47, face(CockpitTypeData.BARLOW_BI), 0, 1f, 112));
            if (rpmValid) {
                float rv = rpmHyst / 1000f;
                fill.setColor(t.tip);
                for (int i = 0; i < 7; i++) {
                    float f = Math.max(0f, Math.min(1f, rv - i));
                    if (f <= 0) break;
                    float x = 942 + 22.5f * i;
                    c.save(); c.clipRect(x, 113, x + 28 * f + (f >= 1 ? 1 : 0), 137);
                    c.drawPath(poly(x + 8, 113, x + 28, 113, x + 20, 137, x, 137), fill);
                    c.restore();
                }
            }
            // Tempo (262,418), 342 px; bei Schild in x24…452 einpassen
            String s = speedText();
            float sx = s.length() >= 3 ? 1.04f : 1.32f, cx = 262;
            if (showSign) { sx = fitX(s, 342, face(CockpitTypeData.BARLOW_BI), -6f, sx, 428); cx = 238; }
            textT(c, s, cx, 418, 342, numColor(), face(CockpitTypeData.BARLOW_BI), Paint.Align.CENTER, -6f, sx);
            if (strong) { fill.setColor(warn); c.drawRect(cx - 70, 430, cx + 70, 438, fill); }
            textT(c, "KM/H", 70, 481, 38, strong ? warn : t.text, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT, 4f, 1f);
            if (gps) text(c, "GPS", 440, 481, 20, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            if (showSign) sign(c, 519, 267);
            // 38 Tempofelder; Spitze tip, Ueberschreitung (Deutlich) in Warnfarbe
            int lit = spValid ? Math.round(38 * Math.max(0f, Math.min(1f, bandSp / 180f))) : 0;
            int limF = strong && fr.limit > 0 ? Math.round(38 * Math.min(1f, fr.limit / 180f)) : 38;
            Pal pit = resolve(prefs, Family.MAXIM, true);
            for (int i = 0; i < lit; i++) {
                fill.setColor(i == lit - 1 ? t.tip : i >= limF ? warn : pit.accent);
                maximField(c, i);
            }
            history(c, 43, 607, 238, 76, pit.accent, 2.5f, 0xFF260719, nowE);
            int lc = loadOk ? PIT_INK : alpha(PIT_INK, 0.55f);
            Typeface bi = face(CockpitTypeData.BARLOW_BI);
            String nm = nmText(), kw = kwText(), tp = tempText();
            textT(c, nm, 333, 665, 67, lc, bi, Paint.Align.LEFT, 0, fitX(nm, 67, bi, 0, 1f, 84));
            textT(c, kw, 505, 665, 67, lc, bi, Paint.Align.LEFT, 0, fitX(kw, 67, bi, 0, 1f, 82));
            textT(c, tp, 675, 665, 62, tOk ? PIT_INK : alpha(PIT_INK, 0.55f), bi, Paint.Align.LEFT, 0, fitX(tp, 62, bi, 0, 1f, 85));
            numUnit(c, fuelText(), "L", 1072, 577, 40, fuel >= 0 ? PIT_INK : alpha(PIT_INK, 0.55f), fuel >= 0 ? PIT_INK : alpha(PIT_INK, 0.55f), bi, Paint.Align.RIGHT);
            tank(c, Family.MAXIM);
            stroke.setColor(alpha(0xFFFFE8C5, 0.8f)); stroke.setStrokeWidth(2); c.drawPath(mask(Family.MAXIM), stroke);
        }

        // ================================================================== Nitro · violetter Blitz
        private static float nx(float kmh) { return 56 + 1168 * Math.max(0f, Math.min(1f, kmh / 180f)); }
        private static final int[] NITRO_DOCK = {0xFF9A6BFF, 0xFF6A3BEA, 0xFF4524B8};
        private Shader nitroBand; private Pal nitroBandFor;

        private void nitroStatic(Canvas c) {
            boolean n = t.night;
            vGradientRect(c, 0, 0, 1280, 720, t.sky, t.bg, t.bg);
            // 26 Keile um (640,370), je 0,11 rad, a und b abwechselnd, 12,5 % Nacht / 8,5 % Tag
            for (int i = 0; i < 26; i++) {
                double a0 = 2 * Math.PI * i / 26, a1 = a0 + 0.11;
                fill.setColor(alpha(i % 2 == 0 ? t.accent : t.accent2, n ? 0.125f : 0.085f));
                c.drawPath(poly(640, 370, 640 + 1600 * (float) Math.cos(a0), 370 + 1600 * (float) Math.sin(a0),
                        640 + 1600 * (float) Math.cos(a1), 370 + 1600 * (float) Math.sin(a1)), fill);
            }
            // Rasterpunkte r2,6, Teilung 13, −16 Grad, a 28 % in gegenueberliegenden Ecken
            double ca = Math.cos(Math.toRadians(-16)), sa = Math.sin(Math.toRadians(-16));
            for (int corner = 0; corner < 2; corner++) {
                float ox0 = corner == 0 ? 0 : 1280, oy0 = corner == 0 ? 720 : 0;
                for (int gi = -30; gi <= 30; gi++) for (int gj = -30; gj <= 30; gj++) {
                    float px = ox0 + (float) (gi * 13 * ca - gj * 13 * sa), py = oy0 + (float) (gi * 13 * sa + gj * 13 * ca);
                    if (px < 0 || px > 1280 || py < 0 || py > 720) continue;
                    float d = (float) Math.hypot(px - ox0, py - oy0);
                    if (d > 300) continue;
                    fill.setColor(alpha(t.accent, 0.28f * (1 - d / 300f)));
                    c.drawCircle(px, py, 2.6f, fill);
                }
            }
            // Tempoband (56,142) bis (1224,142): key 33 px unter 24 px Fuellung; Zahlen alle 20
            stroke.setStrokeCap(Paint.Cap.ROUND);
            stroke.setColor(t.key); stroke.setStrokeWidth(33); c.drawLine(56, 142, 1224, 142, stroke);
            stroke.setColor(t.track); stroke.setStrokeWidth(24); c.drawLine(56, 142, 1224, 142, stroke);
            stroke.setStrokeCap(Paint.Cap.BUTT);
            for (int kv = 0; kv <= 180; kv += 20) {
                float x = nx(kv);
                textT(c, String.valueOf(kv), x, 106, 24, t.text, face(CockpitTypeData.BARLOW_BI), Paint.Align.CENTER, 0, 1f);
                stroke.setColor(t.text); stroke.setStrokeWidth(2); c.drawLine(x, 113, x, 124, stroke);
            }
            // eigene Blitzsilhouette hinter der Zahl, key 8 px
            Path sil = poly(409, 353, 444, 289, 418, 291, 494, 220, 550, 251, 731, 220, 852, 275, 810, 303, 816, 352, 803, 382,
                    809, 448, 694, 436, 652, 499, 538, 451, 426, 482, 468, 396);
            vGradient(c, sil, 220, 499, 0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D);
            stroke.setStrokeJoin(Paint.Join.MITER); stroke.setColor(t.key); stroke.setStrokeWidth(8); c.drawPath(sil, stroke);
            // gelber Blitz links, key 4 px
            Path bolt = poly(494, 294, 428, 338, 458, 340, 404, 390, 500, 330, 468, 328, 512, 294);
            vGradient(c, bolt, 294, 390, 0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06);
            stroke.setStrokeWidth(4); c.drawPath(bolt, stroke);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            star(c, 468, 222, 14, 0xFFFFFFFF); star(c, 818, 262, 17, t.tip); star(c, 793, 452, 12, t.tip);
            // Panels links (32,199,347,314) Versatz 24, rechts (955,199,292,314) Versatz 22
            nitroPanel(c, 32, 199, 347, 314, 24);
            nitroPanel(c, 955, 199, 292, 314, 22);
            Typeface bi = face(CockpitTypeData.BARLOW_BI);
            torqueIcon(c, 90, 236, t.accent);
            textT(c, "DREHZAHL", 113, 244, 20, t.text2, bi, Paint.Align.LEFT, 1f, 1f);
            text(c, "U/min", 343, 330, 22, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.RIGHT);
            stroke.setColor(alpha(t.divider, 0.5f)); stroke.setStrokeWidth(1);
            for (int i = 0; i <= 2; i++) { float y = 372 + 86 * i / 2f; c.drawLine(65, y, 333, y, stroke); }
            text(c, "−30 s", 65, 486, 17, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            text(c, "Jetzt", 333, 486, 17, t.text2, face(CockpitTypeData.INTER), Paint.Align.RIGHT);
            thermo(c, 1014, 238, t.accent);
            textT(c, "AUSSEN", 1035, 244, 20, t.text2, bi, Paint.Align.LEFT, 1f, 1f);
            text(c, "°C", 1150, 322, 30, t.text2, bi, Paint.Align.LEFT);
            pump(c, 1012, 380, t.accent);
            textT(c, "TANK", 1035, 386, 20, t.text2, bi, Paint.Align.LEFT, 1f, 1f);
            fill.setColor(t.key); c.drawPath(mask(Family.NITRO), fill);
            // Schub/Zug y524 zwischen x539 und x747, Nullpunkt x585
            fill.setColor(t.track); c.drawRoundRect(539, 519, 747, 529, 5, 5, fill);
            stroke.setColor(t.key); stroke.setStrokeWidth(2); c.drawLine(585, 513, 585, 535, stroke);
            text(c, "Schub", 563, 553, 15, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
            text(c, "Zug", 733, 553, 15, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
            // Dock (32+305i,573,294,111), Schraegversatz 26, Violettverlauf, weisse Fase, key 6 px, harter Schatten y+7
            for (int i = 0; i < 4; i++) {
                float x = 32 + 305 * i, y = 573;
                Path b = poly(x + 26, y, x + 294, y, x + 268, y + 111, x, y + 111);
                c.save(); c.translate(0, 7); fill.setColor(t.key); c.drawPath(b, fill); c.restore();
                vGradient(c, b, y, y + 111, NITRO_DOCK);
                stroke.setColor(0xB3FFFFFF); stroke.setStrokeWidth(2); c.drawLine(x + 32, y + 7, x + 286, y + 7, stroke);
                stroke.setStrokeJoin(Paint.Join.MITER); stroke.setColor(t.key); stroke.setStrokeWidth(6); c.drawPath(b, stroke);
                stroke.setStrokeJoin(Paint.Join.ROUND);
                icon(c, i, x + 75, y + 54, 34, t.tip, NITRO_DOCK[1]);
                text(c, TILE_LABEL[i], x + 105, y + 66, 34, 0xFFFFFFFF, bi, Paint.Align.LEFT);
            }
            text(c, versionText, 1248, 712, 16, t.text2, face(CockpitTypeData.INTER), Paint.Align.RIGHT);
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        private void nitroPanel(Canvas c, float x, float y, float w, float h, float off) {
            Path p = poly(x + off, y, x + w, y, x + w - off, y + h, x, y + h);
            c.save(); c.translate(0, 7); fill.setColor(t.key); c.drawPath(p, fill); c.restore();   // Sockel 7 px
            vGradient(c, p, y, y + h, t.night ? new int[]{0xFF5045B6, 0xFF292575, 0xFF1A1952} : new int[]{0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF});
            stroke.setColor(alpha(0xFFFFFFFF, t.night ? 0.35f : 0.9f)); stroke.setStrokeWidth(6); stroke.setStrokeCap(Paint.Cap.BUTT);
            c.drawLine(x + off + 10, y + 7, x + w - 12, y + 7, stroke);                         // obere Lichtkante
            stroke.setStrokeJoin(Paint.Join.MITER); stroke.setColor(t.key); stroke.setStrokeWidth(6); c.drawPath(p, stroke);
            stroke.setStrokeJoin(Paint.Join.ROUND);
        }

        private void nitro(Canvas c, long nowE) {
            if (course) text(c, courseText(), 725, 49, 22, t.text2, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            // Tempoband: b -> a -> tip (Nacht) bzw. b -> a -> a (Tag), 36 Intervalle a 5 km/h mit schraegen Trennlinien
            stroke.setStrokeCap(Paint.Cap.ROUND);
            if (spValid && bandSp > 0) {
                if (nitroBandFor != t) {
                    nitroBand = new LinearGradient(56, 0, 1224, 0, new int[]{t.accent2, t.accent, t.night ? t.tip : t.accent}, null, Shader.TileMode.CLAMP);
                    nitroBandFor = t;
                }
                float xe = nx(bandSp);
                c.save(); c.clipRect(40, 120, xe, 166);
                stroke.setShader(nitroBand); stroke.setStrokeWidth(24); c.drawLine(56, 142, 1224, 142, stroke); stroke.setShader(null);
                c.restore();
                if (strong && fr.limit > 0 && fr.limit < bandSp) {
                    c.save(); c.clipRect(nx(fr.limit), 120, xe, 166);
                    stroke.setColor(warn); c.drawLine(56, 142, 1224, 142, stroke);
                    c.restore();
                }
            }
            stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(alpha(t.key, 0.55f)); stroke.setStrokeWidth(2);
            for (int i = 1; i < 36; i++) { float x = 56 + 1168 * i / 36f; c.drawLine(x + 4, 131, x - 4, 153, stroke); }
            if (over && fr.limit <= 180) {
                float xl = nx(fr.limit);
                stroke.setColor(strong ? warn : t.text2); stroke.setStrokeWidth(3); c.drawLine(xl, 125, xl, 159, stroke);
            }
            if (spValid) {
                float xe = nx(bandSp);
                Path m = poly(xe - 8, 127, xe + 8, 127, xe + 8, 151, xe, 159, xe - 8, 151);
                fill.setColor(t.tip); c.drawPath(m, fill);
                stroke.setColor(t.key); stroke.setStrokeWidth(2); c.drawPath(m, stroke);
            }
            stroke.setStrokeCap(Paint.Cap.ROUND);
            // Tempo weiss (640,411), 235 px, Laufweite −4, Breite x1,23, hoechstens 380 px; Kontur 13 px, Versatz 10 px mit 16 px
            String s = speedText();
            Typeface bi = face(CockpitTypeData.BARLOW_BI);
            float sx = fitX(s, 235, bi, -4f, 1.23f, 380);
            setText(235, t.key, bi, Paint.Align.CENTER, -4f, sx);
            txt.setStyle(Paint.Style.FILL_AND_STROKE); txt.setStrokeJoin(Paint.Join.ROUND);
            txt.setStrokeWidth(16); c.drawText(s, 640, 421, txt);
            txt.setStrokeWidth(13); c.drawText(s, 640, 411, txt);
            txt.setStyle(Paint.Style.FILL); txt.setStrokeWidth(0);
            txt.setColor(v == Integer.MIN_VALUE ? 0xFFD8DEFF : strong ? warn : 0xFFFFFFFF);
            c.drawText(s, 640, 411, txt);
            txt.setLetterSpacing(0); txt.setTextScaleX(1f);
            if (strong) { fill.setColor(warn); c.drawRect(570, 426, 710, 434, fill); }
            setText(35, t.key, bi, Paint.Align.CENTER, 0, 1f);
            String unit = gps ? "km/h · GPS" : "km/h";
            txt.setStyle(Paint.Style.STROKE); txt.setStrokeWidth(6); c.drawText(unit, 640, 461, txt);
            txt.setStyle(Paint.Style.FILL); txt.setStrokeWidth(0); txt.setColor(strong ? warn : 0xFFFFFFFF); c.drawText(unit, 640, 461, txt);
            if (showSign) sign(c, 884, 372);
            // links: Drehzahl 98 px Grundlinie 333, Verlauf (65,372,268,86) 5 px
            String rs = rpmText();
            textT(c, rs, 68, 333, 98, rpmValid ? t.text : t.text2, bi, Paint.Align.LEFT, 0, fitX(rs, 98, bi, 0, 1f, 205));
            history(c, 65, 372, 268, 86, t.accent, 5f, t.night ? 0xFF1A1952 : 0xFFCDDFFF, nowE);
            // rechts: Temperatur, Liter (1201,391) 43 px, blaue Fluessigkeit
            String tp = tempText();
            textT(c, tp, 988, 333, 98, tOk ? t.text : t.text2, bi, Paint.Align.LEFT, 0, fitX(tp, 98, bi, 0, 1f, 155));
            textT(c, fuelText() + " L", 1201, 391, 43, fuel >= 0 ? t.text : t.text2, bi, Paint.Align.RIGHT, 0, 1f);
            tank(c, Family.NITRO);
            stroke.setStrokeJoin(Paint.Join.MITER); stroke.setColor(t.key); stroke.setStrokeWidth(4); c.drawPath(mask(Family.NITRO), stroke);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            // Schub/Zug und Nm/kW (x517/767, y537)
            int lc = loadOk ? t.text : t.text2;
            numUnit(c, nmText(), "Nm", 517, 537, 34, lc, lc, bi, Paint.Align.RIGHT);
            numUnit(c, kwText(), "kW", 767, 537, 34, lc, lc, bi, Paint.Align.LEFT);
            if (loadOk) {
                float xv = tqNow >= 0 ? 585 + 162 * Math.min(1f, tqNow / maxTq) : 585 - 46 * Math.min(1f, -tqNow / NEG_NM);
                if (Math.abs(xv - 585) > 1) { fill.setColor(tqNow >= 0 ? t.accent : t.hint); c.drawRoundRect(Math.min(xv, 585), 519, Math.max(xv, 585), 529, 5, 5, fill); }
                fill.setColor(t.key); c.drawRect(xv - 2, 513, xv + 2, 535, fill);
            }
        }
        static final float NEG_NM = 80f;                             // Schubbereich links vom Nullstrich

        // ================================================================== gemeinsame Elemente
        /** Tempolimit-Schild r44 am Anker der Familie (LimitGate/LimitWarn entscheiden; Farben unveraendert). */
        private void sign(Canvas c, float sx, float sy) {
            int L = signLimit, overBy = over ? fr.excess : 0;
            boolean held = !over && ls.signHeld;
            fill.setColor(t.bg); c.drawCircle(sx, sy, 51, fill);                       // freier Rand r51
            if (overBy > 0) { stroke.setColor(warn); stroke.setStrokeWidth(strong ? 5 : 3); c.drawCircle(sx, sy, 51 - (strong ? 2.5f : 1.5f), stroke); }
            else if (kept != 0) { stroke.setColor(kept); stroke.setStrokeWidth(3); c.drawCircle(sx, sy, 49.5f, stroke); }
            else { stroke.setColor(t.divider); stroke.setStrokeWidth(3); c.drawCircle(sx, sy, 49.5f, stroke); }   // Kontrastkontur
            fill.setColor(SIGN_RING); c.drawCircle(sx, sy, 44, fill);
            fill.setColor(SIGN_IN); c.drawCircle(sx, sy, 36, fill);
            boolean three = L >= 100;
            text(c, String.valueOf(L), sx, sy + (three ? 12 : 14), three ? 33 : 39, SIGN_NUM, face(CockpitTypeData.INTER_B), Paint.Align.CENTER);
            if (overBy > 0) text(c, "+" + overBy, sx, sy + (strong ? 83 : 78), strong ? 26 : 21, strong ? warn : t.text, face(CockpitTypeData.INTER_B), Paint.Align.CENTER);
            else text(c, held ? "OSM ·" : "OSM", sx, sy + 73, 18, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
            if (ls.zone) text(c, "Zone", sx, sy + 97, 18, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
        }

        // ------------------------------------------------------------------ 30-s-Verlauf (Viertelsekundenschritte)
        static final long HIST_Q = 250;
        private long gapStatsFor = -1, gapStatsAt; private float gapMaxCached = 1500f;
        private final Path hLine = new Path(), hArea = new Path();
        private Shader hShader; private int hShaderCol; private float hShaderY = Float.NaN;

        /** @return true, solange echte Proben im Fenster liegen (Zeitachse wandert in 250-ms-Schritten). */
        private boolean history(Canvas c, float x0, float y0, float w, float h, int col, float lw, int ring, long nowE) {
            int n = histCopy(nowE);
            if (n == 0) return false;
            long q = nowE - nowE % HIST_Q;
            float yb = y0 + h, gapMax = gapMaxCached;
            hLine.rewind(); hArea.rewind();
            int i = 0;
            while (i < n) {
                int j = i;
                while (j + 1 < n && hT[j + 1] - hT[j] <= gapMax) j++;
                float xl = 0;
                for (int s = i; s <= j; s++) {
                    float x = x0 + w - w * (q - hT[s]) / 30000f, y = yb - h * Math.max(0f, Math.min(1f, hV[s] / 7000f));
                    if (s == i) { hLine.moveTo(x, y); hArea.moveTo(x, yb); hArea.lineTo(x, y); if (j == i) hLine.lineTo(x + 0.5f, y); }
                    else { hLine.lineTo(x, y); hArea.lineTo(x, y); }
                    xl = x;
                }
                hArea.lineTo(xl, yb); hArea.close();
                i = j + 1;
            }
            if (hShader == null || hShaderCol != col || hShaderY != y0) {
                hShader = new LinearGradient(0, y0, 0, yb, (col & 0x00FFFFFF) | 0x55000000, col & 0x00FFFFFF, Shader.TileMode.CLAMP);
                hShaderCol = col; hShaderY = y0;
            }
            c.save();
            c.clipRect(x0, y0 - 8, x0 + w + 1, yb + 1);
            histFill.setShader(hShader); c.drawPath(hArea, histFill);
            stroke.setColor(col); stroke.setStrokeWidth(lw); c.drawPath(hLine, stroke);
            c.restore();
            if (nowE - hT[n - 1] <= Car.SHOW_1HZ) {   // letzter frischer Punkt r6 mit Freistellung
                float x = x0 + w - w * (q - hT[n - 1]) / 30000f, y = yb - h * Math.max(0f, Math.min(1f, hV[n - 1] / 7000f));
                fill.setColor(ring); c.drawCircle(x, y, 8, fill);
                fill.setColor(col); c.drawCircle(x, y, 6, fill);
            }
            homeNext = Math.min(homeNext, HIST_Q - nowE % HIST_Q + 1);
            return true;
        }

        // ------------------------------------------------------------------ Tank: statische Fuellung in der Familienmaske (Abschnitt 4b)
        static final int[][] LIQ = {{0xFFD3FF77, 0xFF7BEC23, 0xFF029661, 0xFF004E41}, {0xFFFFDCC8, 0xFFFF6470, 0xFFE31044, 0xFF740530},
                {0xFFC1FFFF, 0xFF00F4FF, 0xFF1293FF, 0xFF3531DD}};
        static final int[][] LIQ_LINE = {{0xFFDBFFB6, 0xFF03442E}, {0xFFFFE8C5, 0xFFFFE8C5}, {0xFFF3FFFF, 0xFFF3FFFF}};
        private static final float[][] GLINTS = {{30, 62, 3.2f}, {58, 48, 2.6f}, {92, 70, 4.6f}, {126, 54, 3.0f}, {160, 68, 3.8f}, {188, 50, 2.8f}, {46, 76, 3.4f}};
        private final Path[] maskPath = new Path[Family.COUNT];
        private final Path liquid = new Path();
        private int liqFam = -1; private float liqY = Float.NaN, lastK = -1, lastLevel; private int lastKFam = -1;
        private final Shader[] liqShader = new Shader[Family.COUNT];
        private final float[] span = new float[2];

        private Path mask(int f) {
            if (maskPath[f] == null) {
                float[] m = Family.MASK[f];
                Path p = new Path();
                if (f == Family.APEX) p.addCircle(m[0] + 79, m[1] + 79, 79, Path.Direction.CW);
                else {
                    float[] q = f == Family.MAXIM ? Family.MAXIM_MASK : Family.NITRO_MASK;
                    p.moveTo(m[0] + q[0], m[1] + q[1]);
                    for (int i = 2; i + 1 < q.length; i += 2) p.lineTo(m[0] + q[i], m[1] + q[i + 1]);
                    p.close();
                }
                maskPath[f] = p;
            }
            return maskPath[f];
        }

        /** Gueltige Liter und Kapazitaet: ruhige Oberflaeche mit Volumenerhalt; ohne Kapazitaet nur unbefuellte Schraffur. Kein Schwappen. */
        private void tank(Canvas c, int f) {
            float[] m = Family.MASK[f];
            float cap = tankCapacity();
            if (fuel >= 0 && cap > 0) {
                float kf = Math.max(0f, Math.min(1f, fuel / cap));
                if (kf != lastK || f != lastKFam) { lastLevel = Family.tankLevel(f, kf); lastK = kf; lastKFam = f; }
                float y = m[1] + lastLevel;
                if (f != liqFam || y != liqY) {
                    liquid.reset();
                    liquid.addRect(m[0] - 1, y, m[0] + m[2] + 1, m[1] + m[3] + 1, Path.Direction.CW);
                    liquid.op(mask(f), Path.Op.INTERSECT);
                    liqFam = f; liqY = y;
                }
                if (liqShader[f] == null) liqShader[f] = new LinearGradient(0, m[1], 0, m[1] + m[3], LIQ[f], null, Shader.TileMode.CLAMP);
                fill.setShader(liqShader[f]); c.drawPath(liquid, fill); fill.setShader(null);
                if (f == Family.NITRO) {   // bis zu sieben Glanzpunkte unter der Oberflaeche
                    fill.setColor(0xB3FFFFFF);
                    for (float[] g : GLINTS) if (g[1] - g[2] > lastLevel + 4) c.drawCircle(m[0] + g[0], m[1] + g[1], g[2], fill);
                }
                if (kf > 0 && kf < 1 && Family.span(f, lastLevel, span)) {
                    stroke.setStrokeCap(Paint.Cap.BUTT);
                    stroke.setColor(LIQ_LINE[f][t.night ? 0 : 1]); stroke.setStrokeWidth(f == Family.NITRO ? 4 : 2.5f);
                    c.drawLine(m[0] + span[0] + 1, y, m[0] + span[1] - 1, y, stroke);
                    stroke.setStrokeCap(Paint.Cap.ROUND);
                }
            } else if (fuel >= 0) {
                c.save(); c.clipPath(mask(f));
                stroke.setColor(alpha(t.text2, 0.35f)); stroke.setStrokeWidth(1.5f);
                for (float x = m[0] - m[3]; x < m[0] + m[2]; x += 10) c.drawLine(x, m[1] + m[3], x + m[3], m[1], stroke);
                c.restore();
            }
        }

        /** Tankkapazitaet (Prefs "tankCap"): Standard Golf V 55 L (Werksangabe Fronttriebler). 0 = keine Fuellung. */
        private float tankCapacity() {
            try { return prefs.getFloat("tankCap", 55f); } catch (ClassCastException e) { return 55f; }
        }

        // ------------------------------------------------------------------ Dock: vier unveraenderte Ziele
        private static final float[][][] DOCK = new float[Family.COUNT][4][];
        static {
            for (int i = 0; i < 4; i++) {
                DOCK[Family.APEX][i] = new float[]{40 + 300 * i, 621, 340 + 300 * i, 712};
                DOCK[Family.MAXIM][i] = new float[]{1110, 27 + 169 * i, 1280, 193 + 169 * i};
                DOCK[Family.NITRO][i] = new float[]{32 + 305 * i, 573, 326 + 305 * i, 684};
            }
        }

        private void dock(Canvas c) {
            for (int i = 0; i < 4; i++) {
                float[] b = DOCK[fam][i];
                if (pressed >= 0 && pressed == hitBox.size()) {   // gedrueckt: press bzw. Aufhellung der dunklen Tasten
                    if (fam == Family.APEX) { fill.setColor(alpha(t.pressed, 0.85f)); c.drawRoundRect(b[0] + 4, b[1] + 4, b[2] - 4, b[3] - 4, 12, 12, fill); }
                    else if (fam == Family.MAXIM) { fill.setColor(0x30FFFFFF); c.drawPath(poly(1114, b[1], 1280, b[1], 1280, b[1] + 142, 1114, b[1] + 166), fill); }
                    else { fill.setColor(0x40FFFFFF); c.drawPath(poly(b[0] + 26, b[1], b[2], b[1], b[2] - 26, b[3], b[0], b[3]), fill); }
                    if (fam == Family.APEX) {
                        icon(c, i, b[0] + 75, 666, 30, t.accent, t.pressed);
                        text(c, TILE_LABEL[i], b[0] + 109, 674, 23, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
                    }
                }
                final int idx = i;
                hit(b[0], b[1], b[2], b[3], () -> openTile(idx));
            }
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

        private final DoorGlyph doorGlyph = new DoorGlyph();

        boolean toastAllowed() {
            if (Car.mcuReverse == 1) return false;
            if (Car.g3() && (Car.oilWarn || Car.battWarn)) return false;
            return !(Car.g2show() && Car.speed > 5);       // Fahrt (CAN-Tempo): nachholen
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
                hit(x, 160, x + 168, 224, () -> prefs.edit().putInt(Family.THEME_KEY, v).apply());
            }
            // Design-Seite (v2.15): Familie und Helligkeit als Vorschau, Tippen oeffnet die Seite
            fill.setColor(t.bg); c.drawRoundRect(64, 248, 608, 328, 18, 18, fill);
            fill.setColor(t.accent); c.drawRoundRect(84, 266, 128, 310, 12, 12, fill);
            fill.setColor(t.tile); c.drawRoundRect(140, 266, 184, 310, 12, 12, fill);
            txt.setTypeface(regular); txt.setTextSize(26); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text);
            c.drawText("Design", 204, 284, txt);
            txt.setTextSize(20); txt.setColor(t.text2);
            c.drawText(Family.name(fam) + " · " + (t.night ? "Dunkel" : "Hell") + (famColorOn ? " · eigene Farbe" : ""), 204, 312, txt);
            txt.setTextSize(36); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.accent);
            c.drawText("›", 584, 302, txt);
            hit(64, 248, 608, 328, this::openTheme);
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
                boolean v = true;
                try { v = prefs.getBoolean(Brightness.PREF, true); } catch (ClassCastException ignored) {}
                final boolean vv = v;
                if (pressed == hitBox.size()) { fill.setColor(t.pressed); c.drawRoundRect(660, by - 34, 1232, by + 14, 14, 14, fill); }
                txt.setTypeface(regular); txt.setTextSize(22); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
                c.drawText("Helligkeit", 672, by, txt);
                txt.setTextSize(26); txt.setColor(v ? t.text : t.text2);
                c.drawText(cut(v ? sl[3] : "Android (nicht gekoppelt)", 316), 816, by, txt);
                fill.setColor(v ? t.accent : t.track);
                c.drawRoundRect(x0, cy - 16, x1, cy + 16, 16, 16, fill);
                fill.setColor(v ? t.bg : t.text2);
                c.drawCircle(v ? x1 - 16 : x0 + 16, cy, 12, fill);
                hit(660, by - 34, 1232, by + 14, () -> prefs.edit().putBoolean(Brightness.PREF, !vv).apply());
            }
            group(c, 648, 376, 1240, 620, "Datenquellen");
            // 3D-Fahrt (2.21): settings remain reachable in the Canvas fallback.
            txt.setTextSize(20); txt.setTextAlign(Paint.Align.RIGHT); txt.setColor(t.text);
            c.drawText("3D & Messung", 1216, 418, txt);
            hit(1000, 384, 1224, 432, () -> Fahrt3d.show(ctx));
            line(c, 672, 464, "Karte", "© OpenStreetMap contributors");
            line(c, 672, 512, "Stand", sl[2]);
            txt.setTextSize(20); txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2);
            c.drawText("openstreetmap.org/copyright · Lizenz ODbL 1.0", 672, 560, txt);
            c.drawText("Tempolimit = Kartenschätzung, Verkehrszeichen gelten.", 672, 594, txt);
            button(c, 648, 636, 1236, 712, "Diagnose", () -> { mode = DIAG; readUpdateStatus(); });
            button(c, 40, 636, 632, 712, "Android-Einstellungen", () -> { mode = HOME; launch("com.android.settings", null); });
        }

        // ------------------------------------------------------------------ Design-Seite (Astra Rev. 3, Abschnitt 1)
        // Entwurf: Familie, Helligkeitswahl und Farboverride je Familie; erst "Übernehmen" speichert alles als ein Paket,
        // "Verwerfen" und Zurueck verwerfen. Keine Designaktion beruehrt limit_sign, over_style, over_tol, over_color, oem_logo.
        private int draftFam = -1, draftTheme;
        private final boolean[] draftOn = new boolean[Family.COUNT];
        private final int[] draftCol = new int[Family.COUNT];
        /** Unterseite "Farben" der Design-Seite (Zurueck fuehrt zur Design-Seite). */
        boolean colorPage;
        private Bitmap[] thumbs;
        private final long[] thumbKey = new long[Family.COUNT];
        private final Path cardClip = new Path();
        private final RectF cardRect = new RectF();

        void openTheme() { loadDraft(); colorPage = false; mode = THEME; }

        private void loadDraft() {
            draftFam = Family.get(prefs);
            int th = Family.theme(prefs);
            draftTheme = th < 0 || th > 2 ? 0 : th;
            for (int f = 0; f < Family.COUNT; f++) {
                draftOn[f] = Family.colorOn(prefs, f);
                draftCol[f] = prefs.contains(Family.colorKey(f)) ? Family.color(prefs, f) | 0xFF000000 : Family.palette(f, true)[Family.R_A];
            }
        }

        private boolean draftNight() { return CockpitStyle.night(draftTheme, systemNight(ctx)); }

        private void commitDraft() {
            SharedPreferences.Editor e = prefs.edit();
            if (draftTheme != Family.theme(prefs)) e.putInt(Family.THEME_KEY, draftTheme);
            Family.put(e, draftFam);
            for (int f = 0; f < Family.COUNT; f++) {
                boolean on = Family.colorOn(prefs, f);
                if (draftOn[f] && (!on || Family.color(prefs, f) != draftCol[f])) e.putInt(Family.colorKey(f), draftCol[f]).putBoolean(Family.colorOnKey(f), true);
                else if (!draftOn[f] && on) e.remove(Family.colorKey(f)).remove(Family.colorOnKey(f));   // "Originalfarben": nur der Override
            }
            e.apply();
        }

        private void releaseThumbs() {
            if (thumbs != null) for (Bitmap b : thumbs) if (b != null) b.recycle();
            thumbs = null;
        }

        /** Miniatur 352 x 198 der statischen Szene (simulierter Stand, keine Live-Daten); hoechstens eine je Bild. */
        private Bitmap thumb(int f, boolean night, boolean[] built) {
            if (thumbs == null) thumbs = new Bitmap[Family.COUNT];
            long key = ((long) (draftOn[f] ? draftCol[f] : 0) & 0xFFFFFFFFL) << 4 | (draftOn[f] ? 4 : 0) | (night ? 2 : 0) | 1;
            key = key * 31 + Cockpit.Fonts.gen;
            if (thumbs[f] != null && thumbKey[f] == key) return thumbs[f];
            if (built[0]) { built[1] = true; return thumbs[f]; }     // naechstes Bild baut die naechste Miniatur
            built[0] = true;
            Pal save = t; int saveFam = fam;
            try {
                Bitmap b = thumbs[f] != null && !thumbs[f].isRecycled() ? thumbs[f] : Bitmap.createBitmap(352, 198, Bitmap.Config.ARGB_8888);
                Canvas cv = new Canvas(b);
                cv.scale(352f / 1280f, 198f / 720f);
                t = new Pal(f, night, Family.palette(f, night, draftOn[f], draftCol[f]));
                fam = f;
                drawStatic(cv, f);
                sample(cv, f);
                thumbs[f] = b; thumbKey[f] = key;
            } catch (RuntimeException | OutOfMemoryError e) {
                android.util.Log.w("K706Dash", "Miniatur", e);
            } finally { t = save; fam = saveFam; }
            return thumbs[f];
        }

        /** Fester Beispielwert 98 km/h in der Schrift der Familie (keine Messwerte in den Miniaturen). */
        private void sample(Canvas c, int f) {
            if (f == Family.MAXIM) textT(c, "98", 262, 418, 342, t.text, face(CockpitTypeData.BARLOW_BI), Paint.Align.CENTER, -6f, 1.32f);
            else if (f == Family.NITRO) {
                setText(235, t.key, face(CockpitTypeData.BARLOW_BI), Paint.Align.CENTER, -4f, 1.23f);
                txt.setStyle(Paint.Style.FILL_AND_STROKE); txt.setStrokeWidth(13); c.drawText("98", 640, 411, txt);
                txt.setStyle(Paint.Style.FILL); txt.setStrokeWidth(0); txt.setColor(0xFFFFFFFF); c.drawText("98", 640, 411, txt);
                txt.setLetterSpacing(0); txt.setTextScaleX(1f);
            } else {
                textT(c, "98", 640, 398, 158, t.text, face(CockpitTypeData.INTER_B), Paint.Align.CENTER, -8f, 0.96f);
                stroke.setStrokeCap(Paint.Cap.BUTT); stroke.setColor(t.night ? 0xFF83FF32 : 0xFF3A9810); stroke.setStrokeWidth(6);
                r.set(AX - 245, AY - 245, AX + 245, AY + 245); c.drawArc(r, 145, 250 * 98 / 180f, false, stroke);
                stroke.setStrokeCap(Paint.Cap.ROUND);
            }
        }

        private boolean themeEditor(Canvas c) {
            if (!fontsAsked) { Cockpit.Fonts.needFamilies(ctx); fontsAsked = true; }
            if (draftFam < 0) loadDraft();
            if (colorPage) { colorEditor(c); return false; }
            subHeader(c, "Design", () -> mode = SETTINGS);
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f); c.drawLine(40, 96, 1240, 96, stroke);
            final boolean dn = draftNight();
            // Hell | Dunkel (40,112,584,68); Tap schaltet Automatisch aus. Wirksamer Modus bei Automatik als Kontur.
            segment(c, 40, 112, 332, 180, "Hell", draftTheme == 1, draftTheme == 0 && !dn, () -> draftTheme = 1);
            segment(c, 332, 112, 624, 180, "Dunkel", draftTheme == 2, draftTheme == 0 && dn, () -> draftTheme = 2);
            boolean auto = draftTheme == 0;
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.tile); c.drawRoundRect(644, 112, 1240, 180, 18, 18, fill);
            text(c, "Automatisch", 672, 158, 26, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            fill.setColor(auto ? t.accent : t.track); c.drawRoundRect(1132, 130, 1208, 162, 16, 16, fill);
            fill.setColor(auto ? t.bg : t.text2); c.drawCircle(auto ? 1192 : 1148, 146, 12, fill);
            hit(644, 112, 1240, 180, () -> draftTheme = draftTheme == 0 ? (draftNight() ? 2 : 1) : 0);
            // drei Karten (40 + 408i,204,384,324)
            boolean[] built = {false, false};
            for (int i = 0; i < Family.COUNT; i++) {
                final int f = i;
                float x = 40 + 408 * i, y = 204;
                hb = hitBox.size();
                fill.setColor(pressed == hb ? t.pressed : t.tile); c.drawRoundRect(x, y, x + 384, y + 324, 18, 18, fill);
                Bitmap th = thumb(i, dn, built);
                cardRect.set(x + 16, y + 16, x + 368, y + 214);
                if (th != null && !th.isRecycled()) {
                    cardClip.reset(); cardClip.addRoundRect(cardRect, 10, 10, Path.Direction.CW);
                    c.save(); c.clipPath(cardClip); c.drawBitmap(th, x + 16, y + 16, null); c.restore();
                } else {
                    fill.setColor(Family.palette(i, dn)[Family.R_BG]); c.drawRoundRect(cardRect, 10, 10, fill);
                }
                text(c, Family.name(i), x + 20, y + 262, 40, t.text, face(CockpitTypeData.BARLOW_BI), Paint.Align.LEFT);
                text(c, Family.SIGNATURE[i], x + 20, y + 298, 22, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
                if (i == draftFam) {
                    stroke.setColor(t.accent); stroke.setStrokeWidth(3); c.drawRoundRect(x + 1.5f, y + 1.5f, x + 382.5f, y + 322.5f, 17, 17, stroke);
                    fill.setColor(t.accent); c.drawCircle(x + 340, y + 262, 22, fill);
                    stroke.setColor(t.bg); stroke.setStrokeWidth(3.5f);
                    c.drawLine(x + 330, y + 263, x + 337, y + 270, stroke); c.drawLine(x + 337, y + 270, x + 351, y + 255, stroke);
                }
                hit(x, y, x + 384, y + 324, () -> draftFam = f);
            }
            // Aktionen: Farben, Meine Designs, Effekt testen (die beiden letzten nur im nativen Renderer)
            button(c, 40, 544, 424, 612, "Farben", 26, () -> colorPage = true);
            inactive(c, 448, 544, 832, 612, "Meine Designs");
            inactive(c, 856, 544, 1240, 612, "Effekt testen");
            button(c, 40, 632, 424, 704, "Verwerfen", 26, this::loadDraft);
            hb = hitBox.size();
            fill.setColor(pressed == hb ? blend(t.accent, t.bg, 0.25f) : t.accent); c.drawRoundRect(856, 632, 1240, 704, 21, 21, fill);
            text(c, "Übernehmen", 1048, 678, 26, t.bg, face(CockpitTypeData.INTER_B), Paint.Align.CENTER);
            hit(856, 632, 1240, 704, () -> { commitDraft(); mode = SETTINGS; });
            return built[1];
        }

        private void segment(Canvas c, float l, float tp, float rt, float b, String label, boolean on, boolean effective, Runnable a) {
            int hb = hitBox.size();
            fill.setColor(on ? t.accent : pressed == hb ? t.pressed : t.tile);
            c.drawRoundRect(l + 2, tp, rt - 2, b, 18, 18, fill);
            if (effective) { stroke.setColor(t.accent); stroke.setStrokeWidth(3); c.drawRoundRect(l + 3.5f, tp + 1.5f, rt - 3.5f, b - 1.5f, 17, 17, stroke); }
            text(c, label, (l + rt) / 2, (tp + b) / 2 + 9, 26, on ? t.bg : t.text, face(CockpitTypeData.INTER_B), Paint.Align.CENTER);
            hit(l, tp, rt, b, a);
        }

        /** Inaktive Option: sub, ohne Trefferbereich. */
        private void inactive(Canvas c, float l, float tp, float rt, float b, String label) {
            fill.setColor(t.tile); c.drawRoundRect(l, tp, rt, b, 21, 21, fill);
            text(c, label, (l + rt) / 2, (tp + b) / 2 + 9, 26, t.text2, face(CockpitTypeData.INTER), Paint.Align.CENTER);
        }

        // ------------------------------------------------------------------ Farben (HSV-Waehler, Override der Familie)
        static final float SL_X0 = 300, SL_X1 = 1200, SL_Y0 = 236, SL_DY = 74;

        private int sliderAt(float x, float y) {
            if (x < SL_X0 - 24 || x > SL_X1 + 24) return -1;
            for (int i = 0; i < 3; i++) { float sy = SL_Y0 + i * SL_DY; if (y >= sy - 6 && y < sy + 46) return i; }
            return -1;
        }

        private void setSlider(int i, float x) {
            if (draftFam < 0) return;
            float f = Math.max(0f, Math.min(1f, (x - SL_X0) / (SL_X1 - SL_X0)));
            float[] hsv = new float[3]; Color.colorToHSV(draftCol[draftFam], hsv);
            if (i == 0) hsv[0] = f * 359.9f; else hsv[i] = f;
            draftCol[draftFam] = Color.HSVToColor(hsv);
            draftOn[draftFam] = true;
        }

        /** Ziehen auf einem Farbregler; true = behandelt. */
        boolean drag(float x, float y) {
            if (dragSlider < 0 || mode != THEME || !colorPage) return false;
            tapX = x; setSlider(dragSlider, x);
            return true;
        }

        private void colorEditor(Canvas c) {
            final int f = draftFam;
            subHeader(c, "Farben · " + Family.name(f), () -> colorPage = false);
            stroke.setColor(t.divider); stroke.setStrokeWidth(1.5f); c.drawLine(40, 96, 1240, 96, stroke);
            int col = draftCol[f];
            boolean on = draftOn[f];
            int[] pv = Family.palette(f, draftNight(), on, col);
            fill.setColor(pv[Family.R_BG]); c.drawRoundRect(40, 112, 424, 200, 18, 18, fill);
            fill.setColor(pv[Family.R_A]); c.drawRoundRect(64, 132, 184, 180, 12, 12, fill);
            fill.setColor(pv[Family.R_B]); c.drawRoundRect(200, 132, 320, 180, 12, 12, fill);
            fill.setColor(pv[Family.R_TIP]); c.drawRoundRect(336, 132, 400, 180, 12, 12, fill);
            text(c, on ? String.format(Locale.ROOT, "Eigener Akzent #%06X", col & 0xFFFFFF) : "Originalfarben", 448, 152, 26, t.text, face(CockpitTypeData.INTER_B), Paint.Align.LEFT);
            text(c, "Ersetzt a, b wird zu 25 % gemischt; Kontrast wird angepasst.", 448, 186, 20, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            float[] hsv = new float[3]; Color.colorToHSV(col, hsv);
            String[] sl = {"Farbton", "Sättigung", "Helligkeit"};
            for (int i = 0; i < 3; i++) {
                float y = SL_Y0 + i * SL_DY;
                text(c, sl[i], 40, y + 28, 22, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
                int n = i == 0 ? 7 : 2; int[] cols = new int[n];
                for (int j = 0; j < n; j++) {
                    float u = j / (float) (n - 1);
                    cols[j] = i == 0 ? Color.HSVToColor(new float[]{u * 360f, 1f, 1f})
                            : i == 1 ? Color.HSVToColor(new float[]{hsv[0], u, Math.max(hsv[2], 0.35f)})
                            : Color.HSVToColor(new float[]{hsv[0], hsv[1], u});
                }
                fill.setShader(new LinearGradient(SL_X0, 0, SL_X1, 0, cols, null, Shader.TileMode.CLAMP));
                c.drawRoundRect(SL_X0, y + 6, SL_X1, y + 34, 14, 14, fill);
                fill.setShader(null);
                float vv = i == 0 ? hsv[0] / 360f : hsv[i];
                float kx = SL_X0 + (SL_X1 - SL_X0) * vv;
                fill.setColor(0xFFFFFFFF); c.drawCircle(kx, y + 20, 17, fill);
                stroke.setColor(0xFF142025); stroke.setStrokeWidth(3); c.drawCircle(kx, y + 20, 17, stroke);
            }
            // Warnung und Logo (keine Designwerte; sofort wirksam, von "Originalfarben" unberuehrt)
            group(c, 40, 470, 1240, 616, "Warnung und Logo");
            text(c, "Über Limit", 64, 576, 20, t.text2, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            int oc = Math.max(0, Math.min(2, pi("over_color", 0)));
            for (int i = 0; i < 3; i++) {
                float x = 176 + i * 58; final int ov = i;
                fill.setColor(OVER_COLORS[i][t.night ? 0 : 1]); c.drawCircle(x + 22, 570, 18, fill);
                if (i == oc) { stroke.setColor(t.text); stroke.setStrokeWidth(3); c.drawCircle(x + 22, 570, 24, stroke); }
                hit(x - 4, 540, x + 48, 600, () -> prefs.edit().putInt("over_color", ov).apply());
            }
            button(c, 372, 540, 532, 600, signOnlyOver() ? "Nur drüber" : "Schild ein", 22, () -> prefs.edit().putInt("limit_sign", signOnlyOver() ? 0 : 1).apply());
            button(c, 548, 540, 708, 600, overStrong() ? "Deutlich" : "Dezent", 22, () -> prefs.edit().putInt("over_style", overStrong() ? 0 : 1).apply());
            boolean lg = logoOn(prefs);
            int hb = hitBox.size();
            fill.setColor(pressed == hb ? t.pressed : t.bg); c.drawRoundRect(724, 540, 1216, 600, 18, 18, fill);
            emblem.draw(c, 764, 570, 36, t.text & 0x00FFFFFF, lg ? (t.night ? 0.85f : 0.75f) : 0.25f);
            text(c, "Herstellerlogo", 796, 579, 24, t.text, face(CockpitTypeData.INTER), Paint.Align.LEFT);
            fill.setColor(lg ? t.accent : t.track); c.drawRoundRect(1124, 552, 1196, 588, 18, 18, fill);
            fill.setColor(lg ? t.bg : t.text2); c.drawCircle(lg ? 1178 : 1142, 570, 13, fill);
            hit(724, 540, 1216, 600, () -> prefs.edit().putBoolean("oem_logo", !logoOn(prefs)).apply());
            button(c, 40, 632, 424, 704, "Originalfarben", 26, () -> draftOn[f] = false);
            button(c, 856, 632, 1240, 704, "Fertig", 26, () -> colorPage = false);
        }

        /** v2.6: Einstellungszeilen {Drehmoment, Modell, Stand} fuer beide Renderer. */
        private static final TorqueText drehmoment = new TorqueText();
        static String[] settingsLines() {
            return new String[]{
                    drehmoment.text(Torque.valid(), Torque.nm, Torque.kw, Torque.why, SystemClock.elapsedRealtime()),   // 2.22.9: ruhig
                    String.format(Locale.GERMANY, "%.0f kg · cw %.2f · A %.2f m²", Torque.mass + Torque.load, Torque.cw, Torque.area),
                    SpeedLimit.datenstand.isEmpty() ? "kein Index" : SpeedLimit.datenstand + " · " + SpeedLimit.abdeckung,
                    Brightness.shortText()};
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
                l.add(String.format(Locale.GERMANY, "Render nativ (GL, MSAA %.0fx): p50 %.2f · p95 %.2f · p99 %.2f ms · Abstand p50 %.1f / p95 %.1f ms · verpasst %.2f %% · %.1f B/s · %.0f Bilder · %.0f gleiche ausgelassen",
                        f[11], f[0], f[1], f[2], f[4], f[5], f[6], f[7], f[8], f[12]));
                l.add(String.format(Locale.GERMANY, "Bildtakt in Fahrt: Display %.1f Hz · %s · Weg bis zum Display %s · %.0f-mal auf halben Takt gewechselt",   // 2.22.5
                        f[13], f[14] > 1 ? "jeder zweite Takt" : "jeder Takt", f[15] < 0 ? "nicht gemessen" : String.format(Locale.GERMANY, "%.0f ms", f[15]), f[16]));
            } else l.add(String.format(Locale.GERMANY, "Render Canvas: p50 %.2f · p95 %.2f · p99 %.2f ms · Abstand p50 %.1f / p95 %.1f ms · verpasst %.2f %% · %.1f B/s · %d Bilder",
                    workP50, workP95, workP99, gapP50, gapP95, missedPct, fps, framesDrawn));
            l.add("Takt-Sparprofil (nur Cockpit vorn, ohne Video): " + CpuCap.describe());   // v2.15.1
            l.add(Fahrt3d.describe()); // 3D-Fahrt (2.21)
            l.addAll(Energie.diag());                                                         // v2.16 Energie-Audit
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

        /** Letzte Touch-Position (logisch) – fuer Schieberegler im Farbwaehler. */
        float tapX, tapY;
        private int dragSlider = -1;

        void down(float x, float y) {
            tapX = x; tapY = y;
            pressed = hitIndex(x, y);
            dragSlider = mode == THEME && colorPage ? sliderAt(x, y) : -1;
            if (dragSlider >= 0) { setSlider(dragSlider, x); pressed = -1; }
        }

        /** v2.15: keine Rueckblende der Kacheln mehr (statische Effekte); fuer DashView/GlDashView unveraendert aufrufbar. */
        void clearFade() {}

        void release(boolean fire) {
            dragSlider = -1;
            int i = pressed;
            pressed = -1;
            if (i < 0) return;
            if (fire && i < hitAct.size()) {
                try { hitAct.get(i).run(); } catch (RuntimeException e) { android.util.Log.w("K706Dash", "tap", e); }
            }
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
