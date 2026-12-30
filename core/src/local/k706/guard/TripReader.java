package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.zip.CRC32;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;

/**
 * v2.15 Lesemodell des Fahrtenbuchs (K706-Design §6 B) – reiner, lokaler Leser der app-privaten Fahrtdateien in
 * Fahrdaten.dir(). Reine Java-Logik ohne Android und ohne Netz (Host-Test TripReaderTest).
 *
 *  - Nur lesend: nie schreiben, reparieren oder kuerzen. Pfade nur aus gueltigen IDs (FahrdatenStore.validId).
 *  - Liste aus den Dateinamen (neueste zuerst) plus laufende und fortsetzbare Fahrt (je genau einmal); Zusammenfassungen
 *    nur fuer die angefragte Seite, ohne CSV zu entpacken.
 *  - Detail: Gzip-Members einzeln gestreamt (CRC und Laenge geprueft), begrenzte Puffer, hoechstens 16 KiB je Zeile
 *    (fehlerhafte Zeilen gezaehlt und uebersprungen), nicht lesbares letztes Member ausgespart ("Teilarchiv"); laufende
 *    Fahrt nur bis zur bestaetigten Laenge, der Rest ist "ausstehend". CSV nach Kopfzeilen (#S/#M/#E) dekodiert,
 *    unbekannte Zusatzspalten toleriert, E nur an den ersten drei Kommas getrennt.
 *  - Spur nur aus gueltigen M-Positionen (nie bei gps=aus), Verlauf in festen Min/Max-Eimern, Messwerte am Cursor ohne
 *    Ueberbrueckung einer Unterbrechung.
 */
final class TripReader {
    static final int MAX_LINE = 16 * 1024;
    static final long GAP_MS = 3_000;
    static final int BUCKETS = 512, THUMB_PTS = 128, DETAIL_PTS = 2048, RAW_MAX = 640;
    static final int MAX_S = 600_000, MAX_M = 200_000, MAX_NAMED = 4_000;
    static final long MEMBER_BUF = 4L << 20;
    static final long S_HOLD_MS = 300, M_HOLD_MS = 1_500;
    /** Kopfzeilen des Formats 1 (Fahrdaten.S_HEAD/M_HEAD/E_HEAD), falls eine Datei ohne Kopf beginnt. */
    static final String DEF_S = "#S,ms,kmh,rpm";
    static final String DEF_M = "#M,ms,wandUhr,spannungV,aussenC,tankL,kmStand,drehmomentNm,leistungKw,beschlMs2,limit,warnung,"
            + "lat,lon,hoeheM,gpsKmh,kurs,satelliten,dimmer,licht,tueren,handbremse,gurtFahrer,gurtBeifahrer,sitzBeifahrer,lenkungGrad,rueckwaerts,tuerenBekannt";
    static final String DEF_E = "#E,ms,name,wert";

    /** Float-Spalten der M-Zeile (Index = Konstante unten). wandUhr, lat, lon werden getrennt gehalten. */
    static final int KW_I = 5;                                     // MF[KW_I] = leistungKw
    static final String[] MF = {"spannungV", "aussenC", "tankL", "kmStand", "drehmomentNm", "leistungKw", "beschlMs2", "limit", "warnung",
            "hoeheM", "gpsKmh", "kurs", "satelliten", "dimmer", "licht", "tueren", "handbremse", "gurtFahrer", "gurtBeifahrer",
            "sitzBeifahrer", "lenkungGrad", "rueckwaerts", "tuerenBekannt"};
    static final int VOLT = 0, AUSSEN = 1, TANK = 2, ODO = 3, NM = 4, KW = 5, ACC = 6, LIMIT = 7, WARN = 8, ALT = 9, GPSKMH = 10,
            KURS = 11, SATS = 12, DIMMER = 13, LICHT = 14, TUEREN = 15, HANDBREMSE = 16, GURT_F = 17, GURT_B = 18, SITZ_B = 19,
            LENKUNG = 20, RUECK = 21, TUEREN_OK = 22;

    private TripReader() {}

    interface Cancel { boolean cancelled(); }

    private static final class Cancelled extends RuntimeException { Cancelled() { super(null, null, false, false); } }
    private static final class Stop extends RuntimeException { Stop() { super(null, null, false, false); } }

    /** Stand des Rekorders (Kopie aus Fahrdaten.snap()), fuer Tests frei setzbar. */
    static final class Live {
        String runId, pendingId, confirmedId;
        long confirmedLen = -1, runStartWall, runRelMs = -1;
        boolean recordOn = true;
    }

    // ------------------------------------------------------------------ Liste
    static final class Item {
        String id;
        Map<String, String> sum;
        boolean run, pause, hasJson, fromOpen, csvExists;
        long csvBytes = -1;
    }

    static final class Page {
        boolean ready = true, error;
        int total, offset;
        List<Item> items = new ArrayList<>();
    }

    /** Fahrten-IDs neueste zuerst (Dateinamen, laufende und fortsetzbare Fahrt je genau einmal). null = Ordner unlesbar. */
    static List<String> ids(File dir, Live live) {
        String[] names = dir == null ? null : dir.list();
        if (names == null) return null;
        TreeSet<String> ids = new TreeSet<>(Collections.reverseOrder());
        for (String n : names) {
            if (!n.endsWith(FahrdatenStore.CSV)) continue;
            String id = FahrdatenStore.idOf(n);
            if (id != null) ids.add(id);
        }
        if (live != null) {
            if (FahrdatenStore.validId(live.runId)) ids.add(live.runId);
            if (FahrdatenStore.validId(live.pendingId)) ids.add(live.pendingId);
        }
        return new ArrayList<>(ids);
    }

    static Page list(File dir, Live live, int offset, int count) {
        Page p = new Page();
        p.offset = Math.max(0, offset);
        if (dir == null) { p.ready = false; return p; }
        List<String> ids = ids(dir, live);
        if (ids == null) { p.error = true; return p; }
        p.total = ids.size();
        for (int i = p.offset; i < ids.size() && p.items.size() < count; i++) p.items.add(item(dir, ids.get(i), live));
        return p;
    }

    /** Zusammenfassung einer Fahrt (laufend/fortsetzbar aus offen.json, sonst <id>.json); null bei ungueltiger ID. */
    static Item item(File dir, String id, Live live) {
        if (dir == null || !FahrdatenStore.validId(id)) return null;
        Item it = new Item();
        it.id = id;
        File csv = new File(dir, id + FahrdatenStore.CSV);
        it.csvExists = csv.isFile();
        it.csvBytes = it.csvExists ? csv.length() : -1;
        if (live != null) { it.run = id.equals(live.runId); it.pause = !it.run && id.equals(live.pendingId); }
        if (it.run || it.pause) {
            Map<String, String> o = flat(new File(dir, FahrdatenStore.OPEN));
            if (o != null && id.equals(o.get("id"))) { it.sum = o; it.fromOpen = true; }
        }
        if (it.sum == null) {
            Map<String, String> j = flat(new File(dir, id + FahrdatenStore.JSON));
            if (j != null && (j.get("id") == null || id.equals(j.get("id")))) { it.sum = j; it.hasJson = true; }
        }
        return it;
    }

