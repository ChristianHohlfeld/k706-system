package local.k706.guard;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;

import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * v2.15 (Design 4b): Lagesensor fuer den Tank. Sucht einen plausiblen 3-Achsen-TYPE_ACCELEROMETER (Prioritaet 1), sonst einen
 * validierten TYPE_GRAVITY (Prioritaet 2, nur Neigung, braucht eine bekannte Basis), meldet ihn nur bei sichtbarem Tank an
 * (start/stop), misst den Einbau einmalig ein (TiltCalib) und reicht je Sample die kalibrierte spezifische Kraft in
 * Fahrzeugachsen an den nativen FluidState weiter. Ohne gueltige Daten genau ein onTilt(t, 0, 0, 0, 0) – nativ uebernimmt das
 * "Fahrmodell" (Prioritaet 3). Tiefpass, Oszillatoren, Welle und Volumen rechnet ausschliesslich der native Teil.
 *
 * Eingaben fuer die Einmessung (nur lesend, CAN bleibt passiv): Car.speedLog (CAN-Tempo km/h mit elapsedRealtime-ms je Frame),
 * Car.speed/Car.lastGroup2 (Stillstand), Car.fixTime/gpsBearing/gpsSpeed/gpsAcc/gpsBearingAcc (Kursrate), Car.mcuReverse.
 * Keine Positions- oder Sensordateien; gespeichert wird nur die Basis (SharedPreferences "tilt_calib_v1", privat).
 */
final class TiltSensor {
    static final String TAG = "K706Tilt";

    /** Weitergabe an den Renderer; Standard Native.onTilt (Hosttests ersetzen die Senke). */
    interface Sink { void onTilt(long tNanos, float sR, float sF, float sU, int source); }
    static final Sink NATIVE = (t, r, f, u, s) -> { if (Native.active) Native.onTilt(t, r, f, u, s); };
    static volatile Sink sink = NATIVE;

    static final String PREF = "tilt_calib_v1";
    /** Einbaurevision: bei anderer Montage erhoehen -> gespeicherte Einmessung wird ungueltig. */
    static final int MOUNT_REV = 1;
    /** Vorab bekannte Remap-Matrix (zeilenweise 3x3), genau einmal angewandt; noch nicht vermessen -> keine. */
    static final double[] REMAP = null;
    static final int SRC_NONE = 0, SRC_ACCEL = 1, SRC_GRAVITY = 2;
    static final int FAST_US = 20_000, SLOW_US = 100_000;
    static final double SHOCK = 2 * TiltCalib.G, MIN_MAG = 0.5 * TiltCalib.G, MIN_SU = 4.9;
    /** Ruhe-Erkennung fuer 10 Hz: Abweichung vom gleitenden Mittel (0,5 s) – Hysterese gegen Umschalten durch Rauschen. */
    static final double STABLE_IN = 0.15, STABLE_OUT = 0.35;
    static final long SLOW_AFTER_NS = 600_000_000L, DWELL_NS = 2_000_000_000L;
    static final long STALL_NS = 1_000_000_000L, FIRST_SAMPLE_NS = 3_000_000_000L, REREG_NS = 5_000_000_000L;
    static final int VALIDATE_N = 25;
    /** CAN-Tempo: Zeitmarke = Ankunft des Rahmens; Buslaufzeit noch nicht vermessen. */
    static final long CAN_LAG_MS = 0;
    /** Kursrate nur aus verlaesslichem Fix ab 15 km/h; 1-Hz-Fixe kommen mit Verzoegerung, daher 1,5 s statt 1 s Alter. */
    static final long COURSE_AGE_MS = 1_500;

    private static HandlerThread thread;
    private static Handler h;
    private static boolean wanted;                       // guarded by TiltSensor.class

    // ---- nur auf dem Sensor-Thread
    private static Context app;
    private static SensorManager sm;
    private static Sensor sensor;
    private static int source = SRC_NONE;
    private static TiltCalib.Ident ident;
    private static TiltCalib calib;
    private static boolean registered, validated, gotAny, sentInvalid, accelBad, gravBad, sinkBroken;
    private static int curUs, valN;
    private static final double[] valBuf = new double[VALIDATE_N];
    private static long regAtNs, lastSwitchNs, lastTs, lastArrivalNs, clockOff, stableSince, lastEmaTs, lastSpeedMs;
    private static final double[] ema = new double[3];
    private static boolean emaInit;
    private static final double[] out = new double[3];
    private static final long[] spT = new long[64];
    private static final float[] spV = new float[64];
    private static long cFix; private static float cBear = -1; private static double cRate = Double.NaN; private static long cRateAt;
    private static long rateT0; private static int rateN;

