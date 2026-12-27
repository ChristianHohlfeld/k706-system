package local.k706.guard;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * v2.8 (Chris: "Mach den zum Helligkeitsregler des Displays"): Der Dimmer der Kombi-Beleuchtung (CAN-Box-Frame 0x14,
 * 1 Byte; 0x4c -> 0x75 -> 0xfd beim Hochdrehen, 0x00 bei ausgeschalteter Elektronik) steuert die Displayhelligkeit.
 *
 * Regeln (v2.11, Gegencheck 07):
 *  - Nur lesend am CAN. Geschrieben werden ausschliesslich die Android-Einstellungen screen_brightness(_mode).
 *  - Aktiv nur mit Schalter (Prefs "dim_follow", Standard an), gueltigem Dimmerwert > 0 und POSITIV bestaetigtem Licht
 *    (0x24 Byte 0 Bit 2 = 1). Licht aus, unbekannt oder kein Dimmerwert -> Wiederherstellung.
 *  - Gueltigkeit von 0x14/0x24: juenger als 10 s ODER in der laufenden, lebenden CAN-Sitzung empfangen (Kombi.heldValid) –
 *    die App fragt beide nicht ab; falls die Box sie nur bei Aenderung schickt, springt die Helligkeit nicht nach 10 s zurueck.
 *  - Ein einziger serialisierter Schreibweg (DimControl auf Thread "k706-dim") fuer Wert und Modus, Generationen verwerfen
 *    ueberholte Ziele, Erfolg erst nach Ruecklesen, Sicherung per commit vor der ersten Aenderung, Entfernen erst nach
 *    geprueftem Restore. Nach einem Prozessneustart (z. B. Selbst-Update) wird eine liegengebliebene Sicherung
 *    wiederhergestellt, sobald feststeht, dass nicht weiter gedimmt wird (hoechstens START_GRACE_MS Wartezeit auf Daten).
 *  - "Nachtschicht" (Garage) erst nach geprueft angewendetem Dimmen.
 */
final class Brightness {
    static final String TAG = "K706Dim";
    static final String PREF = "dim_follow", SAVED = "dim_saved", SAVED_MODE = "dim_saved_mode";
    /** 0x14/0x24 juenger als TTL immer gueltig; CAN-Sitzung gilt als lebend, solange der letzte Frame juenger als LIVE ist. */
    static final long TTL_MS = 10_000, LIVE_MS = 5_000, START_GRACE_MS = 15_000;
    static volatile int target = -1, applied = -1, lastRaw = -1;
    static volatile String state = "startet", how = "";
    private static DimControl ctl;
    private static ExecutorService writer;
    private static boolean permAsked;
    private static long startedAt, seenDimT, seenB24T;
    private static int dimSession = -1, b24Session = -1;

    static int map(int raw) { return Kombi.dimToBrightness(raw); }
    static boolean wanted(boolean enabled, int dim, int lights) { return Kombi.dimWanted(enabled, dim, lights); }

    /** 1 Hz aus dem Car-Takt und bei jedem neuen Dimmer-/Lichtwert. */
    static synchronized void tick(Context c) {
        if (c == null) return;
        try { run(c); } catch (Throwable t) { Log.w(TAG, "tick", t); state = "Fehler: " + t.getClass().getSimpleName(); }
    }

    /** Gueltiger Dimmerwert (0x14) oder -1. */
    static int dimmerValid() {
        long now = SystemClock.elapsedRealtime();
        return Car.dimmer >= 0 && Kombi.heldValid(now, Car.lastDim, dimSession, Car.session, Car.lastCan, TTL_MS, LIVE_MS) ? Car.dimmer : -1;
    }

    /** Licht laut 0x24 Byte 0 Bit 2: 1 an, 0 aus, -1 unbekannt. */
    static int lightsValid() {
        long now = SystemClock.elapsedRealtime();
        int b = Car.body24;
        return b >= 0 && Kombi.heldValid(now, Car.last24, b24Session, Car.session, Car.lastCan, TTL_MS, LIVE_MS) ? ((b & 4) != 0 ? 1 : 0) : -1;
    }