    static Map<String, String> flat(File f) {
        if (!f.isFile() || f.length() > 256 * 1024) return null;
        try { return FahrdatenStore.parseFlat(new String(FahrdatenStore.readAll(f), StandardCharsets.UTF_8)); }
        catch (IOException e) { return null; }
    }

    // ------------------------------------------------------------------ Detail
    static final class Ev {
        final int ms; final String name, value;
        Ev(int ms, String name, String value) { this.ms = ms; this.name = name; this.value = value; }
    }

    static final class Detail {
        String id;
        Item item;
        long csvBytes, csvModified, limit, readBytes;
        int members, badLines;
        long lines, plainBytes, skippedBytes;
        /** tailBad = letztes Member nicht lesbar (Teilarchiv); pending = angefangener Rest einer laufenden Fahrt. */
        boolean tailBad, pending, truncatedByLimit, headerSeen;
        boolean gpsOff;
        String fmt = "", appVersion = "", headStart = "";
        boolean hasDoorMask;
        // S
        int sN; int[] sMs = new int[256]; float[] sKmh = new float[256], sRpm = new float[256];
        // M
        int mN; int[] mMs = new int[64]; long[] mWall = new long[64]; double[] lat = new double[64], lon = new double[64];
        float[][] mv = new float[MF.length][64];
        boolean[] mHas = new boolean[MF.length];
        // E
        int eTotal;
        List<Ev> raw = new ArrayList<>(), named = new ArrayList<>();
        int brkN; int[] brk = new int[8];
        int resN; int[] res = new int[4];              // v2.19: Zeitpunkte "fortgesetzt" (neuer Kartenabschnitt)
        long gpsUtcAt = -1, gpsUtcVal = -1, endeMs = -1, motorAusMs = -1;
        String endeText;
        int resumeEvents; long resumeGapMs;
        int lastMs;
        FahrdatenStore.Summary derived = new FahrdatenStore.Summary();
        boolean routeOnly;

        // Kopf-Indizes
        int sMsI = 1, sKmhI = 2, sRpmI = 3;
        int mMsI = 1, mWallI = 2, mLatI = 12, mLonI = 13;
        int[] mfI = new int[MF.length];
        int eMsI = 1, eNameI = 2;

        Map<String, String> sum() { return item == null ? null : item.sum; }

        boolean breakBetween(int a, int b) {           // Unterbrechung im Intervall (a, b]
            int i = Arrays.binarySearch(brk, 0, brkN, a + 1);
            if (i < 0) i = -i - 1;
            return i < brkN && brk[i] <= b;
        }

        boolean validPos(int i) { return FuelFetch.validPos(lat[i], lon[i]); }

        long durMs() {
            Map<String, String> s = sum();
            long d = s == null ? -1 : s.containsKey("dauerMs") ? FahrdatenStore.lng(s, "dauerMs", -1) : FahrdatenStore.lng(s, "dauerS", -1) * 1000;
            if (item != null && item.fromOpen) d = Math.max(d, FahrdatenStore.lng(s, "offenRelMs", -1));
            if (d <= 0) d = lastMs;
            return Math.max(1, d);
        }
    }

    /** Leseoptionen: nur Positionen (Miniatur, Fix), hoechstens maxPlain entpackte Bytes, Abbruch nach stopAfterMs. */
    static final class Opt {
        boolean routeOnly; long maxPlain = Long.MAX_VALUE; long stopAfterMs = -1;
    }

    /**
     * Fahrt lesen. null = Fahrt nicht (mehr) vorhanden oder ID ungueltig ("gone"), oder abgebrochen (cancel). IOException =
     * Datei nicht lesbar ("error").
     */
    static Detail read(File dir, String id, Live live, Cancel cancel, Opt opt) throws IOException {
        if (dir == null || !FahrdatenStore.validId(id)) return null;
        if (opt == null) opt = new Opt();
        File csv = new File(dir, id + FahrdatenStore.CSV);
        Detail d = new Detail();
        d.id = id;
        d.routeOnly = opt.routeOnly;
        d.item = item(dir, id, live);
        Arrays.fill(d.mfI, -1);
        head(d, 'S', DEF_S); head(d, 'M', DEF_M); head(d, 'E', DEF_E);      // ersetzt durch die Kopfzeilen der Datei
        FileInputStream in;
        try { in = new FileInputStream(csv); }
        catch (FileNotFoundException e) { return csv.exists() ? fail(e) : null; }
        try {
            d.csvBytes = csv.length(); d.csvModified = csv.lastModified();
            long limit = d.csvBytes;
            boolean running = d.item != null && d.item.run;
            if (running && live != null && id.equals(live.confirmedId) && live.confirmedLen >= 0 && live.confirmedLen <= limit) limit = live.confirmedLen;
            d.limit = limit;
            Lines ln = new Lines(d, cancel, opt);
            Gz g = new Gz(in, limit);
            ByteArrayOutputStream mb = new ByteArrayOutputStream(64 * 1024);
            while (true) {
                if (cancel != null && cancel.cancelled()) return null;
                long start = g.pos();
                try {
                    if (!member(g, mb, ln, opt)) break;
                    d.members++;
                } catch (Stop s) {
                    break;
                } catch (IOException e) {
                    ln.reset();
                    if (running) d.pending = true; else d.tailBad = true;
                    d.skippedBytes = d.csvBytes - start;
                    break;
                }
                if (d.plainBytes > opt.maxPlain) { d.truncatedByLimit = true; break; }
            }
            d.readBytes = g.pos();
            if (running && d.limit < d.csvBytes) d.pending = true;
            if (ln.leftover()) { if (running) d.pending = true; else d.badLines++; }
        } catch (Cancelled c) {
            return null;
        } finally {
            try { in.close(); } catch (IOException ignored) {}
        }
        if (d.item != null && d.item.sum != null && "false".equals(d.item.sum.get("gps"))) d.gpsOff = true;
        Arrays.sort(d.brk, 0, d.brkN);
        int last = 0;
        if (d.sN > 0) last = Math.max(last, d.sMs[d.sN - 1]);
        if (d.mN > 0) last = Math.max(last, d.mMs[d.mN - 1]);
        for (Ev e : d.named) last = Math.max(last, e.ms);
        d.lastMs = last;
        return d;
    }

    private static Detail fail(IOException e) throws IOException { throw e; }

    /** Erster gueltiger Fix (Breite, Laenge) bis withinMs nach Fahrtbeginn aus dem eigenen Archiv; null = keiner/gps=aus. */
    static double[] firstFix(File dir, String id, long withinMs) {
        Opt o = new Opt();
        o.routeOnly = true; o.stopAfterMs = withinMs;
        try {
            Detail d = read(dir, id, null, null, o);
            if (d == null || d.gpsOff) return null;
            for (int i = 0; i < d.mN; i++) if (d.mMs[i] <= withinMs && d.validPos(i)) return new double[]{d.lat[i], d.lon[i]};
        } catch (IOException ignored) {}
        return null;
    }