    // ---- Diagnose-Schnappschuss (beliebiger Thread liest)
    private static volatile String sensorList = "–", stateLine = "nicht gestartet", hwWhy = "";
    private static volatile int vSource = SRC_NONE, vUs;
    private static volatile boolean vReady, vRunning;
    private static volatile float rateHz, rawX, rawY, rawZ, vehR, vehF, vehU;
    private static volatile long lastSentNs, dropped, shocks;
    private static volatile String activeName = "–";

    private TiltSensor() {}

    /** HOME-Tank sichtbar: Sensor anmelden. Idempotent, kehrt sofort zurueck. */
    static synchronized void start(Context c) {
        if (wanted) return;
        wanted = true;
        if (thread == null) {
            thread = new HandlerThread("tilt");
            thread.start();
            h = new Handler(thread.getLooper());
        }
        final Context a = c.getApplicationContext();
        h.post(() -> open(a));
    }

    /** Tank verdeckt / Display pausiert: abmelden. Idempotent. */
    static synchronized void stop() {
        if (!wanted) return;
        wanted = false;
        if (h != null) h.post(TiltSensor::close);
    }

    /** Gespeicherte Einmessung loeschen und neu einmessen (z. B. nach anderer Montage). */
    static void recalibrate(Context c) {
        final Context a = c.getApplicationContext();
        Prefs.get(a).edit().remove(PREF).apply();
        Handler hh;
        synchronized (TiltSensor.class) { hh = h; }
        if (hh == null) return;
        hh.post(() -> {
            calib = null; accelBad = gravBad = false; hwWhy = "";
            Log.i(TAG, "Einmessung geloescht, neu einmessen");
            if (registered) { close(); open(a); }
            else stateLine = "neu einmessen";
        });
    }

    // ------------------------------------------------------------------ Lebenszyklus (Sensor-Thread)
    private static void open(Context a) {
        app = a;
        synchronized (TiltSensor.class) { if (!wanted) return; }
        if (registered) return;
        try {
            if (sm == null) sm = a.getSystemService(SensorManager.class);
            if (sm == null) { noHardware("kein SensorManager"); return; }
            if ("–".equals(sensorList)) sensorList = listSummary(sm);
            choose();
        } catch (Throwable e) {
            Log.w(TAG, "start", e);
            noHardware("Fehler beim Anmelden");
        }
    }

    private static void choose() {
        Sensor s = null; int src = SRC_NONE;
        if (!accelBad) {
            s = sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
            if (s != null && s.getMaximumRange() > 0 && s.getMaximumRange() < 1.5 * TiltCalib.G) {
                accelBad = true; hwWhy = "Beschleunigung: Messbereich " + s.getMaximumRange(); s = null;
            }
            if (s != null) src = SRC_ACCEL;
        }
        if (s == null && !gravBad) {
            s = sm.getDefaultSensor(Sensor.TYPE_GRAVITY);
            if (s != null) src = SRC_GRAVITY;
        }
        if (s == null) { noHardware(hwWhy.isEmpty() ? "kein Beschleunigungs- oder Schwerkraftsensor" : hwWhy); return; }
        sensor = s; source = src;
        ident = new TiltCalib.Ident(s.getName(), s.getVendor(), s.getType(), s.getVersion());
        activeName = s.getName() + " (" + s.getVendor() + ", Typ " + s.getType() + ", minDelay " + s.getMinDelay() + " µs)";
        loadCalib();
        validated = false; valN = 0; gotAny = false; lastTs = 0; emaInit = false; stableSince = 0;
        lastSpeedMs = SystemClock.elapsedRealtime() - 3_000;
        vSource = source; vReady = calib.ready(); stateLine = calib.summary();
        register(FAST_US);
        if (!registered) return;
        h.removeCallbacks(watchdog);
        h.postDelayed(watchdog, 500);
        if (!calib.ready()) invalid();
        Log.i(TAG, "angemeldet: " + (source == SRC_ACCEL ? "Beschleunigung" : "Schwerkraft") + " · " + calib.summary());
    }

    private static void loadCalib() {
        if (calib != null && calib.id.equals(ident)) return;           // im Speicher, gleicher Sensor
        String s = Prefs.get(app).getString(PREF, null);
        if (source == SRC_ACCEL) {
            calib = TiltCalib.restore(s, ident, MOUNT_REV, REMAP);
            if (calib == null) {
                if (s != null) Log.i(TAG, "gespeicherte Einmessung passt nicht (Sensor/Einbau) – neu einmessen");
                calib = new TiltCalib(ident, REMAP);
            }
        } else {
            calib = TiltCalib.adopt(s, ident, MOUNT_REV, REMAP);
            if (calib == null) { calib = new TiltCalib(ident, REMAP); calib.setForwardFromEvents(false); }
        }
    }

