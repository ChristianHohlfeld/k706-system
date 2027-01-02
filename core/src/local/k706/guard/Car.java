package local.k706.guard;

import android.content.Context;
import android.location.*;
import android.os.*;
import android.util.Log;
import java.util.Locale;

/**
 * Direkter Fahrzeugdaten-Pfad: QF-Framework-Binder "mcu_service" (android.qf.mcu.IMcuManager).
 * Wir registrieren uns selbst als IMcuListener und bekommen jeden MCU-Frame, darunter die
 * durchgereichten CAN-Box-Frames (MCU-Kommando 0x41, CAN-Box-Protokoll Kopf 0x2E, VW PQ35).
 *
 * Schreibrichtung: ausschliesslich Lese-Anfragen 0x90 an die CAN-Box ("schick mir Gruppe X"), und nur ueber CanTx
 * (Allowlist, passiver Modus k706_can_passive=1 = gar keine Sendung). Es gibt keinen Pfad, der Steuer-, Einstell-,
 * Codier- oder Flash-Befehle erzeugt; TX_SEND_CAN wird nur in sendFrame() benutzt und nur von CanTx aufgerufen.
 */
final class Car {
    static final String TAG = "K706Car";
    private static final String MCU_IFACE = "android.qf.mcu.IMcuManager";
    private static final String LISTENER_IFACE = "android.qf.mcu.IMcuListener";
    private static final int TX_REGISTER = 2, TX_SEND_CAN = 25;

    // ---- CAN (ueber CAN-Box) ----
    static volatile float speed = -1, rpm = -1, volt = -1, outTemp = Float.NaN, fuel = -1, steerDeg = Float.NaN;
    static volatile long odo = -1;
    /** Bits: 0 VL, 1 VR, 2 HL, 3 HR, 4 Heckklappe, 5 Motorhaube; -1 = unbekannt. */
    static volatile int doors = -1;
    static volatile boolean belt, washer, handbrake, oilWarn, battWarn;
    static volatile int body1Extra = -1;           // 41/01 Datenbyte 2..5 (Byte 5: Blinker 0x40/0x80; Rest noch offen)
    static volatile boolean body1Ok;                // body1Extra gueltig (kann negativ sein)
    /** v2.8: Kombi meldet Platzhalter (Elektronik aus: -50,0 °C, Tank 0) -> Temperatur/Tank unbekannt. */
    static volatile boolean kombiOff;
    /** v2.8: 0x14 Dimmer der Kombi-Beleuchtung (-1 unbekannt), 0x24 Byte 0 (Bit 2 Licht). */
    static volatile int dimmer = -1, body24 = -1;
    static volatile long lastDim, last24;
    /** v2.13: Beginn der laufenden CAN-Verbindung (erster Frame nach einer Luecke > LINK_GAP_MS), Gueltigkeit von 0x14/0x24. */
    static volatile long linkSince;
    static final long LINK_GAP_MS = 5_000;
    private static long prevCan;
    /** v2.13: je empfangenem CAN-Frame (Java- und nativer Pfad). */
    private static void noteCan(long t) {
        if (t == 0 || t == prevCan) return;
        linkSince = Kombi.linkStart(linkSince, prevCan, t, LINK_GAP_MS);
        prevCan = t;
    }
    /** v2.9 Tuerstatus (Astra Rev. 2): letzter CAN-Box-0x24-Rahmen, einzige Quelle des Haubenbits 0x20. */
    static volatile long lastDoor24;
    static final int[] radar = new int[8];          // VL3 VL2 VR2 VR3 | HL2 HL3 HR3 HR2 (Hersteller-Reihenfolge)
    static volatile boolean radarSeen, acSeen;
    static volatile boolean acPower, acAc, acAuto, acRecirc, acDual, acDefrost, acRearDefrost;
    static volatile String acLeft = "", acRight = "", canVersion = "";
    static volatile int acFan = -1, swcKey = -1;
    /**
     * Zuletzt empfangene Rohdaten je Typ[/Sub]. v2.5.15: roh gespeichert und erst bei Abfrage (Diagnose/Http)
     * formatiert – vorher liefen je CAN-Frame (10-20 Hz) rund 15 String.format-Aufrufe.
     */
    private static final android.util.SparseArray<byte[]> seenRaw = new android.util.SparseArray<>();

    /** Typ[/Sub] -> "Laenge:Rohdaten" des zuletzt empfangenen Frames (sortiert, fuer Diagnose). */
    static java.util.TreeMap<String, String> seen() {
        java.util.TreeMap<String, String> m = new java.util.TreeMap<>();
        synchronized (seenRaw) {
            for (int i = 0; i < seenRaw.size(); i++) {
                int key = seenRaw.keyAt(i);
                byte[] d = seenRaw.valueAt(i);
                String k = String.format(Locale.ROOT, "%02x", key >> 9) + ((key & 0x100) != 0 ? String.format(Locale.ROOT, "/%02x", key & 0xff) : "");
                StringBuilder hx = new StringBuilder(d.length * 2);
                for (byte x : d) hx.append(String.format(Locale.ROOT, "%02x", x & 0xff));
                m.put(k, d.length + ":" + hx);
            }
        }
        return m;
    }
    static volatile long lastCan, lastGroup1, lastGroup2, lastGroup3, lastDoors, canFrames;
    /** v2.5: eigene Zeitmarken je Signalquelle (elapsedRealtime, ms). Ein allgemeines lastCan haelt nichts frisch. */
    static volatile long lastSpeed16, lastSteer, lastMcuVolt;
    static volatile float speed16 = -1;            // 0x16 (alternative Dekodierung, nur Diagnose, kein Ersatz)
    /** Echte, zeitgestempelte Proben je 0x41/02-Frame (RPM, Tempo) – eine pro Messung, nie aus Zwischenbildern. */
    static final Samples rpmLog = new Samples(512), speedLog = new Samples(512);
    /** Zeitmarken empfangener 0x26-Frames (Rate fuer die Lenkungs-Qualifikation). */
    static final Samples steerLog = new Samples(64);
    /** Sitzungszaehler: erhoeht sich bei Wiederanlauf/Quellenwechsel -> keine Linie ueber Luecken. */
    static volatile int session;

    // ---- MCU direkt ----
    static volatile float mcuVolt = -1;
    static volatile int mcuHandbrake = -1, mcuReverse = -1, mcuLight = -1, mcuAcc = -1;
    static volatile long lastMcu;

    // ---- GPS ----
    static volatile float gpsSpeed = -1, gpsAcc = -1, gpsBearing = -1, gpsBearingAcc = -1, gpsVAcc = -1;
    /** Messzeit des letzten Fixes (elapsedRealtime, ms, aus getElapsedRealtimeNanos). */
    static volatile long fixTime;
    static final Samples fixLog = new Samples(64);
    /** Querbeschleunigung m/s^2 (rechts positiv) aus GPS-Gierrate; latAt = Messzeit. */
    static volatile float latAcc; static volatile long latAt;
    private static float prevBearing = -1; private static long prevBearingT;
    static volatile double gpsLat = Double.NaN, gpsLon = Double.NaN;
    /** v2.8: UTC-Zeit des letzten Fixes (Location.getTime, ms) – fuer das Fahrtenbuch, die Geraeteuhr kann falsch gehen. */
    static volatile long gpsUtc;
    static volatile double gpsAlt = Double.NaN;
    static volatile int satsUsed, satsSeen;
    static volatile long lastFix;