    // ------------------------------------------------------------------ Gzip-Members (gestreamt)
    private static final class Gz {
        final InputStream in; final long limit;
        final byte[] buf = new byte[64 * 1024];
        long base; int len, off; boolean eof;
        Gz(InputStream in, long limit) { this.in = in; this.limit = limit; }
        long pos() { return base + off; }
        boolean fill() throws IOException {
            if (off < len) return true;
            base += len; len = 0; off = 0;
            long left = limit - base;
            if (left <= 0 || eof) { eof = true; return false; }
            int n = in.read(buf, 0, (int) Math.min(buf.length, left));
            if (n <= 0) { eof = true; return false; }
            len = n;
            return true;
        }
        int read() throws IOException { return fill() ? buf[off++] & 0xff : -1; }
        int need() throws IOException { int b = read(); if (b < 0) throw new EOFException("Member abgeschnitten"); return b; }
    }

    /** Ein Member lesen; false = sauberes Dateiende. Inhalt erst nach bestandener Pruefsumme an die Zeilen. */
    private static boolean member(Gz g, ByteArrayOutputStream mb, Lines ln, Opt opt) throws IOException {
        int b0 = g.read();
        if (b0 < 0) return false;
        if (b0 != 0x1f || g.need() != 0x8b || g.need() != 8) throw new IOException("kein Gzip");
        int flg = g.need();
        for (int i = 0; i < 6; i++) g.need();
        if ((flg & 4) != 0) { int x = g.need() | g.need() << 8; for (int i = 0; i < x; i++) g.need(); }
        if ((flg & 8) != 0) while (g.need() != 0) {}
        if ((flg & 16) != 0) while (g.need() != 0) {}
        if ((flg & 2) != 0) { g.need(); g.need(); }
        Inflater inf = new Inflater(true);
        CRC32 crc = new CRC32();
        byte[] ob = new byte[16 * 1024];
        long total = 0;
        boolean direct = false;
        mb.reset();
        try {
            while (!inf.finished()) {
                if (inf.needsInput()) {
                    if (!g.fill()) throw new EOFException("Member abgeschnitten");
                    inf.setInput(g.buf, g.off, g.len - g.off);
                    g.off = g.len;
                }
                int n = inf.inflate(ob);
                if (n == 0) {
                    if (inf.needsDictionary()) throw new IOException("Woerterbuch");
                    continue;
                }
                crc.update(ob, 0, n);
                total += n;
                if (direct) ln.feed(ob, 0, n);
                else {
                    mb.write(ob, 0, n);
                    if (mb.size() > MEMBER_BUF) { direct = true; ln.feed(mb.toByteArray(), 0, mb.size()); mb.reset(); }
                }
            }
            g.off -= inf.getRemaining();
        } catch (DataFormatException e) {
            throw new IOException("defekt");
        } finally { inf.end(); }
        long c = 0, s = 0;
        for (int i = 0; i < 4; i++) c |= (long) g.need() << (8 * i);
        for (int i = 0; i < 4; i++) s |= (long) g.need() << (8 * i);
        if (c != crc.getValue() || s != (total & 0xffffffffL)) throw new IOException("Pruefsumme");
        ln.d.plainBytes += total;
        if (!direct && mb.size() > 0) ln.feed(mb.toByteArray(), 0, mb.size());
        return true;
    }

    // ------------------------------------------------------------------ Zeilen
    private static final class Lines {
        final Detail d; final Cancel cancel; final Opt opt;
        final byte[] lb = new byte[MAX_LINE];
        int n; boolean over;
        final int[] st = new int[96], en = new int[96];
        Lines(Detail d, Cancel c, Opt o) { this.d = d; this.cancel = c; this.opt = o; }

        void reset() { n = 0; over = false; }
        boolean leftover() { return n > 0 || over; }

        void feed(byte[] b, int off, int len) {
            for (int i = off; i < off + len; i++) {
                byte c = b[i];
                if (c == '\n') { emit(); continue; }
                if (n < MAX_LINE) lb[n++] = c; else over = true;
            }
        }

        private void emit() {
            if (over) { d.badLines++; reset(); return; }
            int k = n;
            if (k > 0 && lb[k - 1] == '\r') k--;
            n = 0;
            if (k == 0) return;
            d.lines++;
            if ((d.lines & 2047) == 0 && cancel != null && cancel.cancelled()) throw new Cancelled();
            String s = new String(lb, 0, k, StandardCharsets.UTF_8);
            try { line(s); } catch (Stop | Cancelled e) { throw e; } catch (RuntimeException e) { d.badLines++; }
        }

        private void line(String s) {
            char c = s.charAt(0);
            if (c == '#') { header(s); return; }
            if (s.length() < 3 || s.charAt(1) != ',') { d.badLines++; return; }
            if (c == 'S') srow(s);
            else if (c == 'M') mrow(s);
            else if (c == 'E') erow(s);
            else d.badLines++;
        }

        private void header(String s) {
            if (s.startsWith("#S,")) head(d, 'S', s);
            else if (s.startsWith("#M,")) head(d, 'M', s);
            else if (s.startsWith("#E,")) head(d, 'E', s);
            else if (s.startsWith("# k706-fahrdaten")) {
                d.headerSeen = true;
                for (String p : s.substring(2).split(";")) {
                    p = p.trim();
                    if (p.startsWith("k706-fahrdaten v")) d.fmt = p.substring("k706-fahrdaten v".length());
                    else if (p.startsWith("version=")) d.appVersion = p.substring(8);
                    else if (p.startsWith("start=")) d.headStart = p.substring(6);
                    else if (p.equals("gps=aus")) d.gpsOff = true;
                }
            }
        }

        private int split(String s) {
            int k = 0, a = 0;
            for (int i = 0; i <= s.length() && k < st.length; i++) {
                if (i == s.length() || s.charAt(i) == ',') { st[k] = a; en[k] = i; k++; a = i + 1; }
            }
            return k;
        }

        private String fld(String s, int k, int i) { return i >= 0 && i < k ? s.substring(st[i], en[i]) : ""; }

        private float f(String s, int k, int i) {
            if (i < 0 || i >= k || st[i] == en[i]) return Float.NaN;
            try { float v = Float.parseFloat(s.substring(st[i], en[i])); return Float.isInfinite(v) ? Float.NaN : v; }
            catch (NumberFormatException e) { return Float.NaN; }
        }

        private double dbl(String s, int k, int i) {
            if (i < 0 || i >= k || st[i] == en[i]) return Double.NaN;
            try { return Double.parseDouble(s.substring(st[i], en[i])); } catch (NumberFormatException e) { return Double.NaN; }
        }

