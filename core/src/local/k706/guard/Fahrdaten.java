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
 * Zeit aufzeichnen"). Zeichnet je Kombi-Sitzung (Zuendung an bis aus) eine Datei auf – nur auf dem K706, in den privaten
 * App-Daten (/data/user_de/0/local.k706.guard/files/fahrdaten, nur die App selbst und root lesen). Nichts geht ins Netz,
 * nichts ins Repository.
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
    static final long END_STALE_MS = 60_000, END_OFF_MS = 5_000, FLUSH_MS = 10_000;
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
    private static String tripId;
    private static long t0E, t0W, lastG2, offSince, lastFlush, lastS, beginFailAt, holdUntil;
    private static FahrdatenStore.Summary sum;
    private static boolean gpsTimeLogged;
    private static final FahrdatenEvents events = new FahrdatenEvents();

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
                recover(d);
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
            if (Car.kombiOff) { if (offSince == 0) offSince = t; return; }
            offSince = 0;
            lastG2 = t;
            if (tripId == null && !begin(t)) return;
            if (t <= lastS) return;
            lastS = t;
            sum.sample(t, kmh, rpm);
            buf.append("S,").append(t - t0E).append(',');
            num(buf, kmh, 2).append(',');
            num(buf, rpm, 0).append('\n');
        }
    }

    /** Jeder MCU-Frame: nur Aenderungen validierter Rohdaten werden Ereignisse (hoechstens 20 je Sekunde, Luecken markiert). */
    static void onFrame(byte[] b) {
        if (app == null || b == null || b.length < 2) return;
        synchronized (lock) {
            if (tripId == null) return;
            events.onFrame(SystemClock.elapsedRealtime(), t0E, b, buf);
        }
    }

    /** 1 Hz aus dem Car-Takt: Messzeile, Fahrtende, periodisches Schreiben. */
    static void tick() {
        if (app == null) return;
        readSettings(false);
        long now = SystemClock.elapsedRealtime();
        synchronized (lock) {
            if (tripId == null) return;
            if (!recordOn) { finish(now, "Aufzeichnung ausgeschaltet"); return; }
            boolean off = offSince != 0 && now - offSince >= END_OFF_MS;
            if (off || now - lastG2 >= END_STALE_MS) { finish(now, off ? "Kombi aus" : "keine CAN-Daten"); return; }
            mrow(now);
            if (now - lastFlush >= FLUSH_MS || buf.length() > 48 * 1024) flush(now, null);
        }
    }

    /** Neue Fahrt: ID und Datei exklusiv anlegen. false = (noch) keine Aufzeichnung. */
    private static boolean begin(long t) {
        File d = dir;
        if (d == null || !recordOn || t < holdUntil) return false;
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
           .append(";zeit=ms seit Fahrtbeginn;leer=unbekannt").append(gpsOn ? "" : ";gps=aus").append('\n');
        buf.append(S_HEAD).append('\n').append(M_HEAD).append('\n').append(E_HEAD).append('\n');
        status = "zeichnet auf: " + tripId;
        return true;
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
        if (pos && !Double.isNaN(Car.gpsLat) && !Double.isNaN(Car.gpsLon)) b.append(String.format(Locale.ROOT, "%.5f,%.5f", Car.gpsLat, Car.gpsLon));
        else b.append(',');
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

    private static void finish(long now, String why) {
        sum.endWall = System.currentTimeMillis();
        sum.durMs = now - t0E;
        sum.endReason = why;
        if (!gpsOn) sum.gps = false;
        events.drain(now, t0E, buf);                              // verworfene Zustaende noch nachliefern
        buf.append("E,").append(now - t0E).append(",ende,").append(why).append('\n');
        boolean logbook = sum.durMs >= 60_000 && sum.samples >= 100;
        flush(now, sum);
        status = "bereit (letzte Fahrt " + tripId + ")";
        tripId = null; sum = null; offSince = 0;
        if (logbook) Garage.unlock(app, Garage.MS_LOGBOOK);
    }

    /** Puffer an den Schreib-Thread geben; close != null beendet die Datei (Zusammenfassung erst nach bestaetigtem Schreiben). */
    private static void flush(long now, FahrdatenStore.Summary close) {
        lastFlush = now;
        final String id = tripId, text = buf.toString();
        buf = new StringBuilder(32 * 1024);
        if (io != null) io.post(() -> write(id, text, close));
    }

    // ------------------------------------------------------------------ Schreiben (eigener Thread)
    static final int MAX_PENDING = 512 * 1024;
    private static String pendingId, errTrip, closedId;
    private static byte[] pendingData;
    private static volatile boolean closedOk;

    private static void write(String id, String text, FahrdatenStore.Summary close) {
        File d = dir;
        if (d == null || id == null) return;
        byte[] data = text.getBytes(StandardCharsets.UTF_8);
        if (pendingData != null) {
            if (id.equals(pendingId)) {                         // Wiederholung nach Schreibfehler
                byte[] all = Arrays.copyOf(pendingData, pendingData.length + data.length);
                System.arraycopy(data, 0, all, pendingData.length, data.length);
                data = all;
            } else lostBytes += pendingData.length;
            pendingData = null; pendingId = null;
        }
        if (data.length > 0) {
            try {
                FahrdatenStore.appendMember(new File(d, id + FahrdatenStore.CSV), data);
            } catch (IOException e) {
                Log.w(TAG, "write", e);
                errTrip = id;
                lastError = "Schreiben: " + e.getMessage();
                status = "Schreibfehler: " + e.getMessage();
                if (data.length <= MAX_PENDING) { pendingData = data; pendingId = id; } else lostBytes += data.length;
            }
        }
        if (close == null) return;
        boolean ok = pendingData == null && !id.equals(errTrip);
        if (pendingData != null) { lostBytes += pendingData.length; pendingData = null; pendingId = null; }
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
        closedId = id; closedOk = ok;
        retention(d);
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
     * v2.11 (Gegencheck 02): vor der Selbst-Installation die laufende Fahrt geordnet abschliessen – Puffer schreiben, letztes
     * Gzip-Member abschliessen und synchronisieren, Zusammenfassung mit endeGrund "unterbrochen: <why>" schreiben.
     * Blockiert hoechstens ca. 3 s, wirft nie und schiebt die Installation NICHT auf (der Aufrufer installiert danach in
     * jedem Fall). Danach beginnt 120 s lang keine neue Fahrt (der Prozess wird ersetzt); resumeAfterUpdate() hebt das auf,
     * falls die Installation scheitert. Nach dem Neustart beginnt bei weiterer Fahrt einfach eine neue Fahrt.
     * @return true, wenn keine Fahrt lief oder ihr Abschluss bestaetigt geschrieben wurde.
     */
    static boolean finishForUpdate(String why) {
        try {
            if (app == null || io == null) return true;
            String id;
            synchronized (lock) {
                long now = SystemClock.elapsedRealtime();
                holdUntil = now + 120_000;
                id = tripId;
                if (id != null) finish(now, "unterbrochen: " + (why == null ? "Update" : why));
            }
            if (!waitIo(3_000)) return false;
            return id == null || (id.equals(closedId) && closedOk);
        } catch (Throwable e) {
            Log.w(TAG, "finishForUpdate", e);
            return false;
        }
    }

    /** Installation gescheitert: Aufzeichnung sofort wieder erlauben. */
    static void resumeAfterUpdate() { synchronized (lock) { holdUntil = 0; } }

    /**
     * Nach einem Prozessende: Archive ohne Zusammenfassung (oder bis 2.10 als unvollstaendig markierte, nie reparierte) pruefen,
     * defekten Rest abschneiden, lesbare Zeilen retten und eine als unvollstaendig markierte Zusammenfassung schreiben.
     */
    private static void recover(File d) {
        File[] fs = d.listFiles();
        if (fs == null) return;
        for (File f : fs) {
            String n = f.getName();
            if (!n.endsWith(FahrdatenStore.CSV)) continue;
            String id = FahrdatenStore.idOf(n);
            if (id == null) continue;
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
        synchronized (lock) { if (tripId != null) protect.add(tripId); }
        if (pendingId != null) protect.add(pendingId);
        int days = keepDays;
        FahrdatenStore.Bilanz r = FahrdatenStore.retention(d, MAX_BYTES, MAX_TRIPS, days > 0 ? days * 86_400_000L : 0, System.currentTimeMillis(), protect);
        if (r.deleteFailed > 0) lastError = r.deleteFailed + " Fahrt(en) nicht loeschbar";
        bytesTotal = r.bytes; trips = r.trips;
    }

    // ------------------------------------------------------------------ Lesen (Http-Thread)
    static File dir() { return dir; }

    /** Index aller Fahrten (neueste zuerst) plus Zustand; ohne Fahrdaten-Inhalte. */
    static String indexJson() {
        sync();
        File d = dir;
        StringBuilder b = new StringBuilder("{\"format\":").append(FORMAT).append(",\"version\":\"").append(BuildInfo.VERSION).append("\",");
        b.append("\"status\":\"").append(esc(status)).append("\",");
        b.append("\"einstellungen\":{\"aufzeichnung\":").append(recordOn).append(",\"gps\":").append(gpsOn)
         .append(",\"tage\":").append(keepDays).append(",\"maxMiB\":").append(MAX_BYTES >> 20).append(",\"maxFahrten\":").append(MAX_TRIPS).append("},");
        String cur; String live;
        synchronized (lock) { cur = tripId; live = sum == null ? null : liveJson(); }
        b.append("\"aktuell\":").append(cur == null ? "null" : "\"" + cur + "\"").append(',');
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
                     .append(",\"laeuft\":").append(id.equals(cur)).append(",\"zusammenfassung\":").append(meta != null && meta.startsWith("{") ? meta : "null").append('}');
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
                + "   mcu22/23/24/28; gpsUtc; luecke = Anzahl wegen Begrenzung (20/s) verworfener Ereignisse, danach letzte Zustaende; ende\n"
                + "Zusammenfassung <id>.json: km aus dem Kilometerstand erst ab 5 km Differenz, sonst integriert (kmQuelle);\n"
                + "   vollstaendig = Abschluss bestaetigt geschrieben; endeGrund; null = Feld unbekannt\n";
    }

    // ------------------------------------------------------------------ Hilfen
    static String describe() {
        String s = (recordOn ? status : "aus (k706_fahrdaten=0)") + " · " + trips + " Fahrten · " + (bytesTotal / 1024) + " KB"
                + " · GPS " + (gpsOn ? "an" : "aus") + " · Aufbewahrung " + (MAX_BYTES >> 20) + " MiB/" + MAX_TRIPS + " Fahrten"
                + (keepDays > 0 ? "/" + keepDays + " Tage" : ", ohne Frist");
        long lost = events.droppedTotal, bad = events.invalid;
        if (lost > 0 || bad > 0) s += " · Ereignisse verworfen " + lost + ", ungueltig " + bad;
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
