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
import java.util.zip.GZIPOutputStream;

/**
 * v2.8 Privates Fahrtenbuch (Chris: "eine Schnittstelle ... um alle Logdaten ... Geschwindigkeitsfahrverhalten, Motor,
 * Zeit aufzeichnen"). Zeichnet je Kombi-Sitzung (Zuendung an bis aus) eine Datei auf – nur auf dem K706, in den privaten
 * App-Daten (/data/user_de/0/local.k706.guard/files/fahrdaten, nur die App selbst und root lesen). Nichts geht ins Netz,
 * nichts ins Repository.
 *
 * Datei <id>.csv.gz (id = Startzeit JJJJMMTT-hhmmss, gzip, alle 10 s synchron geschrieben -> auch eine laufende oder
 * abgebrochene Fahrt ist lesbar) mit drei Zeilenarten, Zeit = ms seit Fahrtbeginn:
 *   S,ms,kmh,rpm                    jede CAN-Messung 0x41/02 (ca. 10 Hz, echte Proben, nie interpolierte Anzeigewerte)
 *   M,ms,...                        1 Hz: Spannung, Temperatur, Tank, km, Drehmoment-Schaetzung, Limit, GPS, Licht, Tueren, Gurte
 *   E,ms,name,wert                  Ereignisse: Rohbit-Aenderungen (41/01, 0x24, 0x14, unbekannte Frames), MCU-Signale, GPS-Uhrzeit
 * Dazu <id>.json mit der Zusammenfassung (Dauer, Strecke, Hoechst-/Schnitttempo, Drehzahl, Tank, Temperatur).
 *
 * Zugriff nur ueber Http (Loopback 127.0.0.1:8706, von aussen per iptables gesperrt; mag kommt per "adb forward" ueber
 * Tailscale) und nur mit dem Schluessel aus files/fahrdaten.key (zufaellig, privat, nie im Code oder Repo).
 *
 * Bewertet wird nichts: keine Punkte, keine Noten. Die Gamification zaehlt nur das einmalige Einrichten ("Logbuch").
 */
final class Fahrdaten {
    static final String TAG = "K706Fahrdaten";
    static final int FORMAT = 1;
    static final long END_STALE_MS = 60_000, END_OFF_MS = 5_000, FLUSH_MS = 10_000;
    static final long MAX_BYTES = 256L << 20;
    static final int MAX_TRIPS = 4000;
    static final String S_HEAD = "#S,ms,kmh,rpm";
    static final String M_HEAD = "#M,ms,wandUhr,spannungV,aussenC,tankL,kmStand,drehmomentNm,leistungKw,beschlMs2,limit,warnung,"
            + "lat,lon,hoeheM,gpsKmh,kurs,satelliten,dimmer,licht,tueren,handbremse,gurtFahrer,gurtBeifahrer,sitzBeifahrer,lenkungGrad,rueckwaerts";
    static final String E_HEAD = "#E,ms,name,wert";

    private static volatile File dir;
    private static volatile Context app;
    private static Handler io;
    private static final Object lock = new Object();
    private static StringBuilder buf = new StringBuilder(32 * 1024);

    // Fahrt (unter lock)
    private static String tripId;
    private static long t0E, t0W, lastG2, offSince, lastFlush, lastS;
    private static Summary sum;
    private static boolean gpsTimeLogged;

    static volatile String status = "startet";
    static volatile long bytesTotal;
    static volatile int trips;

    /** Zusammenfassung einer Fahrt (reine Daten, keine Bewertung). */
    static final class Summary {
        String id; long startWall, endWall, durMs, moveMs; double kmInt; long odo0 = -1, odo1 = -1;
        float vmax = 0, rpmMax = 0, fuel0 = -1, fuel1 = -1, tMin = Float.NaN, tMax = Float.NaN, voltMin = Float.NaN;
        long samples; long pT = 0; float pV = -1; long gpsUtc = 0; boolean complete = true;