        private int ms(String s, int k, int i) {
            if (i < 0 || i >= k || st[i] == en[i]) return -1;
            try { long v = Long.parseLong(s.substring(st[i], en[i])); return v < 0 || v > Integer.MAX_VALUE ? -1 : (int) v; }
            catch (NumberFormatException e) { return -1; }
        }

        private void srow(String s) {
            if (d.routeOnly) return;
            int k = split(s);
            int t = ms(s, k, d.sMsI);
            if (t < 0 || (d.sN > 0 && t <= d.sMs[d.sN - 1])) { d.badLines++; return; }
            float v = f(s, k, d.sKmhI), r = f(s, k, d.sRpmI);
            if (d.sN >= MAX_S) { d.derived.sample(t + 1L, Float.isNaN(v) ? -1 : v, Float.isNaN(r) ? -1 : r); return; }   // Kennwerte weiter
            if (d.sN == d.sMs.length) {
                int m = d.sN * 2;
                d.sMs = Arrays.copyOf(d.sMs, m); d.sKmh = Arrays.copyOf(d.sKmh, m); d.sRpm = Arrays.copyOf(d.sRpm, m);
            }
            d.sMs[d.sN] = t; d.sKmh[d.sN] = v; d.sRpm[d.sN] = r; d.sN++;
            d.derived.sample(t + 1L, Float.isNaN(v) ? -1 : v, Float.isNaN(r) ? -1 : r);
        }

        private void mrow(String s) {
            int k = split(s);
            int t = ms(s, k, d.mMsI);
            if (t < 0 || (d.mN > 0 && t < d.mMs[d.mN - 1])) { d.badLines++; return; }
            if (opt.stopAfterMs >= 0 && t > opt.stopAfterMs) throw new Stop();
            if (d.mN >= MAX_M) return;
            if (d.mN == d.mMs.length) {
                int m = d.mN * 2;
                d.mMs = Arrays.copyOf(d.mMs, m); d.mWall = Arrays.copyOf(d.mWall, m);
                d.lat = Arrays.copyOf(d.lat, m); d.lon = Arrays.copyOf(d.lon, m);
                for (int j = 0; j < MF.length; j++) if (!d.routeOnly) d.mv[j] = Arrays.copyOf(d.mv[j], m);
            }
            int i = d.mN;
            d.mMs[i] = t;
            double w = dbl(s, k, d.mWallI);
            d.mWall[i] = Double.isNaN(w) ? -1 : (long) w;
            d.lat[i] = dbl(s, k, d.mLatI); d.lon[i] = dbl(s, k, d.mLonI);
            if (!d.routeOnly) for (int j = 0; j < MF.length; j++) {
                float v = f(s, k, d.mfI[j]);
                d.mv[j][i] = v;
                if (!Float.isNaN(v)) d.mHas[j] = true;
            }
            d.mN++;
            if (!d.routeOnly && d.mfI[KW_I] >= 0) d.derived.power(t + 1L, f(s, k, d.mfI[KW_I]));   // v2.16 Verbrauchsmodell
        }

        private void erow(String s) {
            int c1 = s.indexOf(',');
            int c2 = c1 < 0 ? -1 : s.indexOf(',', c1 + 1);
            if (c2 < 0) { d.badLines++; return; }
            int c3 = s.indexOf(',', c2 + 1);
            String ms = s.substring(c1 + 1, c2), name = c3 < 0 ? s.substring(c2 + 1) : s.substring(c2 + 1, c3), value = c3 < 0 ? "" : s.substring(c3 + 1);
            int t;
            try { long v = Long.parseLong(ms); if (v < 0 || v > Integer.MAX_VALUE) { d.badLines++; return; } t = (int) v; }
            catch (NumberFormatException e) { d.badLines++; return; }
            if (name.isEmpty()) { d.badLines++; return; }
            d.eTotal++;
            Ev e = new Ev(t, name, value);
            if (d.raw.size() < RAW_MAX && !d.routeOnly) d.raw.add(e);
            if (rawName(name)) return;
            if (d.named.size() < MAX_NAMED) d.named.add(e);
            switch (name) {
                case "unterbrochen": addBrk(t); break;
                case "fortgesetzt":
                    addBrk(t); d.resumeEvents++; d.resumeGapMs += lead(value);
                    if (d.resN == d.res.length) d.res = Arrays.copyOf(d.res, d.resN * 2);
                    d.res[d.resN++] = t;
                    break;
                case "gpsUtc": if (d.gpsUtcAt < 0) { long v = lead(value); if (v > 0) { d.gpsUtcAt = t; d.gpsUtcVal = v; } } break;
                case "ende": {
                    d.endeMs = t;
                    int q = value.indexOf(";motorAusMs=");
                    d.endeText = q < 0 ? value : value.substring(0, q);
                    if (q >= 0) d.motorAusMs = lead(value.substring(q + 12));
                    break;
                }
                default: break;
            }
        }

        private void addBrk(int t) {
            if (d.brkN == d.brk.length) d.brk = Arrays.copyOf(d.brk, d.brkN * 2);
            d.brk[d.brkN++] = t;
        }
    }

    /** Rohdaten-Ereignis (Hex-Nutzlast eines Frames: 41/xx, 24, 14 …, mcuXX) – nur im Rohmodus. */
    static boolean rawName(String n) {
        int l = n.length();
        if (l == 2) return hex(n.charAt(0)) && hex(n.charAt(1));
        if (l == 5 && (n.startsWith("41/") || n.startsWith("mcu"))) return hex(n.charAt(3)) && hex(n.charAt(4));
        return false;
    }

    private static boolean hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

    static long lead(String v) {
        int i = 0;
        while (i < v.length() && Character.isDigit(v.charAt(i))) i++;
        if (i == 0 || i > 18) return -1;
        return Long.parseLong(v.substring(0, i));
    }

    private static void head(Detail d, char kind, String line) {
        String[] h = line.split(",", -1);
        if (kind == 'S') { d.sMsI = idx(h, "ms"); d.sKmhI = idx(h, "kmh"); d.sRpmI = idx(h, "rpm"); }
        else if (kind == 'E') { d.eMsI = idx(h, "ms"); d.eNameI = idx(h, "name"); }
        else {
            d.mMsI = idx(h, "ms"); d.mWallI = idx(h, "wandUhr"); d.mLatI = idx(h, "lat"); d.mLonI = idx(h, "lon");
            for (int j = 0; j < MF.length; j++) d.mfI[j] = idx(h, MF[j]);
            d.hasDoorMask = d.mfI[TUEREN_OK] >= 0;
        }
    }

    private static int idx(String[] h, String n) {
        for (int i = 1; i < h.length; i++) if (h[i].trim().equals(n)) return i;
        return -1;
    }

    // ------------------------------------------------------------------ Spur (offline)
    static final class Route {
        List<int[]> segs = new ArrayList<>();
        int points, validPoints;
        boolean gpsOff;
        int firstI = -1, lastI = -1;
        /** v2.19: groesste Ausdehnung in Metern (Massstab der Listenminiatur); partial = Luecke, fehlender Anfang/Schluss. */
        double extM;
        boolean partial;
    }