    private static DimControl control(final Context c) {
        if (ctl != null) return ctl;
        final Context app = c.getApplicationContext();
        final ContentResolver cr = app.getContentResolver();
        final SharedPreferences p = Prefs.get(app);
        writer = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "k706-dim"); t.setDaemon(true); return t; });
        DimControl.Sink sink = new DimControl.Sink() {
            @Override public boolean canWrite() {
                try { return Settings.System.canWrite(app); } catch (RuntimeException e) { return false; }
            }
            @Override public int getInt(String key, int def) {
                try { return Settings.System.getInt(cr, key, def); } catch (RuntimeException e) { return def; }
            }
            @Override public boolean putInt(String key, int v) {
                try { return Settings.System.putInt(cr, key, v); } catch (RuntimeException e) { Log.w(TAG, "put " + key, e); return false; }
            }
            @Override public String root(String cmd) throws Exception { return Root.sh(cmd + " 2>&1"); }
        };
        DimControl.Store store = new DimControl.Store() {
            @Override public int saved() { return p.getInt(SAVED, -1); }
            @Override public int savedMode() { return p.getInt(SAVED_MODE, -1); }
            @Override public boolean save(int v, int mode) { return p.edit().putInt(SAVED, v).putInt(SAVED_MODE, mode).commit(); }
            @Override public boolean clear() { return p.edit().remove(SAVED).remove(SAVED_MODE).commit(); }
        };
        ctl = new DimControl(sink, store, writer);
        ctl.onDimVerified = () -> Garage.unlock(app, Garage.MS_NIGHT);     // v2.8 "Nachtschicht", erst nach bestaetigter Aenderung
        return ctl;
    }

    private static void run(Context c) {
        DimControl d = control(c);
        long now = SystemClock.elapsedRealtime();
        if (startedAt == 0) startedAt = now;
        // Empfangssitzung je Wert merken (Car ruft tick bei jeder Aenderung und 1x/s)
        if (Car.lastDim != seenDimT) { seenDimT = Car.lastDim; dimSession = Car.session; }
        if (Car.last24 != seenB24T) { seenB24T = Car.last24; b24Session = Car.session; }
        SharedPreferences p = Prefs.get(c);
        boolean enabled = p.getBoolean(PREF, true);
        int raw = dimmerValid(), lights = lightsValid();
        lastRaw = raw;
        if (!wanted(enabled, raw, lights)) {
            boolean unknown = enabled && (raw < 0 || lights < 0) && raw != 0 && lights != 0;
            if (d.backupPending() && unknown && now - startedAt < START_GRACE_MS) {
                state = "wartet auf Kombi-Daten (Sicherung bleibt)";
            } else {
                d.restore();
                state = !enabled ? "aus (Einstellung)" : raw == 0 ? "Kombi ohne Dimmung" : raw < 0 ? "kein Dimmerwert"
                        : lights == 0 ? "Licht aus" : "Licht unbekannt";
                if (d.backupPending()) state += " · Wiederherstellung";
            }
        } else {
            if (!Settings.System.canWrite(c) && !permAsked) {
                permAsked = true;      // Recht fehlt (Einrichtung erst mit der naechsten Systemschicht-Runde): einmal anfragen
                writer.execute(() -> { try { Root.sh("appops set " + c.getPackageName() + " WRITE_SETTINGS allow"); } catch (Exception e) { Log.w(TAG, "appops", e); } });
            }
            d.dimTo(map(raw));
            state = "folgt Kombi-Dimmer";
        }
        target = d.target; applied = d.applied; how = d.how;
        if (!d.error.isEmpty()) state += " · " + d.error;
    }

    /** Sicherung offen (Wiederherstellung steht aus)? Fuer /state. */
    static boolean pendingRestore() { DimControl d = ctl; return d != null && d.backupPending(); }

    /** Kurztext fuer die Einstellungsseite. */
    static String shortText() {
        if (target >= 0) return "Kombi-Dimmer · " + Math.round(target * 100f / 255f) + " %";
        return state.startsWith("aus") ? "Kombi-Dimmer" : "Kombi-Dimmer · " + state;
    }

    static String describe() {
        DimControl d = ctl;
        int ap = d == null ? applied : d.applied;
        return state + (target >= 0 ? " · Ziel " + target + "/255" : "") + (ap >= 0 ? " · bestaetigt " + ap : "")
                + (lastRaw >= 0 ? " · 0x14=" + Integer.toHexString(lastRaw) : "") + (how.isEmpty() ? "" : " · " + how);
    }
}