        void sample(long t, float kmh, float rpm) {
            samples++;
            if (kmh >= 0) {
                vmax = Math.max(vmax, kmh);
                if (pT != 0 && t > pT && t - pT < 2_000 && pV >= 0) {
                    double h = (t - pT) / 3_600_000.0;
                    kmInt += h * (kmh + pV) / 2;
                    if (kmh > 0.5f || pV > 0.5f) moveMs += t - pT;
                }
                pT = t; pV = kmh;
            }
            if (rpm >= 0) rpmMax = Math.max(rpmMax, rpm);
        }

        String json() {
            StringBuilder b = new StringBuilder("{");
            q(b, "id", id); q(b, "format", FORMAT); q(b, "version", BuildInfo.VERSION);
            q(b, "start", iso(startWall)); q(b, "ende", iso(endWall)); q(b, "startMs", startWall); q(b, "endeMs", endWall);
            q(b, "dauerS", durMs / 1000); q(b, "fahrzeitS", moveMs / 1000);
            q(b, "kmIntegriert", round(kmInt, 3));
            q(b, "kmStandStart", odo0); q(b, "kmStandEnde", odo1);
            q(b, "km", odo0 >= 0 && odo1 >= odo0 && odo1 - odo0 < 2000 ? (double) (odo1 - odo0) : round(kmInt, 1));
            q(b, "vmaxKmh", round(vmax, 1));
            q(b, "vSchnittKmh", moveMs > 0 ? round(kmInt / (moveMs / 3_600_000.0), 1) : 0);
            q(b, "rpmMax", Math.round(rpmMax));
            q(b, "tankStartL", fuel0); q(b, "tankEndeL", fuel1);
            q(b, "aussenMinC", tMin); q(b, "aussenMaxC", tMax); q(b, "spannungMinV", voltMin);
            q(b, "proben", samples); q(b, "gpsUtcStart", gpsUtc); q(b, "vollstaendig", complete);
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }
    }