    /**
     * Gueltige M-Positionen, x = ΔLaenge·cos(mittlere Breite), y = −ΔBreite, Laenge am Datumswechsel entfaltet, getrennt an
     * ungueltigen Paaren, Luecken > 3 s und Unterbrechungen, je Segment vereinfacht (Douglas-Peucker, tol in 0..10000),
     * einheitlich in 0..10000 eingepasst und zentriert, Nord oben. Hoechstens maxPts Punkte (sonst groebere Toleranz, dann
     * kuerzeste Abschnitte weglassen – nie falsch verbinden).
     */
    static Route route(Detail d, int maxPts, double tol) {
        Route r = new Route();
        if (d == null) return r;
        if (d.gpsOff) { r.gpsOff = true; return r; }
        List<int[]> segIdx = new ArrayList<>();
        int segStart = -1, prev = -1;
        int[] order = new int[d.mN];
        int cnt = 0;
        List<Integer> bounds = new ArrayList<>();
        boolean invalidSince = false;
        for (int i = 0; i < d.mN; i++) {
            if (!d.validPos(i)) { if (prev >= 0) invalidSince = true; continue; }
            boolean brk = prev < 0 || invalidSince || d.mMs[i] - d.mMs[prev] > GAP_MS || d.breakBetween(d.mMs[prev], d.mMs[i]);
            if (brk) bounds.add(cnt);
            order[cnt++] = i;
            prev = i; invalidSince = false;
        }
        r.validPoints = cnt;
        if (cnt == 0) return r;
        r.firstI = order[0]; r.lastI = order[cnt - 1];
        double[] x = new double[cnt], y = new double[cnt];
        double latSum = 0, lonU = d.lon[order[0]], prevLon = d.lon[order[0]];
        for (int k = 0; k < cnt; k++) {
            int i = order[k];
            double lo = d.lon[i];
            double dl = lo - prevLon;
            while (dl > 180) dl -= 360;
            while (dl < -180) dl += 360;
            lonU = k == 0 ? lo : lonU + dl;
            prevLon = lo;
            x[k] = lonU; y[k] = d.lat[i]; latSum += d.lat[i];
        }
        double c = Math.cos(Math.toRadians(latSum / cnt));
        double minX = Double.MAX_VALUE, maxX = -Double.MAX_VALUE, minY = Double.MAX_VALUE, maxY = -Double.MAX_VALUE;
        for (int k = 0; k < cnt; k++) {
            x[k] = x[k] * c; y[k] = -y[k];
            minX = Math.min(minX, x[k]); maxX = Math.max(maxX, x[k]); minY = Math.min(minY, y[k]); maxY = Math.max(maxY, y[k]);
        }
        double w = maxX - minX, h = maxY - minY, ext = Math.max(w, h);
        r.extM = ext * Math.PI / 180 * 6_371_000.0;
        r.partial = bounds.size() > 1 || (d.mN > 0 && (d.mMs[r.firstI] - d.mMs[0] > GAP_MS || d.mMs[d.mN - 1] - d.mMs[r.lastI] > GAP_MS));
        double s = ext > 1e-12 ? 10000 / ext : 0;
        double ox = (10000 - w * s) / 2, oy = (10000 - h * s) / 2;
        for (int k = 0; k < cnt; k++) {
            x[k] = s == 0 ? 5000 : ox + (x[k] - minX) * s;
            y[k] = s == 0 ? 5000 : oy + (y[k] - minY) * s;
        }
        bounds.add(cnt);
        for (int b = 0; b + 1 < bounds.size(); b++) segIdx.add(new int[]{bounds.get(b), bounds.get(b + 1)});
        double t = Math.max(0.5, tol);
        List<int[]> out = null;
        for (int iter = 0; iter < 16; iter++) {
            out = new ArrayList<>();
            int total = 0;
            for (int[] sg : segIdx) { int[] p = simplify(x, y, sg[0], sg[1], t); out.add(p); total += p.length / 2; }
            if (total <= maxPts) break;
            t *= 1.7;
        }
        int total = 0;
        for (int[] p : out) total += p.length / 2;
        if (total > maxPts) {                                       // zu viele Abschnitte: kuerzeste weglassen
            List<int[]> sorted = new ArrayList<>(out);
            Collections.sort(sorted, (a, b) -> Double.compare(extent(b), extent(a)));
            Set<int[]> keep = Collections.newSetFromMap(new IdentityHashMap<>());
            int n = 0;
            for (int[] p : sorted) { if (n + p.length / 2 > maxPts) continue; keep.add(p); n += p.length / 2; }
            List<int[]> o2 = new ArrayList<>();
            for (int[] p : out) if (keep.contains(p)) o2.add(p);
            out = o2;
        }
        r.segs = out;
        for (int[] p : out) r.points += p.length / 2;
        return r;
    }

    private static double extent(int[] p) {
        int a = Integer.MAX_VALUE, b = Integer.MIN_VALUE, c = Integer.MAX_VALUE, e = Integer.MIN_VALUE;
        for (int i = 0; i < p.length; i += 2) { a = Math.min(a, p[i]); b = Math.max(b, p[i]); c = Math.min(c, p[i + 1]); e = Math.max(e, p[i + 1]); }
        return (double) (b - a) + (e - c) + p.length * 1e-3;
    }

    /** Douglas-Peucker (iterativ) auf [from, to), Ergebnis als gerundete x,y-Paare ohne direkte Wiederholungen. */
    static int[] simplify(double[] x, double[] y, int from, int to, double tol) {
        int n = to - from;
        if (n <= 0) return new int[0];
        boolean[] keep = new boolean[n];
        keep[0] = true; keep[n - 1] = true;
        ArrayDeque<int[]> st = new ArrayDeque<>();
        if (n > 2) st.push(new int[]{0, n - 1});
        double t2 = tol * tol;
        while (!st.isEmpty()) {
            int[] q = st.pop();
            int a = q[0], b = q[1];
            double ax = x[from + a], ay = y[from + a], bx = x[from + b], by = y[from + b];
            double dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
            double best = -1; int bi = -1;
            for (int i = a + 1; i < b; i++) {
                double px = x[from + i] - ax, py = y[from + i] - ay, d2;
                if (l2 == 0) d2 = px * px + py * py;
                else {
                    double u = Math.max(0, Math.min(1, (px * dx + py * dy) / l2));
                    double ex = px - u * dx, ey = py - u * dy;
                    d2 = ex * ex + ey * ey;
                }
                if (d2 > best) { best = d2; bi = i; }
            }
            if (bi >= 0 && best > t2) { keep[bi] = true; if (bi - a > 1) st.push(new int[]{a, bi}); if (b - bi > 1) st.push(new int[]{bi, b}); }
        }
        int[] o = new int[n * 2];
        int k = 0, lx = Integer.MIN_VALUE, ly = Integer.MIN_VALUE;
        for (int i = 0; i < n; i++) {
            if (!keep[i]) continue;
            int px = (int) Math.round(Math.max(0, Math.min(10000, x[from + i]))), py = (int) Math.round(Math.max(0, Math.min(10000, y[from + i])));
            if (px == lx && py == ly) continue;
            o[k++] = px; o[k++] = py; lx = px; ly = py;
        }
        return Arrays.copyOf(o, k);
    }

