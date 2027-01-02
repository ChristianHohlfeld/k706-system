package local.k706.guard;

import android.content.Context;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.text.SimpleDateFormat;
import java.util.*;

/**
 * v2.8 Privates Fahrtenbuch (Chris: "eine Schnittstelle ... um alle Logdaten ... Geschwindigkeitsfahrverhalten, Motor,
 * Zeit aufzeichnen"). Zeichnet je Fahrt eine Datei auf – nur auf dem K706, in den privaten App-Daten
 * (/data/user_de/0/local.k706.guard/files/fahrdaten, nur die App selbst und root lesen). Nichts geht ins Netz, nichts ins
 * Repository.
 *
 * v2.12 Fahrt = MOTOR AN bis MOTOR AUS (Regeln und Begruendung: FahrtGrenze). Bis 2.11 galt Kombi an bis Kombi aus.
 * Eine begonnene Fahrt wird nach jedem Schreiben in offen.json gesichert. Ein Selbst-Update (suspendForUpdate), ein Absturz
 * oder ein Neustart des Radios teilt die Fahrt nicht mehr: der neue Prozess setzt dieselbe Fahrt (gleiche ID, gleiche Datei,
 * Zeitachse ms seit Fahrtbeginn laeuft weiter) fort, sobald der Motor innerhalb von 5 min wieder laeuft – Ereignisse
 * "unterbrochen" und "fortgesetzt" markieren die Luecke, die Zusammenfassung zaehlt Unterbrechungen und ihre Dauer.
 *
 * Datei <id>.csv.gz (id = Startzeit JJJJMMTT-hhmmss-xxxx, v2.11 mit 4 Hex-Zeichen Zufall und exklusiv angelegt; alte IDs ohne
 * Zusatz bleiben lesbar). gzip aus abgeschlossenen Members, alle 10 s geschrieben und synchronisiert -> auch eine laufende oder
 * abgebrochene Fahrt ist lesbar (Details: FahrdatenStore). Drei Zeilenarten, Zeit = ms seit Fahrtbeginn:
 *   S,ms,kmh,rpm                    jede CAN-Messung 0x41/02 (ca. 10 Hz, echte Proben, nie interpolierte Anzeigewerte)
 *   M,ms,...                        1 Hz: Spannung, Temperatur, Tank, km, Drehmoment-Schaetzung, Limit, GPS, Licht, Tueren, Gurte
 *   E,ms,name,wert                  Ereignisse: Rohbit-Aenderungen (41/01, 0x24, 0x14, unbekannte Frames), MCU-Signale, GPS-Uhrzeit,
 *                                   v2.11: nur pruefsummen-gueltige Rahmen, volle Nutzlast, Lueckenmarke "luecke" (FahrdatenEvents)
 * Dazu <id>.json mit der Zusammenfassung (Dauer, Strecke, Hoechst-/Schnitttempo, Drehzahl, Tank, Temperatur).
 *
 * Zugriff nur ueber Http (Loopback 127.0.0.1:8706, von aussen per iptables gesperrt; mag kommt per "adb forward" ueber
 * Tailscale) und nur mit dem Schluessel aus files/fahrdaten.key (zufaellig, privat, nie im Code oder Repo).
 *
 * Schalter (settings global, ohne neues Release): k706_fahrdaten=0 schaltet die Aufzeichnung aus (eine laufende Fahrt wird
 * abgeschlossen), k706_fahrdaten_gps=0 speichert keine Koordinaten, Hoehe und Kurs, k706_fahrdaten_tage=N loescht Fahrten
 * nach N Tagen (Standard: keine Frist). Immer gilt: hoechstens 256 MiB und 4.000 Fahrten, die aeltesten gehen zuerst.
 *
 * Bewertet wird nichts: keine Punkte, keine Noten. Die Gamification zaehlt nur das einmalige Einrichten ("Logbuch").
 */
final class Fahrdaten {
    static final String TAG = "K706Fahrdaten";
    static final int FORMAT = FahrdatenStore.FORMAT;
    static final long FLUSH_MS = 10_000, SUSPEND_MS = 120_000;
    static final long MAX_BYTES = 256L << 20;
    static final int MAX_TRIPS = 4000;
    static final String S_HEAD = "#S,ms,kmh,rpm";
    static final String M_HEAD = "#M,ms,wandUhr,spannungV,aussenC,tankL,kmStand,drehmomentNm,leistungKw,beschlMs2,limit,warnung,"
            + "lat,lon,hoeheM,gpsKmh,kurs,satelliten,dimmer,licht,tueren,handbremse,gurtFahrer,gurtBeifahrer,sitzBeifahrer,lenkungGrad,rueckwaerts,tuerenBekannt";
    static final String E_HEAD = "#E,ms,name,wert";

    private static volatile File dir;
    private static volatile Context app;
    private static Handler io;
    private static final Object lock = new Object();
    private static StringBuilder buf = new StringBuilder(32 * 1024);
    private static final Random rnd = new java.security.SecureRandom();

    // Fahrt (unter lock)
    private static volatile String tripId;   // geschrieben nur unter lock
    private static long t0E, t0W, lastFlush, lastS, beginFailAt;
    private static FahrdatenStore.Summary sum;
    private static boolean gpsTimeLogged;
    private static final FahrdatenEvents events = new FahrdatenEvents();
    /** v2.12: Motor an/aus, Zuendung (FahrtGrenze); Update-Pause (elapsedRealtime, 0 = keine); gesicherte offene Fahrt. */
    private static final FahrtGrenze grenze = new FahrtGrenze();
    private static long suspendedAt, suspendedUntil;
    private static FahrdatenStore.Offen pending;
    static volatile String pendingId;

    static volatile String status = "startet";
    static volatile long bytesTotal;
    static volatile int trips;
    /** v2.11 Schalter (settings global), alle 30 s gelesen. */
    static volatile boolean recordOn = true, gpsOn = true;
    static volatile int keepDays;
    private static long settingsAt;
    /** Letzter Schreib-/Schliessfehler (sichtbar in describe), verlorene Bytes nach endgueltig gescheitertem Schreiben. */
    static volatile String lastError;
    static volatile long lostBytes;

