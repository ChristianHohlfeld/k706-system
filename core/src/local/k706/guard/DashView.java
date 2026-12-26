package local.k706.guard;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.*;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.text.SimpleDateFormat;
import java.util.*;

/**
 * K706-Homescreen v2.4 (Referenz 1280x720, skaliert). Ein selbst gezeichneter Bildschirm im
 * Prozess des Systemdienstes – kein eigener UI-Prozess, keine Bibliotheken.
 *
 *  Kopfzeile   Uhr links · Statussymbole + Tag/Nacht-Taste rechts
 *  links       Geschwindigkeit + Drehzahl
 *  Mitte       Navigation + Schnellstart + App-Raster; bei Tuer/Klappe offen: Golf-V-Draufsicht
 *  rechts      Aussen · Bordnetz · Tank
 *  unten       Warnungen, nur wenn aktiv
 *
 * Ereignisgesteuert: neu gezeichnet wird 1x pro Sekunde (CAN-Takt) oder bei Beruehrung.
 */
public class DashView extends View {
    private final Painter p;
    private final long[] frameNs = new long[240];
    private int frameIdx, frameCount;
    static volatile float drawP95Ms = -1, drawMaxMs = -1;
    static volatile long framesDrawn;

    public DashView(Context c) {
        super(c);
        p = new Painter(c);
        p.interactive = true;
    }

    @Override protected void onDraw(Canvas c) {
        long t0 = System.nanoTime();
        boolean moving;
        try { moving = p.draw(c, getWidth(), getHeight(), true); }
        catch (RuntimeException e) {             // Zeichenfehler duerfen den Waechter nie mitreissen
            android.util.Log.e("K706Dash", "draw", e);
            moving = false;
        }
        stat(System.nanoTime() - t0);
        if (moving) postInvalidateOnAnimation();
        else postInvalidateDelayed(1000 - SystemClock.uptimeMillis() % 1000 + 20);
    }