    /** v2.19 Listenminiatur: "m<Ausdehnung m>;p<0|1>;" + encode (Massstab ohne Ort, keine Koordinaten). Leer ohne Spur. */
    static String thumb(Route r) {
        String e = encode(r);
        if (e.isEmpty()) return "";
        return "m" + Math.round(Math.max(0, r.extM)) + ";p" + (r.partial ? 1 : 0) + ";" + e;
    }

    // ------------------------------------------------------------------ v2.19 Karte: Positionen fuer den nativen Aufbau
    static final byte GI_BREAK = 1, GI_RESUME = 2, GI_CONT = 4;
    /** Hoechstens so viele Positionen ungekuerzt (12 h bei 1 Hz); laengere Archive gleichmaessig ausgeduennt, Luecken bleiben. */
    static final int GEO_MAX = 43_200;

    static final class Geo {
        int n; int[] ms = new int[0]; double[] lat = new double[0], lon = new double[0]; float[] kmh = new float[0], course = new float[0];
        byte[] flags = new byte[0];
        boolean endpoints;
    }

    private static boolean resumeBetween(Detail d, int a, int b) {
        for (int i = 0; i < d.resN; i++) if (d.res[i] > a && d.res[i] <= b) return true;
        return false;
    }

    /**
     * Gueltige Positionen mit Tempo/Kurs je Zeile; GI_BREAK nach ungueltigen Zeilen und Unterbrechungen, GI_RESUME nach
     * "fortgesetzt". gps=aus -> leer. Ohne Positionen, aber mit Start- und Zielpunkt der Zusammenfassung: zwei getrennte
     * Endpunkte (endpoints). Nur im Speicher, nie geloggt.
     */
    static Geo geo(Detail d, Map<String, String> sum, long durMs) { return geo(d, sum, durMs, GEO_MAX); }

    static Geo geo(Detail d, Map<String, String> sum, long durMs, int max) {
        Geo g = new Geo();
        if (d == null || d.gpsOff) return g;
        int cnt = 0;
        for (int i = 0; i < d.mN; i++) if (d.validPos(i)) cnt++;
        if (cnt == 0) {
            double a = FahrdatenStore.dbl(sum, "startLat", Double.NaN), b = FahrdatenStore.dbl(sum, "startLon", Double.NaN);
            double c = FahrdatenStore.dbl(sum, "zielLat", Double.NaN), e = FahrdatenStore.dbl(sum, "zielLon", Double.NaN);
            if (sum == null || "false".equals(sum.get("gps")) || !FuelFetch.validPos(a, b) || !FuelFetch.validPos(c, e)) return g;
            g.n = 2; g.endpoints = true;
            g.ms = new int[]{0, (int) Math.max(1, Math.min(Integer.MAX_VALUE, durMs))};
            g.lat = new double[]{a, c}; g.lon = new double[]{b, e};
            g.kmh = new float[]{-1, -1}; g.course = new float[]{-1, -1}; g.flags = new byte[]{0, GI_BREAK};
            return g;
        }
        int step = Math.max(1, (cnt + max - 1) / Math.max(1, max));
        int cap = cnt / step + 2;
        g.ms = new int[cap]; g.lat = new double[cap]; g.lon = new double[cap]; g.kmh = new float[cap]; g.course = new float[cap]; g.flags = new byte[cap];
        float[] vk = d.mHas[GPSKMH] && d.mv[GPSKMH].length >= d.mN ? d.mv[GPSKMH] : null;
        float[] vc = d.mHas[KURS] && d.mv[KURS].length >= d.mN ? d.mv[KURS] : null;
        int prev = -1, kept = -1, k = 0, since = 0;
        boolean invalid = false, brk = false, res = false;
        for (int i = 0; i < d.mN; i++) {
            if (!d.validPos(i)) { if (prev >= 0) invalid = true; continue; }
            boolean b = prev >= 0 && (invalid || d.mMs[i] - d.mMs[prev] > GAP_MS || d.breakBetween(d.mMs[prev], d.mMs[i]));
            boolean r = prev >= 0 && resumeBetween(d, d.mMs[prev], d.mMs[i]);
            brk |= b; res |= r;
            prev = i; invalid = false;
            boolean last = i == d.mN - 1;
            if (!(kept < 0 || brk || res || ++since >= step || last || k == 0)) continue;
            if (k >= cap) break;
            g.ms[k] = d.mMs[i]; g.lat[k] = d.lat[i]; g.lon[k] = d.lon[i];
            float v = vk == null ? Float.NaN : vk[i], c = vc == null ? Float.NaN : vc[i];
            g.kmh[k] = Float.isNaN(v) ? -1 : v; g.course[k] = Float.isNaN(c) ? -1 : c;
            g.flags[k] = (byte) ((brk ? GI_BREAK : 0) | (res ? GI_RESUME : 0) | (!brk && !res && kept >= 0 && step > 1 ? GI_CONT : 0));
            k++; kept = i; since = 0; brk = false; res = false;
        }
        g.n = k;
        return g;
    }

    /** Segmente durch '|', Punkte "x,y" durch ' '. */
    static String encode(Route r) {
        if (r == null) return "";
        StringBuilder b = new StringBuilder();
        for (int[] p : r.segs) {
            if (p.length == 0) continue;
            if (b.length() > 0) b.append('|');
            for (int i = 0; i < p.length; i += 2) { if (i > 0) b.append(' '); b.append(p[i]).append(',').append(p[i + 1]); }
        }
        return b.toString();
    }

    // ------------------------------------------------------------------ Verlauf (feste Min/Max-Eimer)
    static final class Series {
        String key, label, unit;
        int dec;
        float min = Float.NaN, max = Float.NaN;
        float[] bmin, bmax;
        long durMs;
        int count;
    }