    // ------------------------------------------------------------------ Start
    static synchronized void init(Context c) {
        if (app != null) return;
        app = c.getApplicationContext();
        HandlerThread t = new HandlerThread("fahrdaten", android.os.Process.THREAD_PRIORITY_BACKGROUND);
        t.start();
        io = new Handler(t.getLooper());
        io.post(() -> {
            try {
                readSettings(true);
                File d = new File(app.createDeviceProtectedStorageContext().getFilesDir(), "fahrdaten");
                if (!d.isDirectory() && !d.mkdirs()) { status = "Ordner fehlt"; return; }
                key(app);
                FahrdatenStore.Offen p = loadOpen(d);
                recover(d, p == null ? null : p.sum.id);
                if (p == null) p = legacyOpen(d);
                synchronized (lock) { pending = p; pendingId = p == null ? null : p.sum.id; }
                dir = d;
                retention(d);
                status = "bereit";
            } catch (Throwable e) { Log.w(TAG, "init", e); status = "Fehler: " + e.getMessage(); }
        });
    }

    /** v2.11: Schalter lesen (hoechstens alle 30 s). */
    private static void readSettings(boolean force) {
        long now = SystemClock.elapsedRealtime();
        if (!force && now - settingsAt < 30_000) return;
        settingsAt = now;
        try {
            android.content.ContentResolver cr = app.getContentResolver();
            recordOn = !"0".equals(trim(android.provider.Settings.Global.getString(cr, "k706_fahrdaten")));
            gpsOn = !"0".equals(trim(android.provider.Settings.Global.getString(cr, "k706_fahrdaten_gps")));
            String t = trim(android.provider.Settings.Global.getString(cr, "k706_fahrdaten_tage"));
            int days = 0;
            try { if (t != null) days = Math.max(0, Math.min(36500, Integer.parseInt(t))); } catch (NumberFormatException ignored) {}
            keepDays = days;
        } catch (RuntimeException e) { Log.w(TAG, "settings", e); }
    }

    private static String trim(String s) { return s == null ? null : s.trim(); }