    private static Handler h;
    private static IBinder mcu;
    /** v2.11 (Befund 04): einzige Sende-Stelle; Zaehler/Modus fuer /state. */
    private static final CanTx tx = new CanTx(Car::sendFrame);
    static volatile String txMode = "abfrage";
    static volatile long txSent, txBlocked;
    private static long lastPassiveRead;
    private static void txMirror() { txMode = tx.mode(); txSent = tx.sent; txBlocked = tx.blocked; }
    /** settings global k706_can_passive (1 = keine Anfrage an die Box), alle 30 s gelesen. */
    private static void readPassive(boolean force) {
        long now = SystemClock.elapsedRealtime();
        if (!force && now - lastPassiveRead < 30_000) return;
        lastPassiveRead = now;
        try {
            String v = android.provider.Settings.Global.getString(app.getContentResolver(), "k706_can_passive");
            tx.passive = v != null && "1".equals(v.trim());
        } catch (RuntimeException ignored) {}
        txMirror();
    }
    private static Context app;
    private static int tick, secs;
    static volatile String status = "startet";

    static synchronized void start(Context c) {
        if (h != null) return;
        app = c.getApplicationContext();
        Native.init(app);                // v2.6: NDK-Kern laden (oder Java-Rueckfall) – vor dem ersten Frame
        Fahrdaten.init(app);             // v2.8: privates Fahrtenbuch (nur lokal)
        loadPassengerMap(app);
        loadDriveCfg(app);
        Torque.GuardServiceRef.app = app;
        HandlerThread t = new HandlerThread("car");
        t.start();
        h = new Handler(t.getLooper());
        h.post(() -> { DriveProfile.start(app); connect(); });
        h.post(poll);
        h.postDelayed(fast, 500);
        h.post(Car::startGps);
    }

    /** v2.8: Arbeit im Car-Thread einplanen (Brightness-Rampe). */
    static void post(Runnable r, long ms) { Handler hh = h; if (hh != null) hh.postDelayed(r, ms); }

