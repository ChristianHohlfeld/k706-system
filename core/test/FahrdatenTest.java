package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.zip.GZIPInputStream;
import java.util.zip.GZIPOutputStream;

/**
 * v2.11 Gegencheck 05/09: Fahrtenbuch-Dateien und Ereignisse auf dem Host (nur synthetische Daten, Temp-Ordner).
 *   bash core/test/run.sh
 */
public class FahrdatenTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    public static void main(String[] a) throws Exception {
        File d = java.nio.file.Files.createTempDirectory("k706-fd").toFile();
        try {
            ids(d);
            gzip(d);
            writeError(d);
            retention(d);
            summary();
            events();
        } finally { rm(d); }
        if (fails > 0) { System.out.println("FahrdatenTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("FahrdatenTest OK — " + checks + " checks");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    static File sub(File d, String n) { File s = new File(d, n); s.mkdirs(); return s; }

    // 1. Zwei Starts in derselben Sekunde -> zwei Paare; alte IDs weiter gueltig
    static void ids(File root) throws Exception {
        File d = sub(root, "ids");
        long w = 946_688_523_000L;                       // synthetisch: 2000-01-01
        Random r = new Random(7);
        String a = FahrdatenStore.newTrip(d, w, r), b = FahrdatenStore.newTrip(d, w, new Random(7));   // gleicher Zufall -> Kollision
        ok(!a.equals(b), "zwei Starts gleiche Sekunde -> verschiedene IDs");
        ok(a.substring(0, 15).equals(b.substring(0, 15)), "gleiche Startsekunde im Praefix");
        ok(new File(d, a + ".csv.gz").isFile() && new File(d, b + ".csv.gz").isFile(), "beide Archive exklusiv angelegt");
        FahrdatenStore.appendMember(new File(d, a + ".csv.gz"), "A\n".getBytes(StandardCharsets.UTF_8));
        FahrdatenStore.appendMember(new File(d, b + ".csv.gz"), "B\n".getBytes(StandardCharsets.UTF_8));
        ok(read(new File(d, a + ".csv.gz")).equals("A\n") && read(new File(d, b + ".csv.gz")).equals("B\n"), "Inhalte getrennt");
        ok(FahrdatenStore.validId("20000101-010203"), "alte ID gueltig");
        ok(FahrdatenStore.validId(a), "neue ID gueltig");
        ok(!FahrdatenStore.validId("20000101-010203-XYZ1") && !FahrdatenStore.validId("../x") && !FahrdatenStore.validId(null), "ungueltige IDs");
        ok("20000101-010203".equals(FahrdatenStore.idOf("20000101-010203.csv.gz")) && (a).equals(FahrdatenStore.idOf(a + ".json")), "idOf");
        ok(FahrdatenStore.idOf("index.json") == null, "idOf fremde Datei");
        ok(FahrdatenStore.idTime(a) > 0, "Startzeit aus ID");
    }

    // 2. Members, abgeschnittene Datei, alte SYNC_FLUSH-Datei
    static void gzip(File root) throws Exception {
        File d = sub(root, "gz");
        File f = new File(d, "20000101-000000-0001.csv.gz");
        StringBuilder all = new StringBuilder();
        for (int i = 0; i < 5; i++) {
            String t = "S," + i + ",1.00,800\n";
            all.append(t);
            FahrdatenStore.appendMember(f, t.getBytes(StandardCharsets.UTF_8));
        }
        ok(read(f).equals(all.toString()), "verkettete Members lesbar (GZIPInputStream)");
        FahrdatenStore.Scan s = FahrdatenStore.scan(f);
        ok(s.members == 5 && !s.tailBad && s.goodEnd == f.length(), "Scan: 5 gueltige Members");
        // Prozessabbruch mitten im naechsten Member simulieren: halbes Member anhaengen
        long good = f.length();
        byte[] half = gz("S,99,2.00,900\nS,100,2.10,910\n");
        try (FileOutputStream o = new FileOutputStream(f, true)) { o.write(half, 0, half.length - 9); }
        ok(FahrdatenStore.scan(f).tailBad, "abgeschnittenes Member erkannt");
        FahrdatenStore.Repair r = FahrdatenStore.repair(f);
        ok(r.changed && r.cutBytes == half.length - 9, "defekter Rest abgeschnitten (" + r.cutBytes + ")");
        String after = read(f);
        ok(after.startsWith(all.toString()), "gueltiger Stand erhalten");
        ok(after.length() >= all.length() && after.endsWith("\n"), "gerettete Zeilen enden mit ganzer Zeile");
        ok(!FahrdatenStore.scan(f).tailBad, "nach Reparatur gueltig");
        ok(f.length() >= good, "Datei nicht kleiner als letzter gueltiger Stand");
        // Bis 2.10: ein einziges Member mit SYNC_FLUSH ohne Abschluss
        File old = new File(d, "20000101-000001.csv.gz");
        try (FileOutputStream fo = new FileOutputStream(old)) {
            GZIPOutputStream g = new GZIPOutputStream(fo, 1024, true);
            g.write("# alt\nS,1,0.00,0\nS,2,0.00,0\n".getBytes(StandardCharsets.UTF_8));
            g.flush();                                   // SYNC_FLUSH, kein finish -> wie Prozessende in 2.10
        }
        boolean threw = false;
        try { read(old); } catch (EOFException e) { threw = true; }
        ok(threw, "alte Datei vor Reparatur: unerwartetes Dateiende");
        FahrdatenStore.Repair r2 = FahrdatenStore.repair(old);
        ok(r2.changed && r2.salvagedBytes > 0, "alte Datei repariert");
        ok(read(old).equals("# alt\nS,1,0.00,0\nS,2,0.00,0\n"), "alte Datei: alle synchronisierten Zeilen gerettet");
        // Muell statt Gzip
        File junk = new File(d, "20000101-000002.csv.gz");
        try (FileOutputStream o = new FileOutputStream(junk)) { o.write("kein gzip".getBytes(StandardCharsets.US_ASCII)); }
        FahrdatenStore.Repair r3 = FahrdatenStore.repair(junk);
        ok(r3.changed && r3.empty && junk.length() == 0, "Muell vollstaendig abgeschnitten");
        File empty = new File(d, "20000101-000003.csv.gz");
        empty.createNewFile();
        FahrdatenStore.Repair r4 = FahrdatenStore.repair(empty);
        ok(!r4.changed && r4.empty, "leere Datei: nichts zu reparieren, leer");
    }

    // Schreibfehler mitten im Member -> Datei bleibt auf altem Stand, Ausnahme kommt an
    static void writeError(File root) throws Exception {
        File d = sub(root, "err");
        File f = new File(d, "20000101-000000-0002.csv.gz");
        FahrdatenStore.appendMember(f, "S,1,0.00,0\n".getBytes(StandardCharsets.UTF_8));
        long len = f.length();
        FahrdatenStore.testWrap = o -> new FilterOutputStream(o) {
            int n;
            @Override public void write(int b) throws IOException { if (++n > 12) throw new IOException("Datentraeger voll (Test)"); out.write(b); }
            @Override public void write(byte[] b, int off, int l) throws IOException { for (int i = 0; i < l; i++) write(b[off + i]); }
        };
        boolean threw = false;
        try { FahrdatenStore.appendMember(f, "S,2,0.00,0\nS,3,0.00,0\n".getBytes(StandardCharsets.UTF_8)); }
        catch (IOException e) { threw = true; }
        finally { FahrdatenStore.testWrap = null; }
        ok(threw, "Schreibfehler wird gemeldet");
        ok(f.length() == len, "halbes Member zurueckgeschnitten");
        ok(read(f).equals("S,1,0.00,0\n") && !FahrdatenStore.scan(f).tailBad, "Archiv nach Schreibfehler gueltig");
        FahrdatenStore.appendMember(f, "S,2,0.00,0\n".getBytes(StandardCharsets.UTF_8));
        ok(read(f).equals("S,1,0.00,0\nS,2,0.00,0\n"), "Wiederholung danach angehaengt");
    }

    // 3. Grenzen: Paare gemeinsam, Bilanz nur bei Erfolg, Waisen
    static void retention(File root) throws Exception {
        File d = sub(root, "ret");
        String[] ids = {"20000101-000001", "20000102-000001-00aa", "20000103-000001-00bb", "20000104-000001-00cc"};
        for (String id : ids) { blob(new File(d, id + ".csv.gz"), 1000); blob(new File(d, id + ".json"), 100); }
        blob(new File(d, "20000105-000001-00dd.json"), 50);                 // verwaiste Zusammenfassung
        blob(new File(d, "20000104-000001-00cc.json.tmp"), 10);             // abgebrochenes atomares Schreiben
        blob(new File(d, "index.json"), 10);                                 // fremde Datei bleibt
        FahrdatenStore.Bilanz r = FahrdatenStore.retention(d, 2300, 4000, 0, System.currentTimeMillis(), Collections.<String>emptyList());
        ok(r.orphans == 2, "Waisen bereinigt (" + r.orphans + ")");
        ok(!new File(d, ids[0] + ".csv.gz").exists() && !new File(d, ids[0] + ".json").exists(), "aelteste Fahrt als Paar geloescht");
        ok(!new File(d, ids[1] + ".csv.gz").exists() && !new File(d, ids[1] + ".json").exists(), "zweitaelteste als Paar geloescht");
        ok(new File(d, ids[2] + ".json").exists() && new File(d, ids[3] + ".csv.gz").exists(), "neuere bleiben");
        ok(r.trips == 2 && r.bytes == 2200 && r.deleted == 2, "Bilanz " + r.trips + "/" + r.bytes);
        ok(new File(d, "index.json").exists(), "fremde Datei unberuehrt");
        // Anzahlgrenze + Schutz der laufenden Fahrt
        FahrdatenStore.Bilanz r2 = FahrdatenStore.retention(d, Long.MAX_VALUE, 0, 0, System.currentTimeMillis(), Collections.singletonList(ids[2]));
        ok(new File(d, ids[2] + ".csv.gz").exists() && !new File(d, ids[3] + ".csv.gz").exists(), "laufende Fahrt geschuetzt, andere geloescht");
        ok(r2.trips == 1, "Anzahl nach Schutz");
        // Loeschfehler: Ordner ohne Schreibrecht -> Bilanz unveraendert
        File e = sub(root, "ret-ro");
        blob(new File(e, "20000101-000009.csv.gz"), 1000); blob(new File(e, "20000101-000009.json"), 100);
        e.setWritable(false, false);
        boolean ro;
        try { ro = !new File(e, "probe").createNewFile(); } catch (IOException x) { ro = true; }
        if (ro) {
            FahrdatenStore.Bilanz r3 = FahrdatenStore.retention(e, 10, 4000, 0, System.currentTimeMillis(), Collections.<String>emptyList());
            ok(r3.deleteFailed == 1 && r3.trips == 1 && r3.bytes == 1100, "Loeschfehler: Bilanz bleibt");
        } else System.out.println("  info Loeschfehler-Test uebersprungen (root)");
        e.setWritable(true, true);
        // Zeitliche Frist
        File t = sub(root, "ret-age");
        File oldCsv = new File(t, "20000101-000001-0001.csv.gz"), newCsv = new File(t, "20000101-000002-0002.csv.gz");
        blob(oldCsv, 10); blob(newCsv, 10);
        long now = System.currentTimeMillis();
        oldCsv.setLastModified(now - 10L * 86_400_000L); newCsv.setLastModified(now - 3_600_000L);
        FahrdatenStore.Bilanz r4 = FahrdatenStore.retention(t, Long.MAX_VALUE, 4000, 7L * 86_400_000L, now, Collections.<String>emptyList());
        ok(!oldCsv.exists() && newCsv.exists() && r4.trips == 1, "Frist 7 Tage");
    }

    // 4. km-Quelle, -1,0 °C, 0 L
    static void summary() {
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = "20000101-000000-0003"; s.startWall = 946_684_800_000L; s.endWall = s.startWall + 120_000;
        s.odo0 = 12345; s.odo1 = 12345;
        long t = 1000;
        for (int i = 0; i < 360; i++) { s.sample(t, 36f, 1500f); t += 100; }     // 36 km/h x 36 s = 0,36 km
        s.fuel0 = 0f; s.fuel1 = 0f; s.tMin = -1.0f; s.tMax = -1.0f; s.voltMin = Float.NaN;
        String j = s.json();
        ok(j.contains("\"km\":0.4") && j.contains("\"kmQuelle\":\"integriert\""), "kurzer Weg integriert: " + pick(j, "km"));
        ok(j.contains("\"aussenMinC\":-1.0") && j.contains("\"aussenMaxC\":-1.0"), "-1,0 °C bleibt gueltig");
        ok(j.contains("\"tankStartL\":0.0") && j.contains("\"tankEndeL\":0.0"), "0 L bleibt gueltig");
        ok(j.contains("\"spannungMinV\":null"), "unbekannte Spannung feldbezogen null");
        ok(j.contains("\"kmStandStart\":12345"), "Kilometerstand");
        s.odo1 = 12395;
        ok(s.json().contains("\"km\":50.0") && s.json().contains("\"kmQuelle\":\"kmStand\""), "lange Strecke aus Kilometerstand");
        FahrdatenStore.Summary u = new FahrdatenStore.Summary();
        u.id = "20000101-000000-0004";
        String k = u.json();
        ok(k.contains("\"kmStandStart\":null") && k.contains("\"tankStartL\":null") && k.contains("\"aussenMinC\":null"), "unbekannt = null");
        u.endReason = "unterbrochen: Update \"x\"";
        ok(u.json().contains("\"endeGrund\":\"unterbrochen: Update \\\"x\\\"\""), "endeGrund escaped");
    }

    static String pick(String j, String k) { int i = j.indexOf("\"" + k + "\":"); return i < 0 ? "?" : j.substring(i, Math.min(j.length(), i + 20)); }

    // 5. Ereignisse: Pruefsumme, volle Nutzlast, Begrenzung mit Nachlieferung
    static void events() {
        FahrdatenEvents e = new FahrdatenEvents();
        StringBuilder out = new StringBuilder();
        long t0 = 1_000;
        // ungueltige Pruefsumme -> kein Ereignis
        byte[] bad = frame(0x41, new int[]{0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
        bad[bad.length - 1] ^= 0x55;
        e.onFrame(2_000, t0, bad, out);
        ok(out.length() == 0 && e.invalid == 1, "ungueltige Pruefsumme verworfen");
        // 41/01 Aenderung erst in Byte 9 (bis 2.10 nur 8 Bytes verglichen)
        int[] p = {0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        e.onFrame(2_000, t0, frame(0x41, p), out);
        int n0 = lines(out);
        p[9] = 0x40;
        e.onFrame(2_010, t0, frame(0x41, p), out);
        ok(lines(out) == n0 + 1 && out.toString().contains("41/01,01000000000000000040"), "Aenderung in Byte 9 erkannt");
        // 0x24: Aenderung in Byte 3 (bis 2.10 nur 2 Bytes)
        e.onFrame(2_020, t0, frame(0x24, new int[]{0x04, 0x00, 0x00}), out);
        e.onFrame(2_030, t0, frame(0x24, new int[]{0x04, 0x00, 0x01}), out);
        ok(out.toString().contains("24,040001"), "0x24 Byte 3 erkannt");
        // 41/02 (S-Zeilen) und Wiederholung ohne Aenderung -> kein Ereignis
        int before = lines(out);
        e.onFrame(2_040, t0, frame(0x41, new int[]{0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}), out);
        e.onFrame(2_050, t0, frame(0x24, new int[]{0x04, 0x00, 0x01}), out);
        ok(lines(out) == before, "keine Ereignisse fuer 41/02 und unveraenderte Rahmen");

        // 21 Aenderungen in einer Sekunde
        FahrdatenEvents f = new FahrdatenEvents();
        StringBuilder o = new StringBuilder();
        long w = 10_000;
        for (int i = 1; i <= 21; i++) f.onFrame(w + i, t0, frame(0x41, new int[]{0x01, i, 0, 0, 0, 0}), o);
        ok(lines(o) == 20, "20 Ereignisse in der ersten Sekunde (" + lines(o) + ")");
        ok(f.droppedTotal == 1, "verworfenes Ereignis gezaehlt");
        // Wiederholung der 21. Aenderung 2 s spaeter -> wird gemeldet (Vergleichsspeicher nicht fortgeschrieben)
        f.onFrame(w + 2_000, t0, frame(0x41, new int[]{0x01, 21, 0, 0, 0, 0}), o);
        String s = o.toString();
        ok(s.contains(",luecke,1\n"), "Lueckenmarke");
        ok(s.contains("41/01,011500000000"), "Aenderung 21 nachgeliefert");
        int count21 = 0; for (String l : s.split("\n")) if (l.endsWith("41/01,011500000000")) count21++;
        ok(count21 == 1, "Aenderung 21 genau einmal (" + count21 + ")");
        // Nachlieferung auch ohne neuen Frame (tick)
        FahrdatenEvents g = new FahrdatenEvents();
        StringBuilder q = new StringBuilder();
        for (int i = 1; i <= 25; i++) g.onFrame(w + i, t0, frame(0x24, new int[]{i, 0}), q);
        g.tick(w + 500, t0, q);
        ok(lines(q) == 20, "tick im selben Fenster liefert nichts");
        g.tick(w + 1_100, t0, q);
        ok(q.toString().contains(",luecke,5\n") && q.toString().endsWith("24,1900\n"), "tick liefert letzten Zustand nach");
        // Fahrtende: drain
        FahrdatenEvents h = new FahrdatenEvents();
        StringBuilder z = new StringBuilder();
        for (int i = 1; i <= 22; i++) h.onFrame(w + i, t0, frame(0x24, new int[]{i, 1}), z);
        h.drain(w + 30, t0, z);
        ok(z.toString().contains(",luecke,2\n") && z.toString().endsWith("24,1601\n"), "drain beim Fahrtende");
        // MCU-Signale
        StringBuilder m = new StringBuilder();
        FahrdatenEvents k = new FahrdatenEvents();
        k.onFrame(w, t0, new byte[]{0x28, 1}, m); k.onFrame(w + 1, t0, new byte[]{0x28, 1}, m); k.onFrame(w + 2, t0, new byte[]{0x28, 0}, m);
        ok(lines(m) == 2 && m.toString().contains("mcu28,1") && m.toString().contains("mcu28,0"), "MCU-Ereignisse");
        // zu kurzer Rahmen
        k.onFrame(w + 3, t0, new byte[]{0x41, 0x2e, 0x24, 5, 1}, m);
        ok(k.invalid == 1, "zu kurzer Rahmen ungueltig");
    }

    /** MCU-Rahmen 41 2E typ len daten cs (cs = ~(typ+len+daten)). */
    static byte[] frame(int type, int[] data) {
        byte[] b = new byte[5 + data.length];
        b[0] = 0x41; b[1] = 0x2e; b[2] = (byte) type; b[3] = (byte) data.length;
        int s = type + data.length;
        for (int i = 0; i < data.length; i++) { b[4 + i] = (byte) data[i]; s += data[i] & 0xff; }
        b[4 + data.length] = (byte) (s ^ 0xff);
        return b;
    }

    static int lines(StringBuilder s) { int n = 0; for (int i = 0; i < s.length(); i++) if (s.charAt(i) == '\n') n++; return n; }

    static String read(File f) throws IOException {
        try (InputStream in = new GZIPInputStream(new FileInputStream(f))) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[4096]; int n;
            while ((n = in.read(b)) > 0) o.write(b, 0, n);
            return new String(o.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    static byte[] gz(String s) throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (GZIPOutputStream g = new GZIPOutputStream(o)) { g.write(s.getBytes(StandardCharsets.UTF_8)); }
        return o.toByteArray();
    }

    static void blob(File f, int n) throws IOException { try (FileOutputStream o = new FileOutputStream(f)) { o.write(new byte[n]); } }
}