    /** Privater Zugriffsschluessel (32 Hex-Zeichen), einmal erzeugt, nur fuer die App lesbar. */
    static String key(Context c) {
        File f = new File(c.createDeviceProtectedStorageContext().getFilesDir(), "fahrdaten.key");
        try {
            if (f.isFile()) {
                String k = new String(readAll(f), StandardCharsets.US_ASCII).trim();
                if (k.matches("[0-9a-f]{32}")) return k;
            }
            byte[] r = new byte[16];
            new SecureRandom().nextBytes(r);
            StringBuilder b = new StringBuilder();
            for (byte x : r) b.append(String.format(Locale.ROOT, "%02x", x & 0xff));
            File tmp = new File(f.getPath() + ".tmp");
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(b.toString().getBytes(StandardCharsets.US_ASCII)); o.getFD().sync(); }
            tmp.setReadable(false, false); tmp.setReadable(true, true); tmp.setWritable(false, false); tmp.setWritable(true, true);
            if (!tmp.renameTo(f)) throw new IOException("rename");
            return b.toString();
        } catch (IOException e) { Log.w(TAG, "key", e); return null; }
    }

    /** Konstantzeit-Vergleich des Schluessels. */
    static boolean keyOk(Context c, String given) {
        String k = key(c);
        if (k == null || given == null || given.length() != k.length()) return false;
        int d = 0;
        for (int i = 0; i < k.length(); i++) d |= k.charAt(i) ^ given.charAt(i);
        return d == 0;
    }

    // ------------------------------------------------------------------ Eingang (Car-Thread)
    /** Jede akzeptierte CAN-Messung 0x41/02 (t = elapsedRealtime). */
    static void onG2(long t, float kmh, float rpm) {
        if (app == null) return;
        synchronized (lock) {
            if (suspendedUntil != 0) { if (t < suspendedUntil) return; unsuspend(t, "Installation nicht abgeschlossen"); }
            if (Car.kombiOff) {
                boolean was = grenze.offSince != 0;
                grenze.kombiOff(t);
                if (tripId != null && !was) { event(t, "kombi", "aus"); flush(t, null); }   // sichern: das Radio geht evtl. gleich aus
                return;
            }
            boolean wasOff = grenze.offSince != 0, wasRunning = grenze.running;
            boolean run = grenze.sample(t, kmh, rpm);
            if (tripId == null) {
                if (!run) return;                                    // Zuendung an ohne Motor: keine Fahrt
                if (pending != null) checkPending(t, true);          // gesicherte Fahrt fortsetzen oder abschliessen
                if (tripId == null && !begin(t)) return;
            } else {
                if (wasOff) event(t, "kombi", "an");
                if (wasRunning != run) event(t, "motor", run ? "an" : "aus");
            }
            boolean stopNow = tripId != null && wasRunning && !run;
            if (t <= lastS) return;
            lastS = t;
            sum.sample(t, kmh, rpm);
            buf.append("S,").append(t - t0E).append(',');
            num(buf, kmh, 2).append(',');
            num(buf, rpm, 0).append('\n');
            if (stopNow) flush(t, null);                              // Motor aus: Stillstand sofort sichern
        }
    }

    private static void event(long t, String name, String value) {
        buf.append("E,").append(Math.max(0, t - t0E)).append(',').append(name).append(',').append(value).append('\n');
    }

    /** Jeder MCU-Frame: nur Aenderungen validierter Rohdaten werden Ereignisse (hoechstens 20 je Sekunde, Luecken markiert). */
    static void onFrame(byte[] b) {
        if (app == null || b == null || b.length < 2) return;
        synchronized (lock) {
            if (tripId == null || suspendedUntil != 0) return;
            events.onFrame(SystemClock.elapsedRealtime(), t0E, b, buf);
        }
    }

    /**
     * v2.17 Unabhaengig gemessene Strecke der laufenden Fahrt (CAN-Tempo integriert, m) fuer den angenaeherten Startort;
     * -1 ohne Fahrt oder ohne frische CAN-Messung (fehlende Messung ist nicht 0 m).
     */
    static long tripDistM() {
        synchronized (lock) {
            if (tripId == null || sum == null || sum.samples == 0 || lastS == 0 || SystemClock.elapsedRealtime() - lastS > 3_000) return -1;
            return Math.round(sum.kmInt * 1000);
        }
    }

    /** v2.16 Energie-Audit: laufende Fahrt (ID) oder null – nur lesen. */
    static String currentTrip() { synchronized (lock) { return tripId; } }

    /** 1 Hz aus dem Car-Takt: Messzeile, Fahrtende, gesicherte Fahrt, periodisches Schreiben. */
    static void tick() {
        if (app == null) return;
        readSettings(false);
        FuelPrice.tick(app);                                      // v2.17: Preislogik (eigener Thread, postet nur bei Wechsel, wirft nie)
        long now = SystemClock.elapsedRealtime();
        String fixId = null; long fixRel = 0; boolean fixGps = false;     // v2.19 Live-Punkt (nach dem Schloss gemeldet)
        synchronized (lock) {
            if (suspendedUntil != 0) { if (now < suspendedUntil) return; unsuspend(now, "Installation nicht abgeschlossen"); }
            if (pending != null) {
                if (!recordOn) closePending(pending, "Aufzeichnung ausgeschaltet");
                else checkPending(now, false);
            }
            if (tripId == null) return;
            if (!recordOn) { finish(now, "Aufzeichnung ausgeschaltet", now); return; }
            String why = grenze.end(now);
            if (why != null) { finish(now, why, grenze.endAt); return; }
            mrow(now);
            if (now - lastFlush >= FLUSH_MS || buf.length() > 48 * 1024) flush(now, null);
            fixId = tripId; fixRel = now - t0E; fixGps = gpsOn && sum != null && sum.gps;
        }
        liveFix(fixId, fixRel, now, fixGps);                      // v2.19: ausserhalb des Schlosses
    }

    /**
     * v2.19 Streckenkarte: dieselbe 1-Hz-Messung als Live-Punkt an den nativen RAM-Ring (nur bei Aufzeichnung mit GPS; GPS aus
     * verwirft den Ring sofort). Ungenau (> 50 m) oder alt (> 2 s) = kein Positionspunkt. Keine Datei, kein Log.
     */
    private static void liveFix(String id, long rel, long now, boolean gps) {
        if (id == null || !Native.loaded || rel < 0 || rel > Integer.MAX_VALUE) return;
        long ft = Car.fixTime;
        double la = Car.gpsLat, lo = Car.gpsLon;
        float acc = Car.gpsAcc, kmh = Car.gpsSpeed, crs = Car.gpsBearing;
        boolean fresh = gps && ft != 0 && now - ft <= 2_000 && now >= ft && !Double.isNaN(la) && !Double.isNaN(lo) && acc >= 0 && acc <= 50;
        try {
            Native.tripFix(id, (int) rel, fresh ? la : Double.NaN, fresh ? lo : Double.NaN, fresh && kmh >= 0 ? kmh : -1,
                    fresh && crs >= 0 ? crs : -1, fresh ? acc : -1, fresh ? now - ft : -1, gps);
        } catch (Throwable t) { /* Renderer nicht geladen: Karte bleibt beim Archivstand */ }
    }

    /** v2.19: Zwischenstand der laufenden Fahrt fuer die Fahrtenbuch-Ansicht (Zusammenfassung wie offen.json, ohne Datei-I/O). */
    static String liveState(String id) {
        synchronized (lock) {
            if (tripId == null || sum == null || !tripId.equals(id)) return null;
            return snapshot(SystemClock.elapsedRealtime());
        }
    }

    /** Neue Fahrt: ID und Datei exklusiv anlegen. false = (noch) keine Aufzeichnung. */
    private static boolean begin(long t) {
        File d = dir;
        if (d == null || !recordOn) return false;
        if (beginFailAt != 0 && t - beginFailAt < 30_000) return false;
        long w = System.currentTimeMillis();
        String id;
        try { id = FahrdatenStore.newTrip(d, w, rnd); }
        catch (IOException e) { beginFailAt = t; lastError = "Anlegen: " + e.getMessage(); status = "Fehler: " + lastError; return false; }
        beginFailAt = 0;
        t0E = t; t0W = w; lastFlush = t; lastS = 0; gpsTimeLogged = false;
        tripId = id;
        sum = new FahrdatenStore.Summary(); sum.id = tripId; sum.startWall = t0W; sum.gps = gpsOn;
        events.reset();
        buf.setLength(0);
        buf.append("# k706-fahrdaten v").append(FORMAT).append(";start=").append(iso(t0W)).append(";version=").append(BuildInfo.VERSION)
           .append(";zeit=ms seit Fahrtbeginn;leer=unbekannt;fahrt=Motor an bis Motor aus").append(gpsOn ? "" : ";gps=aus").append('\n');
        buf.append(S_HEAD).append('\n').append(M_HEAD).append('\n').append(E_HEAD).append('\n');
        event(t, "motor", "an");
        status = "zeichnet auf: " + tripId;
        return true;
    }

    // ------------------------------------------------------------------ v2.12: Fortsetzen
    /** Gesicherte offene Fahrt: fortsetzen (Motor laeuft wieder), abschliessen (Zuendung aus, zu lange her) oder warten. */
    private static void checkPending(long now, boolean running) {
        FahrdatenStore.Offen p = pending;
        long gap = FahrtGrenze.gap(p.uptime, p.wall, now, System.currentTimeMillis());
        long stoppedFor = p.stopRelMs >= 0 ? Math.max(0, p.relMs - p.stopRelMs) : -1;
        long offFor = grenze.offSince != 0 ? now - grenze.offSince : -1;
        int d = FahrtGrenze.decide(gap, stoppedFor, offFor, running && dir != null && recordOn);
        if (d == FahrtGrenze.FORTSETZEN) resume(p, now, gap);
        else if (d == FahrtGrenze.ABSCHLIESSEN) closePending(p, FahrtGrenze.closeReason(gap, stoppedFor, offFor));
    }

    /** Dieselbe Fahrt weiterfuehren: Zeitachse laeuft ueber die Luecke weiter, km ueber die Luecke als Trapez geschaetzt. */
    private static void resume(FahrdatenStore.Offen p, long now, long gap) {
        pending = null; pendingId = null;
        tripId = p.sum.id;
        sum = p.sum;
        t0E = now - (p.relMs + gap);
        t0W = sum.startWall;
        sum.complete = true; sum.endReason = ""; sum.error = null;
        sum.resumes++; sum.gapMs += gap;
        if (p.lastSampleRel >= 0 && p.lastKmh >= 0) { sum.pT = t0E + p.lastSampleRel; sum.pV = p.lastKmh; sum.bridgeMs = FahrtGrenze.RESUME_MS + 60_000; }
        else { sum.pT = 0; sum.pV = -1; }
        lastS = 0; gpsTimeLogged = sum.gpsUtc != 0;
        events.reset();
        buf.setLength(0);
        buf.append("E,").append(now - t0E).append(",fortgesetzt,").append(gap).append(" ms Luecke, ").append(BuildInfo.VERSION)
           .append(p.legacy ? " (Fahrt von 2.11)" : "").append('\n');
        event(now, "motor", "an");
        status = "zeichnet auf: " + tripId + " (fortgesetzt)";
        flush(now, null);                                         // Sicherung sofort erneuern (2.11: alte Zusammenfassung entfernen)
    }

    /** Gesicherte Fahrt mit ihrem gesicherten Stand abschliessen (Ende = Motor aus bzw. letzte Sicherung). */
    private static void closePending(FahrdatenStore.Offen p, String why) {
        pending = null; pendingId = null;
        if (p.legacy) return;                                     // 2.11 hat die Zusammenfassung schon geschrieben
        FahrdatenStore.Summary s = p.sum;
        long endRel = p.stopRelMs >= 0 && p.stopRelMs <= p.relMs ? p.stopRelMs : p.relMs;
        s.durMs = endRel;
        s.endWall = p.wall - (p.relMs - endRel);
        s.endReason = why;
        s.complete = true;
        if (!gpsOn) s.gps = false;
        final String id = s.id, text = "E," + p.relMs + ",ende," + why + "\n";
        if (io != null) io.post(() -> write(id, text, s, null));
        if (s.durMs >= 60_000 && s.samples >= 100) Garage.unlock(app, Garage.MS_LOGBOOK);
        status = "bereit (letzte Fahrt " + id + ")";
    }

    /** Update-Pause aufheben (Installation gescheitert oder dauert zu lange): dieselbe Fahrt laeuft weiter. */
    private static void unsuspend(long now, String why) {
        long gap = Math.max(0, now - suspendedAt);
        suspendedUntil = 0; suspendedAt = 0;
        if (grenze.lastData != 0) grenze.lastData = Math.max(grenze.lastData, now);   // Pause ist keine CAN-Luecke
        if (tripId == null) return;
        sum.resumes++; sum.gapMs += gap;
        sum.bridgeMs = gap + 60_000;
        events.reset();
        buf.append("E,").append(now - t0E).append(",fortgesetzt,").append(gap).append(" ms Luecke, ").append(why).append('\n');
        status = "zeichnet auf: " + tripId + " (fortgesetzt)";
    }

    /** Sicherung der laufenden Fahrt (unter lock gebaut, damit die Zusammenfassung zum Puffer passt). */
    private static String snapshot(long now) {
        FahrdatenStore.Offen o = new FahrdatenStore.Offen();
        o.sum = sum;
        o.relMs = now - t0E;
        o.stopRelMs = !grenze.running && grenze.stopSince != 0 ? Math.max(0, grenze.stopSince - t0E) : -1;
        o.uptime = now; o.wall = System.currentTimeMillis();
        o.lastSampleRel = sum.pT != 0 ? sum.pT - t0E : -1; o.lastKmh = sum.pV;
        sum.durMs = o.relMs; sum.endWall = o.wall; sum.complete = false; sum.endReason = "laeuft";
        String j = o.json();
        sum.complete = true; sum.endReason = "";
        return j;
    }

    private static void mrow(long now) {
        StringBuilder b = buf;
        events.tick(now, t0E, b);
        float volt = Car.displayVolt();
        float temp = Car.g2() && !Float.isNaN(Car.outTemp) ? Car.outTemp : Float.NaN;
        float fuel = Car.g2() && Car.fuel >= 0 ? Car.fuel : -1;
        long odo = Car.g2() ? Car.odo : -1;
        if (odo >= 0) { if (sum.odo0 < 0) sum.odo0 = odo; sum.odo1 = odo; }
        if (fuel >= 0) { if (sum.fuel0 < 0) sum.fuel0 = fuel; sum.fuel1 = fuel; }
        if (!Float.isNaN(temp)) { sum.tMin = Float.isNaN(sum.tMin) ? temp : Math.min(sum.tMin, temp); sum.tMax = Float.isNaN(sum.tMax) ? temp : Math.max(sum.tMax, temp); }
        if (volt > 0) sum.voltMin = Float.isNaN(sum.voltMin) ? volt : Math.min(sum.voltMin, volt);
        boolean tq = Torque.valid();
        sum.power(now, tq ? Torque.kw : Float.NaN);                 // v2.16: Verbrauch aus Motordaten (FuelModel)
        LimitWarn.State ls = LimitWarn.current(now);
        int limit = ls.frame.warning ? ls.frame.limit : ls.sign;
        boolean gps = Car.fixFresh(2_000);
        b.append("M,").append(now - t0E).append(',').append(System.currentTimeMillis()).append(',');
        num(b, volt > 0 ? volt : Float.NaN, 2).append(',');
        num(b, temp, 1).append(',');
        num(b, fuel >= 0 ? fuel : Float.NaN, 0).append(',');
        if (odo >= 0) b.append(odo); b.append(',');
        num(b, tq ? Torque.nm : Float.NaN, 0).append(',');
        num(b, tq ? Torque.kw : Float.NaN, 1).append(',');
        num(b, tq ? Torque.accel : Float.NaN, 2).append(',');
        if (limit > 0) b.append(limit); b.append(',');
        b.append(ls.frame.warning ? 1 : 0).append(',');
        boolean pos = gps && gpsOn;                       // v2.11: k706_fahrdaten_gps=0 -> ohne Koordinaten, Hoehe und Kurs
        if (pos && !Double.isNaN(Car.gpsLat) && !Double.isNaN(Car.gpsLon)) {
            b.append(String.format(Locale.ROOT, "%.5f,%.5f", Car.gpsLat, Car.gpsLon));
            sum.position(Car.gpsLat, Car.gpsLon);                // v2.12: Start-/Zielposition der Zusammenfassung
        } else b.append(',');
        b.append(',');
        num(b, pos && !Double.isNaN(Car.gpsAlt) ? (float) Car.gpsAlt : Float.NaN, 0).append(',');
        num(b, gps && Car.gpsSpeed >= 0 ? Car.gpsSpeed : Float.NaN, 1).append(',');
        num(b, pos && Car.gpsBearing >= 0 ? Car.gpsBearing : Float.NaN, 0).append(',');
        b.append(Car.satsUsed).append(',');
        int dim = Car.dimmerNow(), li = Car.lightsNow();
        if (dim >= 0) b.append(dim); b.append(',');
        if (li >= 0) b.append(li); b.append(',');
        // v2.11 (Gegencheck 13): Gueltigkeit je Gruppe – nur Bits bekannter Gruppen; tuerenBekannt (letzte Spalte) = Maske der gueltigen Bits
        int known = Car.doorKnownMask();
        if (known != 0) b.append(Car.doorOpenMask() & known); b.append(',');
        if (Car.g1()) b.append(Car.handbrake ? 1 : 0); b.append(',');
        if (Car.g1()) b.append(Car.belt ? 1 : 0); b.append(',');
        int pb = Car.passengerBelt(), ps = Car.passengerSeat();
        if (pb >= 0) b.append(pb); b.append(',');
        if (ps >= 0) b.append(ps); b.append(',');
        num(b, Car.fresh(Car.lastSteer, 3_000) ? Car.steerDeg : Float.NaN, 1).append(',');
        if (Car.mcuReverse >= 0) b.append(Car.mcuReverse);
        b.append(',').append(known);
        b.append('\n');
        if (!gpsTimeLogged && Car.gpsUtc > 0 && gps) {    // echte Uhrzeit (GPS) einmal je Fahrt, die Geraeteuhr kann falsch gehen
            gpsTimeLogged = true; sum.gpsUtc = Car.gpsUtc - (now - Car.fixTime);
            b.append("E,").append(now - t0E).append(",gpsUtc,").append(sum.gpsUtc).append('\n');
        }
    }

    /** Fahrt abschliessen; endAt = Zeitpunkt Motor aus (elapsedRealtime), Dauer und Ende der Zusammenfassung beziehen sich darauf. */
    private static void finish(long now, String why, long endAt) {
        long endRel = Math.max(0, Math.min(now, endAt) - t0E);
        sum.endWall = System.currentTimeMillis() - (now - Math.min(now, endAt));
        sum.durMs = endRel;
        sum.endReason = why;
        if (!gpsOn) sum.gps = false;
        events.drain(now, t0E, buf);                              // verworfene Zustaende noch nachliefern
        buf.append("E,").append(now - t0E).append(",ende,").append(why).append(";motorAusMs=").append(endRel).append('\n');
        boolean logbook = sum.durMs >= 60_000 && sum.samples >= 100;
        flush(now, sum);
        status = "bereit (letzte Fahrt " + tripId + ")";
        tripId = null; sum = null;
        if (logbook) Garage.unlock(app, Garage.MS_LOGBOOK);
    }

    /**
     * Puffer an den Schreib-Thread geben; close != null beendet die Datei (Zusammenfassung erst nach bestaetigtem Schreiben),
     * sonst wird die Fahrt danach in offen.json gesichert (v2.12).
     */
    private static void flush(long now, FahrdatenStore.Summary close) {
        lastFlush = now;
        final String id = tripId, text = buf.toString(), state = close == null && tripId != null ? snapshot(now) : null;
        buf = new StringBuilder(32 * 1024);
        if (io != null) io.post(() -> write(id, text, close, state));
    }

    // ------------------------------------------------------------------ Schreiben (eigener Thread)
    static final int MAX_PENDING = 512 * 1024;
    private static String pendingDataId, errTrip;
    private static byte[] pendingData;
    /** v2.12: zuletzt bestaetigt gesicherte Fahrt (offen.json passt zum Archiv). */
    private static volatile String savedId;
    private static volatile long savedSeq, writeSeq;

    private static void write(String id, String text, FahrdatenStore.Summary close, String state) {
        File d = dir;
        if (d == null || id == null) return;
        byte[] data = text.getBytes(StandardCharsets.UTF_8);
        if (pendingData != null) {
            if (id.equals(pendingDataId)) {                     // Wiederholung nach Schreibfehler
                byte[] all = Arrays.copyOf(pendingData, pendingData.length + data.length);
                System.arraycopy(data, 0, all, pendingData.length, data.length);
                data = all;
            } else lostBytes += pendingData.length;
            pendingData = null; pendingDataId = null;
        }
        if (data.length > 0) {
            try {
                File cf = new File(d, id + FahrdatenStore.CSV);
                FahrdatenStore.appendMember(cf, data);
                confLen = cf.length(); confId = id;                  // v2.15: bestaetigter Stand fuer den Fahrtenbuch-Leser
            } catch (IOException e) {
                Log.w(TAG, "write", e);
                errTrip = id;
                lastError = "Schreiben: " + e.getMessage();
                status = "Schreibfehler: " + e.getMessage();
                if (data.length <= MAX_PENDING) { pendingData = data; pendingDataId = id; } else lostBytes += data.length;
            }
        }
        if (close == null) {
            if (state == null || pendingData != null) return;      // Sicherung nur, wenn das Archiv auf demselben Stand ist
            try {
                FahrdatenStore.writeAtomic(new File(d, FahrdatenStore.OPEN), state);
                File js = new File(d, id + FahrdatenStore.JSON);       // 2.11-Fahrt fortgesetzt: alte Zusammenfassung entfernen
                if (js.exists() && !js.delete()) Log.w(TAG, "json " + id);
                savedId = id; savedSeq = ++writeSeq;
            } catch (IOException e) { Log.w(TAG, "offen", e); lastError = "Sicherung: " + e.getMessage(); }
            return;
        }
        boolean ok = pendingData == null && !id.equals(errTrip);
        if (pendingData != null) { lostBytes += pendingData.length; pendingData = null; pendingDataId = null; }
        close.complete = ok;
        if (!ok) close.error = lastError == null ? "Schreibfehler" : lastError;
        try {
            FahrdatenStore.writeAtomic(new File(d, id + FahrdatenStore.JSON), close.json());
        } catch (IOException e) {
            Log.w(TAG, "json", e);
            ok = false;
            lastError = "Zusammenfassung: " + e.getMessage();
            status = "Schreibfehler: " + e.getMessage();
        }
        if (id.equals(errTrip)) errTrip = null;
        dropOpen(d, id);
        retention(d);
    }

    /** offen.json entfernen, wenn sie zu dieser (jetzt abgeschlossenen) Fahrt gehoert. */
    private static void dropOpen(File d, String id) {
        File f = new File(d, FahrdatenStore.OPEN);
        if (!f.isFile()) return;
        try {
            Map<String, String> m = FahrdatenStore.parseFlat(new String(readAll(f), StandardCharsets.UTF_8));
            if (m == null || id.equals(m.get("id"))) { if (!f.delete()) Log.w(TAG, "offen.json nicht loeschbar"); }
        } catch (IOException e) { Log.w(TAG, "offen", e); }
    }

    /** Wartet hoechstens ms, bis der Schreib-Thread alles Vorherige erledigt hat. */
    private static boolean waitIo(long ms) {
        Handler hh = io;
        if (hh == null) return true;
        final Object done = new Object();
        final boolean[] ok = {false};
        if (!hh.post(() -> { synchronized (done) { ok[0] = true; done.notifyAll(); } })) return false;
        synchronized (done) {
            long end = SystemClock.uptimeMillis() + ms;
            while (!ok[0]) { long w = end - SystemClock.uptimeMillis(); if (w <= 0) break; try { done.wait(w); } catch (InterruptedException e) { break; } }
            return ok[0];
        }
    }

    /** Laufende Fahrt sofort schreiben (Http liest danach die Datei). Blockiert hoechstens 3 s. */
    static void sync() {
        if (io == null) return;
        synchronized (lock) { if (tripId != null && buf.length() > 0) flush(SystemClock.elapsedRealtime(), null); }
        waitIo(3_000);
    }

    /**
     * v2.12 (Chris: "Update sollte es resumable machen, wenn die Strecke schon angefangen hat, nicht upcutten"): vor der
     * Selbst-Installation die laufende Fahrt NICHT abschliessen, sondern sichern – Puffer als abgeschlossenes Gzip-Member
     * schreiben (fsync), Ereignis "unterbrochen", Stand in offen.json. Der neue Prozess setzt dieselbe Fahrt fort (init ->
     * loadOpen, checkPending). Bis die Installation den Prozess ersetzt, ruht die Aufzeichnung (hoechstens SUSPEND_MS);
     * scheitert sie, laeuft dieselbe Fahrt weiter (resumeAfterUpdate).
     * Blockiert hoechstens ca. 3 s, wirft nie und schiebt die Installation NICHT auf (der Aufrufer installiert danach in
     * jedem Fall; keine Abhaengigkeit vom Fahrzustand).
     * @return true, wenn keine Fahrt lief oder ihre Sicherung bestaetigt geschrieben wurde.
     */
    static boolean suspendForUpdate(String why) {
        try {
            if (app == null || io == null) return true;
            String id;
            long seq;
            synchronized (lock) {
                long now = SystemClock.elapsedRealtime();
                if (suspendedUntil == 0) suspendedAt = now;
                suspendedUntil = now + SUSPEND_MS;
                id = tripId;
                seq = writeSeq;
                if (id != null) {
                    events.drain(now, t0E, buf);
                    buf.append("E,").append(now - t0E).append(",unterbrochen,").append(why == null ? "Update" : why).append('\n');
                    flush(now, null);
                }
            }
            if (!waitIo(3_000)) return false;
            return id == null || (id.equals(savedId) && savedSeq > seq);
        } catch (Throwable e) {
            Log.w(TAG, "suspendForUpdate", e);
            return false;
        }
    }

    /** Installation gescheitert: dieselbe Fahrt sofort weiter aufzeichnen. */
    static void resumeAfterUpdate() {
        synchronized (lock) { if (suspendedUntil != 0) unsuspend(SystemClock.elapsedRealtime(), "Installation fehlgeschlagen"); }
    }

    /** v2.12: gesicherte offene Fahrt (offen.json) laden; schon abgeschlossene oder verwaiste Sicherung entfernen. */
    private static FahrdatenStore.Offen loadOpen(File d) {
        File f = new File(d, FahrdatenStore.OPEN);
        if (!f.isFile()) return null;
        try {
            FahrdatenStore.Offen o = FahrdatenStore.Offen.parse(new String(readAll(f), StandardCharsets.UTF_8));
            if (o != null && new File(d, o.sum.id + FahrdatenStore.CSV).isFile()) {
                File js = new File(d, o.sum.id + FahrdatenStore.JSON);
                if (!js.isFile()) return o;
                String m = new String(readAll(js), StandardCharsets.UTF_8);
                FahrdatenStore.Offen leg = FahrdatenStore.Offen.fromInterrupted(m);
                if (leg != null) return o;                          // 2.11-Fahrt fortgesetzt, Zusammenfassung noch nicht entfernt
            }
        } catch (IOException e) { Log.w(TAG, "offen", e); }
        if (!f.delete()) Log.w(TAG, "offen.json nicht loeschbar");
        return null;
    }

    /** v2.12: von 2.11 vor dem Update abgeschlossene Fahrt (neueste, hoechstens RESUME_MS her) als fortsetzbar uebernehmen. */
    private static FahrdatenStore.Offen legacyOpen(File d) {
        File[] fs = d.listFiles((x, n) -> n.endsWith(FahrdatenStore.JSON) && FahrdatenStore.idOf(n) != null);
        if (fs == null || fs.length == 0) return null;
        Arrays.sort(fs, (x, y) -> y.getName().compareTo(x.getName()));
        try {
            String id = FahrdatenStore.idOf(fs[0].getName());
            if (!new File(d, id + FahrdatenStore.CSV).isFile()) return null;
            FahrdatenStore.Offen o = FahrdatenStore.Offen.fromInterrupted(new String(readAll(fs[0]), StandardCharsets.UTF_8));
            if (o == null) return null;
            long age = System.currentTimeMillis() - o.wall;
            return age >= 0 && age <= FahrtGrenze.RESUME_MS ? o : null;
        } catch (IOException e) { Log.w(TAG, "legacy", e); return null; }
    }

    /**
     * Nach einem Prozessende: Archive ohne Zusammenfassung (oder bis 2.10 als unvollstaendig markierte, nie reparierte) pruefen,
     * defekten Rest abschneiden, lesbare Zeilen retten und eine als unvollstaendig markierte Zusammenfassung schreiben.
     */
    private static void recover(File d, String openId) {
        File[] fs = d.listFiles();
        if (fs == null) return;
        for (File f : fs) {
            String n = f.getName();
            if (!n.endsWith(FahrdatenStore.CSV)) continue;
            String id = FahrdatenStore.idOf(n);
            if (id == null) continue;
            if (id.equals(openId)) {                              // v2.12: offene Fahrt nur reparieren, sie wird fortgesetzt
                try { FahrdatenStore.repair(f); } catch (IOException e) { Log.w(TAG, "recover", e); }
                continue;
            }
            File js = new File(d, id + FahrdatenStore.JSON);
            String old = null;
            if (js.isFile()) {
                try { old = new String(readAll(js), StandardCharsets.UTF_8).trim(); } catch (IOException e) { old = ""; }
                if (!old.contains("\"vollstaendig\":false") || old.contains("\"archivGeprueft\"")) continue;
            }
            try {
                FahrdatenStore.Repair r = FahrdatenStore.repair(f);
                if (old == null && r.empty) { if (f.delete()) continue; }
                if (old != null && old.endsWith("}")) {
                    FahrdatenStore.writeAtomic(js, old.substring(0, old.length() - 1) + ",\"archivGeprueft\":true,\"abgeschnittenBytes\":"
                            + r.cutBytes + ",\"gerettetBytes\":" + r.salvagedBytes + "}");
                    continue;
                }
                FahrdatenStore.Summary s = new FahrdatenStore.Summary();
                s.id = id; s.complete = false; s.endReason = "Prozessende ohne Abschluss";
                s.startWall = FahrdatenStore.idTime(id);
                s.endWall = f.lastModified();
                s.cutBytes = r.cutBytes; s.salvagedBytes = r.salvagedBytes;
                FahrdatenStore.writeAtomic(js, s.json());
            } catch (IOException e) { Log.w(TAG, "recover", e); lastError = "Wiederherstellung: " + e.getMessage(); }
        }
    }

    /** Hoechstens MAX_BYTES und MAX_TRIPS (optional k706_fahrdaten_tage); die aeltesten Fahrten (csv.gz + json) gehen gemeinsam. */
    static void retention(File d) {
        List<String> protect = new ArrayList<>();
        synchronized (lock) { if (tripId != null) protect.add(tripId); if (pending != null) protect.add(pending.sum.id); }
        if (pendingDataId != null) protect.add(pendingDataId);
        int days = keepDays;
        FahrdatenStore.Bilanz r = FahrdatenStore.retention(d, MAX_BYTES, MAX_TRIPS, days > 0 ? days * 86_400_000L : 0, System.currentTimeMillis(), protect);
        if (r.deleteFailed > 0) lastError = r.deleteFailed + " Fahrt(en) nicht loeschbar";
        bytesTotal = r.bytes; trips = r.trips;
    }

    // ------------------------------------------------------------------ Lesen (Http-Thread)
    static File dir() { return dir; }

    /** v2.15: Laenge des Archivs nach dem letzten bestaetigt geschriebenen Member (Schreib-Thread). */
    private static volatile String confId;
    private static volatile long confLen;

    /**
     * v2.15 Unveraenderlicher Stand fuer die Fahrtenbuch-Ansicht (TripBridge, FuelPrice): unter lock nur kopiert, keine
     * Datei-I/O, keine Seiteneffekte (anders als indexJson/liveJson).
     */
    static final class Snap {
        final String tripId, pendingId, confirmedId;
        final long t0E, t0W, confirmedLen;
        final boolean tripGps, recordOn, gpsOn;
        Snap(String tripId, String pendingId, long t0E, long t0W, boolean tripGps, String confirmedId, long confirmedLen, boolean recordOn, boolean gpsOn) {
            this.tripId = tripId; this.pendingId = pendingId; this.t0E = t0E; this.t0W = t0W; this.tripGps = tripGps;
            this.confirmedId = confirmedId; this.confirmedLen = confirmedLen; this.recordOn = recordOn; this.gpsOn = gpsOn;
        }
    }

    /** 2.22.8: Laeuft eine Fahrt? Ohne lock, fuer den UI-Thread: unter lock wird auch gerechnet und auf den Speicher zugegriffen. */
    static boolean laeuft() { return tripId != null; }

    static Snap snap() {
        String cid = confId; long clen = confLen;
        synchronized (lock) {
            return new Snap(tripId, pending == null ? null : pending.sum.id, t0E, t0W, sum != null && sum.gps, cid, clen, recordOn, gpsOn);
        }
    }

    /**
     * v2.16 Fahrt loeschen (Fahrtenbuch-Ansicht, zweistufig bestaetigt) – auf dem Schreib-Thread, in derselben Reihenfolge wie
     * Archiv, Sprit-Zusatzdatensatz und Aufbewahrung; laufende und fortsetzbare Fahrt sind geschuetzt (unter lock geprueft).
     * Wartet hoechstens waitMs; Ergebnis FahrdatenStore.DEL_*.
     */
    static String deleteTrip(String id, long waitMs) {
        if (!FahrdatenStore.validId(id)) return FahrdatenStore.DEL_INVALID;
        final String[] r = {null};
        final Object done = new Object();
        Runnable job = () -> {
            String res;
            File d = dir;
            synchronized (lock) {
                List<String> protect = new ArrayList<>(2);
                if (tripId != null) protect.add(tripId);
                if (pending != null && pending.sum != null && pending.sum.id != null) protect.add(pending.sum.id);
                res = FahrdatenStore.deletePair(d, id, protect);
            }
            Log.i(TAG, "loeschen " + res);
            synchronized (done) { r[0] = res; done.notifyAll(); }
        };
        if (!postIo(job)) return FahrdatenStore.DEL_FAILED;
        long end = SystemClock.uptimeMillis() + waitMs;
        synchronized (done) {
            while (r[0] == null) {
                long left = end - SystemClock.uptimeMillis();
                if (left <= 0) return FahrdatenStore.DEL_FAILED;
                try { done.wait(left); } catch (InterruptedException e) { return FahrdatenStore.DEL_FAILED; }
            }
            return r[0];
        }
    }

    /** v2.15: Aufgabe auf dem Schreib-Thread (Sprit-Zusatzdatensatz in derselben Reihenfolge wie Archiv und Aufbewahrung). */
    static boolean postIo(Runnable r) {
        Handler h = io;
        return h != null && h.post(r);
    }

    /** Index aller Fahrten (neueste zuerst) plus Zustand; ohne Fahrdaten-Inhalte. */
    static String indexJson() {
        sync();
        File d = dir;
        StringBuilder b = new StringBuilder("{\"format\":").append(FORMAT).append(",\"version\":\"").append(BuildInfo.VERSION).append("\",");
        b.append("\"status\":\"").append(esc(status)).append("\",");
        b.append("\"einstellungen\":{\"aufzeichnung\":").append(recordOn).append(",\"gps\":").append(gpsOn)
         .append(",\"tage\":").append(keepDays).append(",\"maxMiB\":").append(MAX_BYTES >> 20).append(",\"maxFahrten\":").append(MAX_TRIPS).append("},");
        String cur, live, open;
        synchronized (lock) { cur = tripId; live = sum == null ? null : liveJson(); open = pending == null ? null : pending.sum.id; }
        b.append("\"aktuell\":").append(cur == null ? "null" : "\"" + cur + "\"").append(',');
        b.append("\"fortsetzbar\":").append(open == null ? "null" : "\"" + open + "\"").append(',');
        if (live != null) b.append("\"aktuellZusammenfassung\":").append(live).append(',');
        b.append("\"fahrten\":[");
        if (d != null) {
            File[] fs = d.listFiles((x, n) -> n.endsWith(FahrdatenStore.CSV) && FahrdatenStore.idOf(n) != null);
            if (fs != null) {
                Arrays.sort(fs, (x, y) -> y.getName().compareTo(x.getName()));
                boolean first = true;
                for (File f : fs) {
                    String id = FahrdatenStore.idOf(f.getName());
                    File js = new File(d, id + FahrdatenStore.JSON);
                    String meta = null;
                    if (js.isFile()) { try { meta = new String(readAll(js), StandardCharsets.UTF_8).trim(); } catch (IOException ignored) {} }
                    if (!first) b.append(',');
                    first = false;
                    b.append("{\"id\":\"").append(id).append("\",\"datei\":\"").append(id).append(".csv.gz\",\"bytes\":").append(f.length())
                     .append(",\"laeuft\":").append(id.equals(cur) || id.equals(open)).append(",\"zusammenfassung\":").append(meta != null && meta.startsWith("{") ? meta : "null").append('}');
                }
            }
        }
        b.append("]}");
        return b.toString();
    }

    private static String liveJson() {
        FahrdatenStore.Summary s = sum;
        long now = SystemClock.elapsedRealtime();
        s.durMs = now - t0E; s.endWall = System.currentTimeMillis();
        s.complete = false; s.endReason = "laeuft";
        return s.json();
    }

    /** Fahrt-ID: JJJJMMTT-hhmmss (bis 2.10) oder JJJJMMTT-hhmmss-xxxx (ab 2.11). */
    static boolean validId(String id) { return FahrdatenStore.validId(id); }

    static String schema() {
        return "k706-fahrdaten v" + FORMAT + " (gzip-CSV aus abgeschlossenen Members, Zeit = ms seit Fahrtbeginn, leeres Feld = unbekannt)\n"
                + S_HEAD + "   CAN 0x41/02 je Messung (~10 Hz): Tempo km/h, Drehzahl U/min\n"
                + M_HEAD + "\n   1 Hz; wandUhr = Geraeteuhr (ms, kann falsch gehen -> E gpsUtc), drehmoment/leistung/beschl = Modellschaetzung,\n"
                + "   limit = Tempolimit-Anzeige (OSM), warnung 1 = Ueberschreitung, licht = 0x24 Byte0 Bit2, tueren = Bits VL VR HL HR Heck Haube (nur gueltige Gruppen),\n"
                + "   tuerenBekannt (v2.11) = Maske der gueltigen Tuerbits (0x1f Seitentueren+Heck aus 41/01, 0x20 Haube aus 0x24),\n"
                + "   gurtFahrer 1 = nicht angelegt, gurtBeifahrer/sitzBeifahrer nur mit Zuordnung (settings global k706_beifahrer),\n"
                + "   lat/lon/hoeheM/kurs leer bei k706_fahrdaten_gps=0\n"
                + E_HEAD + "   41/xx (ausser 41/02), 24, 14, andere Frame-Typen: volle Nutzlast hex bei Aenderung (nur gueltige Pruefsumme);\n"
                + "   mcu22/23/24/28; gpsUtc; luecke = Anzahl wegen Begrenzung (20/s) verworfener Ereignisse, danach letzte Zustaende;\n"
                + "   v2.12: motor an/aus, kombi an/aus, unterbrochen (Update, Daten gesichert), fortgesetzt (Luecke in ms; Zeitachse laeuft\n"
                + "   weiter), ende (Grund;motorAusMs = Fahrtende = Motor aus, ms seit Fahrtbeginn)\n"
                + "Fahrt (v2.12) = Motor an (>= 400 U/min oder >= 3 km/h bei Kombi an) bis Motor aus (Zuendung 5 s aus, 3 min Motor- und\n"
                + "   Fahrzeugstillstand bei Zuendung an, oder 60 s keine CAN-Daten); Update/Prozessende setzt dieselbe Fahrt fort (bis 5 min)\n"
                + "Zusammenfassung <id>.json: km aus dem Kilometerstand erst ab 5 km Differenz, sonst integriert (kmQuelle);\n"
                + "   vollstaendig = Abschluss bestaetigt geschrieben; endeGrund; null = Feld unbekannt;\n"
                + "   v2.12: dauerS/ende bis Motor aus, start/zielLat/Lon (nur mit GPS), unterbrechungen, lueckeS\n";
    }

    // ------------------------------------------------------------------ Hilfen
    static String describe() {
        String s = (recordOn ? status : "aus (k706_fahrdaten=0)") + " · " + trips + " Fahrten · " + (bytesTotal / 1024) + " KB"
                + " · GPS " + (gpsOn ? "an" : "aus") + " · Aufbewahrung " + (MAX_BYTES >> 20) + " MiB/" + MAX_TRIPS + " Fahrten"
                + (keepDays > 0 ? "/" + keepDays + " Tage" : ", ohne Frist");
        long lost = events.droppedTotal, bad = events.invalid;
        if (lost > 0 || bad > 0) s += " · Ereignisse verworfen " + lost + ", ungueltig " + bad;
        String open = pendingId;
        if (open != null) s += " · fortsetzbar: " + open;
        String e = lastError;
        if (e != null) s += " · letzter Fehler: " + e;
        if (lostBytes > 0) s += " · verloren " + (lostBytes / 1024) + " KB";
        return s;
    }

    static StringBuilder num(StringBuilder b, float v, int dec) { return Kombi.num(b, v, dec); }

    static String iso(long ms) { return FahrdatenStore.iso(ms); }

    private static String esc(String s) { return FahrdatenStore.esc(s); }

    static byte[] readAll(File f) throws IOException { return FahrdatenStore.readAll(f); }
}
