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
    static final class Bilanz { long bytes; int trips; int deleted; int deleteFailed; int orphans; }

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
            String id = idOf(n);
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
            q(b, "vollstaendig", complete); q(b, "endeGrund", endReason);
            if (error != null) q(b, "fehler", error);
            if (cutBytes >= 0) { q(b, "archivGeprueft", true); q(b, "abgeschnittenBytes", cutBytes); q(b, "gerettetBytes", salvagedBytes); }
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }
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
