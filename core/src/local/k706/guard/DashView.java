package local.k706.guard;

import android.content.Context;
import android.graphics.*;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.text.SimpleDateFormat;
import java.util.*;

/**
 * Ein einziger, selbst gezeichneter Bildschirm (Referenz 1280x720, skaliert).
 * Drei Zonen: Tempo/Drehzahl links, Fahrzeug von oben in der Mitte, vier Werte rechts.
 * Unten Medienleiste mit drei Tasten. Warnungen erscheinen nur, wenn sie aktiv sind.
 */
public class DashView extends View {
    private final Painter p;
    private long healthUntil;

    public DashView(Context c) {
        super(c);
        p = new Painter(c);
        setKeepScreenOn(false);
    }

    @Override protected void onDraw(Canvas c) {
        p.showHealth = SystemClock.uptimeMillis() < healthUntil;
        boolean moving = p.draw(c, getWidth(), getHeight(), true);
        // Fluessig, aber sparsam: 60 fps nur solange etwas animiert, sonst 4 fps fuer Uhr/Live-Werte.
        if (moving) postInvalidateOnAnimation(); else postInvalidateDelayed(250);
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() != MotionEvent.ACTION_UP) return true;
        float x = (e.getX() - p.ox) / p.k, y = (e.getY() - p.oy) / p.k;
        if (y > 600) {
            if (x > 920) MediaListener.control(x < 1040 ? 0 : x < 1150 ? 1 : 2);
        } else if (y < 64) {
            healthUntil = SystemClock.uptimeMillis() + 6000;
        }
        performClick();
        invalidate();
        return true;
    }

    @Override public boolean performClick() { return super.performClick(); }

    /** Zeichnet den Zustand; auch offscreen nutzbar (Http /dash.png). */
    static final class Painter {
        static final int BG = 0xFF0B0D10, BAR = 0xFF101419, TXT = 0xEBFFFFFF, DIM = 0x8CFFFFFF, FAINT = 0x40FFFFFF,
                LINE = 0xFF33404C, BODY = 0xFF141A20, ACC = 0xFF4FC3F7, OK = 0xFF66BB6A, WARN = 0xFFFFB300, BAD = 0xFFFF5252;
        final Paint big = new Paint(Paint.ANTI_ALIAS_FLAG), txt = new Paint(Paint.ANTI_ALIAS_FLAG),
                fill = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Typeface light = Typeface.create("sans-serif-light", Typeface.NORMAL),
                medium = Typeface.create("sans-serif-medium", Typeface.NORMAL);
        final SimpleDateFormat clock = new SimpleDateFormat("HH:mm", Locale.GERMANY);
        float k = 1, ox, oy;
        boolean showHealth;
        // geglaettete Anzeigewerte
        private float vSpeed = -1, vRpm = -1, vSteer = 0, vFuel = -1;
        private long lastFrame;

        Painter(Context c) {
            big.setTypeface(light);
            big.setFontFeatureSettings("tnum");
            txt.setTypeface(medium);
            txt.setFontFeatureSettings("tnum");
            stroke.setStyle(Paint.Style.STROKE);
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        private float ease(float cur, float target, float dt, float tau) {
            if (target < 0) return -1;
            if (cur < 0) return target;
            float a = 1f - (float) Math.exp(-dt / tau);
            float n = cur + (target - cur) * a;
            return Math.abs(n - target) < 0.05f ? target : n;
        }

        /** @return true, solange noch animiert wird. */
        boolean draw(Canvas c, int w, int h, boolean animate) {
            long now = SystemClock.uptimeMillis();
            float dt = lastFrame == 0 || !animate ? 10f : Math.min(0.25f, (now - lastFrame) / 1000f);
            lastFrame = now;
            float tSpeed = Car.bestSpeed(), tRpm = Car.canLive() ? Car.rpm : -1;
            float tSteer = Float.isNaN(Car.steerDeg) || !Car.canLive() ? 0 : Car.steerDeg;
            vSpeed = ease(vSpeed, tSpeed, dt, 0.18f);
            vRpm = ease(vRpm, tRpm, dt, 0.15f);
            vSteer = vSteer + (tSteer - vSteer) * (1f - (float) Math.exp(-dt / 0.2f));
            vFuel = ease(vFuel, Car.fuel, dt, 0.5f);
            boolean moving = vSpeed != tSpeed || vRpm != tRpm || Math.abs(vSteer - tSteer) > 0.5f;

            c.drawColor(BG);
            k = Math.min(w / 1280f, h / 720f);
            ox = (w - 1280 * k) / 2; oy = (h - 720 * k) / 2;
            c.save();
            c.translate(ox, oy);
            c.scale(k, k);
            top(c);
            speed(c);
            car(c);
            tiles(c);
            warnings(c);
            media(c);
            c.restore();
            return moving;
        }

        // ------------------------------------------------------------ Kopfzeile
        private void top(Canvas c) {
            txt.setColor(TXT); txt.setTextSize(30); txt.setTextAlign(Paint.Align.LEFT);
            c.drawText(clock.format(new Date()), 40, 46, txt);
            if (showHealth) {
                txt.setColor(DIM); txt.setTextSize(18); txt.setTextAlign(Paint.Align.CENTER);
                c.drawText(GuardService.status(), 640, 40, txt);
            }
            // Statuspunkte rechts: WLAN, VPN, GPS, CAN
            String g = GuardService.status();
            int wifi = g.contains("WLAN: verbunden") ? OK : g.contains("WLAN") ? WARN : FAINT;
            int vpn = g.contains("Tailscale: an") ? OK : g.contains("Tailscale") ? WARN : FAINT;
            int gps = Car.gpsLive() ? OK : Car.satsSeen > 0 ? WARN : FAINT;
            int can = Car.canLive() ? OK : Car.lastMcu != 0 ? WARN : FAINT;
            String[] l = {"WLAN", "VPN", Car.gpsLive() ? "GPS " + Car.satsUsed : "GPS", "CAN"};
            int[] col = {wifi, vpn, gps, can};
            float x = 1240;
            txt.setTextSize(17); txt.setTextAlign(Paint.Align.RIGHT);
            for (int i = l.length - 1; i >= 0; i--) {
                txt.setColor(DIM);
                c.drawText(l[i], x, 43, txt);
                float tw = txt.measureText(l[i]);
                fill.setColor(col[i]);
                c.drawCircle(x - tw - 10, 37, 5, fill);
                x -= tw + 40;
            }
        }

        // ------------------------------------------------------------ Tempo + Drehzahl
        private void speed(Canvas c) {
            big.setColor(TXT); big.setTextSize(190); big.setTextAlign(Paint.Align.CENTER);
            c.drawText(vSpeed < 0 ? "–" : String.valueOf(Math.round(vSpeed)), 280, 320, big);
            txt.setColor(DIM); txt.setTextSize(24); txt.setTextAlign(Paint.Align.CENTER);
            boolean gpsOnly = vSpeed >= 0 && !(Car.lastGroup2 != 0 && SystemClock.elapsedRealtime() - Car.lastGroup2 < 4000);
            c.drawText(gpsOnly ? "km/h · GPS" : "km/h", 280, 368, txt);
            // Drehzahlband 0..7000
            float x0 = 80, x1 = 480, y = 440;
            stroke.setStrokeWidth(8); stroke.setColor(0xFF1E252C);
            c.drawLine(x0, y, x1, y, stroke);
            if (vRpm >= 0) {
                float f = Math.min(1f, vRpm / 7000f);
                stroke.setColor(vRpm > 5500 ? WARN : ACC);
                c.drawLine(x0, y, x0 + (x1 - x0) * f, y, stroke);
            }
            fill.setColor(FAINT);
            for (int i = 1; i < 7; i++) c.drawCircle(x0 + (x1 - x0) * i / 7f, y + 18, 2, fill);
            txt.setColor(DIM); txt.setTextSize(22);
            c.drawText(vRpm < 0 ? "Drehzahl –" : String.format(Locale.GERMANY, "%,d U/min", Math.round(vRpm / 10f) * 10), 280, 490, txt);
        }

        // ------------------------------------------------------------ Fahrzeug von oben
        private void car(Canvas c) {
            float cx = 650, cy = 320, bw = 150, bh = 300;
            int d = Car.doors;
            boolean known = d >= 0;
            // Radar (nur wenn das Auto welche meldet)
            if (Car.radarSeen) {
                int[] r;
                synchronized (Car.radar) { r = Car.radar.clone(); }
                radarArc(c, cx, cy - bh / 2 - 10, true, Arrays.copyOfRange(r, 4, 8));
                radarArc(c, cx, cy + bh / 2 + 10, false, Arrays.copyOfRange(r, 0, 4));
            }
            // Raeder; vordere drehen mit dem Lenkwinkel (Lenkuebersetzung ~15:1)
            float wheel = Math.max(-35, Math.min(35, vSteer / 15f));
            fill.setColor(0xFF232B33);
            for (int i = 0; i < 4; i++) {
                float wx = cx + (i % 2 == 0 ? -1 : 1) * (bw / 2 + 4), wy = cy + (i < 2 ? -bh / 2 + 70 : bh / 2 - 70);
                c.save();
                c.translate(wx, wy);
                if (i < 2) c.rotate(wheel);
                c.drawRoundRect(-9, -24, 9, 24, 6, 6, fill);
                c.restore();
            }
            // Karosserie
            RectF body = new RectF(cx - bw / 2, cy - bh / 2, cx + bw / 2, cy + bh / 2);
            fill.setColor(BODY);
            c.drawRoundRect(body, 46, 46, fill);
            stroke.setStrokeWidth(3); stroke.setColor(LINE);
            c.drawRoundRect(body, 46, 46, stroke);
            // Scheiben
            fill.setColor(0xFF1C242C);
            c.drawRoundRect(cx - 52, cy - 95, cx + 52, cy - 50, 14, 14, fill);
            c.drawRoundRect(cx - 50, cy + 70, cx + 50, cy + 100, 12, 12, fill);
            // Motorhaube / Heckklappe
            hatch(c, cx, cy - bh / 2 + 4, known && (d & 0x20) != 0, true);
            hatch(c, cx, cy + bh / 2 - 4, known && (d & 0x10) != 0, false);
            // Tueren: Scharnier vorn, oeffnen nach aussen
            door(c, cx - bw / 2, cy - 40, -1, known && (d & 1) != 0);
            door(c, cx + bw / 2, cy - 40, 1, known && (d & 2) != 0);
            door(c, cx - bw / 2, cy + 35, -1, known && (d & 4) != 0);
            door(c, cx + bw / 2, cy + 35, 1, known && (d & 8) != 0);
            // Klima nur, wenn das Auto Klimadaten sendet
            if (Car.acSeen) {
                txt.setTextSize(20); txt.setTextAlign(Paint.Align.CENTER);
                txt.setColor(Car.acPower ? TXT : DIM);
                String m = (Car.acAuto ? "AUTO  " : "") + (Car.acAc ? "AC  " : "") + (Car.acFan >= 0 ? "Lüfter " + Car.acFan : "");
                c.drawText(Car.acLeft + "°   " + m.trim() + "   " + Car.acRight + "°", cx, 520, txt);
            } else if (!known) {
                txt.setTextSize(18); txt.setTextAlign(Paint.Align.CENTER); txt.setColor(FAINT);
                c.drawText("Türstatus wartet auf CAN", cx, 520, txt);
            }
        }

        private void door(Canvas c, float x, float y, int side, boolean open) {
            float len = 62;
            stroke.setStrokeWidth(6);
            if (!open) {
                stroke.setColor(LINE);
                c.drawLine(x, y - len / 2, x, y + len / 2, stroke);
                return;
            }
            stroke.setColor(WARN);
            double a = Math.toRadians(40);
            float hx = x, hy = y - len / 2;          // Scharnier vorn
            c.drawLine(hx, hy, hx + side * (float) (Math.sin(a) * len), hy + (float) (Math.cos(a) * len), stroke);
        }

        private void hatch(Canvas c, float cx, float y, boolean open, boolean front) {
            stroke.setStrokeWidth(5);
            stroke.setColor(open ? WARN : LINE);
            float dy = open ? (front ? -26 : 26) : 0;
            c.drawLine(cx - 44, y + dy, cx + 44, y + dy, stroke);
            if (open) {
                stroke.setStrokeWidth(3);
                c.drawLine(cx - 44, y + dy, cx - 52, y, stroke);
                c.drawLine(cx + 44, y + dy, cx + 52, y, stroke);
            }
        }

        private void radarArc(Canvas c, float cx, float cy, boolean front, int[] lv) {
            stroke.setStrokeWidth(10);
            stroke.setStrokeCap(Paint.Cap.BUTT);
            for (int i = 0; i < 4; i++) {
                int l = lv[i];
                if (l <= 0) continue;
                stroke.setColor(l >= 3 ? BAD : l == 2 ? WARN : ACC);
                float r = 40 + (4 - Math.min(l, 4)) * 14;
                RectF o = new RectF(cx - 90 - r / 3, cy - r, cx + 90 + r / 3, cy + r);
                float start = (front ? 200 : 20) + i * 35;
                c.drawArc(o, start, 30, false, stroke);
            }
            stroke.setStrokeCap(Paint.Cap.ROUND);
        }

        // ------------------------------------------------------------ Vier Werte rechts (2x2, ohne Rahmen)
        private void tiles(Canvas c) {
            float vb = Car.bestVolt();
            tile(c, 920, 190, "AUSSEN", Float.isNaN(Car.outTemp) ? "–" : fmt(Car.outTemp), "°C", TXT);
            tile(c, 1140, 190, "BORDNETZ", vb <= 0 ? "–" : fmt(vb), "V",
                    vb <= 0 ? TXT : vb < 11.8f || vb > 15.0f ? WARN : TXT);
            tile(c, 920, 400, "TANK", vFuel < 0 ? "–" : String.valueOf(Math.round(vFuel)), "L",
                    vFuel >= 0 && vFuel < 8 ? WARN : TXT);
            if (vFuel >= 0) {
                float x0 = 860, x1 = 980, y = 452;
                stroke.setStrokeWidth(5); stroke.setColor(0xFF1E252C);
                c.drawLine(x0, y, x1, y, stroke);
                stroke.setColor(vFuel < 8 ? WARN : ACC);
                c.drawLine(x0, y, x0 + (x1 - x0) * Math.min(1f, vFuel / 55f), y, stroke);   // Golf V: 55 L
            }
            tile(c, 1140, 400, "KM-STAND", Car.odo < 0 ? "–" : String.format(Locale.GERMANY, "%,d", Car.odo), "km", TXT);
        }

        private void tile(Canvas c, float cx, float base, String label, String value, String unit, int color) {
            big.setColor(color); big.setTextAlign(Paint.Align.CENTER);
            big.setTextSize(value.length() > 6 ? 46 : 72);
            c.drawText(value, cx, base, big);
            txt.setTextAlign(Paint.Align.CENTER);
            txt.setColor(DIM); txt.setTextSize(20);
            c.drawText(unit, cx, base + 32, txt);
            txt.setColor(FAINT); txt.setTextSize(15); txt.setLetterSpacing(0.15f);
            c.drawText(label, cx, base - 88, txt);
            txt.setLetterSpacing(0);
        }

        private static String fmt(float v) { return String.format(Locale.GERMANY, "%.1f", v); }

        // ------------------------------------------------------------ Warnungen (nur wenn aktiv)
        private void warnings(Canvas c) {
            List<String> w = new ArrayList<>();
            boolean can = Car.canLive();
            if (Car.mcuReverse == 1) w.add("Rückwärtsgang");
            if (can && Car.handbrake) w.add("Handbremse");
            if (can && Car.oilWarn) w.add("Öldruck");
            if (can && Car.battWarn) w.add("Batterie");
            if (can && Car.belt) w.add("Gurt");
            if (can && Car.washer) w.add("Waschwasser");
            if (w.isEmpty()) return;
            txt.setTextSize(19); txt.setTextAlign(Paint.Align.CENTER);
            float total = 0;
            for (String s : w) total += txt.measureText(s) + 40 + 14;
            float x = 640 - total / 2;
            for (String s : w) {
                float tw = txt.measureText(s) + 40;
                boolean red = s.equals("Öldruck") || s.equals("Batterie");
                fill.setColor(red ? 0x33FF5252 : 0x26FFB300);
                c.drawRoundRect(x, 548, x + tw, 584, 18, 18, fill);
                txt.setColor(red ? BAD : WARN);
                c.drawText(s, x + tw / 2, 573, txt);
                x += tw + 14;
            }
        }

        // ------------------------------------------------------------ Medienleiste
        private void media(Canvas c) {
            fill.setColor(BAR);
            c.drawRect(0, 600, 1280, 720, fill);
            String t = MediaListener.title, a = MediaListener.artist;
            txt.setTextAlign(Paint.Align.LEFT);
            if (t.isEmpty() && a.isEmpty()) {
                txt.setColor(FAINT); txt.setTextSize(24);
                c.drawText("Keine Wiedergabe", 40, 670, txt);
            } else {
                txt.setColor(TXT); txt.setTextSize(28);
                c.drawText(cut(t.isEmpty() ? a : t, 820), 40, 655, txt);
                txt.setColor(DIM); txt.setTextSize(21);
                c.drawText(cut(t.isEmpty() ? appName(MediaListener.app) : a, 820), 40, 690, txt);
            }
            int col = MediaListener.app.isEmpty() ? FAINT : TXT;
            fill.setColor(col);
            prev(c, 980, 660);
            if (MediaListener.playing) {
                c.drawRoundRect(1083, 642, 1093, 678, 3, 3, fill);
                c.drawRoundRect(1103, 642, 1113, 678, 3, 3, fill);
            } else tri(c, 1088, 640, 1088, 680, 1122, 660);
            tri(c, 1200, 644, 1200, 676, 1224, 660);
            tri(c, 1222, 644, 1222, 676, 1246, 660);
        }

        private void prev(Canvas c, float x, float y) {
            tri(c, x + 22, y - 16, x + 22, y + 16, x - 2, y);
            tri(c, x + 44, y - 16, x + 44, y + 16, x + 20, y);
        }

        private void tri(Canvas c, float x1, float y1, float x2, float y2, float x3, float y3) {
            Path p = new Path();
            p.moveTo(x1, y1); p.lineTo(x2, y2); p.lineTo(x3, y3); p.close();
            c.drawPath(p, fill);
        }

        private String cut(String s, float max) {
            if (txt.measureText(s) <= max) return s;
            int n = txt.breakText(s, true, max - txt.measureText("…"), null);
            return s.substring(0, n) + "…";
        }

        private static String appName(String pkg) {
            if (pkg.contains("fmradio")) return "Radio";
            if (pkg.contains("spotify")) return "Spotify";
            if (pkg.contains("bluetooth") || pkg.contains("bt")) return "Bluetooth";
            return pkg;
        }
    }
}