    private static void register(int us) {
        try {
            if (registered) sm.unregisterListener(listener);
            registered = sm.registerListener(listener, sensor, us, 0, h);
        } catch (RuntimeException e) { Log.w(TAG, "register", e); registered = false; }
        curUs = us; vUs = us;
        lastSwitchNs = regAtNs = SystemClock.elapsedRealtimeNanos();
        vRunning = registered;
        if (!registered) { hwWhy = "Anmeldung abgelehnt"; stateLine = "Ausfall: Anmeldung abgelehnt"; invalid(); }
    }

    private static void close() {
        h.removeCallbacks(watchdog);
        if (registered) { try { sm.unregisterListener(listener); } catch (RuntimeException ignored) {} }
        registered = false; vRunning = false;
        persistIfChanged();
        invalid();
        sensor = null; source = SRC_NONE; vSource = SRC_NONE; vReady = false; rateHz = 0;
    }

    private static void noHardware(String why) {
        hwWhy = why; sensor = null; source = SRC_NONE; vSource = SRC_NONE; vReady = false; vRunning = false;
        stateLine = "keine Hardware (" + why + ")";
        invalid();
    }

    /** Aktuellen Sensor verwerfen (Validierung/Ausfall) und den naechsten der Prioritaetsliste versuchen. */
    private static void reject(String why) {
        Log.w(TAG, (source == SRC_ACCEL ? "Beschleunigung" : "Schwerkraft") + " verworfen: " + why);
        if (source == SRC_ACCEL) accelBad = true; else gravBad = true;
        hwWhy = why;
        h.removeCallbacks(watchdog);
        if (registered) { try { sm.unregisterListener(listener); } catch (RuntimeException ignored) {} }
        registered = false;
        persistIfChanged();
        calib = null;
        invalid();
        choose();
    }

    private static final SensorEventListener listener = new SensorEventListener() {
        @Override public void onSensorChanged(SensorEvent e) {
            if (e.sensor != sensor || e.values == null || e.values.length < 3) return;
            onEvent(e.timestamp, e.values[0], e.values[1], e.values[2]);
        }
        @Override public void onAccuracyChanged(Sensor s, int accuracy) {}
    };

    private static final Runnable watchdog = new Runnable() {
        @Override public void run() {
            if (!registered) return;
            long now = SystemClock.elapsedRealtimeNanos();
            if (!gotAny && now - regAtNs > FIRST_SAMPLE_NS) { reject("keine Samples"); return; }
            long last = Math.max(lastArrivalNs, regAtNs);
            if (now - last > Math.max(STALL_NS, 5L * curUs * 1000L)) {
                if (!sentInvalid) Log.w(TAG, "Ausfall: keine Samples seit " + (now - last) / 1_000_000 + " ms");
                invalid();
                rateHz = 0;
                if (now - last > REREG_NS && now - regAtNs > REREG_NS) register(curUs);
            }
            if (calib != null) { stateLine = calib.summary(); vReady = calib.ready(); }
            h.postDelayed(this, 500);
        }
    };

    // ------------------------------------------------------------------ Samples (Sensor-Thread)
    private static void onEvent(long ts, float x, float y, float z) {
        long now = SystemClock.elapsedRealtimeNanos();
        lastArrivalNs = now; gotAny = true;
        if (rateT0 == 0 || now - rateT0 > 4_000_000_000L) { rateT0 = now; rateN = 0; }
        rateN++;
        if (now - rateT0 >= 2_000_000_000L) { rateHz = rateN * 1e9f / (now - rateT0); rateT0 = now; rateN = 0; }
        if (!(finite(x) && finite(y) && finite(z)) || ts <= lastTs) { dropped++; return; }
        lastTs = ts;
        double m = Math.sqrt((double) x * x + (double) y * y + (double) z * z);
        if (m > SHOCK) { shocks++; return; }                          // kurze Schlaege ueber 2 g
        if (m < MIN_MAG) { dropped++; return; }
        long d = now - ts;                                            // Sensoruhr vs. elapsedRealtimeNanos (Android 10: gleich)
        clockOff = Math.abs(d) < 2_000_000_000L ? 0 : d;
        rawX = x; rawY = y; rawZ = z;
        if (!validated) { validate(m); return; }
        feedCalib(ts, x, y, z);
        if (calib == null) return;
        forward(ts, x, y, z);
        rateControl(ts, x, y, z, now);
    }