    // ------------------------------------------------------------------ Start
    static synchronized void init(Context c) {
        if (app != null) return;
        app = c.getApplicationContext();
        HandlerThread t = new HandlerThread("fahrdaten", android.os.Process.THREAD_PRIORITY_BACKGROUND);
        t.start();
        io = new Handler(t.getLooper());
        io.post(() -> {
            try {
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
            if (tripId == null) begin(t);
            if (t <= lastS) return;
            lastS = t;
            sum.sample(t, kmh, rpm);
            buf.append("S,").append(t - t0E).append(',');
            num(buf, kmh, 2).append(',');
            num(buf, rpm, 0).append('\n');
        }
    }

    private static final int[] lastRaw41 = new int[8], lastRaw24 = new int[2];
    private static final SparseArrayInt lastOther = new SparseArrayInt();
    private static int last14 = -1, mcuLast22 = -1, mcuLast23 = -1, mcuLast24 = -1, mcuLast28 = -1;
    private static long evWindow; private static int evCount;

    /** Jeder MCU-Frame: nur Aenderungen der beobachteten Rohbits werden Ereignisse (hoechstens 20 je Sekunde). */
    static void onFrame(byte[] b) {
        if (app == null || b == null || b.length < 2) return;
        int cmd = b[0] & 0xff;
        synchronized (lock) {
            if (cmd == 0x41 && b.length >= 5 && b[1] == 0x2e) {
                int type = b[2] & 0xff, len = b[3] & 0xff;
                if (b.length < 5 + len) return;
                if (type == 0x41 && len >= 1 && (b[4] & 0xff) == 0x01) {
                    if (changed(lastRaw41, b, 4, Math.min(len, 8))) event("41/01", hex(b, 4, len));
                } else if (type == 0x24) {
                    if (changed(lastRaw24, b, 4, Math.min(len, 2))) event("24", hex(b, 4, len));
                } else if (type == 0x14 && len >= 1) {
                    int v = b[4] & 0xff;
                    if (v != last14) { last14 = v; event("14", Integer.toHexString(v)); }
                } else if (type != 0x41 && type != 0x26 && type != 0x16 && type != 0x30 && type != 0x20) {
                    int h = 0;
                    for (int i = 0; i < len; i++) h = h * 31 + (b[4 + i] & 0xff);
                    int key = type << 8 | Math.min(len, 255);
                    if (lastOther.get(key, Integer.MIN_VALUE) != h) { lastOther.put(key, h); event(String.format(Locale.ROOT, "%02x", type), hex(b, 4, len)); }
                } else if (type == 0x41 && len >= 2 && (b[4] & 0xff) == 0x03) {
                    int v = b[5] & 0xff, k = 0x4103 << 8;
                    if (lastOther.get(k, -1) != v) { lastOther.put(k, v); event("41/03", hex(b, 4, len)); }
                }
            } else if (cmd == 0x22 && (b[1] & 0xff) != mcuLast22) { mcuLast22 = b[1] & 0xff; event("mcu22", Integer.toString(mcuLast22)); }
            else if (cmd == 0x23 && (b[1] & 0xff) != mcuLast23) { mcuLast23 = b[1] & 0xff; event("mcu23", Integer.toString(mcuLast23)); }
            else if (cmd == 0x24 && (b[1] & 0xff) != mcuLast24) { mcuLast24 = b[1] & 0xff; event("mcu24", Integer.toString(mcuLast24)); }
            else if (cmd == 0x28 && (b[1] & 0xff) != mcuLast28) { mcuLast28 = b[1] & 0xff; event("mcu28", Integer.toString(mcuLast28)); }
        }
    }

    private static boolean changed(int[] last, byte[] b, int off, int n) {
        boolean ch = false;
        for (int i = 0; i < last.length; i++) {
            int v = i < n ? b[off + i] & 0xff : -1;
            if (last[i] != v + 1) { last[i] = v + 1; ch = true; }
        }
        return ch;
    }

    private static void event(String name, String value) {
        if (tripId == null) return;
        long now = SystemClock.elapsedRealtime();
        if (now - evWindow >= 1000) { evWindow = now; evCount = 0; }
        if (++evCount > 20) return;
        buf.append("E,").append(now - t0E).append(',').append(name).append(',').append(value).append('\n');
    }

    /** 1 Hz aus dem Car-Takt: Messzeile, Fahrtende, periodisches Schreiben. */
    static void tick() {
        if (app == null) return;
        long now = SystemClock.elapsedRealtime();
        synchronized (lock) {
            if (tripId == null) return;
            boolean off = offSince != 0 && now - offSince >= END_OFF_MS;
            if (off || now - lastG2 >= END_STALE_MS) { finish(now, off ? "Kombi aus" : "keine CAN-Daten"); return; }
            mrow(now);
            if (now - lastFlush >= FLUSH_MS || buf.length() > 48 * 1024) flush(now, null);
        }
    }

    private static void begin(long t) {
        t0E = t; t0W = System.currentTimeMillis(); lastFlush = t; lastS = 0; gpsTimeLogged = false;
        tripId = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date(t0W));
        sum = new Summary(); sum.id = tripId; sum.startWall = t0W;
        Arrays.fill(lastRaw41, 0); Arrays.fill(lastRaw24, 0); last14 = -1; lastOther.clear();
        buf.setLength(0);
        buf.append("# k706-fahrdaten v").append(FORMAT).append(";start=").append(iso(t0W)).append(";version=").append(BuildInfo.VERSION)
           .append(";zeit=ms seit Fahrtbeginn;leer=unbekannt\n");
        buf.append(S_HEAD).append('\n').append(M_HEAD).append('\n').append(E_HEAD).append('\n');
        status = "zeichnet auf: " + tripId;
    }

    private static void mrow(long now) {
        StringBuilder b = buf;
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
        if (gps && !Double.isNaN(Car.gpsLat) && !Double.isNaN(Car.gpsLon)) b.append(String.format(Locale.ROOT, "%.5f,%.5f", Car.gpsLat, Car.gpsLon));
        else b.append(',');
        b.append(',');
        num(b, gps && !Double.isNaN(Car.gpsAlt) ? (float) Car.gpsAlt : Float.NaN, 0).append(',');
        num(b, gps && Car.gpsSpeed >= 0 ? Car.gpsSpeed : Float.NaN, 1).append(',');
        num(b, gps && Car.gpsBearing >= 0 ? Car.gpsBearing : Float.NaN, 0).append(',');
        b.append(Car.satsUsed).append(',');
        int dim = Car.dimmerNow(), li = Car.lightsNow();
        if (dim >= 0) b.append(dim); b.append(',');
        if (li >= 0) b.append(li); b.append(',');
        if (Car.doorsFresh()) b.append(Car.doors & 0x3f); b.append(',');
        if (Car.g1()) b.append(Car.handbrake ? 1 : 0); b.append(',');
        if (Car.g1()) b.append(Car.belt ? 1 : 0); b.append(',');
        int pb = Car.passengerBelt(), ps = Car.passengerSeat();
        if (pb >= 0) b.append(pb); b.append(',');
        if (ps >= 0) b.append(ps); b.append(',');
        num(b, Car.fresh(Car.lastSteer, 3_000) ? Car.steerDeg : Float.NaN, 1).append(',');
        if (Car.mcuReverse >= 0) b.append(Car.mcuReverse);
        b.append('\n');
        if (!gpsTimeLogged && Car.gpsUtc > 0 && gps) {    // echte Uhrzeit (GPS) einmal je Fahrt, die Geraeteuhr kann falsch gehen
            gpsTimeLogged = true; sum.gpsUtc = Car.gpsUtc - (now - Car.fixTime);
            b.append("E,").append(now - t0E).append(",gpsUtc,").append(sum.gpsUtc).append('\n');
        }
    }

    private static void finish(long now, String why) {
        sum.endWall = System.currentTimeMillis();
        sum.durMs = now - t0E;
        buf.append("E,").append(now - t0E).append(",ende,").append(why).append('\n');
        String js = sum.json();
        boolean logbook = sum.durMs >= 60_000 && sum.samples >= 100;
        flush(now, js);
        status = "bereit (letzte Fahrt " + tripId + ")";
        tripId = null; sum = null; offSince = 0;
        if (logbook) Garage.unlock(app, Garage.MS_LOGBOOK);
    }

    /** Puffer an den Schreib-Thread geben; closeJson != null beendet die Datei. */
    private static void flush(long now, String closeJson) {
        lastFlush = now;
        final String id = tripId, text = buf.toString();
        buf = new StringBuilder(32 * 1024);
        if (io != null) io.post(() -> write(id, text, closeJson));
    }

    // ------------------------------------------------------------------ Schreiben (eigener Thread)
    private static String outId;
    private static OutputStream out;

    private static void write(String id, String text, String closeJson) {
        File d = dir;
        if (d == null || id == null) return;
        try {
            if (!id.equals(outId)) {
                closeOut();
                out = new GZIPOutputStream(new FileOutputStream(new File(d, id + ".csv.gz"), true), 16 * 1024, true);
                outId = id;
            }
            out.write(text.getBytes(StandardCharsets.UTF_8));
            out.flush();                                       // SYNC_FLUSH: lesbar bis hierher
            if (closeJson != null) {
                closeOut();
                writeAtomic(new File(d, id + ".json"), closeJson);
                retention(d);
            }
        } catch (IOException e) {
            Log.w(TAG, "write", e);
            status = "Schreibfehler: " + e.getMessage();
            closeOut();
        }
    }

    private static void closeOut() {
        if (out != null) { try { out.close(); } catch (IOException ignored) {} }
        out = null; outId = null;
    }

    /** Laufende Fahrt sofort schreiben (Http liest danach die Datei). Blockiert hoechstens 3 s. */
    static void sync() {
        if (io == null) return;
        synchronized (lock) { if (tripId != null && buf.length() > 0) flush(SystemClock.elapsedRealtime(), null); }
        final Object done = new Object();
        final boolean[] ok = {false};
        io.post(() -> { synchronized (done) { ok[0] = true; done.notifyAll(); } });
        synchronized (done) {
            long end = SystemClock.uptimeMillis() + 3_000;
            while (!ok[0]) { long w = end - SystemClock.uptimeMillis(); if (w <= 0) break; try { done.wait(w); } catch (InterruptedException e) { break; } }
        }
    }

    /** Nach einem Prozessende: Dateien ohne Zusammenfassung erhalten eine als unvollstaendig markierte. */
    private static void recover(File d) {
        File[] fs = d.listFiles();
        if (fs == null) return;
        for (File f : fs) {
            String n = f.getName();
            if (!n.endsWith(".csv.gz")) continue;
            String id = n.substring(0, n.length() - 7);
            File js = new File(d, id + ".json");
            if (js.exists() || !id.matches("\\d{8}-\\d{6}")) continue;
            Summary s = new Summary(); s.id = id; s.complete = false;
            try { s.startWall = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).parse(id).getTime(); } catch (Exception ignored) {}
            s.endWall = f.lastModified();
            try { writeAtomic(js, s.json()); } catch (IOException e) { Log.w(TAG, "recover", e); }
        }
    }