    /**
     * 512 Eimer ueber 0..durMs, je Eimer Min/Max. Getrennt je zusammenhaengendem Zeitabschnitt: eine Luecke (> 3 s ohne
     * gueltige Probe oder Unterbrechung) laesst mindestens einen Eimer leer; innerhalb eines Abschnitts werden Eimer
     * zwischen zwei Proben auf der Verbindungslinie gefuellt (so, wie die Linie gezeichnet wird).
     */
    static Series bucket(int[] t, float[] v, int n, long durMs, Detail d) {
        Series s = new Series();
        s.durMs = Math.max(1, durMs);
        s.bmin = new float[BUCKETS]; s.bmax = new float[BUCKETS];
        Arrays.fill(s.bmin, Float.NaN); Arrays.fill(s.bmax, Float.NaN);
        boolean[] forced = new boolean[BUCKETS];
        int pT = -1, pB = -1; float pV = Float.NaN;
        for (int i = 0; i < n; i++) {
            float x = v[i];
            int ti = t[i];
            if (Float.isNaN(x) || ti < 0 || ti > s.durMs) continue;
            int b = (int) Math.min(BUCKETS - 1, (long) ti * BUCKETS / s.durMs);
            boolean brk = pT >= 0 && (ti - pT > GAP_MS || (d != null && d.breakBetween(pT, ti)));
            if (brk && b - pB <= 1) { forced[b] = true; s.bmin[b] = Float.NaN; s.bmax[b] = Float.NaN; }
            if (pT >= 0 && !brk && b - pB > 1) {
                for (int k = pB + 1; k < b; k++) {
                    if (forced[k]) continue;
                    double mid = (k + 0.5) * s.durMs / BUCKETS;
                    float iv = (float) (pV + (x - pV) * (mid - pT) / Math.max(1, ti - pT));
                    add(s, k, iv);
                }
            }
            if (!forced[b]) add(s, b, x);
            s.min = Float.isNaN(s.min) ? x : Math.min(s.min, x);
            s.max = Float.isNaN(s.max) ? x : Math.max(s.max, x);
            s.count++;
            pT = ti; pB = b; pV = x;
        }
        return s;
    }

    private static void add(Series s, int b, float v) {
        s.bmin[b] = Float.isNaN(s.bmin[b]) ? v : Math.min(s.bmin[b], v);
        s.bmax[b] = Float.isNaN(s.bmax[b]) ? v : Math.max(s.bmax[b], v);
    }

    /** Alle Verlaufsgroessen mit Daten (kmh, rpm aus S; Spannung … Leistung aus M). */
    static List<Series> series(Detail d) {
        List<Series> out = new ArrayList<>();
        if (d == null) return out;
        long dur = d.durMs();
        add(out, bucket(d.sMs, d.sKmh, d.sN, dur, d), "kmh", "Geschwindigkeit", "km/h", 1);
        add(out, bucket(d.sMs, d.sRpm, d.sN, dur, d), "rpm", "Drehzahl", "U/min", 0);
        int[][] m = {{VOLT, 2}, {AUSSEN, 1}, {TANK, 0}, {ALT, 0}, {GPSKMH, 1}, {NM, 0}, {KW, 1}};
        String[][] names = {{"spannungV", "Spannung", "V"}, {"aussenC", "Außentemperatur", "°C"}, {"tankL", "Tankstand", "L"},
                {"hoeheM", "Höhe", "m"}, {"gpsKmh", "GPS-Tempo", "km/h"}, {"drehmomentNm", "Moment · Modell", "Nm"}, {"leistungKw", "Leistung · Modell", "kW"}};
        for (int i = 0; i < m.length; i++) {
            if (m[i][0] == ALT && d.gpsOff) continue;
            if (d.mv[m[i][0]] == null || d.mv[m[i][0]].length < d.mN) continue;
            add(out, bucket(d.mMs, d.mv[m[i][0]], d.mN, dur, d), names[i][0], names[i][1], names[i][2], m[i][1]);
        }
        return out;
    }

    private static void add(List<Series> out, Series s, String key, String label, String unit, int dec) {
        if (s.count == 0) return;
        s.key = key; s.label = label; s.unit = unit; s.dec = dec;
        out.add(s);
    }

    // ------------------------------------------------------------------ Cursor
    /** Letzte gueltige S-Zeile am oder vor ms (hoechstens 300 ms alt, keine Unterbrechung dazwischen), sonst -1. */
    static int sAt(Detail d, long ms) {
        int i = last(d.sMs, d.sN, ms);
        for (; i >= 0 && ms - d.sMs[i] <= S_HOLD_MS; i--) {
            if (Float.isNaN(d.sKmh[i]) && Float.isNaN(d.sRpm[i])) continue;
            return d.breakBetween(d.sMs[i], (int) ms) ? -1 : i;
        }
        return -1;
    }

    /** Letzte M-Zeile am oder vor ms (hoechstens 1500 ms alt, keine Unterbrechung dazwischen), sonst -1. */
    static int mAt(Detail d, long ms) {
        int i = last(d.mMs, d.mN, ms);
        if (i < 0 || ms - d.mMs[i] > M_HOLD_MS || d.breakBetween(d.mMs[i], (int) ms)) return -1;
        return i;
    }

    private static int last(int[] a, int n, long ms) {
        int lo = 0, hi = n - 1, r = -1;
        while (lo <= hi) { int mid = (lo + hi) >>> 1; if (a[mid] <= ms) { r = mid; lo = mid + 1; } else hi = mid - 1; }
        return r;
    }

    // ------------------------------------------------------------------ Ereignisse (Lesemodus)
    static final class Row {
        final int ms; final String text, origin, kind;
        Row(int ms, String text, String origin, String kind) { this.ms = ms; this.text = text; this.origin = origin; this.kind = kind; }
    }

    static final String DERIVED = "ca. · 1 Hz";
    private static final String[] DOORS = {"Tür vorne links", "Tür vorne rechts", "Tür hinten links", "Tür hinten rechts", "Heckklappe", "Motorhaube"};

    /**
     * Echte Ereignisse (E) und sicher dekodierte Uebergaenge zwischen gueltigen, aufeinanderfolgenden M-Zeilen (gekennzeichnet
     * "ca. · 1 Hz"). Erster Zustand = Ausgangslage, kein Uebergang ueber Luecken oder unbekannte Zustaende. Hoechstens max
     * Zeilen (das Fahrtende bleibt immer enthalten).
     */
    static List<Row> events(Detail d, int max) {
        List<Row> e = new ArrayList<>();
        if (d == null) return e;
        for (Ev v : d.named) {
            Row r = named(v);
            if (r != null) e.add(r);
        }
        List<Row> m = transitions(d);
        List<Row> all = new ArrayList<>(e.size() + m.size());
        int i = 0, j = 0;
        while (i < e.size() || j < m.size()) {                     // stabil nach Zeit mischen
            if (j >= m.size() || (i < e.size() && e.get(i).ms <= m.get(j).ms)) all.add(e.get(i++)); else all.add(m.get(j++));
        }
        if (all.size() > max) {
            Row endRow = null;
            for (Row r : all) if (r.origin.equals("Fahrtende")) endRow = r;
            List<Row> cut = new ArrayList<>(all.subList(0, max - (endRow == null ? 0 : 1)));
            if (endRow != null && !cut.contains(endRow)) cut.add(endRow);
            all = cut;
        }
        return all;
    }