    // ---------------------------------------------------------------- MCU-Binder
    private static final Binder listener = new Binder() {
        @Override protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) throws RemoteException {
            if (code != 1) return super.onTransact(code, data, reply, flags);
            data.enforceInterface(LISTENER_IFACE);
            final byte[] b = data.createByteArray();
            if (reply != null) reply.writeNoException();
            // Der Hersteller-Dienst haelt beim Verteilen ein globales Lock: sofort zurueck, spaeter parsen.
            if (b != null && h != null) h.post(() -> onMcu(b));
            return true;
        }
    };

    private static void connect() {
        try {
            IBinder b = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("getService", String.class).invoke(null, "mcu_service");
            if (b == null) throw new IllegalStateException("mcu_service fehlt");
            Parcel d = Parcel.obtain(), r = Parcel.obtain();
            try {
                d.writeInterfaceToken(MCU_IFACE);
                d.writeStrongBinder(listener);
                d.writeString(app.getPackageName());
                b.transact(TX_REGISTER, d, r, 0);
                r.readException();
            } finally { d.recycle(); r.recycle(); }
            b.linkToDeath(() -> { mcu = null; driveLink(); status = "MCU-Dienst weg, verbinde neu"; h.postDelayed(Car::connect, 3000); }, 0);
            mcu = b;
            linkGen++;
            driveLink();
            status = "verbunden";
            Log.i(TAG, "mcu_service Listener registriert");
            readPassive(true);
            tx.onConnect();              // CAN-Box-Version (im passiven Modus nichts)
            txMirror();
        } catch (Throwable e) {
            status = "MCU: " + e;
            Log.w(TAG, "connect", e);
            h.postDelayed(Car::connect, 5000);
        }
    }

    /** Einziger TX_SEND_CAN-Aufruf; nur CanTx ruft ihn, und nur mit einem geprueften Allowlist-Frame. */
    private static void sendFrame(byte[] f) {
        IBinder b = mcu;
        if (b == null || !CanTx.isAllowedFrame(f)) return;
        Parcel d = Parcel.obtain(), r = Parcel.obtain();
        try {
            d.writeInterfaceToken(MCU_IFACE);
            d.writeByteArray(f);
            d.writeInt(f.length);
            b.transact(TX_SEND_CAN, d, r, 0);
            r.readException();
        } catch (Exception e) {
            Log.w(TAG, "query", e);
        } finally { d.recycle(); r.recycle(); }
    }

    private static final Runnable poll = new Runnable() {
        @Override public void run() {
            try {
                readPassive(false);
                boolean acc = !"false".equals(GuardService.prop("sys.qf.is.acc.on"));
                if (acc) tick++;
                // 0x41/02 und 0x26 laufen seit v2.5.1 im schnellen, adaptiven Takt (fast); Klima antwortet nur mit Climatronic
                if (mcu != null) tx.onSlowTick(tick, acc, !canVersion.isEmpty());
                txMirror();
                gpsWatchdog();
                HandyGps.takt(app, acc, (o, at) -> h.post(() -> handyOrt(o, at)));   // 2.22.2: GPS des Handys im WLAN
                if (++secs % 30 == 1) { loadPassengerMap(app); loadDriveCfg(app); }   // v2.8 Beifahrer, 2.20 Bremse/Gang-Freischaltung
                driveLink();                                       // 2.20: ACC/Verbindung fuer die Gueltigkeit von MCU 0x28
                Fahrdaten.tick();                                 // v2.8: privates Fahrtenbuch (1 Hz)
                Brightness.tick(app);                             // v2.8: Kombi-Dimmer -> Displayhelligkeit
                Weather.tick(app);                                // v2.13: Wetter an der GPS-Position (eigener Thread)
                TripBridge.mapIndex(app);                         // 2.21.1: Offline-Index fuer die Minimap ab dem Start (bisher erst nach dem Oeffnen einer Fahrt)
            } catch (Throwable t) { Log.w(TAG, "poll", t); }
            h.postDelayed(this, 1000);
        }
    };

    /**
     * v2.5.1 (Chris: "alle Echtzeitdaten so schnell wie moeglich"): Fahrdaten-Gruppe 0x41/02 und Lenkung
     * 0x26 im schnellen Takt anfragen – weiterhin ausschliesslich Lese-Anfragen 0x90. Adaptiv: antwortet die
     * CAN-Box nicht mehr auf mindestens 70 % der Anfragen, wird der Takt verlangsamt (bis 1.000 ms), bei
     * stabiler Antwort wieder bis zum Ziel beschleunigt. Ziel: settings global k706_poll_ms (Standard 100).
     */
    static volatile int fastMs = 150, targetMs = 100;
    static volatile long fastReq, fastResp;
    private static long adaptReq, adaptResp, lastTargetRead;
    private static final Runnable fast = new Runnable() {
        @Override public void run() {
            try {
                if (mcu != null && tx.onFastTick(!"false".equals(GuardService.prop("sys.qf.is.acc.on")))) {
                    fastReq++;
                    adapt();
                }
            } catch (Throwable t) { Log.w(TAG, "fast", t); }
            h.postDelayed(this, fastMs);
        }
    };

    private static void adapt() {
        long now = SystemClock.elapsedRealtime();
        if (now - lastTargetRead > 30_000) {
            lastTargetRead = now;
            try {
                String v = android.provider.Settings.Global.getString(app.getContentResolver(), "k706_poll_ms");
                if (v != null) targetMs = Math.max(50, Math.min(1000, Integer.parseInt(v.trim())));
            } catch (RuntimeException ignored) {}
        }
        long dq = fastReq - adaptReq;
        if (dq < 20) return;
        double ratio = (fastResp - adaptResp) / (double) dq;
        adaptReq = fastReq; adaptResp = fastResp;
        if (ratio < 0.7) fastMs = Math.min(1000, Math.round(fastMs * 1.4f));
        else if (ratio > 0.9 && fastMs > targetMs) fastMs = Math.max(targetMs, Math.round(fastMs / 1.2f));
        else if (fastMs < targetMs) fastMs = targetMs;
    }

    /**
     * v2.5.5 (Chris: "121, 0, 121, 122 ganz schnell"): Bei 10 Hz kommen vereinzelt Frames mit gueltiger
     * Pruefsumme, aber unmoeglichen Werten (z. B. Tempo 0 mitten in 121 km/h). Ein Sprung, der physikalisch
     * nicht geht (> 60 km/h pro s oder > 10.000 U/min pro s gegenueber dem letzten akzeptierten Wert),
     * wird verworfen – ausser der naechste Frame bestaetigt ihn (dann war es ein echter Sprung, z. B. nach
     * einer Luecke). Nur Lesen/Filtern, keine Anfrage aendert sich.
     */
    static volatile long glitchRejected;
    private static long accT; private static float accRpm = -1, accSpeed = -1;
    private static float pendRpm = -1, pendSpeed = -1;

    private static boolean plausible(long t, float r, float v) {
        long dt = t - accT;
        if (accT == 0 || dt > 1_500 || accSpeed < 0) { accept(t, r, v); return true; }
        float sec = Math.max(0.05f, dt / 1000f);
        boolean ok = Math.abs(v - accSpeed) / sec <= 60f && Math.abs(r - accRpm) / sec <= 10_000f;
        if (ok) { accept(t, r, v); return true; }
        // bestaetigt der zweite Frame in Folge denselben neuen Wert? -> echter Sprung
        if (pendSpeed >= 0 && Math.abs(v - pendSpeed) < 3f && Math.abs(r - pendRpm) < 300f) { accept(t, r, v); return true; }
        pendSpeed = v; pendRpm = r;
        glitchRejected++;
        return false;
    }

    private static void accept(long t, float r, float v) { accT = t; accRpm = r; accSpeed = v; pendSpeed = -1; pendRpm = -1; }

    // ---------------------------------------------------------------- Parser
    private static void onMcu(byte[] b) {
        if (b.length < 2) return;
        if (Native.active) { nativeMcu(b); return; }
        int dimBefore = dimmer, b24Before = body24;
        try { javaMcu(b); } finally {
            if (dimmer != dimBefore || body24 != b24Before) Brightness.tick(app);
            Fahrdaten.onFrame(b);
        }
    }

    private static void javaMcu(byte[] b) {
        int cmd = b[0] & 0xff;
        lastMcu = SystemClock.elapsedRealtime();
        switch (cmd) {
            case 0x41: if (b.length >= 5 && b[1] == 0x2e) can(java.util.Arrays.copyOfRange(b, 1, b.length)); break;
            case 0x29: mcuVolt = (b[1] & 0xff) / 10f; lastMcuVolt = lastMcu; break;     // Bordspannung am Radio, 0x8C = 14,0 V
            case 0x22: mcuLight = b[1] & 0xff; break;
            case 0x23: mcuHandbrake = b[1] & 0xff; break;
            case 0x24: mcuAcc = b[1] & 0xff; break;
            case 0x28: mcuReverse = b[1] & 0xff; break;
            default:
        }
    }

    // ---------------------------------------------------------------- v2.6: nativer Datenpfad
    private static final float[] mf = new float[8];
    private static final long[] ml = new long[16];
    private static final int[] mi = new int[19];
    private static final byte[] mv = new byte[48];

    /**
     * Fahrdaten (0x41/01-03, 0x16, 0x20, 0x24, 0x26, 0x30, MCU 0x22-0x29) wertet libk706 aus – inklusive
     * Plausibilitaetsfilter, Sitzung, Live-Interpolation, Tempowarnung und Drehmoment. Java spiegelt danach nur
     * die Werte in die bisherigen Felder (Http, Diagnose, GuardService, EngineSound lesen unveraendert Car.*)
     * und fuehrt die rein diagnostische Inventur (Rohframes, Klima, Radar) wie bisher.
     */
    private static void nativeMcu(byte[] b) {
        int ev = Native.onMcu(b);
        if (ev == 0) return;
        int dimBefore = dimmer, b24Before = body24;
        mirror();
        if (dimmer != dimBefore || body24 != b24Before) Brightness.tick(app);      // v2.8: Dimmer sofort umsetzen
        Fahrdaten.onFrame(b);                                                       // v2.8: Bitaenderungen fuers Fahrtenbuch
        if ((ev & Native.EV_CAN) != 0 && (b[0] & 0xff) == 0x41 && b.length >= 5 && b[1] == 0x2e) canDiag(java.util.Arrays.copyOfRange(b, 1, b.length));
        if ((ev & Native.EV_G2) != 0) {
            rpmLog.add(lastGroup2, rpm);
            speedLog.add(lastGroup2, speed);
            Fahrdaten.onG2(lastGroup2, speed, rpm);
            try { LimitWarn.nativeEvaluate(); } catch (Throwable e) { Log.w(TAG, "limitwarn", e); }
            try { Torque.nativeMirror(); } catch (Throwable e) { Log.w(TAG, "torque", e); }
        }
        if ((ev & Native.EV_STEER) != 0) steerLog.add(lastSteer, steerDeg);
    }

    private static void mirror() {
        Native.carState(mf, ml, mi, mv);
        speed = mf[0]; rpm = mf[1]; volt = mf[2]; outTemp = mf[3]; fuel = mf[4]; steerDeg = mf[5]; speed16 = mf[6]; mcuVolt = mf[7];
        odo = ml[0]; lastCan = ml[1]; noteCan(lastCan); lastGroup1 = ml[2]; lastGroup2 = ml[3]; lastGroup3 = ml[4]; lastDoors = ml[5]; canFrames = ml[6];
        lastSpeed16 = ml[7]; lastSteer = ml[8]; lastMcuVolt = ml[9]; lastMcu = ml[10]; glitchRejected = ml[11]; fastResp = ml[12];
        doors = mi[0]; belt = mi[1] != 0; washer = mi[2] != 0; handbrake = mi[3] != 0; oilWarn = mi[4] != 0; battWarn = mi[5] != 0;
        body1Extra = mi[6]; swcKey = mi[7]; session = mi[8]; mcuHandbrake = mi[9]; mcuReverse = mi[10]; mcuLight = mi[11]; mcuAcc = mi[12];
        acSeen = mi[13] != 0; radarSeen = mi[14] != 0;
        kombiOff = mi[15] != 0; dimmer = mi[16]; body24 = mi[17]; body1Ok = mi[18] != 0; lastDim = ml[13]; last24 = ml[14]; lastDoor24 = ml[15];
        int n = 0; while (n < mv.length && mv[n] != 0) n++;
        if (n > 0) canVersion = new String(mv, 0, n, java.nio.charset.StandardCharsets.US_ASCII).trim();
    }

    /** Nur Diagnose (nativer Pfad): Rohframe-Inventur, Klima- und Radar-Details. Keine Fahrdaten. */
    private static void canDiag(byte[] f) {
        int type = u(f, 1), len = u(f, 2);
        if (f.length < 4 + len) return;
        int s = 0;
        for (int i = 1; i < 3 + len; i++) s += f[i] & 0xff;
        if ((byte) (s ^ 0xff) != f[3 + len]) return;
        int key = type == 0x41 && len > 0 ? (type << 9) | 0x100 | u(f, 3) : type << 9;
        synchronized (seenRaw) {
            byte[] raw = seenRaw.get(key);
            if (raw == null || raw.length != len) { raw = new byte[len]; seenRaw.put(key, raw); }
            System.arraycopy(f, 3, raw, 0, len);
        }
        final int d = 3;
        if (type == 0x21 && len >= 5) {
            int a = u(f, d), w = u(f, d + 1);
            acPower = (a & 0x80) != 0; acAc = (a & 0x40) != 0; acRecirc = (a & 0x20) != 0;
            acAuto = (a & 0x08) != 0; acDual = (a & 0x04) != 0; acDefrost = (a & 0x02) != 0;
            acRearDefrost = (a & 0x01) != 0; acFan = w & 0x0f;
            acLeft = temp(f[d + 2]); acRight = temp(f[d + 3]);
        } else if ((type == 0x22 || type == 0x23) && len >= 4) {
            int o = type == 0x23 ? 0 : 4;
            synchronized (radar) { for (int i = 0; i < 4; i++) radar[o + i] = u(f, d + i); }
        }
    }

    private static int u(byte[] f, int i) { return f[i] & 0xff; }

    /** f = CAN-Box-Frame: 2E typ len daten... cs. Daten beginnen bei Index 3 (wie Herstellerparser). */
    private static void can(byte[] f) {
        int type = u(f, 1), len = u(f, 2);
        if (f.length < 4 + len) return;
        int s = 0;
        for (int i = 1; i < 3 + len; i++) s += f[i] & 0xff;
        if ((byte) (s ^ 0xff) != f[3 + len]) return;     // Pruefsumme falsch -> verwerfen
        lastCan = SystemClock.elapsedRealtime();
        noteCan(lastCan);
        canFrames++;
        // Passive Inventur aller empfangenen Frame-Typen (fuer die Drehmoment-/Motorlast-Pruefung).
        int key = type == 0x41 && len > 0 ? (type << 9) | 0x100 | u(f, 3) : type << 9;
        synchronized (seenRaw) {
            byte[] raw = seenRaw.get(key);
            if (raw == null || raw.length != len) { raw = new byte[len]; seenRaw.put(key, raw); }
            System.arraycopy(f, 3, raw, 0, len);
        }
        final int d = 3;
        switch (type) {
            case 0x41:
                int sub = u(f, d);
                if (sub == 1 && len >= 2) {
                    int x = u(f, d + 1);
                    doors = (doors < 0 ? 0 : doors & 0x20) | (x & 0x1f);
                    handbrake = (x & 0x20) != 0; washer = (x & 0x40) != 0; belt = (x & 0x80) != 0;
                    lastGroup1 = lastDoors = SystemClock.elapsedRealtime();
                    // v2.11 (Befund 05): kurzes Paket -> Zusatzbytes unbekannt (gleich car.cpp)
                    if (len >= 6) { body1Extra = (u(f, d + 2) << 24) | (u(f, d + 3) << 16) | (u(f, d + 4) << 8) | u(f, d + 5); body1Ok = true; }
                    else { body1Extra = -1; body1Ok = false; }
                } else if (sub == 2 && len >= 13) {
                    float nRpm = u(f, d + 1) * 256 + u(f, d + 2);
                    float nSpeed = (u(f, d + 3) * 256 + u(f, d + 4)) * 0.01f;
                    if (!plausible(lastCan, nRpm, nSpeed)) break;      // v2.5.5: Ausreisser-Frame verwerfen
                    rpm = nRpm;
                    speed = nSpeed;
                    volt = (u(f, d + 5) * 256 + u(f, d + 6)) * 0.01f;
                    short rawT = (short) ((u(f, d + 7) << 8) | u(f, d + 8));
                    kombiOff = kombiPlaceholder(rawT);         // v2.8: Elektronik aus -> Platzhalter, keine Messwerte
                    outTemp = kombiOff ? Float.NaN : rawT * 0.1f;
                    odo = ((long) u(f, d + 9) << 16) | (u(f, d + 10) << 8) | u(f, d + 11);
                    fuel = kombiOff ? -1 : u(f, d + 12);
                    if (lastGroup2 == 0 || lastCan - lastGroup2 > 10_000) { session++; body1Extra = -1; body1Ok = false; }   // Wiederanlauf
                    lastGroup2 = lastCan;
                    rpmLog.add(lastCan, rpm);
                    speedLog.add(lastCan, speed);
                    Fahrdaten.onG2(lastCan, speed, rpm);
                    fastResp++;
                    Live.rpm.sample(lastCan, rpm);
                    Live.speed.sample(lastCan, speed);
                    try { LimitWarn.onCan(lastCan, speed); } catch (Throwable e) { Log.w(TAG, "limitwarn", e); }
                    try { Torque.onCan(lastCan, rpm, speed, outTemp, fuel); } catch (Throwable e) { Log.w(TAG, "torque", e); }
                    DashView.dataChanged();
                } else if (sub == 3 && len >= 2) {
                    int x = u(f, d + 1);
                    oilWarn = (x & 0x80) != 0; battWarn = (x & 0x40) != 0;
                    lastGroup3 = lastCan;
                }
                break;
            case 0x14:
                if (len >= 1) { dimmer = u(f, d); lastDim = lastCan; }
                break;
            case 0x16:
                // v2.5: eigene Zeitmarke; unbestaetigte Alternativ-Dekodierung -> nur Diagnose, kein Ersatz fuer 0x41/02.
                if (len >= 2) { speed16 = (u(f, d) + u(f, d + 1) * 256) / 16f; lastSpeed16 = lastCan; }
                break;
            case 0x20:
                if (len >= 1) swcKey = u(f, d);
                break;
            case 0x21:
                if (len >= 5) {
                    int a = u(f, d), w = u(f, d + 1);
                    acPower = (a & 0x80) != 0; acAc = (a & 0x40) != 0; acRecirc = (a & 0x20) != 0;
                    acAuto = (a & 0x08) != 0; acDual = (a & 0x04) != 0; acDefrost = (a & 0x02) != 0;
                    acRearDefrost = (a & 0x01) != 0; acFan = w & 0x0f;
                    acLeft = temp(f[d + 2]); acRight = temp(f[d + 3]);
                    // Leere Frames (alles 0) kommen auch ohne Climatronic -> nur echte Klimadaten zeigen.
                    if ((a | w | u(f, d + 2) | u(f, d + 3)) != 0) acSeen = true;
                }
                break;
            case 0x22: case 0x23:
                if (len >= 4) {
                    int o = type == 0x23 ? 0 : 4;
                    synchronized (radar) { for (int i = 0; i < 4; i++) radar[o + i] = u(f, d + i); }
                    radarSeen = true;
                }
                break;
            case 0x24:
                if (len >= 2) {
                    int x = u(f, d + 1);
                    doors = x & 0x3f;
                    lastDoors = lastDoor24 = lastCan;
                    body24 = u(f, d); last24 = lastCan;
                }
                break;
            case 0x26:
                if (len >= 2) {
                    int raw = (short) ((u(f, d + 1) << 8) | u(f, d));
                    steerDeg = -raw / 10f;                  // Vorzeichen wie Herstellerparser; Skala 0,1 Grad (Annahme)
                    lastSteer = lastCan;
                    steerLog.add(lastCan, steerDeg);
                }
                break;
            case 0x30:
                canVersion = new String(f, d, len, java.nio.charset.StandardCharsets.US_ASCII).replace("\0", "").trim();
                break;
            default:
        }
    }

    private static String temp(byte b) {
        if (b == 0) return "LO";
        if (b == 31) return "HI";
        return String.format(Locale.GERMANY, "%.1f", b / 2f + 17.5f);
    }

    // ---------------------------------------------------------------- GPS
    private static LocationListener ll, llRueck;
    private static GnssStatus.Callback gnssCb;
    private static long lastGpsKick;
    private static boolean rueckAn;
    private static int gpsKicks;

    /**
     * Watchdog: der QF-Energiemanager entfernt GPS-Auftraege gelegentlich -> neu anmelden. 2.21.1: auch ohne gemeldete
     * Satelliten (bis 2.21.0 blieb ein vor dem ersten Satellitenbild entfernter Auftrag fuer immer weg); dann meist ohne
     * vorheriges Abmelden, damit die Suche des Empfaengers nicht neu beginnt. Ohne GPS-Fix liefern die uebrigen
     * Standortquellen des Geraets den Rueckfall fuer Karte und 3D-Welt; mit GPS-Fix werden sie wieder abgemeldet.
     */
    private static void gpsWatchdog() {
        long now = SystemClock.elapsedRealtime();
        boolean live = gpsLive();
        rueckfall(!live && Standort.rueckfall(now, lastFix));
        if (!Standort.neuAnmelden(live, satsUsed, now, lastGpsKick)) return;
        lastGpsKick = now;
        if (Standort.erstAbmelden(satsUsed, ++gpsKicks)) {
            try { if (ll != null) app.getSystemService(LocationManager.class).removeUpdates(ll); } catch (RuntimeException ignored) {}
        }
        Log.i(TAG, "GPS-Auftrag neu angemeldet");
        startGps();
    }

    /** 2.21.1: uebrige Standortquellen (Netz, Fused, Werks-Anbieter) nur anfordern, solange der GPS-Empfaenger schweigt. */
    @SuppressWarnings("MissingPermission")
    private static void rueckfall(boolean an) {
        if (an == rueckAn || llRueck == null) return;
        rueckAn = an;
        try {
            LocationManager lm = app.getSystemService(LocationManager.class);
            lm.removeUpdates(llRueck);
            if (!an) return;
            for (String p : lm.getAllProviders()) {
                if (LocationManager.GPS_PROVIDER.equals(p) || LocationManager.PASSIVE_PROVIDER.equals(p)) continue;
                try { lm.requestLocationUpdates(p, 5000, 0, llRueck, h.getLooper()); }
                catch (RuntimeException e) { Log.w(TAG, "standort rueckfall", e); }
            }
        } catch (Throwable e) { Log.w(TAG, "standort rueckfall", e); }
    }

    // 2.22: letzter bekannter Standort ueber Neustarts (StandortMerker): eine private Datei, nur fuer Karte und 3D-Fenster
    private static StandortMerker.Ort gemerkt;
    private static long gemerktAt;
    private static float letzterKurs = -1;

    /** Gemerkten Standort beim Start zeigen: Messzeit 1 = aelter als jeder echte Fix, zaehlt also nie als frisch. */
    private static void gemerkterOrt() {
        try {
            gemerkt = StandortMerker.laden(app.getNoBackupFilesDir());
            if (gemerkt != null && letzterKurs < 0) letzterKurs = gemerkt.kurs;
            if (gemerkt != null && Native.active) Native.homeFix(1, gemerkt.lat, gemerkt.lon, -1, gemerkt.kurs, -1, false, -1, -1);
        } catch (Throwable e) { Log.w(TAG, "standort gemerkt"); }
    }

    /** Je GPS-Fix: Standort merken, wenn sich das Auto weit genug bewegt hat (selten, kleine Datei, kein Verlauf). */
    private static void merkeOrt(long now) {
        if (gpsBearing >= 0 && gpsSpeed >= 5) letzterKurs = gpsBearing;
        if (!StandortMerker.schreiben(gemerkt, gpsLat, gpsLon, gpsSpeed, gemerkt == null ? Long.MAX_VALUE : now - gemerktAt)) return;
        StandortMerker.Ort o = new StandortMerker.Ort(gpsLat, gpsLon, letzterKurs);
        try { if (StandortMerker.speichern(app.getNoBackupFilesDir(), o)) { gemerkt = o; gemerktAt = now; } }
        catch (Throwable e) { Log.w(TAG, "standort merken"); }
    }

    /** 2.21.1: zuletzt bekannter Standort des Systems (alle Quellen, GPS bevorzugt) sofort an Karte und 3D-Welt. */
    @SuppressWarnings("MissingPermission")
    private static void letzterOrt(LocationManager lm) {
        long now = SystemClock.elapsedRealtime();
        Location best = null; long bestAt = 0; boolean bestGps = false;
        for (String p : lm.getAllProviders()) {
            try {
                Location l = lm.getLastKnownLocation(p);
                if (l == null) continue;
                long at = Standort.zeit(l.getElapsedRealtimeNanos(), now);
                boolean gps = LocationManager.GPS_PROVIDER.equals(l.getProvider());
                if (best == null || Standort.besser(at, gps, bestAt, bestGps)) { best = l; bestAt = at; bestGps = gps; }
            } catch (RuntimeException e) { Log.w(TAG, "letzter standort", e); }
        }
        if (best != null) zeigeOrt(best, bestAt);
    }

    /** Standort nur fuer die Anzeige (Minimap, 3D-Welt): bleibt im RAM des nativen Kerns, kein Fahrtenbuch, kein Tempolimit. */
    private static void zeigeOrt(Location l, long ft) {
        if (!Native.active) return;
        try {
            Native.homeFix(ft, l.getLatitude(), l.getLongitude(), l.hasSpeed() ? l.getSpeed() * 3.6f : -1,
                    l.hasBearing() ? l.getBearing() : -1, l.hasAccuracy() ? l.getAccuracy() : -1, false, l.hasBearingAccuracy() ? l.getBearingAccuracyDegrees() : -1,
                    l.hasSpeedAccuracy() ? l.getSpeedAccuracyMetersPerSecond() : -1);
        } catch (Throwable e) { Log.w(TAG, "minimap", e); }
    }

    // 2.22.3: Was die Ortung ueber Lenkrad und Tacho gelernt hat, gilt auch nach dem Neustart. Eine Zeile ohne Ort, privat.
    private static final String GELERNT = "ortung-gelernt.txt";
    private static String gelernt = "";
    private static long gelerntAt;
    private static void ladeGelerntes() {
        try { gelernt = Native.read(new java.io.File(app.getNoBackupFilesDir(), GELERNT)); if (Native.active && !gelernt.isEmpty()) Native.ortungLaden(gelernt); }
        catch (Throwable e) { Log.w(TAG, "ortung laden", e); }
    }
    /** Hoechstens alle zwei Minuten schreiben, und nur, wenn sich etwas geaendert hat. */
    private static void merkeGelerntes(long now) {
        if (now - gelerntAt < 120_000) return;
        gelerntAt = now;
        try {
            String s = Native.ortungGelernt();
            if (s != null && !s.isEmpty() && !s.equals(gelernt) && Native.write(new java.io.File(app.getNoBackupFilesDir(), GELERNT), s)) gelernt = s;
        } catch (Throwable e) { Log.w(TAG, "ortung merken", e); }
    }

    private static final Standort.Wahl wahl = new Standort.Wahl();

    /** 2.22.2: Meldung des Handys, 2.22.3 zugleich mit dem Radio – nur fuer Karte und 3D-Fenster, bleibt im RAM des nativen Kerns. */
    private static void handyOrt(Nmea.Ort o, long at) {
        if (!Native.active || !wahl.handy(at, o.lat, o.lon, o.acc, SystemClock.elapsedRealtime())) return;
        try { Native.homeFix(at, o.lat, o.lon, o.kmh, o.kurs, o.acc >= 0 ? o.acc : 15, true, -1, -1); } catch (Throwable e) { Log.w(TAG, "minimap", e); }
    }

    private static void onOrt(Location l) {
        long now = SystemClock.elapsedRealtime();
        long ft = Standort.zeit(l.getElapsedRealtimeNanos(), now);   // 2.21.1: nie in der Zukunft (sonst verwirft die Einmal-Regel alle Fixe danach)
        if (!LocationManager.GPS_PROVIDER.equals(l.getProvider())) {
            // 2.21.1 Rueckfall: andere Quelle nur ohne frischen GPS-Fix und nur fuer die Anzeige
            if (wahl.handyGilt(now)) return;    // 2.22.2: das Handy liefert genauer
            if (Standort.rueckfall(now, lastFix)) zeigeOrt(l, ft);
            return;
        }
        if (ft <= fixTime) return;                  // je gueltigem Fix hoechstens einmal auswerten
        lastFix = now;
        fixTime = ft;
        gpsSpeed = l.hasSpeed() ? l.getSpeed() * 3.6f : -1;
        gpsAcc = l.hasAccuracy() ? l.getAccuracy() : -1;
        gpsBearing = l.hasBearing() ? l.getBearing() : -1;
        gpsBearingAcc = l.hasBearingAccuracy() ? l.getBearingAccuracyDegrees() : -1;
        gpsVAcc = l.hasVerticalAccuracy() ? l.getVerticalAccuracyMeters() : -1;
        gpsAlt = l.hasAltitude() ? l.getAltitude() : Double.NaN;
        gpsLat = l.getLatitude(); gpsLon = l.getLongitude(); gpsUtc = l.getTime();
        try { FuelPrice.onFix(ft, gpsLat, gpsLon, gpsAcc); } catch (Throwable e) { Log.w(TAG, "sprit fix", e); }   // v2.17 Startort (gerundet)
        if (gpsAcc >= 0 && gpsAcc <= 50) merkeOrt(now);   // 2.22: letzter bekannter Standort fuer den naechsten Start
        // Gierrate aus Kursaenderung -> Querbeschleunigung (fuer die Tank-Physik; kein Sensor im K706)
        if (l.hasBearing() && gpsSpeed >= 10 && prevBearing >= 0 && ft - prevBearingT < 2_500) {
            float db = ((l.getBearing() - prevBearing + 540f) % 360f) - 180f;
            float yaw = (float) Math.toRadians(db) / ((ft - prevBearingT) / 1000f);
            latAcc = gpsSpeed / 3.6f * yaw; latAt = ft;
        }
        prevBearing = l.hasBearing() && gpsSpeed >= 10 ? l.getBearing() : -1; prevBearingT = ft;
        fixLog.add(ft, gpsSpeed);
        float spAcc = l.hasSpeedAccuracy() ? l.getSpeedAccuracyMetersPerSecond() : -1;
        if (Native.active) {
            // v2.6: GPS bleibt in Java (LocationListener); Werte gehen an den nativen Kern
            try { Native.torqueGps(ft, gpsAlt, gpsVAcc); } catch (Throwable e) { Log.w(TAG, "torque gps", e); }
            try { SpeedLimit.onFix(app, l, ft); } catch (Throwable e) { Log.w(TAG, "limit", e); }
            Native.onGps(ft, gpsSpeed, gpsAcc, gpsBearing, gpsBearingAcc, latAcc, latAt, spAcc);
            try { if (wahl.radio(ft, gpsLat, gpsLon, gpsAcc, now)) Native.homeFix(ft, gpsLat, gpsLon, gpsSpeed, gpsBearing, gpsAcc, false, gpsBearingAcc, spAcc); } catch (Throwable e) { Log.w(TAG, "minimap", e); }   // 2.21
            merkeGelerntes(now);
            try { LimitWarn.nativeEvaluate(); } catch (Throwable e) { Log.w(TAG, "limitwarn", e); }
            return;
        }
        try { Torque.onGps(ft, gpsAlt, gpsVAcc); } catch (Throwable e) { Log.w(TAG, "torque gps", e); }
        try { SpeedLimit.onFix(app, l, ft); } catch (Throwable e) { Log.w(TAG, "limit", e); }
        try { LimitWarn.onGps(ft, gpsSpeed, gpsAcc, spAcc); } catch (Throwable e) { Log.w(TAG, "limitwarn", e); }
        DashView.dataChanged();
    }

    @SuppressWarnings("MissingPermission")
    private static void startGps() {
        try {
            LocationManager lm = app.getSystemService(LocationManager.class);
            if (ll == null) {
                ll = new LocationListener() {
                    @Override public void onLocationChanged(Location l) { onOrt(l); }
                    @Override public void onStatusChanged(String p, int s, Bundle e) {}
                    @Override public void onProviderEnabled(String p) {}
                    @Override public void onProviderDisabled(String p) {}
                };
                llRueck = new LocationListener() {
                    @Override public void onLocationChanged(Location l) { onOrt(l); }
                    @Override public void onStatusChanged(String p, int s, Bundle e) {}
                    @Override public void onProviderEnabled(String p) {}
                    @Override public void onProviderDisabled(String p) {}
                };
            }
            if (gelerntAt == 0) { gelerntAt = 1; ladeGelerntes(); }   // 2.22.3
            if (fixTime == 0 && gemerkt == null) gemerkterOrt();   // 2.22: zuerst der gemerkte Standort (auch nach einem Kaltstart des Radios)
            if (fixTime == 0) letzterOrt(lm);       // 2.21.1: bis zum ersten Fix zeigen Karte und 3D-Welt den letzten bekannten Standort
            // Passiv: bekommt die Fixes, die das Werks-System ohnehin anfordert (der QF-Energiemanager
            // entzieht Hintergrund-Apps den aktiven GPS-Auftrag). Aktiv zusaetzlich, falls erlaubt.
            lm.requestLocationUpdates(LocationManager.PASSIVE_PROVIDER, 0, 0, ll, h.getLooper());
            try { lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000, 0, ll, h.getLooper()); }
            catch (RuntimeException e) { Log.w(TAG, "gps aktiv", e); }
            if (gnssCb != null) return;
            lm.registerGnssStatusCallback(gnssCb = new GnssStatus.Callback() {
                @Override public void onSatelliteStatusChanged(GnssStatus s) {
                    int used = 0;
                    for (int i = 0; i < s.getSatelliteCount(); i++) if (s.usedInFix(i)) used++;
                    satsUsed = used; satsSeen = s.getSatelliteCount();
                }
            }, h);
        } catch (Throwable e) {
            Log.w(TAG, "gps", e);
            h.postDelayed(Car::startGps, 30_000);
        }
    }

    // ---------------------------------------------------------------- Hilfen
    static boolean canLive() { return lastCan != 0 && SystemClock.elapsedRealtime() - lastCan < 5000; }
    static boolean gpsLive() { return lastFix != 0 && SystemClock.elapsedRealtime() - lastFix < 5000; }

    /** Beste Geschwindigkeit: CAN (Tacho-Wert) wenn frisch, sonst GPS. */
    /**
     * Datenvertrag (v2.4): zyklische 1-Hz-Werte gelten nach 3 ausgebliebenen Abfragen als veraltet,
     * die 3-s-Gruppen (Tueren/Warnungen) nach 3 ausgebliebenen Zyklen. Veraltet -> Anzeige "–".
     */
    static final long STALE_1HZ = 3_500, STALE_3S = 10_000;
    static boolean fresh(long t, long max) { return t != 0 && SystemClock.elapsedRealtime() - t < max; }
    static boolean g1() { return fresh(lastGroup1, STALE_3S); }
    static boolean g2() { return fresh(lastGroup2, STALE_1HZ); }
    static boolean g3() { return fresh(lastGroup3, STALE_3S); }
    /** Rohwert: gemeinsame Tuermaske (Seitentueren/Klappe + Haube) mit EINER Frist. Fuer Anzeige/Logik doorKnownMask & Co. nutzen. */
    static boolean doorsFresh() { return doors >= 0 && fresh(lastDoors, STALE_3S); }
    /**
     * v2.11 (Gegencheck Befund 13): Gueltigkeit je Gruppe wie DoorSignal/Symbol – Seitentueren + Heckklappe (Bits 0..4) ueber den
     * letzten 41/01- oder 0x24-Rahmen (doorSideAgeMs), die Haube (Bit 5) nur ueber 0x24 (doorHoodAgeMs); Frist je 10 s.
     * known = frisch bekannte Bits, open = davon offen, unresolved = als offen gemeldet, aber veraltet ("unklar", nie "zu").
     */
    static DoorSignal doorSignal() { return DoorSignal.read(doors, lastDoors, lastDoor24, SystemClock.elapsedRealtime()); }
    static int doorKnownMask() { return doorSignal().known; }
    static int doorOpenMask() { return doorSignal().open; }
    static int doorUnresolvedMask() { return doorSignal().unresolved; }
    static long doorSideAgeMs() { return age(lastDoors); }
    static long doorHoodAgeMs() { return age(lastDoor24); }
    /** v2.8: Platzhalter der CAN-Box bei ausgeschaltetem Kombi (Rohwert -500 = -50,0 °C; Sensorbereich endet bei -40 °C). */
    static boolean kombiPlaceholder(short rawTemp) { return Kombi.placeholder(rawTemp); }
    /**
     * v2.8: gueltiger Dimmerwert 0x14 (0..255) oder -1. v2.13: gleiche Gueltigkeit wie die Helligkeitsregelung (Brightness,
     * laufende CAN-Verbindung) – bis 2.12 galt hier stur 10 s, Fahrtenbuch und /state zeigten deshalb fast immer "kein Dimmer".
     */
    static int dimmerNow() { return Brightness.dimmerValid(); }
    /** v2.8: Licht an laut 0x24 Byte 0 Bit 2; -1 unbekannt (v2.13: Gueltigkeit wie dimmerNow). */
    static int lightsNow() { return Brightness.lightsValid(); }
    /**
     * v2.8 Beifahrer (Chris: Gurt auch fuer den Beifahrer, Sitzbelegung auslesen). Die CAN-Box liefert den Fahrergurt
     * (41/01 Byte 1 Bit 7). Fuer Beifahrergurt und Sitzbelegung ist bisher kein Bit belegt (41/01 Byte 2/3 in allen
     * Mitschnitten 00). Die Zuordnung ist deshalb einstellbar, ohne neues Release:
     *   settings put global k706_beifahrer "gurt=2:80,sitz=2:40"      (Byte 2..5 von 41/01, Maske hex, "!" = invertiert)
     * Bit gesetzt = Gurt NICHT angelegt bzw. Sitz besetzt (wie beim Fahrergurt). Die Fahrdaten-Ereignisse (Fahrdaten.java)
     * protokollieren jede Bitaenderung von 41/01 und 0x24, damit sich das Bit mit einem Testlauf finden laesst.
     * Code = Byte << 16 | (invertiert ? 0x100 : 0) | Maske; 0 = nicht zugeordnet.
     */
    static int[] passengerMap(String spec) { return Kombi.passengerMap(spec); }
    static int mapped(int code, int byteVal) { return Kombi.mapped(code, byteVal); }
    static volatile int pbeltCode, pseatCode;
    /** Beifahrergurt: 1 nicht angelegt, 0 angelegt, -1 unbekannt. */
    static int passengerBelt() { return mapped(pbeltCode, body1Byte(pbeltCode >> 16)); }
    /** Beifahrersitz: 1 besetzt, 0 frei, -1 unbekannt. */
    static int passengerSeat() { return mapped(pseatCode, body1Byte(pseatCode >> 16)); }
    static void loadPassengerMap(Context c) {
        try {
            int[] m = passengerMap(android.provider.Settings.Global.getString(c.getContentResolver(), "k706_beifahrer"));
            pbeltCode = m[0]; pseatCode = m[1];
            android.content.SharedPreferences p = Prefs.get(c);     // fuer den Renderer (GlDashView reicht Aenderungen weiter)
            if (p.getInt("pbelt", 0) != m[0] || p.getInt("pseat", 0) != m[1]) p.edit().putInt("pbelt", m[0]).putInt("pseat", m[1]).apply();
        } catch (RuntimeException e) { Log.w(TAG, "beifahrer", e); }
    }

    /**
     * 2.20 Bremse und Gang (Claude-Pruefung-Astra.md 4): Freischaltung nach Chris' Aufnahme ohne neues Release.
     *   settings put global k706_drive_pedal "24:01"        Fussbremse = CAN-Box 0x24 Byte 0, Maske hex ("!" invertiert); fehlt = aus
     *   settings put global k706_drive_rueck "24:02"        Rueckwaertsgang zusaetzlich aus 0x24 (MCU 0x28 gilt immer)
     *   settings put global k706_gang_mitten "147.1,81.9,54.2,40.2,31.6"   gelernte Gangmitten U/min je km/h (Teil B)
     *   settings put global k706_gang_kalibriert 1          Regel "zwischen zwei Baendern -> ausgekuppelt" frei
     * Auswertung und Pruefung der Texte nativ (drive.cpp, Unit-Tests); ungueltig = aus bzw. Vorgabe.
     */
    static void loadDriveCfg(Context c) {
        if (!Native.active) return;
        try {
            android.content.ContentResolver r = c.getContentResolver();
            Native.driveConfig(android.provider.Settings.Global.getString(r, "k706_drive_pedal"),
                               android.provider.Settings.Global.getString(r, "k706_drive_rueck"),
                               android.provider.Settings.Global.getString(r, "k706_gang_mitten"),
                               android.provider.Settings.Global.getString(r, "k706_gang_kalibriert"));
        } catch (Throwable e) { Log.w(TAG, "drive", e); }
    }
    private static volatile int linkGen;
    private static void driveLink() {
        if (!Native.active) return;
        try { Native.driveLink(linkGen, mcu != null, !"false".equals(GuardService.prop("sys.qf.is.acc.on"))); }
        catch (Throwable e) { Log.w(TAG, "drive", e); }
    }

    /** v2.8: 41/01-Datenbyte 2..5 (frisch) oder -1. */
    static int body1Byte(int idx) {
        if (!body1Ok || !g1() || idx < 2 || idx > 5) return -1;
        return Kombi.byteOf(body1Extra, idx);
    }
    static long age(long t) { return t == 0 ? -1 : SystemClock.elapsedRealtime() - t; }
    /** Quelle der angezeigten Geschwindigkeit: "CAN", "GPS" oder "" (keine). */
    static String speedSource() { return g2() && speed >= 0 ? "CAN" : gpsLive() && gpsSpeed >= 0 ? "GPS" : ""; }

    static float bestSpeed() {
        if (g2() && speed >= 0) return speed;
        return gpsLive() ? gpsSpeed : -1;
    }

    static float bestVolt() { return volt > 0 && g2() ? volt : fresh(lastMcu, 10_000) ? mcuVolt : -1; }

    /** Fix hoechstens maxMs alt (Messzeit). */
    static boolean fixFresh(long maxMs) { return fixTime != 0 && SystemClock.elapsedRealtime() - fixTime <= maxMs; }

    /** v2.5-Anzeigevertrag: 1-Hz-Fahrdaten ab 3.000 ms ohne gueltige Messung -> "—". */
    static final long SHOW_1HZ = 3_000;
    static boolean g2show() { return fresh(lastGroup2, SHOW_1HZ); }

    /** Tempo fuer die Anzeige: CAN 0x41/02; ersatzweise GPS-Fix <= 2 s mit Genauigkeit <= 25 m. */
    static float displaySpeed() {
        if (g2show() && speed >= 0) return speed;
        if (fixFresh(2_000) && gpsSpeed >= 0 && gpsAcc >= 0 && gpsAcc <= 25) return gpsSpeed;
        return -1;
    }
    static boolean displaySpeedGps() { return !(g2show() && speed >= 0) && displaySpeed() >= 0; }

    /** Spannung: frischer CAN-Wert bevorzugt, sonst frischer und plausibler MCU-0x29-Wert. Keine Mittelung. */
    static float displayVolt() {
        if (g2show() && volt > 5 && volt < 20) return volt;
        if (fresh(lastMcuVolt, SHOW_1HZ) && mcuVolt > 5 && mcuVolt < 20) return mcuVolt;
        return -1;
    }
    static String voltSource() {
        if (g2show() && volt > 5 && volt < 20) return "CAN 41/02";
        if (fresh(lastMcuVolt, SHOW_1HZ) && mcuVolt > 5 && mcuVolt < 20) return "MCU 0x29";
        return "keine";
    }

    /** Ringpuffer fuer zeitgestempelte Proben; thread-sicher, Lesen als Kopie. */
    static final class Samples {
        final long[] t; final float[] v; int n, head;
        /** v2.6: zaehlt jede Probe (inkrementelles Kopieren im Verlauf, Astra-Fix 2). */
        private long version;
        Samples(int cap) { t = new long[cap]; v = new float[cap]; }
        synchronized void add(long time, float value) {
            t[head] = time; v[head] = value; head = (head + 1) % t.length; if (n < t.length) n++;
            version++;
        }
        synchronized long version() { return version; }
        /** v2.6: nur Proben mit Zeit > after (zeitlich geordnet); @return Anzahl. */
        synchronized int copyAfter(long after, long[] ot, float[] ov) {
            int first = n;
            for (int i = n - 1; i >= 0; i--) { if (t[(head - n + i + t.length) % t.length] <= after) break; first = i; }
            int m = 0;
            for (int i = first; i < n && m < ot.length; i++) { int j = (head - n + i + t.length) % t.length; ot[m] = t[j]; ov[m] = v[j]; m++; }
            return m;
        }
        /** Kopiert Proben juenger als since in zeitlicher Reihenfolge; @return Anzahl. */
        synchronized int copy(long since, long[] ot, float[] ov) {
            int m = 0;
            for (int i = 0; i < n && m < ot.length; i++) {
                int j = (head - n + i + t.length) % t.length;
                if (t[j] < since) continue;
                ot[m] = t[j]; ov[m] = v[j]; m++;
            }
            return m;
        }
        synchronized long last() { return n == 0 ? 0 : t[(head - 1 + t.length) % t.length]; }
        /** Abstaende der letzten Proben: {p50, p95, rate Hz} ueber das Fenster ms; null ohne Daten. */
        synchronized float[] stats(long windowMs) {
            long now = SystemClock.elapsedRealtime();
            long[] d = new long[n]; int m = 0; long prev = -1; int cnt = 0;
            for (int i = 0; i < n; i++) {
                int j = (head - n + i + t.length) % t.length;
                if (t[j] < now - windowMs) continue;
                cnt++;
                if (prev >= 0) d[m++] = t[j] - prev;
                prev = t[j];
            }
            if (m == 0) return null;
            long[] s = java.util.Arrays.copyOf(d, m); java.util.Arrays.sort(s);
            return new float[]{s[m / 2], s[Math.min(m - 1, (int) Math.ceil(m * 0.95) - 1)], cnt * 1000f / windowMs};
        }
    }

    static String summary() {
        return String.format(Locale.ROOT, "MCU %s | CAN %s (%d Frames, Box %s) | %.0f km/h %.0f U/min %.1f V %.1f°C Tank %.0f L km %d Tueren %s | GPS %s %d/%d Sat",
                status, canLive() ? "live" : "still", canFrames, canVersion.isEmpty() ? "?" : canVersion,
                speed, rpm, bestVolt(), outTemp, fuel, odo, doors < 0 ? "?" : Integer.toBinaryString(doors),
                gpsLive() ? "Fix" : "kein Fix", satsUsed, satsSeen);
    }
}