    /** Erste Samples: Median des Betrags muss zur Schwerkraft passen (Einheit, Achsenzahl, Skalierung). */
    private static void validate(double m) {
        valBuf[valN++] = m;
        if (valN < VALIDATE_N) return;
        double[] s = valBuf.clone();
        Arrays.sort(s);
        double med = s[VALIDATE_N / 2];
        boolean ok = source == SRC_ACCEL ? med >= 7.8 && med <= 11.8 : med >= 9.0 && med <= 10.6;
        if (ok) { validated = true; Log.i(TAG, "Sensor plausibel"); return; }
        reject(String.format(Locale.ROOT, "Betrag %.2f m/s² unplausibel", med));
    }

    private static void feedCalib(long ts, float x, float y, float z) {
        if (calib == null || calib.state() == TiltCalib.REJECTED || calib.ready() && calib.verified()) return;
        int n = Car.speedLog.copyAfter(lastSpeedMs, spT, spV);
        for (int i = 0; i < n; i++) {
            lastSpeedMs = spT[i];
            calib.speed((spT[i] - CAN_LAG_MS) * 1_000_000L - clockOff, spV[i] < 0 ? Double.NaN : spV[i] / 3.6);
        }
        calib.sample(ts, x, y, z, courseRate(), Car.mcuReverse == 1);
        if (calib.takeChanged()) {
            persist();
            stateLine = calib.summary(); vReady = calib.ready();
            Log.i(TAG, "Einmessung: " + stateLine);
        }
    }

    /** Kursrate in °/s, im Uhrzeigersinn positiv (359° -> 1° = +2°); 0 im Stand; NaN ohne verlaesslichen Kurs. */
    private static double courseRate() {
        long nowMs = SystemClock.elapsedRealtime();
        if (canStill()) return 0;
        long ft = Car.fixTime;
        if (ft != cFix) {
            float b = Car.gpsBearing, gv = Car.gpsSpeed, acc = Car.gpsAcc, bacc = Car.gpsBearingAcc;
            boolean ok = b >= 0 && gv >= 15 && acc > 0 && acc <= 25 && (bacc < 0 || bacc <= 15) && Car.mcuReverse != 1;
            if (ok && cBear >= 0 && ft > cFix && ft - cFix <= 2_500) {
                double db = ((b - cBear + 540.0) % 360.0) - 180.0;
                cRate = db * 1000.0 / (ft - cFix); cRateAt = ft;
            } else if (!ok) cRate = Double.NaN;
            cBear = ok ? b : -1; cFix = ft;
        }
        return Double.isNaN(cRate) || nowMs - cRateAt > COURSE_AGE_MS ? Double.NaN : cRate;
    }

    private static boolean canStill() {
        float v = Car.speed;
        return Car.fresh(Car.lastGroup2, 1_500) && v >= 0 && v < 0.05f;
    }

    private static void forward(long ts, float x, float y, float z) {
        if (!calib.project(x, y, z, out)) { invalid(); return; }
        if (out[2] <= MIN_SU) return;                                  // keine plausible Schwerkraft nach oben
        vehR = (float) out[0]; vehF = (float) out[1]; vehU = (float) out[2];
        send(ts, vehR, vehF, vehU, source);
        sentInvalid = false; lastSentNs = SystemClock.elapsedRealtimeNanos();
    }

    /** Genau ein ungueltiges Sample je Ausfall – nativ blendet dann ins Fahrmodell. */
    private static void invalid() {
        if (sentInvalid) return;
        sentInvalid = true;
        long t = lastTs > 0 ? lastTs + 1 : SystemClock.elapsedRealtimeNanos();
        send(t, 0, 0, 0, SRC_NONE);
    }

    private static void send(long t, float r, float f, float u, int src) {
        if (sinkBroken) return;
        try { sink.onTilt(t, r, f, u, src); }
        catch (Throwable e) { sinkBroken = true; Log.w(TAG, "onTilt nicht verfuegbar", e); }
    }

