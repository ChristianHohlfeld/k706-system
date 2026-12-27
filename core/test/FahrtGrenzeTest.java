package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.zip.GZIPInputStream;

/**
 * v2.12: Beginn/Ende einer Fahrtenbuch-Fahrt (Motor an bis Motor aus) und Fortsetzen nach Update/Prozessende.
 * Nur synthetische Daten (erfundene Zeiten, Tempi, Koordinaten 0/0-nah), Temp-Ordner.
 *   bash core/test/run.sh
 */
public class FahrtGrenzeTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    public static void main(String[] a) throws Exception {
        grenze();
        startStopp();
        zuendungAus();
        keineDaten();
        luecke();
        entscheidung();
        sicherung();
        ueberbruecken();
        parser();
        File d = java.nio.file.Files.createTempDirectory("k706-fg").toFile();
        try { ablauf(d); } finally { rm(d); }
        if (fails > 0) { System.out.println("FahrtGrenzeTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("FahrtGrenzeTest OK — " + checks + " checks");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    /** 10 Hz Messungen von t bis t+ms mit festem Tempo/Drehzahl. @return Endzeit */
    static long feed(FahrtGrenze g, long t, long ms, float kmh, float rpm) {
        for (long x = 0; x < ms; x += 100) g.sample(t + x, kmh, rpm);
        return t + ms;
    }

    // Zuendung an ohne Motor -> keine Fahrt; Motor an -> Beginn; Rollen ohne Drehzahl -> Beginn
    static void grenze() {
        FahrtGrenze g = new FahrtGrenze();
        boolean any = false;
        for (long t = 1_000; t < 61_000; t += 100) any |= g.sample(t, 0f, 0f);
        ok(!any, "Zuendung an, Motor aus: keine Fahrt");
        ok(g.end(61_000) == null || g.stopSince != 0, "Stillstand erfasst");
        ok(g.sample(61_100, 0f, 180f) == false, "Anlasser (180 U/min) noch kein Motor an");
        ok(g.sample(61_200, 0f, 820f), "Leerlauf 820 U/min: Motor an");
        ok(g.stopSince == 0, "Stillstand zurueckgesetzt");
        ok(g.sample(61_300, 0f, 300f), "Hysterese: 300 U/min bleibt an");
        FahrtGrenze r = new FahrtGrenze();
        ok(r.sample(1_000, 5f, 0f), "Rollen ohne Drehzahl (5 km/h): Fahrt");
        FahrtGrenze n = new FahrtGrenze();
        ok(!n.sample(1_000, 2f, 0f), "2 km/h ohne Motor (Rangieren/Rauschen): keine Fahrt");
    }

    // Start-Stopp an der Ampel (90 s) bleibt dieselbe Fahrt, 3 min Stillstand beendet sie zum Stillstandsbeginn
    static void startStopp() {
        FahrtGrenze g = new FahrtGrenze();
        long t = feed(g, 1_000, 60_000, 50f, 2000f);
        long stop = t;
        t = feed(g, t, 90_000, 0f, 0f);
        ok(g.end(t) == null, "Start-Stopp 90 s: Fahrt laeuft weiter");
        t = feed(g, t, 30_000, 30f, 1800f);
        ok(g.end(t) == null && g.stopSince == 0, "Motor wieder an");
        stop = t;
        t = feed(g, t, FahrtGrenze.STEHT_MS - 200, 0f, 0f);
        ok(g.end(t) == null, "knapp unter 3 min: noch keine Ende");
        t = feed(g, t, 300, 0f, 0f);
        String why = g.end(t);
        ok(FahrtGrenze.MOTOR_AUS.equals(why), "3 min Motor/Fahrzeug steht: " + why);
        ok(g.endAt == stop, "Ende = Beginn des Stillstands (" + (g.endAt - stop) + ")");
        // stehender Motor, aber Auto rollt (Gefaelle, Schleppen) -> kein Stillstand
        FahrtGrenze h = new FahrtGrenze();
        long u = feed(h, 1_000, 10_000, 40f, 1500f);
        u = feed(h, u, 200_000, 20f, 0f);
        ok(h.end(u) == null, "rollt ohne Drehzahl: kein Ende");
    }

    // Zuendung aus: Ende = Zeitpunkt, an dem der Motor ausging
    static void zuendungAus() {
        FahrtGrenze g = new FahrtGrenze();
        long t = feed(g, 1_000, 30_000, 30f, 1500f);
        long stop = t;
        t = feed(g, t, 20_000, 0f, 0f);               // Motor aus, Zuendung noch 20 s an
        long off = t;
        for (long x = 0; x < 4_000; x += 100) g.kombiOff(t + x);
        ok(g.end(off + 4_000) == null, "Kombi 4 s aus: noch kein Ende");
        String why = g.end(off + 5_000);
        ok(FahrtGrenze.ZUENDUNG_AUS.equals(why) && g.endAt == stop, "Zuendung aus -> Ende beim Motor-aus (" + why + ")");
        // Motor laeuft bis zur Zuendung aus (Schluessel gedreht)
        FahrtGrenze k = new FahrtGrenze();
        long u = feed(k, 1_000, 30_000, 0f, 800f);
        k.kombiOff(u);
        ok(FahrtGrenze.ZUENDUNG_AUS.equals(k.end(u + 5_000)) && k.endAt == u, "Ende = Kombi-aus-Zeitpunkt");
        // kurzes Kombi-aus (Anlasser-Spannungseinbruch) teilt nicht
        FahrtGrenze m = new FahrtGrenze();
        long v = feed(m, 1_000, 10_000, 0f, 800f);
        m.kombiOff(v); m.kombiOff(v + 1_000);
        v = feed(m, v + 2_000, 10_000, 10f, 1200f);
        ok(m.end(v) == null && m.offSince == 0, "2 s Kombi-aus: dieselbe Fahrt");
    }

    static void keineDaten() {
        FahrtGrenze g = new FahrtGrenze();
        long t = feed(g, 1_000, 30_000, 80f, 2500f);
        ok(g.end(t + 59_000) == null, "59 s ohne Daten: noch kein Ende");
        ok(FahrtGrenze.KEINE_DATEN.equals(g.end(t + 60_000)) && g.endAt == t - 100, "60 s ohne Daten: Ende bei letzter Messung");
    }

    // gap(): gleicher Boot (monotone Uhr), Neustart (Wanduhr), Uhr zurueck
    static void luecke() {
        long up = 3_600_000, wall = 1_700_000_000_000L;
        ok(FahrtGrenze.gap(up, wall, up + 25_000, wall + 25_300) == 25_000, "gleicher Boot: monotone Uhr");
        ok(FahrtGrenze.gap(up, wall, up + 25_000, wall + 26_000 + 120_000) == 146_000, "Wanduhr sprang: Wanduhr");
        ok(FahrtGrenze.gap(up, wall, 40_000, wall + 90_000) == 90_000, "Neustart (Uptime kleiner): Wanduhr");
        ok(FahrtGrenze.gap(30_000, wall, 95_000, wall + 200_000) == 200_000, "Neustart mit groesserer Uptime: Wanduhr");
        ok(FahrtGrenze.gap(0, wall, 50_000, wall + 40_000) == 40_000, "2.11-Fahrt ohne Uptime: Wanduhr");
        ok(FahrtGrenze.gap(up, wall, 10_000, wall - 5_000) == -1, "Uhr zurueck nach Neustart: unbestimmbar");
    }

    static void entscheidung() {
        ok(FahrtGrenze.decide(30_000, -1, -1, true) == FahrtGrenze.FORTSETZEN, "Update 30 s, Motor laeuft -> fortsetzen");
        ok(FahrtGrenze.decide(30_000, -1, -1, false) == FahrtGrenze.WARTEN, "Update 30 s, Motor (noch) aus -> warten");
        ok(FahrtGrenze.decide(FahrtGrenze.RESUME_MS + 1, -1, -1, true) == FahrtGrenze.ABSCHLIESSEN, "zu lange her -> abschliessen");
        ok(FahrtGrenze.decide(-1, -1, -1, true) == FahrtGrenze.ABSCHLIESSEN, "Zeit unbestimmbar -> abschliessen");
        ok(FahrtGrenze.decide(30_000, 60_000, -1, true) == FahrtGrenze.FORTSETZEN, "Start-Stopp ueber das Update -> fortsetzen");
        ok(FahrtGrenze.decide(60_000, 150_000, -1, false) == FahrtGrenze.ABSCHLIESSEN, "Stillstand 150 s + 60 s -> Motor aus");
        ok(FahrtGrenze.MOTOR_AUS.equals(FahrtGrenze.closeReason(60_000, 150_000, -1).substring(0, 9)), "Grund Motor aus");
        ok(FahrtGrenze.decide(20_000, -1, 5_000, false) == FahrtGrenze.ABSCHLIESSEN, "Zuendung 5 s aus -> abschliessen");
        ok(FahrtGrenze.closeReason(20_000, -1, 5_000).startsWith(FahrtGrenze.ZUENDUNG_AUS), "Grund Zuendung aus");
        ok(FahrtGrenze.decide(20_000, -1, 3_000, false) == FahrtGrenze.WARTEN, "Kombi 3 s aus -> warten");
    }

    static FahrdatenStore.Summary synth(String id) {
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = id; s.startWall = 946_684_800_000L;
        s.odo0 = 1000; s.odo1 = 1002; s.fuel0 = 40; s.fuel1 = 39; s.tMin = -1f; s.tMax = 2.5f; s.voltMin = 13.9f;
        long t = 5_000;
        for (int i = 0; i < 600; i++) { s.sample(t, 72f, 2100f); t += 100; }  // 60 s mit 72 km/h = 1,2 km
        s.position(0.1, 0.2); s.position(0.1005, 0.2005);
        s.gpsUtc = 946_684_801_000L;
        return s;
    }

    // offen.json: Rundreise aller Felder; 2.11-Zusammenfassung "unterbrochen: Update" wird fortsetzbar
    static void sicherung() {
        FahrdatenStore.Summary s = synth("20000101-000000-00a1");
        FahrdatenStore.Offen o = new FahrdatenStore.Offen();
        o.sum = s; o.relMs = 65_000; o.stopRelMs = -1; o.uptime = 7_200_000; o.wall = s.startWall + 65_000;
        o.lastSampleRel = 64_900; o.lastKmh = 72f;
        s.durMs = o.relMs;
        String j = o.json();
        FahrdatenStore.Offen p = FahrdatenStore.Offen.parse(j);
        ok(p != null, "offen.json lesbar");
        if (p == null) return;
        ok(p.sum.id.equals(s.id) && p.relMs == 65_000 && p.stopRelMs == -1 && p.uptime == 7_200_000 && p.wall == o.wall, "Zeitbezug");
        ok(p.lastSampleRel == 64_900 && p.lastKmh == 72f && !p.legacy, "letzte Probe");
        ok(Math.abs(p.sum.kmInt - s.kmInt) < 0.001 && p.sum.moveMs == s.moveMs && p.sum.samples == 600, "km/Fahrzeit/Proben");
        ok(p.sum.odo0 == 1000 && p.sum.fuel0 == 40f && p.sum.tMin == -1f && p.sum.voltMin == 13.9f && p.sum.vmax == 72f && p.sum.rpmMax == 2100f, "Werte");
        ok(p.sum.startWall == s.startWall && p.sum.gpsUtc == s.gpsUtc, "Startzeit, GPS-Uhr");
        ok(p.sum.startLat == 0.1 && p.sum.endLon == 0.2005, "Start-/Zielposition");
        ok(FahrdatenStore.Offen.fromInterrupted(j) == null, "eigene Sicherung ist keine 2.11-Unterbrechung");
        ok(FahrdatenStore.Offen.parse(s.json()) == null, "Zusammenfassung ist keine Sicherung");
        // 2.11-Format (Felder wie 2.11.0, synthetisch)
        String v211 = "{\"id\":\"20000101-000000-00b2\",\"format\":1,\"version\":\"2.11.0\",\"start\":\"x\",\"ende\":\"y\",\"startMs\":946684800000,"
                + "\"endeMs\":946685400000,\"dauerS\":600,\"fahrzeitS\":540,\"kmIntegriert\":7.25,\"kmStandStart\":1000,\"kmStandEnde\":1007,"
                + "\"km\":7.0,\"kmQuelle\":\"kmStand\",\"vmaxKmh\":88.5,\"vSchnittKmh\":48.3,\"rpmMax\":3100,\"tankStartL\":40.0,\"tankEndeL\":39.0,"
                + "\"aussenMinC\":-1.0,\"aussenMaxC\":0.5,\"spannungMinV\":null,\"proben\":5400,\"gpsUtcStart\":0,\"gps\":true,"
                + "\"vollstaendig\":true,\"endeGrund\":\"unterbrochen: Update auf 2.12.0\"}";
        FahrdatenStore.Offen l = FahrdatenStore.Offen.fromInterrupted(v211);
        ok(l != null && l.legacy, "2.11 'unterbrochen: Update' fortsetzbar");
        if (l != null) {
            ok(l.relMs == 600_000 && l.wall == 946_685_400_000L && l.uptime == 0, "2.11 Zeitbezug aus Zusammenfassung");
            ok(l.sum.kmInt == 7.25 && l.sum.moveMs == 540_000 && l.sum.samples == 5400 && l.sum.odo0 == 1000 && Float.isNaN(l.sum.voltMin), "2.11 Werte");
            ok(l.sum.endReason.isEmpty(), "Endgrund zurueckgesetzt");
        }
        ok(FahrdatenStore.Offen.fromInterrupted(v211.replace("unterbrochen: Update auf 2.12.0", "Kombi aus")) == null, "normales 2.11-Ende nicht fortsetzbar");
        ok(FahrdatenStore.Offen.fromInterrupted(v211.replace("\"endeGrund\"", "\"archivGeprueft\":true,\"endeGrund\"")) == null, "gepruefte Wrackfahrt nicht fortsetzbar");
        // Endgrund "unterbrochen, nicht fortgesetzt" (2.12) wird nie wieder geoeffnet
        ok(FahrdatenStore.Offen.fromInterrupted(v211.replace("unterbrochen: Update auf 2.12.0", "unterbrochen, nicht fortgesetzt")) == null, "2.12-Abschluss bleibt zu");
        // Zusammenfassung 2.12: neue Felder, ohne GPS keine Positionen
        String js = s.json();
        ok(js.contains("\"startLat\":0.1,") && js.contains("\"zielLon\":0.2005,") && js.contains("\"unterbrechungen\":0"), "Positionen + Unterbrechungen");
        ok(js.contains("\"fahrtRegel\":\"Motor an bis Motor aus\""), "Fahrtregel");
        s.gps = false;
        ok(s.json().contains("\"startLat\":null") && s.json().contains("\"zielLon\":null"), "ohne GPS keine Positionen");
    }

    // km ueber die Update-Luecke: Trapez zwischen letzter Probe davor und erster danach, nur einmal
    static void ueberbruecken() {
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.sample(1_000, 90f, 2500f);
        s.sample(1_100, 90f, 2500f);
        double km0 = s.kmInt;
        s.sample(31_100, 90f, 2500f);                    // 30 s Luecke ohne Bruecke: nicht integriert
        ok(Math.abs(s.kmInt - km0) < 1e-9, "Luecke ohne Bruecke nicht integriert");
        s.bridgeMs = FahrtGrenze.RESUME_MS;
        s.sample(61_100, 90f, 2500f);                    // 30 s mit 90 km/h = 0,75 km
        ok(Math.abs(s.kmInt - km0 - 0.75) < 1e-6, "Bruecke: 0,75 km (" + (s.kmInt - km0) + ")");
        ok(s.bridgeMs == 0, "Bruecke nur einmal");
        ok(s.moveMs >= 30_000, "Fahrzeit enthaelt Luecke");
    }

    static void parser() {
        Map<String, String> m = FahrdatenStore.parseFlat("{ \"a\" : 1, \"b\":\"x\\\"y\\\\z\\u00e4\", \"c\":null, \"d\":true, \"e\":-1.5 }");
        ok(m != null && "1".equals(m.get("a")) && "x\"y\\zä".equals(m.get("b")) && m.containsKey("c") && m.get("c") == null, "flaches JSON");
        ok(m != null && "true".equals(m.get("d")) && "-1.5".equals(m.get("e")), "bool/negativ");
        ok(FahrdatenStore.parseFlat("{\"a\":{\"b\":1}}") == null, "verschachtelt abgelehnt");
        ok(FahrdatenStore.parseFlat("{\"a\":1") == null && FahrdatenStore.parseFlat("") == null && FahrdatenStore.parseFlat(null) == null, "kaputt abgelehnt");
        ok(FahrdatenStore.parseFlat("{}") != null, "leeres Objekt");
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = "20000101-000000-00c3"; s.endReason = "x \"y\" \\ z\n";
        ok(s.endReason.equals(FahrdatenStore.parseFlat(s.json()).get("endeGrund")), "Escape-Rundreise");
    }

    /**
     * Ablauf wie im Geraet: Fahrt beginnt, wird gesichert (Update), "neuer Prozess" liest offen.json, setzt fort und schliesst ab.
     * Ergebnis: EINE Datei, EINE Zusammenfassung, Zeitachse durchgehend, Unterbrechung gezaehlt.
     */
    static void ablauf(File d) throws Exception {
        long w0 = 946_684_800_000L;
        String id = FahrdatenStore.newTrip(d, w0, new Random(3));
        File csv = new File(d, id + FahrdatenStore.CSV);
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = id; s.startWall = w0;
        long t0 = 100_000, t = t0;
        StringBuilder b = new StringBuilder("# k706-fahrdaten v1;fahrt=Motor an bis Motor aus\nE,0,motor,an\n");
        for (int i = 0; i < 300; i++) { s.sample(t, 50f, 1800f); b.append("S,").append(t - t0).append(",50.00,1800\n"); t += 100; }
        b.append("E,").append(t - t0).append(",unterbrochen,Update auf 9.9.9\n");
        FahrdatenStore.appendMember(csv, b.toString().getBytes(StandardCharsets.UTF_8));
        FahrdatenStore.Offen o = new FahrdatenStore.Offen();
        o.sum = s; o.relMs = t - t0; o.uptime = t; o.wall = w0 + (t - t0); o.lastSampleRel = s.pT - t0; o.lastKmh = s.pV;
        FahrdatenStore.writeAtomic(new File(d, FahrdatenStore.OPEN), o.json());

        // --- neuer Prozess, 25 s spaeter, gleicher Boot
        long now = t + 25_000;
        FahrdatenStore.Offen p = FahrdatenStore.Offen.parse(new String(FahrdatenStore.readAll(new File(d, FahrdatenStore.OPEN)), StandardCharsets.UTF_8));
        ok(p != null, "Sicherung gelesen");
        long gap = FahrtGrenze.gap(p.uptime, p.wall, now, p.wall + 25_000);
        ok(gap == 25_000, "Luecke 25 s");
        ok(FahrtGrenze.decide(gap, -1, -1, true) == FahrtGrenze.FORTSETZEN, "fortsetzen");
        long t0n = now - (p.relMs + gap);                 // wie Fahrdaten.resume
        ok(t0n == t0, "Zeitachse unveraendert (gleicher Boot)");
        FahrdatenStore.Summary r = p.sum;
        r.resumes++; r.gapMs += gap;
        r.pT = t0n + p.lastSampleRel; r.pV = p.lastKmh; r.bridgeMs = FahrtGrenze.RESUME_MS;
        StringBuilder c = new StringBuilder("E,").append(now - t0n).append(",fortgesetzt,").append(gap).append(" ms Luecke\n");
        long u = now;
        for (int i = 0; i < 300; i++) { r.sample(u, 50f, 1800f); c.append("S,").append(u - t0n).append(",50.00,1800\n"); u += 100; }
        c.append("E,").append(u - t0n).append(",ende,Zuendung aus;motorAusMs=").append(u - t0n).append('\n');
        FahrdatenStore.appendMember(csv, c.toString().getBytes(StandardCharsets.UTF_8));
        r.durMs = u - t0n; r.endReason = FahrtGrenze.ZUENDUNG_AUS;
        FahrdatenStore.writeAtomic(new File(d, id + FahrdatenStore.JSON), r.json());
        new File(d, FahrdatenStore.OPEN).delete();

        String all = read(csv);
        ok(all.contains("unterbrochen,Update") && all.contains("fortgesetzt,25000"), "Marken im selben Archiv");
        long last = -1; boolean mono = true; int n = 0;
        for (String line : all.split("\n")) {
            if (!line.startsWith("S,")) continue;
            long ms = Long.parseLong(line.split(",")[1]);
            if (ms <= last) mono = false;
            last = ms; n++;
        }
        ok(mono && n == 600, "Zeitachse durchgehend steigend, alle Proben (" + n + ")");
        File[] fs = d.listFiles((x, nm) -> FahrdatenStore.idOf(nm) != null);
        ok(fs != null && fs.length == 2, "genau ein Paar csv.gz + json");
        String js = r.json();
        ok(js.contains("\"unterbrechungen\":1") && js.contains("\"lueckeS\":25"), "Unterbrechung in der Zusammenfassung");
        // 30 s + 25 s Luecke (ueberbrueckt) + 30 s mit 50 km/h = 85 s -> 1,18 km
        double km = 50.0 * 85 / 3600;
        ok(Math.abs(r.kmInt - km) < 0.01, "km inkl. Luecke " + r.kmInt + " ~ " + km);
        ok(r.durMs == 85_000, "Dauer ueber die Luecke " + r.durMs);
    }

    static String read(File f) throws IOException {
        try (InputStream in = new GZIPInputStream(new FileInputStream(f))) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[4096]; int n;
            while ((n = in.read(b)) > 0) o.write(b, 0, n);
            return new String(o.toByteArray(), StandardCharsets.UTF_8);
        }
    }
}