    /** Hoechstens MAX_BYTES und MAX_TRIPS; die aeltesten Fahrten (csv.gz + json) gehen zuerst. */
    static void retention(File d) {
        File[] fs = d.listFiles((x, n) -> n.matches("\\d{8}-\\d{6}\\.(csv\\.gz|json)"));
        if (fs == null) return;
        Arrays.sort(fs, (a, b) -> a.getName().compareTo(b.getName()));
        long total = 0; int n = 0;
        for (File f : fs) { total += f.length(); if (f.getName().endsWith(".csv.gz")) n++; }
        for (File f : fs) {
            if (total <= MAX_BYTES && n <= MAX_TRIPS) break;
            String id = f.getName().substring(0, 15);
            if (id.equals(outId) || id.equals(tripId)) continue;
            total -= f.length();
            if (f.getName().endsWith(".csv.gz")) n--;
            if (!f.delete()) Log.w(TAG, "loeschen " + f);
        }
        bytesTotal = total; trips = n;
    }

    // ------------------------------------------------------------------ Lesen (Http-Thread)
    static File dir() { return dir; }

    /** Index aller Fahrten (neueste zuerst) plus Zustand; ohne Fahrdaten-Inhalte. */
    static String indexJson() {
        sync();
        File d = dir;
        StringBuilder b = new StringBuilder("{\"format\":").append(FORMAT).append(",\"version\":\"").append(BuildInfo.VERSION).append("\",");
        b.append("\"status\":\"").append(esc(status)).append("\",");
        String cur; String live;
        synchronized (lock) { cur = tripId; live = sum == null ? null : liveJson(); }
        b.append("\"aktuell\":").append(cur == null ? "null" : "\"" + cur + "\"").append(',');
        if (live != null) b.append("\"aktuellZusammenfassung\":").append(live).append(',');
        b.append("\"fahrten\":[");
        if (d != null) {
            File[] fs = d.listFiles((x, n) -> n.matches("\\d{8}-\\d{6}\\.csv\\.gz"));
            if (fs != null) {
                Arrays.sort(fs, (x, y) -> y.getName().compareTo(x.getName()));
                boolean first = true;
                for (File f : fs) {
                    String id = f.getName().substring(0, 15);
                    File js = new File(d, id + ".json");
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
        Summary s = sum;
        long now = SystemClock.elapsedRealtime();
        s.durMs = now - t0E; s.endWall = System.currentTimeMillis();
        String j = s.json();
        return j;
    }

    static boolean validId(String id) { return id != null && id.matches("\\d{8}-\\d{6}"); }

    static String schema() {
        return "k706-fahrdaten v" + FORMAT + " (gzip-CSV, Zeit = ms seit Fahrtbeginn, leeres Feld = unbekannt)\n"
                + S_HEAD + "   CAN 0x41/02 je Messung (~10 Hz): Tempo km/h, Drehzahl U/min\n"
                + M_HEAD + "\n   1 Hz; wandUhr = Geraeteuhr (ms, kann falsch gehen -> E gpsUtc), drehmoment/leistung/beschl = Modellschaetzung,\n"
                + "   limit = Tempolimit-Anzeige (OSM), warnung 1 = Ueberschreitung, licht = 0x24 Byte0 Bit2, tueren = Bits VL VR HL HR Heck Haube,\n"
                + "   gurtFahrer 1 = nicht angelegt, gurtBeifahrer/sitzBeifahrer nur mit Zuordnung (settings global k706_beifahrer)\n"
                + E_HEAD + "   41/01, 24, 14, 41/03, andere Frame-Typen: Rohbytes hex bei Aenderung; mcu22/23/24/28; gpsUtc; ende\n";
    }

    // ------------------------------------------------------------------ Hilfen
    static String describe() { return status + " · " + trips + " Fahrten · " + (bytesTotal / 1024) + " KB"; }

    static StringBuilder num(StringBuilder b, float v, int dec) { return Kombi.num(b, v, dec); }

    private static String hex(byte[] b, int off, int n) {
        StringBuilder s = new StringBuilder(n * 2);
        for (int i = 0; i < n && off + i < b.length; i++) s.append(Character.forDigit((b[off + i] >> 4) & 15, 16)).append(Character.forDigit(b[off + i] & 15, 16));
        return s.toString();
    }

    static String iso(long ms) {
        if (ms <= 0) return "";
        SimpleDateFormat f = new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.ROOT);
        return f.format(new Date(ms));
    }

    private static double round(double v, int dec) { double m = Math.pow(10, dec); return Math.round(v * m) / m; }

    private static void q(StringBuilder b, String k, Object v) {
        b.append('"').append(k).append("\":");
        if (v instanceof String) b.append('"').append(esc((String) v)).append('"');
        else if (v instanceof Float && (((Float) v).isNaN() || ((Float) v) < -1e8f)) b.append("null");
        else if (v instanceof Float && ((Float) v) == -1f) b.append("null");
        else b.append(v);
        b.append(',');
    }

    private static String esc(String s) { return s.replace("\\", "\\\\").replace("\"", "\\\""); }

    static byte[] readAll(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f)) {
            ByteArrayOutputStream o = new ByteArrayOutputStream((int) Math.min(f.length(), 1 << 20));
            byte[] b = new byte[8192]; int n;
            while ((n = in.read(b)) > 0) o.write(b, 0, n);
            return o.toByteArray();
        }
    }

    private static void writeAtomic(File f, String s) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(s.getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
        if (!tmp.renameTo(f)) throw new IOException("rename " + f);
    }

    /** Kleine int->int-Tabelle ohne Boxing (Android SparseIntArray ist im Host-Test nicht vorhanden). */
    static final class SparseArrayInt {
        private int[] k = new int[16], v = new int[16]; private int n;
        int get(int key, int def) { for (int i = 0; i < n; i++) if (k[i] == key) return v[i]; return def; }
        void put(int key, int val) {
            for (int i = 0; i < n; i++) if (k[i] == key) { v[i] = val; return; }
            if (n == 64) return;                               // begrenzt (unbekannte Frame-Typen)
            if (n == k.length) { k = Arrays.copyOf(k, n * 2); v = Arrays.copyOf(v, n * 2); }
            k[n] = key; v[n] = val; n++;
        }
        void clear() { n = 0; }
    }
}
