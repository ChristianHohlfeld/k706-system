package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.15 Lesemodell des Fahrtenbuchs (TripReader/TripText): Liste, Detail, Gzip-Members, Kopfzeilen, Spur, Verlauf,
 * Ereignisse, Messwerte am Cursor. Nur synthetische Fahrten im Temp-Ordner; Positionen liegen erkennbar kuenstlich im
 * Golf von Guinea (Breite ~1°, Laenge ~2°) bzw. am Datumswechsel.
 *   bash core/test/run.sh
 */
public class TripReaderTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    static void eq(Object a, Object b, String what) { ok(Objects.equals(a, b), what + " (ist: " + a + ", soll: " + b + ")"); }

    public static void main(String[] a) throws Exception {
        TimeZone.setDefault(TimeZone.getTimeZone("Europe/Berlin"));
        File d = java.nio.file.Files.createTempDirectory("k706-trip").toFile();
        try {
            listing(sub(d, "list"));
            midnight(sub(d, "mitternacht"));
            sameSecond(sub(d, "sekunde"));
            liveOnce(sub(d, "live"));
            truncated(sub(d, "teil"));
            noJson(sub(d, "ohnejson"));
            columns(sub(d, "spalten"));
            gpsOff(sub(d, "gpsaus"));
            invalid(sub(d, "ungueltig"));
            deletion(sub(d, "weg"));
            route(sub(d, "spur"));
            seriesAndWindow(sub(d, "verlauf"));
            events(sub(d, "ereignisse"));
            geoMap(sub(d, "karte"));
        } finally { rm(d); }
        if (fails > 0) { System.out.println("TripReaderTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("TripReaderTest OK — " + checks + " checks");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    static File sub(File d, String n) { File s = new File(d, n); s.mkdirs(); return s; }

    // ------------------------------------------------------------------ synthetische Fahrten
    static long wall(int y, int mo, int day, int h, int mi, int s) {
        Calendar c = Calendar.getInstance(TimeZone.getDefault());
        c.clear(); c.set(y, mo - 1, day, h, mi, s);
        return c.getTimeInMillis();
    }

    static String head(long start, boolean gpsOff) {
        return "# k706-fahrdaten v1;start=" + FahrdatenStore.iso(start) + ";version=2.14.0;zeit=ms seit Fahrtbeginn;leer=unbekannt;fahrt=Motor an bis Motor aus"
                + (gpsOff ? ";gps=aus" : "") + "\n" + TripReader.DEF_S + "\n" + TripReader.DEF_M + "\n" + TripReader.DEF_E + "\n";
    }

    /** M-Zeile im Format 1 (Spaltenfolge wie Fahrdaten.M_HEAD). Position NaN = leer. */
    static String m(int ms, long wall, double lat, double lon, int licht, int tueren, int handbremse) {
        String pos = Double.isNaN(lat) ? "," : String.format(Locale.ROOT, "%.5f,%.5f", lat, lon);
        return "M," + ms + "," + (wall + ms) + ",14.10,3.5,43,1000,60,14.1,0.12,50,0," + pos + ",120,48.0,90,9,1," + licht + "," + tueren + ","
                + handbremse + ",0,,,1.5,0,31\n";
    }

    static String s(int ms, double kmh, int rpm) { return String.format(Locale.ROOT, "S,%d,%.2f,%d\n", ms, kmh, rpm); }

    static String summary(String id, long start, long durMs, double km, boolean gps, int resumes, long gapMs) {
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = id; s.startWall = start; s.endWall = start + durMs; s.durMs = durMs; s.moveMs = durMs - 60_000; s.kmInt = km;
        s.vmax = 103; s.rpmMax = 3640; s.samples = 1000; s.gps = gps; s.resumes = resumes; s.gapMs = gapMs; s.endReason = "Motor aus";
        if (gps) { s.position(1.0, 2.0); s.position(1.01, 2.01); }
        return s.json();
    }

    static void put(File d, String id, String text) throws IOException {
        FahrdatenStore.appendMember(new File(d, id + FahrdatenStore.CSV), text.getBytes(StandardCharsets.UTF_8));
    }

    static void json(File d, String id, String j) throws IOException { FahrdatenStore.writeAtomic(new File(d, id + FahrdatenStore.JSON), j); }

    /** Fahrt mit n Sekunden: S 10 Hz, M 1 Hz mit Position, Ereignisse Motor an/aus. */
    static String trip(File d, long start, int secs, Random r, boolean gps) throws IOException {
        String id = FahrdatenStore.newTrip(d, start, r);
        StringBuilder b = new StringBuilder(head(start, !gps));
        b.append("E,0,motor,an\n");
        for (int t = 0; t < secs; t++) {
            for (int k = 0; k < 10; k++) b.append(s(t * 1000 + k * 100, 30 + 20 * Math.sin(t / 10.0), 1500 + t));
            b.append(m(t * 1000 + 50, start, gps ? 1.0 + t * 0.0002 : Double.NaN, 2.0 + t * 0.0001, t > secs / 2 ? 1 : 0, 0, t < 3 ? 1 : 0));
            if (t % 20 == 19) { put(d, id, b.toString()); b.setLength(0); }
        }
        b.append("E,").append(secs * 1000).append(",ende,Motor aus;motorAusMs=").append(secs * 1000 - 500).append('\n');
        put(d, id, b.toString());
        json(d, id, summary(id, start, secs * 1000L, secs / 100.0, gps, 0, 0));
        return id;
    }

    static List<String> detail(File d, String id, TripReader.Live live) throws IOException {
        TripReader.Detail det = TripReader.read(d, id, live, null, null);
        TripText.View v = TripText.view(det.item, live, det);
        FuelCalc.Result fr = TripText.fuel(det.item.sum, v, FuelStore.read(d, id), null, TripText.Model.of(det));   // wie TripBridge.open
        return TripText.detail(7, det, v, fr, null, null);
    }

    static String find(List<String> l, String prefix) { for (String s : l) if (s.startsWith(prefix)) return s; return null; }

    static int count(List<String> l, String prefix) { int n = 0; for (String s : l) if (s.startsWith(prefix)) n++; return n; }

    // ------------------------------------------------------------------ Tests
    static void listing(File d) throws Exception {
        TripReader.Live live = new TripReader.Live();
        TripReader.Page p = TripReader.list(d, live, 0, 48);
        eq(p.total, 0, "0 Fahrten");
        ok(p.items.isEmpty(), "leere Liste");
        ok(!TripReader.list(null, live, 0, 48).ready, "Ordner nicht bereit -> laden");
        String one = trip(d, wall(2026, 12, 26, 9, 32, 0), 120, new Random(1), true);
        p = TripReader.list(d, live, 0, 48);
        eq(p.total, 1, "1 Fahrt");
        TripReader.Item it = p.items.get(0);
        eq(it.id, one, "ID der Zeile");
        ok(it.sum != null && it.hasJson, "Zusammenfassung ohne CSV-Entpacken");
        String two = trip(d, wall(2026, 12, 27, 12, 6, 0), 60, new Random(2), false);
        String three = trip(d, wall(2026, 12, 28, 16, 12, 0), 90, new Random(3), true);
        p = TripReader.list(d, live, 0, 48);
        eq(p.total, 3, "3 Fahrten");
        eq(p.items.get(0).id, three, "neueste zuerst");
        eq(p.items.get(2).id, one, "aelteste zuletzt");
        p = TripReader.list(d, live, 1, 1);
        ok(p.items.size() == 1 && p.items.get(0).id.equals(two) && p.offset == 1, "Seite ab Offset");
        TripText.View v = TripText.view(TripReader.item(d, three, live), live, null);
        String[] st = TripText.status(v, null);
        String row = TripText.listRow(v, st, TripText.fuel(v.m, v, null, null), "");
        String[] f = row.split("\t", -1);
        eq(f.length, 13, "13 Felder je Zeile");
        eq(f[0] + "|" + f[1] + "|" + f[2] + "|" + f[3], "T|" + three + "|28.12.2026|16:12 – 16:13", "Datum und Zeitspanne");
        eq(f[10] + "|" + f[11], "gps|GPS-Spur", "Status GPS-Spur");
        eq(f[8], "—", "ohne Profil kein Betrag");
        TripText.View v2 = TripText.view(TripReader.item(d, two, live), live, null);
        eq(TripText.status(v2, null)[0], "nogps", "Ohne GPS");
        List<String> dl = detail(d, three, live);
        eq(dl.get(0), "D\t7\t" + three + "\tok", "Antwortkopf");
        eq(dl.get(1), "H\t28.12.2026 / 16:12 – 16:13", "Kopfzeile");
        ok(find(dl, "O\tDatum\t28.12.2026") != null && find(dl, "O\tSpitze\t103 km/h") != null, "Uebersicht");
        ok(find(dl, "R\t") != null && find(dl, "R\t").length() > 3, "Spur vorhanden");
        // v2.19: erster/letzter Fix nur noch als Uhrzeit, keine Koordinaten mehr im Detailprotokoll (Karte ueber Native.tripGeo)
        String rt = find(dl, "RT\t");
        ok(rt != null && rt.startsWith("RT\t16:12:00\t"), "erster Fix mit Uhrzeit: " + rt);
        ok(find(dl, "RF\t") == null, "keine Koordinatenzeile mehr");
        boolean noPos = true;
        for (String l : dl) if (l.contains("° N") || l.contains("° O")) noPos = false;
        ok(noPos, "keine Position im Detailprotokoll");
        ok(count(dl, "P\t") >= 9, "Verlaufsgroessen mit Daten");
        ok(find(dl, "Q\tDatei\t" + three + ".csv.gz") != null, "Datei & Qualitaet");
        // v2.16: Liter aus den Motordaten des Archivs (Fahrt vor 2.16 ohne Modellwert), unabhaengig nachgerechnet:
        // 900 Proben (10 Hz, 1500 + s U/min), Leistung 14,1 kW aus der 1-Hz-Zeile; die erste Sekunde steht die Zeile erst nach
        // den Proben in der Datei -> 0,9 s ohne Leistung
        double ml = FuelModel.rateMlS(1500, Float.NaN) * 0.9;
        for (int i = 9; i < 899; i++) ml += FuelModel.rateMlS(1500 + i / 10, 14.1f) * 0.1;
        String lit = "ca. " + TripFmt.liters(Math.round(ml * 1000), 2);
        ok(find(dl, "O\tLiter\t" + lit) != null, "Liter aus Motordaten ohne Profil: " + lit + " / " + find(dl, "O\tLiter"));
        ok(find(dl, "FM\tMotordaten · Tankabgleich sammelt") != null, "Verbrauchsquelle Motordaten");
        String fb = find(dl, "FB\t");
        ok(fb != null && fb.startsWith("FB\t—\t") && !fb.contains("Verbrauchsprofil"), "ohne Preis kein Betrag, kein Profil gefordert: " + fb);
    }

    static void midnight(File d) throws Exception {
        long start = wall(2026, 12, 28, 23, 50, 0);
        String id = FahrdatenStore.newTrip(d, start, new Random(9));
        put(d, id, head(start, false) + s(0, 10, 900) + "E,0,motor,an\n");
        json(d, id, summary(id, start, 30 * 60_000L, 12, false, 0, 0));
        TripText.View v = TripText.view(TripReader.item(d, id, null), null, null);
        eq(TripText.span(v), "23:50 – 00:20 +1", "Folgetag kenntlich");
        eq(TripFmt.date(v.start), "28.12.2026", "Datum des Starts");
    }

    static void sameSecond(File d) throws Exception {
        long w = wall(2026, 12, 20, 8, 0, 0);
        String a = FahrdatenStore.newTrip(d, w, new Random(7)), b = FahrdatenStore.newTrip(d, w, new Random(7));
        put(d, a, head(w, true) + s(100, 11, 800));
        put(d, b, head(w, true) + s(100, 22, 900));
        json(d, a, summary(a, w, 60_000, 1, false, 0, 0));
        json(d, b, summary(b, w, 60_000, 2, false, 0, 0));
        TripReader.Page p = TripReader.list(d, null, 0, 48);
        eq(p.total, 2, "zwei IDs in derselben Sekunde");
        ok(!a.equals(b), "verschiedene IDs");
        TripReader.Detail da = TripReader.read(d, a, null, null, null), db = TripReader.read(d, b, null, null, null);
        ok(da.sKmh[0] == 11f && db.sKmh[0] == 22f, "jede Zeile oeffnet genau ihre ID");
    }

    static void liveOnce(File d) throws Exception {
        long w = wall(2026, 12, 21, 10, 0, 0);
        String old = trip(d, w, 30, new Random(11), true);
        String pend = FahrdatenStore.newTrip(d, w + 3_600_000, new Random(12));
        put(d, pend, head(w + 3_600_000, false) + s(0, 0, 800));
        String run = FahrdatenStore.newTrip(d, w + 7_200_000, new Random(13));
        put(d, run, head(w + 7_200_000, false) + s(0, 0, 800) + s(100, 5, 900) + m(50, w + 7_200_000, 1.0, 2.0, 0, 0, 0));
        long confirmed = new File(d, run + ".csv.gz").length();
        put(d, run, s(200, 6, 950));                                   // noch nicht bestaetigt (ausstehend)
        // offen.json gehoert zur laufenden Fahrt
        FahrdatenStore.Offen o = new FahrdatenStore.Offen();
        o.sum = new FahrdatenStore.Summary(); o.sum.id = run; o.sum.startWall = w + 7_200_000; o.sum.samples = 2;
        o.relMs = 150; o.uptime = 1; o.wall = w + 7_200_150;
        FahrdatenStore.writeAtomic(new File(d, FahrdatenStore.OPEN), o.json());
        TripReader.Live live = new TripReader.Live();
        live.runId = run; live.pendingId = pend; live.confirmedId = run; live.confirmedLen = confirmed;
        live.runStartWall = w + 7_200_000; live.runRelMs = 300;
        List<String> ids = TripReader.ids(d, live);
        eq(ids.size(), 3, "laufende und fortsetzbare Fahrt je genau einmal");
        eq(new HashSet<>(ids).size(), 3, "keine Doppelten");
        live.runId = "20261221-130000-beef";                          // laufende Fahrt noch ohne Datei im Listing
        eq(TripReader.ids(d, live).size(), 4, "laufende Fahrt eingefuegt");
        live.runId = run;
        TripReader.Page p = TripReader.list(d, live, 0, 48);
        TripReader.Item ri = p.items.get(0);
        ok(ri.id.equals(run) && ri.run && ri.fromOpen, "laufend aus offen.json");
        ok(p.items.get(1).pause, "fortsetzbar markiert");
        TripText.View v = TripText.view(ri, live, null);
        eq(TripText.status(v, null)[1], "Läuft", "Status Läuft");
        ok(TripText.span(v).endsWith("jetzt"), "Startzeit bis jetzt");
        eq(TripText.status(TripText.view(p.items.get(1), live, null), null)[1], "Pausiert", "Status Pausiert");
        TripReader.Detail det = TripReader.read(d, run, live, null, null);
        eq(det.sN, 2, "nur bestaetigter Stand gelesen");
        ok(det.pending && !det.tailBad, "Rest ausstehend, kein Teilarchiv");
        String st = TripText.status(TripText.view(det.item, live, det), det)[2];
        ok(st.startsWith("Bis ") && st.endsWith(" gespeichert"), "Bis … gespeichert: " + st);
    }

    static void truncated(File d) throws Exception {
        long w = wall(2026, 12, 22, 7, 0, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(21));
        put(d, id, head(w, true) + s(0, 1, 800) + s(100, 2, 800));
        put(d, id, s(200, 3, 800) + s(300, 4, 800));
        File f = new File(d, id + ".csv.gz");
        long good = f.length();
        File tmp = new File(d, "x.gz");
        FahrdatenStore.appendMember(tmp, (s(400, 5, 800) + s(500, 6, 800)).getBytes(StandardCharsets.UTF_8));
        byte[] third = FahrdatenStore.readAll(tmp);
        tmp.delete();
        try (FileOutputStream o = new FileOutputStream(f, true)) { o.write(third, 0, third.length - 6); }   // Abschluss fehlt
        json(d, id, summary(id, w, 60_000, 1, false, 0, 0));
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        eq(det.members, 2, "zwei lesbare Members");
        eq(det.sN, 4, "Daten der lesbaren Members");
        ok(det.tailBad, "Teilarchiv erkannt");
        eq(det.skippedBytes, f.length() - good, "ausgesparte Bytes");
        eq(f.length(), good + third.length - 6, "Quelldatei unveraendert (kein Kuerzen)");
        String[] st = TripText.status(TripText.view(det.item, null, det), det);
        ok(st[0].equals("part") && st[3].equals("1") && st[2].startsWith("Teilarchiv"), "Teilweise mit caution: " + st[2]);
        // CRC-Fehler im letzten Member
        String id2 = FahrdatenStore.newTrip(d, w + 1000, new Random(22));
        put(d, id2, head(w, true) + s(0, 1, 800));
        put(d, id2, s(100, 2, 800));
        File f2 = new File(d, id2 + ".csv.gz");
        byte[] all = FahrdatenStore.readAll(f2);
        all[all.length - 6] ^= 0x55;
        try (FileOutputStream o = new FileOutputStream(f2)) { o.write(all); }
        TripReader.Detail d2 = TripReader.read(d, id2, null, null, null);
        ok(d2.members == 1 && d2.sN == 1 && d2.tailBad, "Pruefsummenfehler: letztes Member ausgespart");
    }

    static void noJson(File d) throws Exception {
        long w = wall(2026, 12, 23, 18, 0, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(31));
        StringBuilder b = new StringBuilder(head(w, true));
        for (int i = 0; i < 100; i++) b.append(s(i * 100, 36, 2000));
        put(d, id, b.toString());
        TripReader.Item it = TripReader.item(d, id, null);
        ok(it.sum == null && !it.hasJson, "Zusammenfassung fehlt");
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        TripText.View v = TripText.view(it, null, det);
        eq(TripText.status(v, det)[0], "part", "ohne Summary: Teilweise");
        ok(!Double.isNaN(v.km) && v.km > 0 && v.vmax == 36, "Werte aus dem lesbaren Archiv");
        TripText.View lv = TripText.view(it, null, null);
        eq(TripText.kmText(lv), "—", "Liste ohne Summary: Strecke fehlt");
        eq(TripText.listRow(lv, TripText.status(lv, null), TripText.fuel(null, lv, null, null), "").split("\t", -1)[2], "23.12.2026", "Datum aus der ID");
        // Summary mit unbekannten Nullen (Prozessende ohne Abschluss, keine Proben)
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = id; s.complete = false; s.endReason = "Prozessende ohne Abschluss"; s.startWall = w; s.endWall = w + 10_000;
        json(d, id, s.json());
        TripText.View z = TripText.view(TripReader.item(d, id, null), null, null);
        eq(TripText.kmText(z), "—", "0 km ohne Proben = fehlend");
        eq(TripText.fuel(z.m, z, null, null).amountText, "—", "keine 0,00 €");
    }

    static void columns(File d) throws Exception {
        long w = wall(2026, 12, 24, 11, 0, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(41));
        String text = "# k706-fahrdaten v1;start=x;version=9.9.9\n"
                + "#S,ms,kmh,neuS,rpm\n"
                + "#M,ms,zukunft,wandUhr,spannungV,lat,lon,licht\n"
                + "#E,ms,name,wert\n"
                + "S,100,12.50,abc,800\n"
                + "S,200,13.00,,900,,\n"                                    // leere Endspalten
                + "M,150,7,1234,12.30,,,1,,\n"
                + "E,300,ende,Motor aus, Test, mit Kommas;motorAusMs=250\n"
                + "E,310,24,0102ff\n"
                + "Q,unbekannt\n"
                + "S,xyz,1,1\n";
        StringBuilder big = new StringBuilder("E,320,riesig,");
        while (big.length() < TripReader.MAX_LINE + 100) big.append('x');
        put(d, id, text + big + "\n" + "S,400,14.00,,1000\n");
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        eq(det.sN, 3, "S nach Kopfnamen, unbekannte Spalte toleriert");
        ok(det.sKmh[0] == 12.5f && det.sRpm[0] == 800f && det.sRpm[1] == 900f, "kmh/rpm per Name");
        eq(det.mN, 1, "M gelesen");
        ok(det.mWall[0] == 1234 && det.mv[TripReader.VOLT][0] == 12.3f && det.mv[TripReader.LICHT][0] == 1f, "M per Name trotz neuer Spalte");
        ok(Float.isNaN(det.mv[TripReader.TANK][0]), "fehlende Spalte = unbekannt");
        ok(!det.hasDoorMask, "ohne tuerenBekannt keine Maske");
        eq(det.badLines, 3, "fehlerhafte Zeilen gezaehlt (Typ Q, ms xyz, > 16 KiB)");
        TripReader.Ev ende = null, hex = null;
        for (TripReader.Ev e : det.raw) { if (e.name.equals("ende")) ende = e; if (e.name.equals("24")) hex = e; }
        ok(ende != null && ende.value.equals("Motor aus, Test, mit Kommas;motorAusMs=250"), "E nur an den ersten drei Kommas getrennt");
        eq(det.motorAusMs, 250L, "motorAusMs");
        ok(hex != null && hex.value.equals("0102ff"), "Rohdaten (Hex) erhalten");
        List<TripReader.Row> rows = TripReader.events(det, 400);
        boolean fe = false, rawShown = false;
        for (TripReader.Row r : rows) { if (r.text.startsWith("Fahrtende · Motor aus, Test, mit Kommas · Motor aus bei +00:00")) fe = true; if (r.text.contains("0102ff")) rawShown = true; }
        ok(fe, "Fahrtende mit Grund und motorAusMs");
        ok(!rawShown, "Hexdaten nur im Rohmodus");
        eq(det.appVersion, "9.9.9", "Version aus dem Dateikopf");
    }

    /** v2.19 Streckenkarte: Positionen fuer den nativen Aufbau (Unterbrechung, Fortsetzung, Endpunkte, Ausduennung), Miniatur. */
    static void geoMap(File d) throws Exception {
        long w = wall(2026, 12, 28, 10, 0, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(77));
        StringBuilder b = new StringBuilder(head(w, false));
        for (int t = 0; t < 30; t++) {
            boolean gap = t >= 10 && t < 13;
            b.append(m(t * 1000, w, gap ? Double.NaN : 1.0 + t * 0.0001, 2.0, 0, 0, 0));
            if (t == 20) b.append("E,20000,fortgesetzt,5000\n");
        }
        put(d, id, b.toString());
        json(d, id, summary(id, w, 30_000, 0.3, true, 1, 5000));
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        TripReader.Geo g = TripReader.geo(det, det.item.sum, 30_000);
        eq(g.n, 27, "alle gueltigen Positionen, ungueltige Zeilen fehlen");
        ok(g.flags[0] == 0 && g.flags[1] == 0, "Anfang ohne Trennung");
        ok(g.flags[10] == TripReader.GI_BREAK && g.ms[10] == 13_000, "nach ungueltigen Zeilen getrennt");
        ok(g.flags[17] == (TripReader.GI_BREAK | TripReader.GI_RESUME) && g.ms[17] == 20_000, "Fortsetzung beginnt neuen Abschnitt");
        ok(g.kmh[0] == 48f && g.course[0] == 90f, "GPS-Tempo und Kurs je Zeile");
        ok(!g.endpoints, "echte Spur, keine Endpunkte");
        TripReader.Route r = TripReader.route(det, TripReader.THUMB_PTS, TripText.THUMB_TOL);
        String th = TripReader.thumb(r);
        ok(th.startsWith("m322;p1;") && !th.contains("°"), "Miniatur mit Meterausdehnung und Teilspur-Kennung: " + th.substring(0, Math.min(12, th.length())));
        // Ausduennung langer Archive: Abschnittsgrenzen bleiben, durchgehende Punkte tragen GI_CONT
        TripReader.Geo t = TripReader.geo(det, det.item.sum, 30_000, 10);
        boolean cont = false, brk = false, res = false;
        for (int i = 0; i < t.n; i++) { cont |= (t.flags[i] & TripReader.GI_CONT) != 0; brk |= t.ms[i] == 13_000 && (t.flags[i] & TripReader.GI_BREAK) != 0; res |= t.ms[i] == 20_000 && (t.flags[i] & TripReader.GI_RESUME) != 0; }
        ok(t.n < 27 && t.n >= 10 && cont && brk && res && t.ms[t.n - 1] == 29_000, "ausgeduennt mit Trennungen und letztem Punkt (" + t.n + ")");
        // ohne Positionen, aber mit Start-/Zielpunkt der Zusammenfassung: zwei getrennte Endpunkte
        String id2 = FahrdatenStore.newTrip(d, w + 60_000, new Random(78));
        StringBuilder b2 = new StringBuilder(head(w + 60_000, false));
        for (int t2 = 0; t2 < 5; t2++) b2.append(m(t2 * 1000, w + 60_000, Double.NaN, 0, 0, 0, 0));
        put(d, id2, b2.toString());
        json(d, id2, summary(id2, w + 60_000, 5_000, 0.1, true, 0, 0));
        TripReader.Detail d2 = TripReader.read(d, id2, null, null, null);
        TripReader.Geo e = TripReader.geo(d2, d2.item.sum, 5_000);
        ok(e.endpoints && e.n == 2 && e.flags[1] == TripReader.GI_BREAK, "nur Endpunkte, ohne erfundene Verbindung");
        eq(TripReader.thumb(TripReader.route(d2, TripReader.THUMB_PTS, TripText.THUMB_TOL)), "", "ohne Spur keine Miniatur");
    }

    static void gpsOff(File d) throws Exception {
        long w = wall(2026, 12, 25, 9, 0, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(51));
        StringBuilder b = new StringBuilder(head(w, true));
        for (int t = 0; t < 20; t++) { b.append(s(t * 1000, 20, 1000)); b.append(m(t * 1000 + 10, w, 1.0 + t * 0.001, 2.0, 0, 0, 0)); }
        put(d, id, b.toString());
        json(d, id, summary(id, w, 20_000, 0.1, true, 0, 0));
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        ok(det.gpsOff, "gps=aus aus dem Dateikopf");
        eq(TripReader.geo(det, det.item.sum, 20_000).n, 0, "gps=aus: keine Positionen an die Karte (v2.19)");
        TripReader.Route r = TripReader.route(det, TripReader.DETAIL_PTS, 15);
        ok(r.gpsOff && r.segs.isEmpty(), "gps=aus: keine Spur, auch wenn Positionen in der Datei stehen");
        List<String> dl = detail(d, id, null);
        eq(find(dl, "R\t"), "R\t", "keine Spur im Protokoll");
        eq(find(dl, "RN\t"), "RN\tKeine Positionen erfasst", "Hinweis ohne Positionen");
        ok(find(dl, "RF\t") == null && find(dl, "RT\t") == null, "keine Fixe");
        TripText.View v = TripText.view(det.item, null, det);
        ok(find(TripText.window(1, det, v, 5000), "V\tPosition") == null, "keine Position am Cursor");
        ok(TripReader.firstFix(d, id, 60_000) == null, "kein Fix fuer den Preisabruf");
        for (TripReader.Series s : TripReader.series(det)) ok(!s.key.equals("hoeheM"), "keine Hoehe bei gps=aus");
        // Summary gps=false (spaeter ausgeschaltet) sperrt ebenso
        String id2 = FahrdatenStore.newTrip(d, w + 1000, new Random(52));
        put(d, id2, head(w, false) + m(10, w, 1.0, 2.0, 0, 0, 0));
        json(d, id2, summary(id2, w, 20_000, 0.1, false, 0, 0));
        ok(TripReader.route(TripReader.read(d, id2, null, null, null), 128, 90).segs.isEmpty(), "Summary gps=false: keine Spur");
    }

    static void invalid(File d) throws Exception {
        ok(TripReader.read(d, "../etc", null, null, null) == null, "ID mit Pfad abgewiesen");
        ok(TripReader.read(d, "20261228-161200-XYZ1", null, null, null) == null, "ID mit Grossbuchstaben abgewiesen");
        ok(TripReader.read(d, null, null, null, null) == null, "null-ID abgewiesen");
        ok(TripReader.item(d, "x", null) == null, "item ungueltig");
        TripReader.Live live = new TripReader.Live();
        live.runId = "../boese";
        ok(TripReader.ids(d, live).isEmpty(), "ungueltige laufende ID nicht eingefuegt");
    }

    static void deletion(File d) throws Exception {
        long w = wall(2026, 12, 26, 15, 0, 0);
        String id = trip(d, w, 60, new Random(61), true);
        File f = new File(d, id + ".csv.gz");
        final boolean[] del = {false};
        TripReader.Detail det = TripReader.read(d, id, null, () -> { if (!del[0]) { del[0] = f.delete(); } return false; }, null);
        ok(del[0], "Datei waehrend des Lesens geloescht");
        ok(det == null || det.sN >= 0, "Loeschen waehrend des Lesens ohne Ausnahme");
        ok(TripReader.read(d, id, null, null, null) == null, "danach: Fahrt nicht mehr verfuegbar (gone)");
        TripReader.Detail c = null;
        String id2 = trip(d, w + 5000, 60, new Random(62), true);
        c = TripReader.read(d, id2, null, () -> true, null);
        ok(c == null, "Abbruch liefert kein Ergebnis");
    }

    static void route(File d) throws Exception {
        long w = wall(2026, 12, 27, 6, 0, 0);
        // 3 Abschnitte: Luecke > 3 s, ungueltiges Paar dazwischen, Fortsetzung nach Unterbrechung
        String id = FahrdatenStore.newTrip(d, w, new Random(71));
        StringBuilder b = new StringBuilder(head(w, false));
        for (int t = 0; t < 10; t++) b.append(m(t * 1000, w, 1.0 + t * 0.001, 2.0 + t * 0.001, 0, 0, 0));
        for (int t = 15; t < 25; t++) b.append(m(t * 1000, w, 1.0 + t * 0.001, 2.0 + t * 0.002, 0, 0, 0));   // nach 5 s Luecke
        b.append(m(25_000, w, Double.NaN, Double.NaN, 0, 0, 0));
        for (int t = 26; t < 30; t++) b.append(m(t * 1000, w, 1.0 + t * 0.001, 2.0 + t * 0.003, 0, 0, 0));
        b.append("E,30500,unterbrochen,Update\nE,31000,fortgesetzt,500 ms Luecke, 2.15.0\n");
        for (int t = 31; t < 35; t++) b.append(m(t * 1000, w, 1.0 + t * 0.001, 2.0 + t * 0.004, 0, 0, 0));
        put(d, id, b.toString());
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        TripReader.Route r = TripReader.route(det, TripReader.DETAIL_PTS, 15);
        eq(r.segs.size(), 4, "Abschnitte an Luecke, ungueltigem Paar und Unterbrechung");
        String enc = TripReader.encode(r);
        eq(enc.split("\\|").length, 4, "Kodierung mit |");
        boolean range = true;
        for (int[] p : r.segs) for (int v : p) if (v < 0 || v > 10000) range = false;
        ok(range, "0..10000");
        // Nord oben: groessere Breite -> kleineres y
        int[] first = r.segs.get(0), last = r.segs.get(r.segs.size() - 1);
        ok(last[last.length - 1] < first[1], "Nord oben");
        // Einzelpunkt
        String id1 = FahrdatenStore.newTrip(d, w + 1000, new Random(72));
        put(d, id1, head(w, false) + m(0, w, 1.0, 2.0, 0, 0, 0));
        eq(TripReader.encode(TripReader.route(TripReader.read(d, id1, null, null, null), 128, 90)), "5000,5000", "Einzelpunkt zentriert");
        // Datumsgrenze entfalten
        String idx = FahrdatenStore.newTrip(d, w + 2000, new Random(73));
        StringBuilder x = new StringBuilder(head(w, false));
        for (int t = 0; t < 20; t++) { double lo = 179.995 + t * 0.001; if (lo > 180) lo -= 360; x.append(m(t * 1000, w, 1.0 + 0.002 * Math.sin(t), lo, 0, 0, 0)); }
        put(d, idx, x.toString());
        TripReader.Route rx = TripReader.route(TripReader.read(d, idx, null, null, null), TripReader.DETAIL_PTS, 1);
        eq(rx.segs.size(), 1, "ein Abschnitt ueber den Datumswechsel");
        boolean smooth = true;
        int[] p = rx.segs.get(0);
        for (int i = 2; i < p.length; i += 2) if (p[i] < p[i - 2]) smooth = false;
        ok(smooth && p.length > 8, "kein Sprung am Datumswechsel (x monoton): " + TripReader.encode(rx));
        // Punktgrenzen: Miniatur <= 128, Detail <= 2048
        String idl = FahrdatenStore.newTrip(d, w + 3000, new Random(74));
        StringBuilder l = new StringBuilder(head(w, false));
        for (int t = 0; t < 6000; t++) l.append(m(t * 1000, w, 1.0 + 0.01 * Math.sin(t / 7.0) + t * 0.00001, 2.0 + 0.01 * Math.cos(t / 5.0), 0, 0, 0));
        put(d, idl, l.toString());
        TripReader.Detail dl = TripReader.read(d, idl, null, null, null);
        TripReader.Route th = TripReader.route(dl, TripReader.THUMB_PTS, TripText.THUMB_TOL);
        TripReader.Route de = TripReader.route(dl, TripReader.DETAIL_PTS, TripText.DETAIL_TOL);
        ok(th.points <= 128 && th.points > 2, "Miniatur <= 128 Punkte (" + th.points + ")");
        ok(de.points <= 2048 && de.points > th.points, "Detail <= 2048 Punkte (" + de.points + ")");
        // Nur Endpunkte (Summary ohne M-Positionen)
        String ide = FahrdatenStore.newTrip(d, w + 4000, new Random(75));
        put(d, ide, head(w, false) + s(0, 1, 800));
        json(d, ide, summary(ide, w, 60_000, 1, true, 0, 0));
        List<String> dle = detail(d, ide, null);
        eq(find(dle, "RN\t"), "RN\tNur Endpunkte", "nur Endpunkte");
        eq(find(dle, "R\t").split("\\|").length, 2, "Endpunkte als zwei Einzelpunkte, nicht verbunden");
    }

    static void seriesAndWindow(File d) throws Exception {
        long w = wall(2026, 12, 28, 16, 12, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(81));
        StringBuilder b = new StringBuilder(head(w, false));
        for (int t = 0; t < 600; t++) { b.append(s(t * 100, 50, 2000)); if (t % 10 == 0) b.append(m(t * 100, w, 1.0, 2.0, 1, 0, 0)); }
        // 20 s Luecke, dann Fortsetzung
        b.append("E,70000,fortgesetzt,9000 ms Luecke, Test\n");
        for (int t = 800; t < 1200; t++) { b.append(s(t * 100, 80, 3000)); if (t % 10 == 0) b.append(m(t * 100, w, 1.0, 2.0, 1, 0, 0)); }
        put(d, id, b.toString());
        json(d, id, summary(id, w, 120_000, 1.5, true, 1, 9000));
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        List<TripReader.Series> ss = TripReader.series(det);
        TripReader.Series kmh = null;
        for (TripReader.Series s : ss) if (s.key.equals("kmh")) kmh = s;
        ok(kmh != null && kmh.bmin.length == 512, "512 Eimer");
        int gapB = (int) (65_000L * 512 / 120_000);
        ok(Float.isNaN(kmh.bmin[gapB]), "Luecke als leerer Eimer");
        ok(kmh.bmin[10] == 50f && kmh.bmax[500] == 80f, "Min/Max je Abschnitt");
        String p = TripText.plot(kmh);
        String[] pf = p.split("\t", -1);
        eq(pf.length, 9, "P-Zeile mit 9 Feldern");
        eq(pf[4], "Maximum 80 km/h", "Maximum");
        eq(pf[8].split(",", -1).length, 512, "512 Eimer kodiert");
        ok(pf[8].startsWith("50.0:50.0,"), "Eimer min:max mit Punkt");
        TripText.View v = TripText.view(det.item, null, det);
        eq(TripText.status(v, det)[1], "1 Lücke", "Status Luecke");
        List<String> win = TripText.window(3, det, v, 220_00);
        eq(win.get(0), "W\t3\t" + id + "\t22000\t+00:22\t16:12:22", "Fensterkopf");
        eq(find(win, "V\tTempo\t"), "V\tTempo\t50 km/h", "S am Cursor");
        eq(find(win, "V\tLicht\t"), "V\tLicht\tEin", "Zustand am Cursor");
        eq(find(win, "V\tBeifahrergurt\t"), "V\tBeifahrergurt\tUnbekannt", "unbekannter Zustand");
        List<String> w2 = TripText.window(3, det, v, 60_100);
        eq(find(w2, "V\tTempo\t"), "V\tTempo\t50 km/h · −0,2 s", "Zeitversatz der S-Probe");
        List<String> w3 = TripText.window(3, det, v, 60_500);
        eq(find(w3, "V\tTempo\t"), "V\tTempo\t—", "S nach 300 ms offen");
        ok(find(w3, "V\tTankstand\t").equals("V\tTankstand\t43 L · −1,5 s"), "M bis 1500 ms: " + find(w3, "V\tTankstand\t"));
        eq(find(TripText.window(3, det, v, 60_501), "V\tTankstand\t"), "V\tTankstand\t—", "M nach 1500 ms offen");
        List<String> w4 = TripText.window(3, det, v, 70_050);
        eq(find(w4, "V\tTankstand\t"), "V\tTankstand\t—", "keine Uebernahme ueber die Unterbrechung");
    }

    static void events(File d) throws Exception {
        long w = wall(2026, 12, 28, 16, 12, 0);
        String id = FahrdatenStore.newTrip(d, w, new Random(91));
        StringBuilder b = new StringBuilder(head(w, false));
        b.append("E,0,motor,an\n");
        b.append(m(1000, w, Double.NaN, 0, 0, 0, 1));
        b.append(m(2000, w, Double.NaN, 0, 0, 0, 0));                  // Handbremse geloest
        b.append(m(3000, w, Double.NaN, 0, 1, 1, 0));                  // Licht an, Tuer VL auf
        b.append("E,3500,luecke,12\n");
        b.append(m(9000, w, Double.NaN, 0, 0, 0, 0));                  // nach Luecke: kein Uebergang
        b.append(m(10000, w, Double.NaN, 0, 1, 0, 0));                 // Licht an
        b.append("E,11000,unterbrochen,Update\nE,40000,fortgesetzt,29000 ms Luecke, 2.15.0\n");
        b.append("E,41000,ende,Zuendung aus;motorAusMs=40500\n");
        put(d, id, b.toString());
        TripReader.Detail det = TripReader.read(d, id, null, null, null);
        List<TripReader.Row> rows = TripReader.events(det, 400);
        List<String> t = new ArrayList<>();
        for (TripReader.Row r : rows) t.add(r.text + "|" + r.origin);
        ok(t.contains("Motor an|Motor"), "Motor an");
        ok(t.get(1).startsWith("Ausgangslage · Licht aus · Handbremse angezogen · Türen zu"), "Ausgangslage: " + t.get(1));
        ok(t.contains("Handbremse gelöst|ca. · 1 Hz"), "Handbremse geloest (ca. · 1 Hz)");
        ok(t.contains("Licht eingeschaltet|ca. · 1 Hz"), "Licht an");
        ok(t.contains("Tür vorne links geöffnet|ca. · 1 Hz"), "Tuer VL");
        int lightOn = 0;
        for (String s : t) if (s.startsWith("Licht eingeschaltet")) lightOn++;
        eq(lightOn, 2, "kein Uebergang ueber die Luecke erfunden");
        boolean closed = false;
        for (String s : t) if (s.startsWith("Licht ausgeschaltet") || s.startsWith("Tür vorne links geschlossen")) closed = true;
        ok(!closed, "Zustand nach Luecke ist neue Ausgangslage");
        ok(t.contains("12 Ereignisse verworfen · Begrenzung 20/s|App"), "luecke = verworfene Ereignisse");
        ok(t.contains("Fortgesetzt nach 29 s Lücke · 2.15.0|App"), "fortgesetzt mit Dauer");
        ok(t.contains("Fahrtende · Zündung aus · Motor aus bei +00:40|Fahrtende"), "Fahrtende");
        List<String> dl = detail(d, id, null);
        String e = find(dl, "E\t+00:02\t");
        ok(e != null && e.equals("E\t+00:02\t16:12:02\tHandbremse gelöst\tca. · 1 Hz\tinfo"), "E-Zeile: " + e);
        eq(count(dl, "X\t"), 5, "Rohmodus: alle E-Zeilen");
        ok(dl.contains("X\t3500\tluecke\t12"), "Rohzeile ms/name/wert");
        // Rohmodus hoechstens 640, Lesemodus hoechstens 400 (Fahrtende bleibt)
        String id2 = FahrdatenStore.newTrip(d, w + 1000, new Random(92));
        StringBuilder r = new StringBuilder(head(w, false));
        for (int i = 0; i < 1000; i++) r.append("E,").append(i * 10).append(",kombi,").append(i % 2 == 0 ? "aus" : "an").append('\n');
        r.append("E,20000,ende,Motor aus;motorAusMs=19000\n");
        put(d, id2, r.toString());
        TripReader.Detail d2 = TripReader.read(d, id2, null, null, null);
        eq(d2.raw.size(), 640, "Rohmodus auf 640 begrenzt");
        List<TripReader.Row> r2 = TripReader.events(d2, 400);
        eq(r2.size(), 400, "Lesemodus auf 400 begrenzt");
        ok(r2.get(399).origin.equals("Fahrtende"), "Fahrtende bleibt enthalten");
    }
}
