package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.*;
import java.util.zip.CRC32;
import java.util.zip.DataFormatException;
import java.util.zip.GZIPOutputStream;
import java.util.zip.Inflater;

/**
 * v2.11 (Gegencheck 09): Dateien des Fahrtenbuchs – reine Java-Logik ohne Android, auf dem Host getestet (FahrdatenTest).
 *
 *  - Fahrt-ID: Startzeit JJJJMMTT-hhmmss plus 4 Hex-Zeichen Zufall, exklusiv angelegt (createNewFile = O_EXCL). Zwei Starts in
 *    derselben lokalen Sekunde (Uhr zurueckgesetzt, Zeitumstellung) ergeben zwei getrennte Paare. Alte IDs ohne Zusatz
 *    (bis 2.10) bleiben lesbar.
 *  - Archiv: jede Schreibrunde ist ein ABGESCHLOSSENES Gzip-Member (Header, Daten, CRC, Laenge), danach fsync. Verkettete
 *    Members sind gueltiges Gzip (zcat, GZIPInputStream). Ein Abbruch kann nur das letzte Member beschaedigen; ein
 *    fehlgeschlagenes Schreiben wird sofort auf die vorige Laenge zurueckgeschnitten.
 *  - Recovery: Members einzeln pruefen (CRC, Laenge), defekten Rest abschneiden, lesbare Zeilen daraus als neues Member
 *    retten. Auch die bis 2.10 mit SYNC_FLUSH ohne Abschluss geschriebenen Dateien werden so repariert.
 *  - Aufbewahrung: Paare (csv.gz + json) nach Fahrt-ID gemeinsam loeschen; Bilanz nur fuer erfolgreich geloeschte Fahrten;
 *    verwaiste JSON-/Temp-Dateien bereinigen; optional zeitliche Frist.
 */
final class FahrdatenStore {
    static final String ID_RE = "\\d{8}-\\d{6}(-[0-9a-f]{4})?";
    static final String CSV = ".csv.gz", JSON = ".json";
    static final int FORMAT = 1;

    static boolean validId(String id) { return id != null && id.matches(ID_RE); }

    /** Fahrt-ID aus einem Dateinamen (<id>.csv.gz oder <id>.json), sonst null. */
    static String idOf(String name) {
        String id = name.endsWith(CSV) ? name.substring(0, name.length() - CSV.length())
                : name.endsWith(JSON) ? name.substring(0, name.length() - JSON.length()) : null;
        return validId(id) ? id : null;
    }