    /** 50 Hz, in Ruhe mit stabiler Lage nach 0,6 s 10 Hz; bei Bewegung oder Anfahren sofort wieder 50 Hz. */
    private static void rateControl(long ts, float x, float y, float z, long now) {
        double dt = lastEmaTs == 0 ? 0 : (ts - lastEmaTs) * 1e-9;
        lastEmaTs = ts;
        if (!emaInit || dt > 1.0) { ema[0] = x; ema[1] = y; ema[2] = z; emaInit = true; }
        else { double al = 1 - Math.exp(-dt / 0.5); ema[0] += (x - ema[0]) * al; ema[1] += (y - ema[1]) * al; ema[2] += (z - ema[2]) * al; }
        double dx = x - ema[0], dy = y - ema[1], dz = z - ema[2], dev = Math.sqrt(dx * dx + dy * dy + dz * dz);
        boolean still = canStill(), restNeeded = !calib.restDone();     // Ruhe-Einmessung braucht >= 30 Samples in 2 s
        if (curUs == FAST_US) {
            if (dev < STABLE_IN && still) { if (stableSince == 0) stableSince = ts; } else stableSince = 0;
            if (!restNeeded && stableSince != 0 && ts - stableSince >= SLOW_AFTER_NS && now - lastSwitchNs >= DWELL_NS) register(SLOW_US);
        } else if (!still || dev > STABLE_OUT || restNeeded) {
            stableSince = 0;
            register(FAST_US);
        }
    }

    private static void persistIfChanged() { if (calib != null && calib.takeChanged()) persist(); }

    /** Nur die Basis des Beschleunigungssensors wird gespeichert (der Gravity-Sensor uebernimmt sie hoechstens). */
    private static void persist() {
        if (source != SRC_ACCEL || calib == null || app == null) return;
        try { Prefs.get(app).edit().putString(PREF, calib.serialize(MOUNT_REV)).apply(); }
        catch (RuntimeException e) { Log.w(TAG, "speichern", e); }
    }

    private static boolean finite(float v) { return !Float.isNaN(v) && !Float.isInfinite(v); }

    // ------------------------------------------------------------------ Diagnose
    private static String listSummary(SensorManager m) {
        List<Sensor> all = m.getSensorList(Sensor.TYPE_ALL);
        StringBuilder b = new StringBuilder();
        int shown = 0;
        for (Sensor s : all) {
            int t = s.getType();
            if (t != Sensor.TYPE_ACCELEROMETER && t != Sensor.TYPE_GRAVITY && t != Sensor.TYPE_LINEAR_ACCELERATION
                    && t != Sensor.TYPE_GYROSCOPE && t != Sensor.TYPE_ACCELEROMETER_UNCALIBRATED) continue;
            if (shown++ > 0) b.append("; ");
            b.append(s.getName()).append(" (").append(s.getVendor()).append(", Typ ").append(t).append(", minDelay ")
                    .append(s.getMinDelay()).append(" µs)");
        }
        if (shown == 0) b.append("keine Bewegungssensoren");
        return b.append(" · ").append(all.size()).append(" Sensoren gesamt").toString();
    }

    /** Einige Zeilen fuer die Diagnoseseite (nur dort anzeigen). */
    static String describe() {
        long now = SystemClock.elapsedRealtimeNanos();
        long age = lastSentNs == 0 ? -1 : (now - lastSentNs) / 1_000_000;
        int src = vSource;
        String q = vReady && vRunning && age >= 0 && age < 200 ? (src == SRC_ACCEL ? "Sensor" : src == SRC_GRAVITY ? "Schwerkraft" : "Fahrmodell") : "Fahrmodell";
        StringBuilder b = new StringBuilder();
        b.append("Tank-Lage: Quelle ").append(q).append(" · ").append(stateLine).append('\n');
        b.append("Sensoren: ").append(sensorList).append('\n');
        b.append(String.format(Locale.GERMANY, "Aktiv: %s · %s · Wunsch %d Hz · real %.1f Hz · Alter %s · verworfen %d · Schläge > 2 g %d",
                vRunning ? activeName : "abgemeldet", src == SRC_ACCEL ? "Beschleunigung" : src == SRC_GRAVITY ? "Schwerkraft" : "–",
                vUs > 0 ? 1_000_000 / vUs : 0, rateHz, age < 0 ? "–" : age + " ms", dropped, shocks)).append('\n');
        if (!hwWhy.isEmpty()) b.append("Hinweis: ").append(hwWhy).append('\n');
        b.append(String.format(Locale.GERMANY, "Roh x/y/z %.2f / %.2f / %.2f m/s² · ", rawX, rawY, rawZ));
        b.append(vReady ? String.format(Locale.GERMANY, "Fahrzeug R/F/U %.2f / %.2f / %.2f m/s²", vehR, vehF, vehU) : "Fahrzeug R/F/U –");
        return b.toString();
    }
}