    private static Row named(Ev v) {
        String val = TripFmt.text(v.value);
        switch (v.name) {
            case "motor": return new Row(v.ms, "an".equals(v.value) ? "Motor an" : "aus".equals(v.value) ? "Motor aus" : "Motor " + val, "Motor", "info");
            case "kombi": return new Row(v.ms, "an".equals(v.value) ? "Zündung an" : "aus".equals(v.value) ? "Zündung aus" : "Zündung " + val, "Kombi", "info");
            case "unterbrochen": return new Row(v.ms, "Aufzeichnung unterbrochen" + (val.isEmpty() ? "" : " · " + val), "App", "caution");
            case "fortgesetzt": {
                long gap = lead(v.value);
                int c = v.value.indexOf(", ");
                String rest = c >= 0 ? TripFmt.text(v.value.substring(c + 2)) : "";
                return new Row(v.ms, "Fortgesetzt nach " + (gap >= 0 ? TripFmt.dur(gap) : "unbekannter") + " Lücke" + (rest.isEmpty() ? "" : " · " + rest), "App", "caution");
            }
            case "luecke": {
                long n = lead(v.value);
                return new Row(v.ms, (n >= 0 ? n : 0) + " Ereignisse verworfen · Begrenzung 20/s", "App", "caution");
            }
            case "ende": {
                int q = v.value.indexOf(";motorAusMs=");
                String why = TripFmt.text(q < 0 ? v.value : v.value.substring(0, q));
                long off = q < 0 ? -1 : lead(v.value.substring(q + 12));
                return new Row(v.ms, "Fahrtende · " + why + (off >= 0 ? " · Motor aus bei " + TripFmt.rel(off) : ""), "Fahrtende", "info");
            }
            case "gpsUtc": {
                long u = lead(v.value);
                return u > 0 ? new Row(v.ms, "GPS-Zeit empfangen", "GPS", "info") : null;
            }
            default:
                return new Row(v.ms, TripFmt.text(v.name) + (val.isEmpty() ? "" : " · " + val), "App", "info");
        }
    }

    private static List<Row> transitions(Detail d) {
        List<Row> o = new ArrayList<>();
        if (d.routeOnly || d.mN == 0) return o;
        float[] prev = new float[MF.length];
        Arrays.fill(prev, Float.NaN);
        int pms = -1;
        boolean base = false;
        for (int i = 0; i < d.mN; i++) {
            int t = d.mMs[i];
            boolean gap = pms >= 0 && (t - pms > GAP_MS || d.breakBetween(pms, t));
            if (gap) { Arrays.fill(prev, Float.NaN); }
            float[] cur = new float[MF.length];
            for (int j = 0; j < MF.length; j++) cur[j] = d.mv[j][i];
            if (!base) {
                String b = baseline(d, cur);
                if (b != null) { o.add(new Row(t, "Ausgangslage · " + b, DERIVED, "info")); base = true; }
            }
            // Tueren: nur Bits, die in beiden Zeilen gueltig sind (tuerenBekannt), Altdateien ohne Maske als Rohwert
            if (!Float.isNaN(prev[TUEREN]) && !Float.isNaN(cur[TUEREN]) && prev[TUEREN] != cur[TUEREN]) {
                int a = (int) prev[TUEREN], b = (int) cur[TUEREN];
                if (d.hasDoorMask) {
                    int known = Float.isNaN(prev[TUEREN_OK]) || Float.isNaN(cur[TUEREN_OK]) ? 0 : (int) prev[TUEREN_OK] & (int) cur[TUEREN_OK];
                    for (int bit = 0; bit < 6; bit++) {
                        int mask = 1 << bit;
                        if ((known & mask) == 0 || (a & mask) == (b & mask)) continue;
                        o.add(new Row(t, DOORS[bit] + ((b & mask) != 0 ? " geöffnet" : " geschlossen"), DERIVED, "info"));
                    }
                } else o.add(new Row(t, String.format(Locale.ROOT, "Türbits 0x%02x → 0x%02x (Rohwert)", a, b), DERIVED, "info"));
            }
            flip(o, t, prev, cur, HANDBREMSE, "Handbremse angezogen", "Handbremse gelöst", "info");
            flip(o, t, prev, cur, GURT_F, "Fahrergurt gelöst", "Fahrergurt angelegt", "info");
            flip(o, t, prev, cur, GURT_B, "Beifahrergurt gelöst", "Beifahrergurt angelegt", "info");
            flip(o, t, prev, cur, SITZ_B, "Beifahrersitz besetzt", "Beifahrersitz frei", "info");
            flip(o, t, prev, cur, LICHT, "Licht eingeschaltet", "Licht ausgeschaltet", "info");
            flip(o, t, prev, cur, RUECK, "Rückwärtsgang eingelegt", "Rückwärtsgang heraus", "info");
            if (!Float.isNaN(prev[WARN]) && !Float.isNaN(cur[WARN]) && (prev[WARN] != 0) != (cur[WARN] != 0)) {
                if (cur[WARN] != 0) o.add(new Row(t, "Tempowarnung" + (Float.isNaN(cur[LIMIT]) ? "" : " · Limit " + Math.round(cur[LIMIT]) + " km/h"), "OSM-Anzeige · " + DERIVED, "caution"));
                else o.add(new Row(t, "Tempowarnung beendet", "OSM-Anzeige · " + DERIVED, "info"));
            }
            if (!Float.isNaN(prev[LIMIT]) && !Float.isNaN(cur[LIMIT]) && prev[LIMIT] != cur[LIMIT])
                o.add(new Row(t, "Tempolimit-Anzeige " + Math.round(cur[LIMIT]) + " km/h", "OSM-Anzeige · " + DERIVED, "info"));
            for (int j = 0; j < MF.length; j++) prev[j] = cur[j];
            pms = t;
        }
        return o;
    }

    private static void flip(List<Row> o, int t, float[] p, float[] c, int k, String on, String off, String kind) {
        if (Float.isNaN(p[k]) || Float.isNaN(c[k]) || (p[k] != 0) == (c[k] != 0)) return;
        o.add(new Row(t, c[k] != 0 ? on : off, DERIVED, kind));
    }

    private static String baseline(Detail d, float[] c) {
        List<String> p = new ArrayList<>();
        if (!Float.isNaN(c[LICHT])) p.add(c[LICHT] != 0 ? "Licht an" : "Licht aus");
        if (!Float.isNaN(c[HANDBREMSE])) p.add(c[HANDBREMSE] != 0 ? "Handbremse angezogen" : "Handbremse gelöst");
        if (!Float.isNaN(c[TUEREN]) && d.hasDoorMask && !Float.isNaN(c[TUEREN_OK]) && ((int) c[TUEREN_OK] & 0x1f) == 0x1f)
            p.add(((int) c[TUEREN] & 0x1f) == 0 ? "Türen zu" : "Tür offen");
        if (!Float.isNaN(c[GURT_F])) p.add(c[GURT_F] != 0 ? "Fahrergurt nicht angelegt" : "Fahrergurt angelegt");
        return p.isEmpty() ? null : String.join(" · ", p);
    }
}
