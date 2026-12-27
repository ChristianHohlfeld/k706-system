package local.k706.guard;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;

/**
 * v2.8 (Chris: "Mach den zum Helligkeitsregler des Displays"): Der Dimmer der Kombi-Beleuchtung (CAN-Box-Frame 0x14,
 * 1 Byte; Mitschnitt 27.12. 18:46: 0x4c -> 0x75 -> 0xfd beim Hochdrehen, 0x00 bei ausgeschalteter Elektronik) steuert
 * die Displayhelligkeit des K706.
 *
 * Regeln:
 *  - Nur lesend am CAN. Geschrieben wird ausschliesslich die Android-Einstellung screen_brightness.
 *  - Aktiv nur, wenn der Schalter an ist (Prefs "dim_follow", Standard an), ein frischer Dimmerwert > 0 vorliegt und
 *    das Licht nicht nachweislich aus ist (0x24 Byte 0 Bit 2). Tagsueber ohne Licht bleibt die Helligkeit unberuehrt.
 *  - Beim Uebernehmen wird die bisherige Helligkeit (und der Auto-Modus) gemerkt und beim Ende wiederhergestellt.
 *  - Weiche Uebergaenge (Rampe ~300 ms), Schreiben nur bei Aenderung, hoechstens 20 Schreibvorgaenge/s.
 */
final class Brightness {
    static final String TAG = "K706Dim";
    static final String PREF = "dim_follow", SAVED = "dim_saved", SAVED_MODE = "dim_saved_mode";
    static volatile int target = -1, applied = -1, lastRaw = -1;
    static volatile String state = "startet", how = "";
    private static boolean active, permAsked;
    private static long lastWrite;

    static int map(int raw) { return Kombi.dimToBrightness(raw); }
    static boolean wanted(boolean enabled, int dim, int lights) { return Kombi.dimWanted(enabled, dim, lights); }
    static int step(int cur, int tgt, int step) { return Kombi.rampStep(cur, tgt, step); }

    /** 1 Hz aus dem Car-Takt und bei jedem neuen Dimmerwert (Car.onDimmer). */
    static synchronized void tick(Context c) {
        if (c == null) return;
        try { run(c); } catch (Throwable t) { Log.w(TAG, "tick", t); state = "Fehler: " + t.getClass().getSimpleName(); }
    }

    private static void run(Context c) {
        SharedPreferences p = Prefs.get(c);
        boolean enabled = p.getBoolean(PREF, true);
        int raw = Car.dimmerNow(), lights = Car.lightsNow();
        lastRaw = raw;
        ContentResolver cr = c.getContentResolver();
        if (!wanted(enabled, raw, lights)) {
            if (active || p.contains(SAVED)) restore(c, p, cr);
            active = false; target = -1;
            state = !enabled ? "aus (Einstellung)" : raw < 0 ? "kein Dimmerwert" : raw == 0 ? "Kombi ohne Dimmung" : "Licht aus";
            return;
        }
        if (!active) {
            if (!p.contains(SAVED)) {   // bisherige Helligkeit merken (bleibt nach Neustart erhalten)
                int cur = Settings.System.getInt(cr, Settings.System.SCREEN_BRIGHTNESS, 128);
                int mode = Settings.System.getInt(cr, Settings.System.SCREEN_BRIGHTNESS_MODE, 0);
                p.edit().putInt(SAVED, cur).putInt(SAVED_MODE, mode).apply();
                applied = cur;
            }
            active = true;
        }
        target = map(raw);
        state = "folgt Kombi-Dimmer";
        ramp(c, cr);
        Garage.unlock(c, Garage.MS_NIGHT);                     // v2.8 Meilenstein "Nachtschicht" (einmalig)
    }

    /** Rampe in 50-ms-Schritten (~300 ms fuer den vollen Weg), ohne den Car-Takt zu blockieren. */
    private static void ramp(final Context c, final ContentResolver cr) {
        int tgt = target;
        if (tgt < 0 || tgt == applied) return;
        long now = SystemClock.uptimeMillis();
        if (now - lastWrite < 50) return;
        boolean direct;
        try { direct = Settings.System.canWrite(c); } catch (RuntimeException e) { direct = false; }
        int next = direct ? step(applied, tgt, 40) : tgt;       // ueber Root nur den Endwert (keine Shell je Rampenschritt)
        if (write(c, cr, next)) { applied = next; lastWrite = now; }
        if (applied != tgt) Car.post(() -> tick(c), 50);
    }

    private static boolean write(Context c, ContentResolver cr, int v) {
        try {
            if (Settings.System.canWrite(c)) {
                if (Settings.System.getInt(cr, Settings.System.SCREEN_BRIGHTNESS_MODE, 0) != 0)
                    Settings.System.putInt(cr, Settings.System.SCREEN_BRIGHTNESS_MODE, 0);
                Settings.System.putInt(cr, Settings.System.SCREEN_BRIGHTNESS, v);
                how = "Einstellung";
                return true;
            }
        } catch (RuntimeException e) { Log.w(TAG, "write", e); }
        // Recht fehlt (Einrichtung erst mit der naechsten Systemschicht-Runde): einmal anfragen, bis dahin ueber Root
        if (!permAsked) {
            permAsked = true;
            new Thread(() -> { try { Root.sh("appops set " + c.getPackageName() + " WRITE_SETTINGS allow"); } catch (Exception e) { Log.w(TAG, "appops", e); } }, "dim-perm").start();
        }
        final int fv = v;
        how = "Root";
        new Thread(() -> {
            try { Root.sh("settings put system screen_brightness_mode 0; settings put system screen_brightness " + fv); }
            catch (Exception e) { Log.w(TAG, "root", e); how = "kein Schreibrecht"; }
        }, "dim-root").start();
        return true;
    }

    private static void restore(Context c, SharedPreferences p, ContentResolver cr) {
        int v = p.getInt(SAVED, -1), mode = p.getInt(SAVED_MODE, 0);
        if (v >= 0) {
            write(c, cr, Math.max(1, Math.min(255, v)));
            if (mode != 0) {
                try { if (Settings.System.canWrite(c)) Settings.System.putInt(cr, Settings.System.SCREEN_BRIGHTNESS_MODE, mode); }
                catch (RuntimeException e) { Log.w(TAG, "mode", e); }
            }
        }
        applied = -1;
        p.edit().remove(SAVED).remove(SAVED_MODE).apply();
    }

    /** Kurztext fuer die Einstellungsseite. */
    static String shortText() {
        if (target >= 0) return "Kombi-Dimmer · " + Math.round(target * 100f / 255f) + " %";
        return state.startsWith("aus") ? "Kombi-Dimmer" : "Kombi-Dimmer · " + state;
    }

    static String describe() {
        return state + (target >= 0 ? " · Ziel " + target + "/255" : "") + (lastRaw >= 0 ? " · 0x14=" + Integer.toHexString(lastRaw) : "")
                + (how.isEmpty() ? "" : " · " + how);
    }
}