    /** Startzeit (Geraeteuhr) aus der ID, -1 wenn nicht lesbar. */
    static long idTime(String id) {
        try { return new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).parse(id.substring(0, 15)).getTime(); }
        catch (Exception e) { return -1; }
    }

    /** Neue Fahrt-ID und exklusiv angelegte (leere) Archivdatei. */
    static String newTrip(File d, long wallMs, Random rnd) throws IOException {
        String base = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date(wallMs));
        for (int i = 0; i < 64; i++) {
            String id = base + "-" + String.format(Locale.ROOT, "%04x", rnd.nextInt(0x10000));
            if (new File(d, id + JSON).exists()) continue;
            if (new File(d, id + CSV).createNewFile()) return id;
        }
        throw new IOException("keine freie Fahrt-ID");
    }

    /** Nur fuer Tests: Ausgabestrom umhuellen (Schreibfehler simulieren). */
    static volatile Wrap testWrap;
    interface Wrap { OutputStream wrap(OutputStream o); }

    /**
     * Haengt data als abgeschlossenes Gzip-Member an und synchronisiert. Bei jedem Fehler wird die Datei auf die vorige
     * Laenge zurueckgeschnitten und die Ausnahme weitergegeben (kein halbes Member bleibt stehen).
     */
    static void appendMember(File f, byte[] data) throws IOException {
        long before = f.isFile() ? f.length() : 0;
        FileOutputStream fo = new FileOutputStream(f, true);
        boolean ok = false;
        try {
            Wrap w = testWrap;
            OutputStream o = w == null ? fo : w.wrap(fo);
            GZIPOutputStream gz = new GZIPOutputStream(new NoClose(o), 16 * 1024);
            gz.write(data);
            gz.finish();
            gz.flush();
            fo.getFD().sync();
            fo.close();
            ok = true;
        } finally {
            if (!ok) {
                try { fo.close(); } catch (IOException ignored) {}
                truncate(f, before);
            }
        }
    }

    private static final class NoClose extends FilterOutputStream {
        NoClose(OutputStream o) { super(o); }
        @Override public void write(byte[] b, int off, int len) throws IOException { out.write(b, off, len); }
        @Override public void close() throws IOException { flush(); }
    }

    static void truncate(File f, long len) {
        try (RandomAccessFile r = new RandomAccessFile(f, "rw")) { if (r.length() > len) r.setLength(len); }
        catch (IOException ignored) {}
    }

    // ------------------------------------------------------------------ Pruefen und reparieren
    /** Ergebnis einer Archivpruefung. */
    static final class Scan {
        int members; long goodEnd, length; boolean tailBad; byte[] salvaged = new byte[0]; long plainBytes;
    }

    static Scan scan(File f) throws IOException {
        byte[] a = readAll(f);
        Scan s = new Scan();
        s.length = a.length;
        int p = 0;
        while (p < a.length) {
            int start = p;
            try {
                long[] plain = new long[1];
                p = member(a, p, null, plain);
                s.members++; s.goodEnd = p; s.plainBytes += plain[0];
            } catch (IOException e) {
                s.tailBad = true;
                s.salvaged = salvage(a, start);
                break;
            }
        }
        return s;
    }

    /** Ergebnis einer Reparatur (fuer die Zusammenfassung). */
    static final class Repair { boolean changed; long cutBytes; int salvagedBytes; boolean empty; }

    /** Defekten Rest abschneiden, lesbare ganze Zeilen daraus als abgeschlossenes Member anhaengen. */
    static Repair repair(File f) throws IOException {
        Scan s = scan(f);
        Repair r = new Repair();
        if (!s.tailBad) { r.empty = s.plainBytes == 0; return r; }
        r.changed = true;
        r.cutBytes = s.length - s.goodEnd;
        truncate(f, s.goodEnd);
        if (s.salvaged.length > 0) { appendMember(f, s.salvaged); r.salvagedBytes = s.salvaged.length; }
        r.empty = s.plainBytes == 0 && s.salvaged.length == 0;
        return r;
    }

    /** Ein vollstaendiges Member ab p pruefen (CRC32 und Laenge); @return Position hinter dem Member. */
    static int member(byte[] a, int p, OutputStream out, long[] plain) throws IOException {
        try {
            if (a.length - p < 18) throw new EOFException("Member zu kurz");
            if ((a[p] & 0xff) != 0x1f || (a[p + 1] & 0xff) != 0x8b || a[p + 2] != 8) throw new IOException("kein Gzip");
            int q = header(a, p);
            Inflater inf = new Inflater(true);
            try {
                inf.setInput(a, q, a.length - q);
                CRC32 crc = new CRC32();
                byte[] buf = new byte[16 * 1024];
                long total = 0;
                while (!inf.finished()) {
                    int n = inf.inflate(buf);
                    if (n == 0 && (inf.needsInput() || inf.needsDictionary())) throw new EOFException("Member abgeschnitten");
                    crc.update(buf, 0, n);
                    total += n;
                    if (out != null) out.write(buf, 0, n);
                }
                int end = q + (int) inf.getBytesRead();
                if (a.length - end < 8) throw new EOFException("Abschluss fehlt");
                if (le32(a, end) != crc.getValue() || le32(a, end + 4) != (total & 0xffffffffL)) throw new IOException("Pruefsumme");
                if (plain != null) plain[0] = total;
                return end + 8;
            } finally { inf.end(); }
        } catch (DataFormatException | ArrayIndexOutOfBoundsException e) {
            throw new IOException("defekt: " + e.getMessage());
        }
    }

    private static int header(byte[] a, int p) {
        int flg = a[p + 3] & 0xff, q = p + 10;
        if ((flg & 4) != 0) q += 2 + ((a[q] & 0xff) | (a[q + 1] & 0xff) << 8);
        if ((flg & 8) != 0) { while (a[q] != 0) q++; q++; }
        if ((flg & 16) != 0) { while (a[q] != 0) q++; q++; }
        if ((flg & 2) != 0) q += 2;
        if (q > a.length) throw new ArrayIndexOutOfBoundsException(q);
        return q;
    }

    private static long le32(byte[] a, int i) {
        return ((a[i] & 0xffL) | (a[i + 1] & 0xffL) << 8 | (a[i + 2] & 0xffL) << 16 | (a[i + 3] & 0xffL) << 24);
    }

    /** So viel wie moeglich aus einem defekten Member entpacken, auf die letzte ganze Zeile gekuerzt. */
    static byte[] salvage(byte[] a, int p) {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try {
            if (a.length - p < 10 || (a[p] & 0xff) != 0x1f || (a[p + 1] & 0xff) != 0x8b) return new byte[0];
            int q = header(a, p);
            Inflater inf = new Inflater(true);
            try {
                inf.setInput(a, q, a.length - q);
                byte[] buf = new byte[16 * 1024];
                while (!inf.finished()) {
                    int n = inf.inflate(buf);
                    if (n == 0) break;
                    o.write(buf, 0, n);
                }
            } catch (DataFormatException ignored) {
            } finally { inf.end(); }
        } catch (RuntimeException ignored) {}
        byte[] b = o.toByteArray();
        int n = b.length;
        while (n > 0 && b[n - 1] != '\n') n--;
        return Arrays.copyOf(b, n);
    }

    // ------------------------------------------------------------------ Aufbewahrung
    /** v2.15: Fahrt-ID eines zur Fahrt gehoerenden Dateinamens (csv.gz, json, Sprit-Zusatzdatensatz <id>.sprit.json). */
    static String pairId(String name) {
        if (name.endsWith(".sprit.json")) { String id = name.substring(0, name.length() - 11); return validId(id) ? id : null; }
        return idOf(name);
    }

    static final class Bilanz { long bytes; int trips; int deleted; int deleteFailed; int orphans; }

    static final String DEL_OK = "geloescht", DEL_RUNNING = "laeuft", DEL_MISSING = "fehlt", DEL_FAILED = "fehler", DEL_INVALID = "ungueltig";

    /**
     * v2.16 Eine Fahrt auf Wunsch loeschen: alle Dateien derselben ID (csv.gz, json, sprit.json), nichts sonst. Laufende
     * oder fortsetzbare Fahrt (protect) nie. Archiv zuletzt, damit ein Abbruch keine Zusammenfassung ohne Archiv hinterlaesst,
     * die wie eine Fahrt aussieht (verwaiste Reste raeumt retention).
     */
    static String deletePair(File d, String id, Collection<String> protect) {
        if (d == null || !validId(id)) return DEL_INVALID;
        if (protect != null && protect.contains(id)) return DEL_RUNNING;
        File[] fs = d.listFiles();
        if (fs == null) return DEL_FAILED;
        List<File> mine = new ArrayList<>();
        File csv = null;
        for (File f : fs) {
            if (!id.equals(pairId(f.getName()))) continue;
            if (f.getName().endsWith(CSV)) csv = f; else mine.add(f);
        }
        if (csv == null && mine.isEmpty()) return DEL_MISSING;
        boolean ok = true;
        for (File f : mine) ok &= !f.exists() || f.delete();
        if (csv != null) ok &= !csv.exists() || csv.delete();
        return ok ? DEL_OK : DEL_FAILED;
    }

    /**
     * Haelt hoechstens maxBytes/maxTrips (und, falls maxAgeMs > 0, keine Fahrt aelter als maxAgeMs nach Dateizeit).
     * Aelteste Fahrten zuerst, immer als Paar. protect = laufende Fahrt(en), werden nie geloescht.
     */
    static Bilanz retention(File d, long maxBytes, int maxTrips, long maxAgeMs, long nowWall, Collection<String> protect) {
        Bilanz r = new Bilanz();
        File[] fs = d.listFiles();
        if (fs == null) return r;
        TreeMap<String, List<File>> byId = new TreeMap<>();
        for (File f : fs) {
            String n = f.getName();
            if (n.endsWith(".tmp")) { if (f.delete()) r.orphans++; continue; }      // abgebrochenes atomares Schreiben
            String id = pairId(n);
            if (id == null) continue;
            byId.computeIfAbsent(id, k -> new ArrayList<>()).add(f);
        }
        long total = 0; int n = 0;
        for (Iterator<Map.Entry<String, List<File>>> it = byId.entrySet().iterator(); it.hasNext(); ) {
            Map.Entry<String, List<File>> e = it.next();
            boolean hasCsv = false;
            for (File f : e.getValue()) if (f.getName().endsWith(CSV)) hasCsv = true;
            if (!hasCsv && !protect.contains(e.getKey())) {                            // verwaiste Zusammenfassung
                boolean ok = true;
                for (File f : e.getValue()) ok &= f.delete();
                if (ok) { r.orphans++; it.remove(); continue; }
            }
            for (File f : e.getValue()) total += f.length();
            if (hasCsv) n++;
        }
        for (Map.Entry<String, List<File>> e : byId.entrySet()) {
            String id = e.getKey();
            if (protect.contains(id)) continue;
            long size = 0, mod = 0; boolean hasCsv = false;
            for (File f : e.getValue()) { size += f.length(); mod = Math.max(mod, f.lastModified()); if (f.getName().endsWith(CSV)) hasCsv = true; }
            boolean old = maxAgeMs > 0 && mod > 0 && nowWall - mod > maxAgeMs;
            if (!old && total <= maxBytes && n <= maxTrips) continue;
            boolean ok = true;
            for (File f : e.getValue()) if (f.exists() && !f.delete()) ok = false;
            if (ok) { total -= size; if (hasCsv) n--; r.deleted++; }
            else {                                                                     // Bilanz bleibt; vorhandene Reste zaehlen weiter
                r.deleteFailed++;
                long left = 0; for (File f : e.getValue()) if (f.exists()) left += f.length();
                total -= size - left;
                boolean csvLeft = false; for (File f : e.getValue()) if (f.exists() && f.getName().endsWith(CSV)) csvLeft = true;
                if (hasCsv && !csvLeft) n--;
            }
        }
        r.bytes = total; r.trips = n;
        return r;
    }

    // ------------------------------------------------------------------ Zusammenfassung
    /** Zusammenfassung einer Fahrt (reine Daten, keine Bewertung). Ungueltige Felder sind feldbezogen null. */
    static final class Summary {
        String id; long startWall, endWall, durMs, moveMs; double kmInt; long odo0 = -1, odo1 = -1;
        float vmax = 0, rpmMax = 0, fuel0 = -1, fuel1 = -1, tMin = Float.NaN, tMax = Float.NaN, voltMin = Float.NaN;
        long samples; long pT = 0; float pV = -1; long gpsUtc = 0; boolean complete = true; boolean gps = true;
        String endReason = "", error = null;
        long cutBytes = -1; int salvagedBytes = -1;
        /** v2.12: Start-/Zielposition (nur mit k706_fahrdaten_gps), Unterbrechungen (Update, Prozessende) und ihre Dauer. */
        double startLat = Double.NaN, startLon = Double.NaN, endLat = Double.NaN, endLon = Double.NaN;
        int resumes; long gapMs;
        /** v2.12: einmalig darf die naechste Probe eine Unterbrechung bis zu dieser Laenge ueberbruecken (Trapez). */
        long bridgeMs;
        /** v2.16: Verbrauch aus Drehzahl und Motorleistung (FuelModel), ohne Nutzerangabe. */
        final FuelModel.Acc fuel = new FuelModel.Acc();

        void sample(long t, float kmh, float rpm) {
            samples++;
            if (kmh >= 0) {
                vmax = Math.max(vmax, kmh);
                long dt = t - pT;
                if (pT != 0 && t > pT && (dt < 2_000 || dt <= bridgeMs) && pV >= 0) {
                    double h = dt / 3_600_000.0;
                    kmInt += h * (kmh + pV) / 2;
                    if (kmh > 0.5f || pV > 0.5f) moveMs += dt;
                }
                pT = t; pV = kmh; bridgeMs = 0;
            }
            if (rpm >= 0) rpmMax = Math.max(rpmMax, rpm);
            fuel.sample(t, rpm);
        }

        /** v2.16: Motorleistung der 1-Hz-Zeile (kW, NaN = ungueltig), gleiche Zeitbasis wie sample. */
        void power(long t, float kw) { fuel.power(t, kw); }

        void position(double lat, double lon) {
            if (Double.isNaN(lat) || Double.isNaN(lon)) return;
            if (Double.isNaN(startLat)) { startLat = lat; startLon = lon; }
            endLat = lat; endLon = lon;
        }

        /** v2.12: Zusammenfassung aus JSON (eigene Sicherung offen.json oder Zusammenfassung bis 2.11). */
        static Summary fromJson(Map<String, String> m) {
            Summary s = new Summary();
            s.id = m.get("id");
            s.startWall = lng(m, "startMs", 0); s.endWall = lng(m, "endeMs", 0);
            s.durMs = m.containsKey("dauerMs") ? lng(m, "dauerMs", 0) : lng(m, "dauerS", 0) * 1000;
            s.moveMs = m.containsKey("fahrzeitMs") ? lng(m, "fahrzeitMs", 0) : lng(m, "fahrzeitS", 0) * 1000;
            s.kmInt = dbl(m, "kmIntegriert", 0);
            s.odo0 = lng(m, "kmStandStart", -1); s.odo1 = lng(m, "kmStandEnde", -1);
            s.vmax = (float) dbl(m, "vmaxKmh", 0); s.rpmMax = (float) dbl(m, "rpmMax", 0);
            s.fuel0 = (float) dbl(m, "tankStartL", -1); s.fuel1 = (float) dbl(m, "tankEndeL", -1);
            s.tMin = (float) dbl(m, "aussenMinC", Double.NaN); s.tMax = (float) dbl(m, "aussenMaxC", Double.NaN);
            s.voltMin = (float) dbl(m, "spannungMinV", Double.NaN);
            s.samples = lng(m, "proben", 0); s.gpsUtc = lng(m, "gpsUtcStart", 0);
            s.gps = !"false".equals(m.get("gps"));
            s.startLat = dbl(m, "startLat", Double.NaN); s.startLon = dbl(m, "startLon", Double.NaN);
            s.endLat = dbl(m, "zielLat", Double.NaN); s.endLon = dbl(m, "zielLon", Double.NaN);
            s.resumes = (int) lng(m, "unterbrechungen", 0); s.gapMs = lng(m, "lueckeMs", 0);
            String e = m.get("endeGrund"); s.endReason = e == null ? "" : e;
            s.complete = !"false".equals(m.get("vollstaendig"));
            s.fuel.from(m);
            return s;
        }

        /** Kilometerstand hat 1 km Aufloesung: erst ab 5 km Differenz massgeblich, kuerzere Wege aus der Integration. */
        boolean kmFromOdo() { return odo0 >= 0 && odo1 >= odo0 && odo1 - odo0 >= 5 && odo1 - odo0 < 2000; }

        String json() {
            StringBuilder b = new StringBuilder("{");
            q(b, "id", id); q(b, "format", FORMAT); q(b, "version", BuildInfo.VERSION);
            q(b, "start", iso(startWall)); q(b, "ende", iso(endWall)); q(b, "startMs", startWall); q(b, "endeMs", endWall);
            q(b, "dauerS", durMs / 1000); q(b, "fahrzeitS", moveMs / 1000);
            q(b, "kmIntegriert", round(kmInt, 3));
            q(b, "kmStandStart", odo0 >= 0 ? odo0 : null); q(b, "kmStandEnde", odo1 >= 0 ? odo1 : null);
            boolean odo = kmFromOdo();
            q(b, "km", odo ? (Object) (double) (odo1 - odo0) : (Object) round(kmInt, 1));
            q(b, "kmQuelle", odo ? "kmStand" : "integriert");
            q(b, "vmaxKmh", round(vmax, 1));
            q(b, "vSchnittKmh", moveMs > 0 ? round(kmInt / (moveMs / 3_600_000.0), 1) : 0);
            q(b, "rpmMax", Math.round(rpmMax));
            q(b, "tankStartL", fuel0 >= 0 ? (Object) fuel0 : null); q(b, "tankEndeL", fuel1 >= 0 ? (Object) fuel1 : null);
            q(b, "aussenMinC", Float.isNaN(tMin) ? null : (Object) tMin); q(b, "aussenMaxC", Float.isNaN(tMax) ? null : (Object) tMax);
            q(b, "spannungMinV", Float.isNaN(voltMin) ? null : (Object) voltMin);
            q(b, "proben", samples); q(b, "gpsUtcStart", gpsUtc); q(b, "gps", gps);
            q(b, "fahrtRegel", "Motor an bis Motor aus");                                  // v2.12
            q(b, "dauerMs", durMs); q(b, "fahrzeitMs", moveMs);
            boolean pos = gps && !Double.isNaN(startLat);
            q(b, "startLat", pos ? (Object) round(startLat, 5) : null); q(b, "startLon", pos ? (Object) round(startLon, 5) : null);
            q(b, "zielLat", pos ? (Object) round(endLat, 5) : null); q(b, "zielLon", pos ? (Object) round(endLon, 5) : null);
            q(b, "unterbrechungen", resumes); q(b, "lueckeS", gapMs / 1000); q(b, "lueckeMs", gapMs);
            fuel.put(b);                                                                   // v2.16
            q(b, "vollstaendig", complete); q(b, "endeGrund", endReason);
            if (error != null) q(b, "fehler", error);
            if (cutBytes >= 0) { q(b, "archivGeprueft", true); q(b, "abgeschnittenBytes", cutBytes); q(b, "gerettetBytes", salvagedBytes); }
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }
    }

    // ------------------------------------------------------------------ v2.12: Fortsetzen nach Prozessende
    /**
     * Gesicherter Stand einer offenen Fahrt (Datei offen.json im Fahrtenbuch-Ordner, keine Fahrt-ID im Namen -> nie im Index
     * und nie von der Aufbewahrung erfasst). Inhalt: Zusammenfassung plus Zeitbezug. Nach jedem bestaetigt geschriebenen
     * Archiv-Member neu geschrieben (atomar, fsync), passt also immer zum Archiv.
     */
    static final String OPEN = "offen.json";

    static final class Offen {
        Summary sum;
        /** ms seit Fahrtbeginn bei der Sicherung; Motor-Stillstand seit (ms seit Fahrtbeginn, -1 = Motor lief). */
        long relMs, stopRelMs = -1;
        /** elapsedRealtime und Wanduhr bei der Sicherung (Uptime 0 = unbekannt, z. B. Fahrt von 2.11). */
        long uptime, wall;
        /** Letzte Probe (ms seit Fahrtbeginn) und ihr Tempo – zum Ueberbruecken der Unterbrechung in kmIntegriert. */
        long lastSampleRel = -1; float lastKmh = -1;
        /** true = aus einer mit "unterbrochen: Update" abgeschlossenen Fahrt von 2.11 (Zusammenfassung liegt schon vor). */
        boolean legacy;

        String json() {
            String j = sum.json();
            StringBuilder b = new StringBuilder(j.substring(0, j.length() - 1)).append(',');
            q(b, "offenRelMs", relMs); q(b, "offenStopRelMs", stopRelMs); q(b, "offenUptimeMs", uptime); q(b, "offenWandMs", wall);
            q(b, "offenProbeRelMs", lastSampleRel); q(b, "offenKmh", lastKmh);
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }

        static Offen parse(String json) {
            Map<String, String> m = parseFlat(json);
            if (m == null || !validId(m.get("id")) || !m.containsKey("offenRelMs")) return null;
            Offen o = new Offen();
            o.sum = Summary.fromJson(m);
            o.relMs = lng(m, "offenRelMs", 0); o.stopRelMs = lng(m, "offenStopRelMs", -1);
            o.uptime = lng(m, "offenUptimeMs", 0); o.wall = lng(m, "offenWandMs", 0);
            o.lastSampleRel = lng(m, "offenProbeRelMs", -1); o.lastKmh = (float) dbl(m, "offenKmh", -1);
            o.sum.durMs = o.relMs;
            return o.relMs >= 0 && o.wall > 0 ? o : null;
        }

        /**
         * Kompatibilitaet 2.11 -> 2.12: 2.11 schliesst die laufende Fahrt vor dem Update mit endeGrund "unterbrochen: Update ..."
         * ab. Diese Zusammenfassung wird zum offenen Stand (Wanduhr-Bezug), damit auch das erste Update auf 2.12 die Fahrt
         * nicht teilt. null, wenn die Zusammenfassung keine solche Unterbrechung ist.
         */
        static Offen fromInterrupted(String json) {
            Map<String, String> m = parseFlat(json);
            if (m == null || !validId(m.get("id"))) return null;
            String why = m.get("endeGrund");
            if (why == null || !why.startsWith("unterbrochen: Update") || m.containsKey("archivGeprueft")) return null;
            Offen o = new Offen();
            o.sum = Summary.fromJson(m);
            long start = o.sum.startWall, end = o.sum.endWall;
            if (start <= 0 || end < start) return null;
            o.relMs = Math.max(o.sum.durMs, 0);
            o.wall = end; o.uptime = 0; o.legacy = true;
            o.sum.complete = true; o.sum.endReason = "";
            return o;
        }
    }

    /** Flaches JSON-Objekt (Zahlen, Strings, true/false/null) -> Rohwerte (null fuer JSON-null). null bei Syntaxfehler. */
    static Map<String, String> parseFlat(String s) {
        if (s == null) return null;
        Map<String, String> m = new HashMap<>();
        int i = skip(s, 0);
        if (i >= s.length() || s.charAt(i) != '{') return null;
        i = skip(s, i + 1);
        if (i < s.length() && s.charAt(i) == '}') return m;
        try {
            while (true) {
                i = skip(s, i);
                if (s.charAt(i) != '"') return null;
                StringBuilder k = new StringBuilder();
                i = str(s, i, k);
                i = skip(s, i);
                if (s.charAt(i) != ':') return null;
                i = skip(s, i + 1);
                String v;
                if (s.charAt(i) == '"') { StringBuilder b = new StringBuilder(); i = str(s, i, b); v = b.toString(); }
                else {
                    int j = i;
                    while (j < s.length() && ",} \t\r\n".indexOf(s.charAt(j)) < 0) j++;
                    v = s.substring(i, j);
                    if (v.isEmpty() || v.charAt(0) == '{' || v.charAt(0) == '[') return null;
                    if (v.equals("null")) v = null;
                    i = j;
                }
                m.put(k.toString(), v);
                i = skip(s, i);
                if (s.charAt(i) == ',') { i++; continue; }
                if (s.charAt(i) == '}') return m;
                return null;
            }
        } catch (RuntimeException e) { return null; }
    }

    private static int skip(String s, int i) { while (i < s.length() && Character.isWhitespace(s.charAt(i))) i++; return i; }

    private static int str(String s, int i, StringBuilder out) {
        i++;
        while (true) {
            char c = s.charAt(i++);
            if (c == '"') return i;
            if (c != '\\') { out.append(c); continue; }
            char e = s.charAt(i++);
            switch (e) {
                case 'n': out.append('\n'); break;
                case 't': out.append('\t'); break;
                case 'r': out.append('\r'); break;
                case 'b': out.append('\b'); break;
                case 'f': out.append('\f'); break;
                case 'u': out.append((char) Integer.parseInt(s.substring(i, i + 4), 16)); i += 4; break;
                default: out.append(e);
            }
        }
    }

    static long lng(Map<String, String> m, String k, long def) {
        String v = m.get(k);
        if (v == null) return def;
        try { return Long.parseLong(v); } catch (NumberFormatException e) {
            try { double d = Double.parseDouble(v); return Double.isNaN(d) ? def : Math.round(d); } catch (NumberFormatException e2) { return def; }
        }
    }

    static double dbl(Map<String, String> m, String k, double def) {
        String v = m.get(k);
        if (v == null) return def;
        try { return Double.parseDouble(v); } catch (NumberFormatException e) { return def; }
    }

    static String iso(long ms) {
        if (ms <= 0) return "";
        return new SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ssZ", Locale.ROOT).format(new Date(ms));
    }

    static double round(double v, int dec) { double m = Math.pow(10, dec); return Math.round(v * m) / m; }

    static void q(StringBuilder b, String k, Object v) {
        b.append('"').append(k).append("\":");
        if (v == null) b.append("null");
        else if (v instanceof String) b.append('"').append(esc((String) v)).append('"');
        else if (v instanceof Float && (((Float) v).isNaN() || ((Float) v).isInfinite())) b.append("null");
        else if (v instanceof Double && (((Double) v).isNaN() || ((Double) v).isInfinite())) b.append("null");
        else b.append(v);
        b.append(',');
    }

    static String esc(String s) {
        StringBuilder b = new StringBuilder(s.length());
        for (char c : s.toCharArray()) {
            if (c == '"' || c == '\\') b.append('\\').append(c);
            else if (c < 0x20) b.append(String.format(Locale.ROOT, "\\u%04x", (int) c));
            else b.append(c);
        }
        return b.toString();
    }

    static byte[] readAll(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f)) {
            ByteArrayOutputStream o = new ByteArrayOutputStream((int) Math.min(f.length() + 1, 1 << 20));
            byte[] b = new byte[8192]; int n;
            while ((n = in.read(b)) > 0) o.write(b, 0, n);
            return o.toByteArray();
        }
    }

    static void writeAtomic(File f, String s) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(s.getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
        if (!tmp.renameTo(f)) { tmp.delete(); throw new IOException("rename " + f.getName()); }
    }
}