    private void stat(long ns) {
        frameNs[frameIdx] = ns;
        frameIdx = (frameIdx + 1) % frameNs.length;
        if (frameCount < frameNs.length) frameCount++;
        framesDrawn++;
        if (framesDrawn % 30 != 0 && frameCount > 30) return;
        long[] s = Arrays.copyOf(frameNs, frameCount);
        Arrays.sort(s);
        drawP95Ms = s[(int) Math.min(s.length - 1, Math.ceil(s.length * 0.95) - 1)] / 1e6f;
        drawMaxMs = s[s.length - 1] / 1e6f;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() != MotionEvent.ACTION_UP) return true;
        p.tap(getContext(), (e.getX() - p.ox) / p.k, (e.getY() - p.oy) / p.k);
        performClick();
        invalidate();
        return true;
    }

    @Override public boolean performClick() { return super.performClick(); }

    /** Zurueck-Taste: Overlay schliessen. @return true, wenn etwas geschlossen wurde. */
    boolean back() {
        if (p.mode == Painter.HOME) return false;
        p.mode = Painter.HOME;
        invalidate();
        return true;
    }

    // ==========================================================================================
    /** Zeichnet den Zustand; auch offscreen nutzbar (Http /dash.png). */
    static final class Painter {
        static final int HOME = 0, APPS = 1, DIAG = 2;

        /** Farbsatz. Nacht: Astra-Hintergrund #101419. Kontrastziel >= 4,5:1 fuer alle Texte. */
        static final class Theme {
            final int bg, surface, text, text2, line, accent, warn, bad, okc;
            Theme(int bg, int surface, int text, int text2, int line, int accent, int warn, int bad, int okc) {
                this.bg = bg; this.surface = surface; this.text = text; this.text2 = text2; this.line = line;
                this.accent = accent; this.warn = warn; this.bad = bad; this.okc = okc;
            }
        }
        //                              bg          surface     text        text2       line        accent      warn        bad         ok
        static final Theme NIGHT = new Theme(0xFF101419, 0xFF1A2129, 0xFFF2F5F8, 0xFFA9B4C0, 0xFF3A4652, 0xFF4FC3F7, 0xFFFFB300, 0xFFFF6B6B, 0xFF66BB6A);
        static final Theme DAY   = new Theme(0xFFF2F4F6, 0xFFFFFFFF, 0xFF0D1217, 0xFF46515C, 0xFFC4CCD4, 0xFF0369A8, 0xFF9A5B00, 0xFFC62828, 0xFF2E7D32);
        static final int BG = NIGHT.bg;

        static final String[] THEME_NAMES = {"Auto", "Hell", "Dunkel"};
        static final String NAV_FALLBACK = "com.google.android.apps.maps";
        /** Schnellstart: Paket, (optionale) Activity, Beschriftung. Nur Installiertes wird gezeigt. */
        static final String[][] QUICK = {
                {"com.android.fmradio.ext", null, "Radio"},
                {"com.qf.bluetooth", "com.qf.bluetooth.BluetoothActivity", "Telefon"},
                {"com.qf.musicplayer", null, "Musik"},
        };

        final Context ctx;
        final PackageManager pm;
        final SharedPreferences prefs;
        final Paint big = new Paint(Paint.ANTI_ALIAS_FLAG), txt = new Paint(Paint.ANTI_ALIAS_FLAG),
                fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        final SimpleDateFormat clock = new SimpleDateFormat("HH:mm", Locale.GERMANY);
        float k = 1, ox, oy;
        boolean interactive;
        int mode = HOME, page;
        Theme t = NIGHT;

        private float vSpeed = -1, vRpm = -1;
        private long lastFrame, lastOpen, washerSince;
        private final Path carBody = new Path(), glassF = new Path(), glassR = new Path(), tmp = new Path();
        private final RectF r = new RectF();
        private final Map<String, Drawable> icons = new HashMap<>();
        private String navPkg;
        private List<String[]> quick;
        private List<ResolveInfo> apps;
        // Touchflaechen der aktuellen Ansicht (Referenzkoordinaten) -> Aktion
        private final List<float[]> hitBox = new ArrayList<>();
        private final List<Runnable> hitAct = new ArrayList<>();

        Painter(Context c) {
            ctx = c.getApplicationContext();
            pm = ctx.getPackageManager();
            prefs = Prefs.get(ctx);
            Typeface regular = Typeface.create("sans-serif", Typeface.NORMAL);
            Typeface medium = Typeface.create("sans-serif-medium", Typeface.NORMAL);
            big.setTypeface(regular);
            big.setFontFeatureSettings("tnum");
            txt.setTypeface(medium);
            txt.setFontFeatureSettings("tnum");
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
            stroke.setStrokeJoin(Paint.Join.ROUND);
            buildCar();
        }

        private float ease(float cur, float target, float dt, float tau) {
            if (target < 0) return -1;
            if (cur < 0) return target;
            float n = cur + (target - cur) * (1f - (float) Math.exp(-dt / tau));
            return Math.abs(n - target) < 0.3f ? target : n;
        }

        /** @return true, solange noch animiert wird. */
        boolean draw(Canvas c, int w, int h, boolean animate) {
            long now = SystemClock.uptimeMillis();
            float dt = lastFrame == 0 || !animate ? 10f : Math.min(0.25f, (now - lastFrame) / 1000f);
            lastFrame = now;
            float tSpeed = Car.bestSpeed(), tRpm = Car.g2() && Car.rpm >= 0 ? Car.rpm : -1;
            // Kein Nachlaufen/Animieren: Werte springen im CAN-Takt (1 Hz) -> 1 Bild pro Sekunde, minimale Last.
            vSpeed = tSpeed;
            vRpm = tRpm;
            boolean moving = false;

            t = theme();
            c.drawColor(t.bg);
            k = Math.min(w / 1280f, h / 720f);
            ox = (w - 1280 * k) / 2; oy = (h - 720 * k) / 2;
            c.save();
            c.translate(ox, oy);
            c.scale(k, k);
            hitBox.clear(); hitAct.clear();
            top(c);
            if (mode == APPS) appGrid(c);
            else if (mode == DIAG) diag(c);
            else {
                speed(c);
                center(c);
                values(c);
                warnings(c);
            }
            c.restore();
            return moving;
        }

        // ------------------------------------------------------------------ Tag / Nacht
        static int themeChoice(SharedPreferences p) { return p.getInt("theme", 0); }

        /** Auto: MCU-Beleuchtungssignal, falls je gemeldet; sonst Sonnenstand am GPS-Ort; sonst Uhrzeit. */
        Theme theme() {
            int choice = themeChoice(prefs);
            if (choice == 1) return DAY;
            if (choice == 2) return NIGHT;
            return autoNight() ? NIGHT : DAY;
        }

        static String autoSource() {
            if (Car.mcuLight >= 0) return "MCU-Licht";
            if (!Double.isNaN(Car.gpsLat)) return "Sonnenstand";
            return "Uhrzeit";
        }

        static boolean autoNight() {
            if (Car.mcuLight >= 0) return Car.mcuLight != 0;
            Calendar cal = Calendar.getInstance();
            if (!Double.isNaN(Car.gpsLat)) return sunElevation(cal, Car.gpsLat, Car.gpsLon) < -2;
            int hr = cal.get(Calendar.HOUR_OF_DAY);
            return hr < 7 || hr >= 18;
        }

        /** Sonnenhoehe in Grad (NOAA-Naeherung, +-1 Grad genuegt fuer Tag/Nacht). */
        static double sunElevation(Calendar cal, double lat, double lon) {
            double day = cal.get(Calendar.DAY_OF_YEAR);
            double utcH = (cal.getTimeInMillis() / 3600_000.0) % 24;
            double g = 2 * Math.PI / 365 * (day - 1 + (utcH - 12) / 24);
            double decl = 0.006918 - 0.399912 * Math.cos(g) + 0.070257 * Math.sin(g) - 0.006758 * Math.cos(2 * g)
                    + 0.000907 * Math.sin(2 * g) - 0.002697 * Math.cos(3 * g) + 0.00148 * Math.sin(3 * g);
            double eqt = 229.18 * (0.000075 + 0.001868 * Math.cos(g) - 0.032077 * Math.sin(g)
                    - 0.014615 * Math.cos(2 * g) - 0.040849 * Math.sin(2 * g));
            double solarMin = utcH * 60 + eqt + 4 * lon;
            double ha = Math.toRadians(solarMin / 4 - 180);
            double la = Math.toRadians(lat);
            double cz = Math.sin(la) * Math.sin(decl) + Math.cos(la) * Math.cos(decl) * Math.cos(ha);
            return 90 - Math.toDegrees(Math.acos(Math.max(-1, Math.min(1, cz))));
        }

        // ------------------------------------------------------------------ Kopfzeile
        private void top(Canvas c) {
            txt.setColor(t.text); txt.setTextSize(30); txt.setTextAlign(Paint.Align.LEFT);
            c.drawText(clock.format(new Date()), 40, 50, txt);
            if (mode != HOME) {
                txt.setColor(t.text2); txt.setTextSize(22);
                c.drawText(mode == APPS ? "Apps" : "Diagnose", 140, 50, txt);
            }

            // Tag/Nacht-Taste ganz rechts (80 x 72)
            int ch = themeChoice(prefs);
            float bx = 1200;
            stroke.setStrokeWidth(2.5f); stroke.setColor(t.text);
            c.drawCircle(bx, 30, 11, stroke);
            fill.setColor(t.text);
            r.set(bx - 11, 19, bx + 11, 41);
            c.drawArc(r, 90, 180, true, fill);
            txt.setColor(t.text2); txt.setTextSize(18); txt.setTextAlign(Paint.Align.CENTER);
            c.drawText(THEME_NAMES[ch], bx, 64, txt);
            hit(1150, 0, 1280, 76, () -> prefs.edit().putInt("theme", (themeChoice(prefs) + 1) % 3).apply());

            // Status: gesund = kleines Symbol, Fehler = Klartext
            String g = GuardService.status();
            List<String> err = new ArrayList<>();
            boolean paused = g.startsWith("Pause");
            boolean wifiOk = g.contains("WLAN: verbunden") || g.contains("eigener Hotspot");
            boolean vpnOk = g.contains("Tailscale: an");
            if (!paused && !g.isEmpty()) {
                if (!wifiOk) err.add("WLAN " + part(g, "WLAN: "));
                if (!vpnOk) err.add("Tailscale " + part(g, "Tailscale: "));
            }
            if (!Car.canLive()) err.add(Car.lastCan == 0 ? "Fahrzeugdaten fehlen" : "Fahrzeugdaten veraltet");
            float x = 1130;
            txt.setTextAlign(Paint.Align.RIGHT); txt.setTextSize(20);
            for (String e : err) {
                txt.setColor(t.warn);
                c.drawText(e, x, 46, txt);
                float tw = txt.measureText(e);
                fill.setColor(t.warn);
                c.drawCircle(x - tw - 12, 39, 4, fill);
                x -= tw + 36;
            }
            stroke.setColor(t.text2); fill.setColor(t.text2);
            if (Car.gpsLive()) { pin(c, x - 10, 38); x -= 44; }
            if (vpnOk) { lock(c, x - 10, 38); x -= 44; }
            if (wifiOk) { wifiIcon(c, x - 12, 46); x -= 44; }
            hit(Math.min(x, 900), 0, 1140, 76, () -> mode = mode == DIAG ? HOME : DIAG);
        }

        private static String part(String g, String key) {
            int i = g.indexOf(key);
            if (i < 0) return "?";
            int e = g.indexOf(" |", i);
            return g.substring(i + key.length(), e < 0 ? g.length() : e);
        }

        private void wifiIcon(Canvas c, float x, float y) {
            stroke.setStrokeWidth(2.5f);
            for (int i = 1; i <= 3; i++) {
                float rr = i * 6.5f;
                r.set(x - rr, y - rr, x + rr, y + rr);
                c.drawArc(r, 225, 90, false, stroke);
            }
            c.drawCircle(x, y - 1, 2.2f, fill);
        }

        private void lock(Canvas c, float x, float y) {
            stroke.setStrokeWidth(2.5f);
            r.set(x - 6, y - 14, x + 6, y - 2);
            c.drawArc(r, 180, 180, false, stroke);
            c.drawLine(x - 6, y - 8, x - 6, y - 3, stroke);
            c.drawLine(x + 6, y - 8, x + 6, y - 3, stroke);
            c.drawRoundRect(x - 9, y - 3, x + 9, y + 10, 2.5f, 2.5f, fill);
        }

        private void pin(Canvas c, float x, float y) {
            stroke.setStrokeWidth(2.5f);
            c.drawCircle(x, y - 3, 8, stroke);
            c.drawCircle(x, y - 3, 2.5f, fill);
            c.drawLine(x, y + 5, x, y + 11, stroke);
        }

        // ------------------------------------------------------------------ Tempo + Drehzahl
        private void speed(Canvas c) {
            float cx = 220;
            big.setColor(t.text); big.setTextSize(136); big.setTextAlign(Paint.Align.CENTER);
            c.drawText(vSpeed < 0 ? "–" : String.valueOf(Math.round(vSpeed)), cx, 290, big);
            txt.setTextAlign(Paint.Align.CENTER); txt.setTextSize(24);
            String src = Car.speedSource();
            txt.setColor(t.text2);
            c.drawText("km/h", cx, 332, txt);
            if (src.equals("GPS")) {                      // Fallback-Quelle sichtbar kennzeichnen
                txt.setTextSize(20); txt.setColor(t.accent);
                c.drawText("Quelle GPS", cx, 362, txt);
            }
            // Drehzahl
            big.setTextSize(52);
            String rpm = vRpm < 0 ? "–" : String.format(Locale.GERMANY, "%,d", Math.round(vRpm / 10f) * 10);
            c.drawText(rpm, cx, 468, big);
            txt.setColor(t.text2); txt.setTextSize(24);
            c.drawText("U/min", cx, 502, txt);
            float x0 = 80, x1 = 360, y = 530;
            stroke.setStrokeWidth(6); stroke.setColor(t.line);
            c.drawLine(x0, y, x1, y, stroke);
            if (vRpm >= 0) {
                stroke.setColor(vRpm > 5500 ? t.warn : t.accent);
                c.drawLine(x0, y, x0 + (x1 - x0) * Math.min(1f, vRpm / 7000f), y, stroke);
            }
        }

        // ------------------------------------------------------------------ Mitte
        private void center(Canvas c) {
            long now = SystemClock.uptimeMillis();
            boolean open = Car.doorsFresh() && (Car.doors & 0x3f) != 0;
            if (open) lastOpen = now;
            if (open || (lastOpen != 0 && now - lastOpen < 4000)) { car(c, open); return; }
            navAndApps(c);
        }

        private void navAndApps(Canvas c) {
            if (navPkg == null) navPkg = findNav();
            if (quick == null) quick = findQuick();
            // Navigation – grosse Kachel
            float l = 450, rgt = 830;
            fill.setColor(t.surface);
            c.drawRoundRect(l, 110, rgt, 320, 20, 20, fill);
            if (!navPkg.isEmpty()) {
                icon(c, navPkg, l + 36, 160, 104);
                txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text); txt.setTextSize(32);
                c.drawText("Navigation", l + 170, 205, txt);
                txt.setColor(t.text2); txt.setTextSize(22);
                c.drawText(label(navPkg), l + 170, 242, txt);
                final String pk = navPkg;
                hit(l, 110, rgt, 320, () -> launch(pk, null));
            } else {
                txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text2); txt.setTextSize(24);
                c.drawText("Keine Navigations-App installiert", (l + rgt) / 2, 222, txt);
            }
            // FFT-Add-on: eine ruhige Textzeile, nur wenn aktiviert
            if (!EngineSound.result.isEmpty()) {
                txt.setTextAlign(Paint.Align.CENTER); txt.setTextSize(21);
                txt.setColor(EngineSound.synced ? t.warn : t.text2);
                c.drawText(EngineSound.result, (l + rgt) / 2, 545, txt);
            }
            // Schnellstart + Apps (je >= 80 x 80)
            int n = quick.size() + 1;
            float gap = 16, tw = (rgt - l - gap * (n - 1)) / n, y0 = 340, y1 = 500;
            for (int i = 0; i < n; i++) {
                float x = l + i * (tw + gap);
                fill.setColor(t.surface);
                c.drawRoundRect(x, y0, x + tw, y1, 20, 20, fill);
                txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text); txt.setTextSize(21);
                if (i < quick.size()) {
                    final String[] q = quick.get(i);
                    icon(c, q[0], x + tw / 2 - 30, y0 + 28, 60);
                    c.drawText(q[2], x + tw / 2, y1 - 26, txt);
                    hit(x, y0, x + tw, y1, () -> launch(q[0], q[1]));
                } else {
                    gridIcon(c, x + tw / 2, y0 + 58);
                    c.drawText("Apps", x + tw / 2, y1 - 26, txt);
                    hit(x, y0, x + tw, y1, () -> { mode = APPS; page = 0; apps = null; });
                }
            }
        }

        private void gridIcon(Canvas c, float cx, float cy) {
            fill.setColor(t.text);
            for (int i = -1; i <= 1; i++) for (int j = -1; j <= 1; j++)
                c.drawRoundRect(cx + i * 20 - 6, cy + j * 20 - 6, cx + i * 20 + 6, cy + j * 20 + 6, 3, 3, fill);
        }

        // ------------------------------------------------------------------ Golf-V-Draufsicht
        /** Eigene Pfade, Laenge 330 x Breite 150 (Golf V: 4,20 m x 1,76 m), Front oben. */
        private void buildCar() {
            Path b = carBody;
            b.moveTo(0, 0);
            b.cubicTo(40, 0, 66, 6, 72, 30);          // Frontstossfaenger rechts
            b.cubicTo(76, 60, 76, 90, 76, 120);
            b.lineTo(76, 290);
            b.cubicTo(76, 312, 70, 326, 52, 330);     // Heck rechts
            b.lineTo(-52, 330);
            b.cubicTo(-70, 326, -76, 312, -76, 290);
            b.lineTo(-76, 120);
            b.cubicTo(-76, 90, -76, 60, -72, 30);
            b.cubicTo(-66, 6, -40, 0, 0, 0);
            b.close();
            glassF.moveTo(-56, 104); glassF.cubicTo(-20, 92, 20, 92, 56, 104);
            glassF.lineTo(62, 150); glassF.lineTo(-62, 150); glassF.close();
            glassR.moveTo(-60, 272); glassR.lineTo(60, 272); glassR.lineTo(54, 304);
            glassR.cubicTo(20, 310, -20, 310, -54, 304); glassR.close();
        }

        private void car(Canvas c, boolean open) {
            int d = Car.doors < 0 ? 0 : Car.doors;
            float cx = 640, top = 108;
            c.save();
            c.translate(cx, top);
            // Spiegel
            fill.setColor(t.surface);
            c.drawRoundRect(-92, 104, -74, 124, 6, 6, fill);
            c.drawRoundRect(74, 104, 92, 124, 6, 6, fill);
            fill.setColor(t.surface);
            c.drawPath(carBody, fill);
            stroke.setStrokeWidth(3); stroke.setColor(t.line);
            c.drawPath(carBody, stroke);
            // Scheiben + Dach
            fill.setColor(t.line);
            c.drawPath(glassF, fill);
            c.drawPath(glassR, fill);
            stroke.setStrokeWidth(2);
            c.drawLine(-62, 150, -60, 272, stroke);
            c.drawLine(62, 150, 60, 272, stroke);
            // Motorhaube (Bit 5) / Heckklappe (Bit 4)
            boolean hood = (d & 0x20) != 0, hatch = (d & 0x10) != 0;
            stroke.setStrokeWidth(hood ? 6 : 2); stroke.setColor(hood ? t.warn : t.line);
            c.drawLine(-64, 96, 64, 96, stroke);
            if (hood) { fill.setColor((t.warn & 0x00FFFFFF) | 0x40000000); c.drawRect(-64, 20, 64, 96, fill); }
            stroke.setStrokeWidth(hatch ? 6 : 2); stroke.setColor(hatch ? t.warn : t.line);
            c.drawLine(-60, 268, 60, 268, stroke);
            if (hatch) { fill.setColor((t.warn & 0x00FFFFFF) | 0x40000000); c.drawRect(-58, 268, 58, 326, fill); }
            // Tueren: Scharnier vorn, Fluegel oeffnet nach aussen
            door(c, -1, 116, 200, (d & 1) != 0);
            door(c, 1, 116, 200, (d & 2) != 0);
            door(c, -1, 202, 270, (d & 4) != 0);
            door(c, 1, 202, 270, (d & 8) != 0);
            c.restore();

            // Klartext (Farbe ist nie das einzige Merkmal)
            String msg;
            if (!open) msg = "Alles geschlossen";
            else {
                List<String> s = new ArrayList<>();
                if ((d & 1) != 0) s.add("Fahrertür");
                if ((d & 2) != 0) s.add("Beifahrertür");
                if ((d & 4) != 0) s.add("Tür hinten links");
                if ((d & 8) != 0) s.add("Tür hinten rechts");
                if (hatch) s.add("Heckklappe");
                if (hood) s.add("Motorhaube");
                msg = join(s) + " offen";
            }
            txt.setTextAlign(Paint.Align.CENTER); txt.setTextSize(24);
            txt.setColor(open ? t.warn : t.text2);
            c.drawText(msg, cx, top + 330 + 46, txt);
        }

        private void door(Canvas c, int side, float y0, float y1, boolean open) {
            float x = side * 76;
            if (!open) {
                stroke.setStrokeWidth(2); stroke.setColor(t.line);
                c.drawLine(x - side * 2, y1, x + side * 2, y1, stroke);
                return;
            }
            double a = Math.toRadians(50);
            float len = y1 - y0;
            stroke.setStrokeWidth(8); stroke.setColor(t.warn);
            c.drawLine(x, y0, x + side * (float) (Math.sin(a) * len), y0 + (float) (Math.cos(a) * len), stroke);
        }

        private static String join(List<String> s) {
            if (s.size() <= 1) return s.isEmpty() ? "" : s.get(0);
            if (s.size() > 2) return s.size() + " Öffnungen";
            return s.get(0) + " und " + s.get(1);
        }

        // ------------------------------------------------------------------ Werte rechts
        private void values(Canvas c) {
            float vb = Car.bestVolt();
            boolean g2 = Car.g2();
            value(c, 210, "Außen", g2 && !Float.isNaN(Car.outTemp) ? fmt1(Car.outTemp) : "–", "°C", t.text);
            value(c, 360, "Bordnetz", vb > 0 ? fmt1(vb) : "–", "V", vb > 0 && (vb < 11.8f || vb > 15.0f) ? t.warn : t.text);
            float fuel = g2 ? Car.fuel : -1;
            value(c, 510, "Tank", fuel >= 0 ? String.valueOf(Math.round(fuel)) : "–", "L", fuel >= 0 && fuel < 8 ? t.warn : t.text);
        }

        private void value(Canvas c, float base, String label, String v, String unit, int color) {
            float x = 900;
            txt.setTextAlign(Paint.Align.LEFT); txt.setColor(t.text2); txt.setTextSize(21);
            c.drawText(label, x, base - 62, txt);
            big.setTextAlign(Paint.Align.LEFT); big.setColor(color); big.setTextSize(54);
            c.drawText(v, x, base, big);
            float w = big.measureText(v);
            txt.setTextSize(24);
            c.drawText(unit, x + w + 10, base, txt);
        }

        private static String fmt1(float v) { return String.format(Locale.GERMANY, "%.1f", v); }

        // ------------------------------------------------------------------ Warnungen (nur aktiv)
        private void warnings(Canvas c) {
            List<String> w = new ArrayList<>();
            List<Integer> col = new ArrayList<>();
            long now = SystemClock.uptimeMillis();
            if (Car.mcuReverse == 1) { w.add("Rückwärtsgang"); col.add(t.accent); }
            if (Car.g3() && Car.oilWarn) { w.add("! Öldruck"); col.add(t.bad); }
            if (Car.g3() && Car.battWarn) { w.add("! Ladekontrolle"); col.add(t.bad); }
            if (Car.g1() && Car.handbrake) { w.add("Handbremse"); col.add(t.warn); }
            if (Car.g1() && Car.belt) { w.add("Gurt"); col.add(t.warn); }
            boolean washer = Car.g1() && Car.washer;
            if (washer && washerSince == 0) washerSince = now;
            if (!washer) washerSince = 0;
            boolean washerCompact = washer && now - washerSince > 10_000;   // nach 10 s kompakt, nie ganz weg
            if (washer && !washerCompact) { w.add("Waschwasser nachfüllen"); col.add(t.warn); }
            if (w.isEmpty() && !washerCompact) return;
            txt.setTextSize(22); txt.setTextAlign(Paint.Align.CENTER);
            float pad = 44, gap = 16, total = 0;
            for (String s : w) total += txt.measureText(s) + pad + gap;
            float x = 640 - total / 2, y0 = 612, y1 = 664;
            for (int i = 0; i < w.size(); i++) {
                float tw = txt.measureText(w.get(i)) + pad;
                int cc = col.get(i);
                fill.setColor((cc & 0x00FFFFFF) | 0x30000000);
                c.drawRoundRect(x, y0, x + tw, y1, 26, 26, fill);
                txt.setColor(cc);
                c.drawText(w.get(i), x + tw / 2, y0 + 34, txt);
                x += tw + gap;
            }
            if (washerCompact) {                       // kompakt: kleines Symbol + Kurztext rechts unten
                txt.setTextSize(20); txt.setColor(t.warn); txt.setTextAlign(Paint.Align.RIGHT);
                c.drawText("Waschwasser", 1240, 652, txt);
                fill.setColor(t.warn);
                c.drawCircle(1240 - txt.measureText("Waschwasser") - 14, 645, 5, fill);
            }
        }

        // ------------------------------------------------------------------ App-Raster
        private static final int COLS = 6, ROWS = 3;

        private void appGrid(Canvas c) {
            if (apps == null) apps = findApps();
            int per = COLS * ROWS, pages = Math.max(1, (apps.size() + per - 1) / per);
            page = Math.min(page, pages - 1);
            float x0 = 70, y0 = 100, cw = (1210 - x0) / COLS, chh = 168;
            for (int i = 0; i < per; i++) {
                int idx = page * per + i;
                if (idx >= apps.size()) break;
                final ResolveInfo ri = apps.get(idx);
                float x = x0 + (i % COLS) * cw, y = y0 + (i / COLS) * chh;
                String pkg = ri.activityInfo.packageName;
                icon(c, pkg + "/" + ri.activityInfo.name, x + cw / 2 - 36, y + 14, 72);
                txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text); txt.setTextSize(20);
                c.drawText(cut(String.valueOf(ri.loadLabel(pm)), cw - 16), x + cw / 2, y + 122, txt);
                hit(x, y, x + cw, y + chh, () -> {
                    mode = HOME;
                    launch(ri.activityInfo.packageName, ri.activityInfo.name);
                });
            }
            // Fusszeile: Seiten, Startbildschirm-Rueckweg, Schliessen (je >= 80 x 80)
            float fy = 620;
            txt.setTextSize(22);
            button(c, 40, fy, 200, "Schließen", () -> mode = HOME);
            if (pages > 1) {
                button(c, 480, fy, 100, "‹", () -> page = Math.max(0, page - 1));
                txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text2);
                c.drawText((page + 1) + " / " + pages, 640, fy + 50, txt);
                button(c, 700, fy, 100, "›", () -> page = Math.min(pages - 1, page + 1));
            }
            button(c, 1000, fy, 240, "Lawnchair öffnen", () -> { mode = HOME; launch(GuardService.HOME, GuardService.HOME_ACT); });
        }

        private void button(Canvas c, float x, float y, float w, String label, Runnable a) {
            fill.setColor(t.surface);
            c.drawRoundRect(x, y, x + w, y + 80, 20, 20, fill);
            txt.setTextAlign(Paint.Align.CENTER); txt.setColor(t.text); txt.setTextSize(label.length() == 1 ? 40 : 22);
            c.drawText(label, x + w / 2, y + (label.length() == 1 ? 54 : 48), txt);
            hit(x, y, x + w, y + 80, a);
        }

        // ------------------------------------------------------------------ Diagnose
        private void diag(Canvas c) {
            List<String> l = new ArrayList<>();
            l.add("Wächter: " + GuardService.status());
            l.add("Systemschicht: " + GuardService.rootStatus + " · Firewall gesetzt " + GuardService.fwAt());
            l.add(String.format(Locale.GERMANY, "CAN: %s · Alter %s · %d Frames · Box %s",
                    Car.canLive() ? "live" : "still", ms(Car.age(Car.lastCan)), Car.canFrames, Car.canVersion.isEmpty() ? "?" : Car.canVersion));
            l.add("Gruppen-Alter: Tempo/Werte " + ms(Car.age(Car.lastGroup2)) + " · Türen " + ms(Car.age(Car.lastGroup1))
                    + " · Warnlampen " + ms(Car.age(Car.lastGroup3)));
            l.add(String.format(Locale.GERMANY, "Roh (nicht validiert): Lenkwinkel %.1f · Body1 %s · Klima %s · km %d",
                    Car.steerDeg, Integer.toHexString(Car.body1Extra), Car.acSeen ? "Daten" : "unbekannt", Car.odo));
            l.add(String.format(Locale.GERMANY, "GPS: %s · %d/%d Sat · %.1f km/h", Car.gpsLive() ? "Fix" : "kein Fix",
                    Car.satsUsed, Car.satsSeen, Car.gpsSpeed));
            l.add("Thema: " + THEME_NAMES[themeChoice(prefs)] + " · Auto-Quelle " + autoSource()
                    + (Car.mcuLight >= 0 ? " (" + Car.mcuLight + ")" : ""));
            l.add(String.format(Locale.GERMANY, "Zeichnen: p95 %.2f ms · max %.2f ms · %d Frames", drawP95Ms, drawMaxMs, framesDrawn));
            l.add("Startbildschirm: " + GuardService.prop("persist.sys.qf.launcher") + " · Version " + BuildInfo.VERSION);
            l.add("Update-Toast: " + (UpdateToast.last.isEmpty() ? "–" : UpdateToast.last));
            txt.setTextAlign(Paint.Align.LEFT); txt.setTextSize(21);
            float y = 120;
            for (String s : l) {
                txt.setColor(t.text);
                c.drawText(cut(s, 1180), 50, y, txt);
                y += 44;
            }
            button(c, 40, 620, 200, "Schließen", () -> mode = HOME);
            button(c, 1000, 620, 240, "Einstellungen", () -> { mode = HOME; launch("com.android.settings", null); });
        }

        private static String ms(long v) { return v < 0 ? "–" : v < 10_000 ? v + " ms" : (v / 1000) + " s"; }

        // ------------------------------------------------------------------ Hilfen
        private void hit(float l, float tp, float rt, float b, Runnable a) {
            if (!interactive) return;
            hitBox.add(new float[]{l, tp, rt, b});
            hitAct.add(a);
        }

        void tap(Context c, float x, float y) {
            for (int i = hitBox.size() - 1; i >= 0; i--) {
                float[] b = hitBox.get(i);
                if (x >= b[0] && x < b[2] && y >= b[1] && y < b[3]) {
                    try { hitAct.get(i).run(); } catch (RuntimeException e) { android.util.Log.w("K706Dash", "tap", e); }
                    return;
                }
            }
        }

        private void launch(String pkg, String act) {
            try {
                Intent i = act == null ? pm.getLaunchIntentForPackage(pkg)
                        : new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(new ComponentName(pkg, act));
                if (i == null) return;
                ctx.startActivity(i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED));
            } catch (RuntimeException e) { android.util.Log.w("K706Dash", "launch " + pkg, e); }
        }

        private String findNav() {
            try {
                ResolveInfo ri = pm.resolveActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("geo:0,0?q=")), 0);
                if (ri != null && ri.activityInfo != null && !"android".equals(ri.activityInfo.packageName)
                        && pm.getLaunchIntentForPackage(ri.activityInfo.packageName) != null) return ri.activityInfo.packageName;
            } catch (RuntimeException ignored) {}
            return pm.getLaunchIntentForPackage(NAV_FALLBACK) != null ? NAV_FALLBACK : "";
        }

        private List<String[]> findQuick() {
            List<String[]> l = new ArrayList<>();
            for (String[] q : QUICK) if (pm.getLaunchIntentForPackage(q[0]) != null) l.add(q);
            return l;
        }

        private List<ResolveInfo> findApps() {
            List<ResolveInfo> l = pm.queryIntentActivities(
                    new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0);
            List<ResolveInfo> out = new ArrayList<>();
            for (ResolveInfo ri : l) if (!ri.activityInfo.packageName.equals(ctx.getPackageName())) out.add(ri);
            final Map<ResolveInfo, String> lab = new HashMap<>();
            for (ResolveInfo ri : out) lab.put(ri, String.valueOf(ri.loadLabel(pm)).toLowerCase(Locale.GERMANY));
            Collections.sort(out, (a, b) -> lab.get(a).compareTo(lab.get(b)));
            return out;
        }

        private String label(String pkg) {
            try { return String.valueOf(pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0))); }
            catch (Exception e) { return pkg; }
        }

        /** key = Paket oder Paket/Activity. Icons werden einmal geladen und gecacht. */
        private void icon(Canvas c, String key, float x, float y, float size) {
            Drawable d = icons.get(key);
            if (d == null && !icons.containsKey(key)) {
                try {
                    int s = key.indexOf('/');
                    d = s < 0 ? pm.getApplicationIcon(key) : pm.getActivityIcon(new ComponentName(key.substring(0, s), key.substring(s + 1)));
                } catch (Exception e) { d = null; }
                icons.put(key, d);
            }
            if (d == null) return;
            d.setBounds((int) x, (int) y, (int) (x + size), (int) (y + size));
            d.draw(c);
        }

        private String cut(String s, float max) {
            if (txt.measureText(s) <= max) return s;
            int n = txt.breakText(s, true, max - txt.measureText("…"), null);
            return s.substring(0, n) + "…";
        }
    }
}
