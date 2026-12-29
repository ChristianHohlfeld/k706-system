package local.k706.guard;

import com.sun.net.httpserver.HttpServer;

import java.io.*;
import java.math.BigDecimal;
import java.net.InetSocketAddress;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.17 Abnahme Spritkosten (Astra-Spezifikation §7): kontrollierte Uhr, simulierte Standort- und Netzereignisse, lokaler
 * HTTP-Testserver auf 127.0.0.1 – gezaehlt werden die tatsaechlich eingegangenen HTTP-Anfragen je Endpunkt (inklusive
 * Wiederholungen). Zeiten in Sekunden ab Teststart. Nur synthetische Daten: erfundene Stationen, gerundete Mittelpunkte
 * deutscher Grossstaedte als Zellen, ein Platzhalter-Schluessel (kein echter Schluessel).
 *   bash core/test/run.sh
 */
public class FuelPlanTest {
    static int fails, checks;

    static void ok(boolean c, String what) { checks++; if (!c) { fails++; System.out.println("  FAIL " + what); } }

    static void eq(Object a, Object b, String what) { ok(Objects.equals(a, b), what + " (ist: " + a + ", soll: " + b + ")"); }

    // ------------------------------------------------------------------ lokaler Server
    static HttpServer server;
    static String base;
    static final Map<String, String> body = new HashMap<>();
    static final Map<String, Integer> code = new HashMap<>();
    static final Map<String, String> retryAfter = new HashMap<>();
    static final Set<String> abort = new HashSet<>();
    static final List<String> hits = Collections.synchronizedList(new ArrayList<>());
    static volatile Clk now;
    static final String TK = "/json/list.php", FC = "/api/forecast", HI = "/api/history";
    static final String KEY = "00000000-0000-4000-8000-00000000000a", KEY2 = "00000000-0000-4000-8000-00000000000b";

    static void serve() throws IOException {
        server = HttpServer.create(new InetSocketAddress("127.0.0.1", 0), 0);
        for (String p : new String[]{TK, FC, HI}) server.createContext(p, ex -> {
            String path = ex.getRequestURI().getPath();
            hits.add(path + "@" + (now == null ? -1 : now.e / 1000) + (ex.getRequestURI().getQuery() == null ? "" : "?" + ex.getRequestURI().getQuery()));
            if (abort.contains(path)) { ex.close(); return; }
            byte[] b = body.getOrDefault(path, "").getBytes(StandardCharsets.UTF_8);
            if (retryAfter.containsKey(path)) ex.getResponseHeaders().add("Retry-After", retryAfter.get(path));
            ex.getResponseHeaders().add("Content-Type", "application/json");
            ex.sendResponseHeaders(code.getOrDefault(path, 200), b.length == 0 ? -1 : b.length);
            if (b.length > 0) ex.getResponseBody().write(b);
            ex.close();
        });
        server.start();
        base = "http://127.0.0.1:" + server.getAddress().getPort();
    }

    static void reset() { body.clear(); code.clear(); retryAfter.clear(); abort.clear(); hits.clear(); }

    static int n(String path) { int c = 0; synchronized (hits) { for (String h : hits) if (h.startsWith(path + "@")) c++; } return c; }

    static List<Long> at(String path) {
        List<Long> o = new ArrayList<>();
        synchronized (hits) { for (String h : hits) if (h.startsWith(path + "@")) o.add(Long.parseLong(h.substring(path.length() + 1).split("\\?")[0])); }
        return o;
    }

    // ------------------------------------------------------------------ Umgebung
    /** 2027-03-10 10:00 MEZ = 09:00 UTC bei Sekunde 0. */
    static final long U0 = 1_804_669_200_000L;

    static final class Clk implements FuelPlan.Clock {
        volatile long e = 0; long u0 = U0; String boot = "boot-1"; boolean bad;
        @Override public long elapsed() { return e; }
        @Override public long utc() { return bad ? -1 : u0 + e; }
        @Override public String boot() { return boot; }
    }

    static final class Env implements FuelPlan.Keys, FuelPlan.Transport {
        final File dir; final Clk clk = new Clk();
        boolean present = true, confirmed = true; String key = KEY;
        boolean hold;
        final ArrayDeque<Object[]> q = new ArrayDeque<>();
        FuelPlan p;
        final Random rnd = new Random(7);
        Env(File root, String name) { dir = new File(root, name); dir.mkdirs(); now = clk; }
        @Override public boolean present() { return present; }
        @Override public boolean confirmed() { return confirmed; }
        @Override public String key() { return present ? key : null; }

        /** Echter HTTP-Aufruf (keine Weiterleitungen, Zeitlimit), Antwort als Ereignis nach dem aktuellen Ereignis. */
        @Override public void send(FuelPlan.Req r) {
            q.add(new Object[]{r, new FuelHttp(r.url, 10_000, true).run()});   // derselbe Client wie im Radio (nur hier http erlaubt)
        }

        FuelPlan start() {
            p = new FuelPlan(dir, new File(dir, FuelPlan.STATE_FILE), clk, this, this, base + TK, base + FC, base + HI);
            p.start(Long.MAX_VALUE);
            pump();
            return p;
        }

        void pump() { while (!hold && !q.isEmpty()) { Object[] x = q.poll(); p.response((FuelPlan.Req) x[0], (FuelPlan.Resp) x[1]); } }

        /** Zeit bis s (Sekunden) laufen lassen und dabei faellige Termine ausloesen. */
        void to(double s) {
            long t = Math.round(s * 1000);
            for (int guard = 0; p.wake <= t && guard < 1000; guard++) { clk.e = Math.max(clk.e, p.wake); p.timer(); pump(); }
            clk.e = Math.max(clk.e, t);
        }

        void net(boolean up) { p.net(up); pump(); }
        void fix(double lat, double lon, float acc, long dist) { p.fix(clk.e, lat, lon, acc, dist); pump(); }

        String trip() throws IOException { return FahrdatenStore.newTrip(dir, clk.utc() > 0 ? clk.utc() : U0, rnd); }

        String start(FuelPlan.Fix pre) throws IOException { String id = trip(); p.tripStart(id, clk.e, clk.utc(), pre); pump(); return id; }

        void end(String id) { p.tripEnd(id); pump(); }

        FuelStore.Rec rec(String id) { return FuelStore.read(dir, id); }
    }

    static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream(); byte[] b = new byte[4096]; int k;
        while ((k = in.read(b)) > 0) o.write(b, 0, k);
        return o.toByteArray();
    }

    // Zellen: gerundete Stadtmittelpunkte (oeffentlich bekannt), keine Fahrtdaten
    static final double ALAT = 50.11, ALON = 8.68, BLAT = 52.52, BLON = 13.40;

    static FuelPlan.Fix fixAt(Env e, double ageS, double lat, double lon, float acc) { return new FuelPlan.Fix(e.clk.e - Math.round(ageS * 1000), lat, lon, acc); }

    static String st(String id, double dist, String e5, String e10, boolean open) {
        return "{\"id\":\"" + id + "\",\"name\":\"Test\",\"brand\":\"X\",\"dist\":" + dist + ",\"diesel\":1.659,\"e5\":" + e5 + ",\"e10\":" + e10 + ",\"isOpen\":" + open + "}";
    }

    static String tk(String... s) { return "{\"ok\":true,\"license\":\"CC BY 4.0 -  https:\\/\\/creativecommons.tankerkoenig.de\",\"data\":\"MTS-K\",\"status\":\"ok\",\"stations\":[" + String.join(",", s) + "]}"; }

    /** Drei Stationen mit beiden Sorten im 5-km-Kreis: E5 1,889, E10 1,829. */
    static String tkFull() { return tk(st("a", 1, "1.879", "1.819", true), st("b", 2, "1.889", "1.829", true), st("c", 3, "1.899", "1.839", true)); }

    static String forecast(String day, String e5, String e10) {
        return "{\"updatedAt\":\"" + day + "T05:35:03.518Z\",\"fuels\":{\"e5\":{\"heute\":" + e5 + ",\"stand\":\"" + day + "\",\"quelle\":\"panel\",\"serie\":[{\"datum\":\"" + day + "\",\"wert\":1.111}]},"
                + "\"e10\":{\"heute\":" + e10 + ",\"stand\":\"" + day + "\",\"serie\":[{\"datum\":\"" + day + "\",\"wert\":1.222}]},\"diesel\":{\"heute\":1.999,\"stand\":\"" + day + "\"}}}";
    }

    static String history(String... rows) {
        StringBuilder b = new StringBuilder("{\"lizenz\":\"CC BY 4.0 — Quelle: Tankorakel (tankorakel.de), Rohdaten Tankerkönig/MTS-K\",\"einheit\":\"EUR je Liter, Tagesdurchschnitt Deutschland\",\"reihe\":[");
        for (int i = 0; i < rows.length; i++) {
            String[] r = rows[i].split(" ");
            if (i > 0) b.append(',');
            b.append("{\"datum\":\"").append(r[0]).append("\",\"e5\":").append(r[1]).append(",\"e10\":").append(r[2]).append(",\"diesel\":1.9,\"quelle\":\"bundesserie\"}");
        }
        return b.append("]}").toString();
    }

    static final String DAY = "2027-03-10", PREV = "2027-03-09";

    static void defaults() {
        reset();
        body.put(TK, tkFull());
        body.put(FC, forecast(DAY, "1.905", "1.846"));
        body.put(HI, history("2027-03-08 1.801 1.741", PREV + " 1.811 1.751"));
    }

    // ------------------------------------------------------------------
    public static void main(String[] a) throws Exception {
        TimeZone.setDefault(TimeZone.getTimeZone("Europe/Berlin"));
        File root = java.nio.file.Files.createTempDirectory("k706-preis").toFile();
        serve();
        try {
            noDemand(root);
            onlineFull(root);
            offlineUntil240(root);
            flapping(root);
            badFix(root);
            approx(root);
            approxRejected(root);
            reuseAndCells(root);
            endedBeforeRelease(root);
            retry503(root);
            stableAt600(root);
            rate429(root);
            updateFixedAndMidFetch(root);
            resumeMinute11AndLegacy(root);
            oldAnswer(root);
            stations(root);
            keyAndBroken(root);
            midnight(root);
            offlineTwoTrips(root);
            money();
            clockAndReboot(root);
            migration(root);
            dailyRetry(root);
            http();
        } finally { server.stop(0); rm(root); }
        if (fails > 0) { System.out.println("FuelPlanTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("FuelPlanTest OK — " + checks + " checks (Anfragezeiten siehe oben)");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    static void times(String what) {
        System.out.println("  " + what + ": regional " + at(TK) + " s, Tageswert " + at(FC) + " s, Historie " + at(HI) + " s");
    }

    // 1) Keine offenen Fahrten, zehn Netzwechsel -> 0 Anfragen (auch Launcher-/Prozessstart)
    static void noDemand(File root) throws Exception {
        defaults();
        Env e = new Env(root, "leer");
        e.start();
        for (int i = 0; i < 10; i++) { e.to(i * 20); e.net(i % 2 == 0); e.to(i * 20 + 10); }
        e.start(); e.net(true); e.to(400);
        eq(hits.size(), 0, "ohne offene Fahrt keine Anfrage an irgendeine Preisquelle");
    }

    // 2) Online, gueltiger Startort, vollstaendige Antwort -> 1 regionaler Abruf, keine weitere Anfrage fuer die Fahrt
    static void onlineFull(File root) throws Exception {
        defaults();
        Env e = new Env(root, "voll");
        e.start(); e.net(true); e.to(10);
        String id = e.start(fixAt(e, 10, 50.1149, 8.6838, 20));
        e.to(30); e.net(false); e.to(40); e.net(true); e.to(700); e.end(id); e.to(2000);
        eq(n(TK), 1, "genau ein regionaler Abruf");
        eq(n(FC) + n(HI), 0, "kein Tageswert/Historie noetig");
        eq(at(TK), Collections.singletonList(10L), "Abruf sofort beim Fahrtstart (Netz schon validiert)");
        ok(hits.get(0).contains("lat=50.11&lng=8.68&rad=20&type=all&apikey="), "Anfrage mit gerundeter Startzelle: " + hits.get(0).replace(KEY, "KEY"));
        FuelStore.Rec r = e.rec(id);
        eq(r.e5.price, 1_889_000L, "E5 Mittel"); eq(r.e10.price, 1_829_000L, "E10 Mittel");
        ok(r.e5.fixed() && r.e10.fixed() && FuelStore.SRC_REGIONAL.equals(r.e5.src), "regional fest");
        eq(r.e5.radiusKm, 5, "Radius 5 km"); eq(r.e5.n, 3, "drei Stationen");
        eq(r.attempts, 1, "ein Versuch");
        eq(r.day, DAY, "Starttag Berlin");
        times("Online/voll");
    }

    // 3) Offline bis Sekunde 240 -> fruehestens bei 245 s ein Abruf mit urspruenglichem Startort
    static void offlineUntil240(File root) throws Exception {
        defaults();
        Env e = new Env(root, "offline240");
        e.start();
        String id = e.start(fixAt(e, 5, ALAT, ALON, 15));
        e.to(100); e.fix(BLAT, BLON, 5, 120_000);                 // spaeterer Standort ersetzt die Startzelle nicht
        e.to(240); e.net(true); e.to(244.999);
        eq(n(TK), 0, "vor 245 s nichts");
        e.to(260);
        eq(at(TK), Collections.singletonList(245L), "Abruf bei 245 s");
        ok(hits.get(0).contains("lat=50.11&lng=8.68"), "urspruengliche Startzelle");
        ok(e.rec(id).e5.fixed(), "Preis fest");
        times("Offline bis 240 s");
    }

    // 4) Netz 2 s, 4 s, dann dauerhaft -> erst nach 5 stabilen Sekunden genau eine Anfrage je faelligem Endpunkt
    static void flapping(File root) throws Exception {
        defaults();
        Env e = new Env(root, "flattern");
        e.start();
        e.clk.e = 0;
        // eine beendete Fahrt vom Vortag (Historie faellig) und die laufende Fahrt mit Startort (regional faellig)
        e.clk.u0 = U0 - 86_400_000L;
        String old = e.start(null); e.to(30); e.end(old);
        e.clk.u0 = U0; e.clk.e = 30_000;
        e.start(fixAt(e, 1, ALAT, ALON, 10));
        e.to(40); e.net(true); e.to(42); e.net(false); e.to(50); e.net(true); e.to(54); e.net(false); e.to(60); e.net(true);
        e.to(64.9);
        eq(hits.size(), 0, "keine Anfrage vor 5 stabilen Sekunden");
        e.to(200);
        eq(at(TK), Collections.singletonList(65L), "regional genau einmal bei 65 s");
        eq(at(HI), Collections.singletonList(65L), "Historie genau einmal bei 65 s");
        eq(n(FC), 0, "Tageswert nicht faellig (Regionalpreis vollstaendig)");
        times("Netz 2 s/4 s/dauerhaft");
    }

    // 5) Standort 35 s alt oder Genauigkeit 150 m -> kein regionaler Abruf mit diesem Fix
    static void badFix(File root) throws Exception {
        defaults();
        Env e = new Env(root, "fix-alt");
        e.start(); e.net(true); e.to(10);
        String id = e.start(fixAt(e, 35, ALAT, ALON, 10));
        e.to(120); e.end(id);
        eq(n(TK), 0, "35 s alter Fix: kein Regionalabruf");
        eq(n(FC), 1, "stattdessen Tageswert");
        eq(e.rec(id).cell, FuelStore.CELL_NO, "kein Startort");
        defaults();
        Env g = new Env(root, "fix-150");
        g.start(); g.net(true); g.to(10);
        String id2 = g.start(fixAt(g, 1, ALAT, ALON, 150));
        for (int s = 11; s < 80; s += 5) { g.to(s); g.fix(ALAT, ALON, 150, 10); }
        g.to(120);
        eq(n(TK), 0, "150 m Genauigkeit: kein Regionalabruf");
        ok(g.rec(id2).e5.provisional() && FuelStore.SRC_DAY.equals(g.rec(id2).e5.src), "vorlaeufiger Bundeswert");
    }

    // 6) Erster Fix bei 35 s mit 220 m gesicherter Strecke -> angenaeherter Startort, vorlaeufiger Bundeswert darf weichen
    static void approx(File root) throws Exception {
        defaults();
        Env e = new Env(root, "angenaehert");
        e.start(); e.net(true); e.to(10);
        String id = e.start(null);
        e.to(20);
        ok(e.rec(id).e5.provisional() && e.rec(id).e10.provisional(), "zunaechst vorlaeufiger Bundeswert");
        e.to(45); e.fix(ALAT, ALON, 30, 220);
        e.to(200);
        FuelStore.Rec r = e.rec(id);
        eq(r.cell, FuelStore.CELL_APPROX, "angenaeherter Startort");
        eq(n(TK), 1, "ein Regionalabruf");
        ok(r.e5.fixed() && FuelStore.SRC_REGIONAL.equals(r.e5.src) && r.e5.price == 1_889_000L, "Bundeswert ist dem Regionalpreis gewichen");
        times("Angenaehert 35 s/220 m");
    }

    // 7) Fix bei 35 s ohne Wegmessung, bei 55 s nach 601 m, erst nach 2 min -> keine regionale Anfrage mit diesem Fix
    static void approxRejected(File root) throws Exception {
        String[] cases = {"ohne-weg", "601m", "2min"};
        for (String c : cases) {
            defaults();
            Env e = new Env(root, "abgelehnt-" + c);
            e.start(); e.net(true); e.to(10);
            String id = e.start(null);
            if (c.equals("ohne-weg")) { e.to(45); e.fix(ALAT, ALON, 10, -1); }
            else if (c.equals("601m")) { e.to(65); e.fix(ALAT, ALON, 10, 601); }
            else { e.to(130); e.fix(ALAT, ALON, 10, 300); }
            e.to(300);
            eq(n(TK), 0, "kein Regionalabruf (" + c + ")");
            ok(!e.rec(id).cell.equals(FuelStore.CELL_APPROX), "kein angenaeherter Startort (" + c + ")");
        }
        // Grenzfaelle: ohne Wegmessung bis 15 s zulaessig, mit Wegmessung genau 500 m und genau 60 s zulaessig
        defaults();
        Env e = new Env(root, "grenze");
        e.start(); e.net(true); e.to(10);
        String id = e.start(null);
        e.to(25); e.fix(ALAT, ALON, 100, -1);
        eq(e.rec(id).cell, FuelStore.CELL_APPROX, "15 s ohne Wegmessung, 100 m Genauigkeit: zulaessig");
        defaults();
        Env g = new Env(root, "grenze60");
        g.start(); g.net(true); g.to(10);
        String id2 = g.start(null);
        g.to(70); g.fix(ALAT, ALON, 50, 500);
        eq(g.rec(id2).cell, FuelStore.CELL_APPROX, "genau 60 s und 500 m: zulaessig");
    }

    // 8) A bei 0 s, gleiche Zelle bei 120 s, andere Zelle B bei 180 s -> A wiederverwenden, B fruehestens bei 300 s
    static void reuseAndCells(File root) throws Exception {
        defaults();
        Env e = new Env(root, "zellen");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;    // Netz seit -10 s stabil
        String a = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(60); e.end(a);
        e.to(120);
        String same = e.start(fixAt(e, 2, ALAT, ALON, 10));
        FuelStore.Rec rs = e.rec(same);
        ok(rs.e5.fixed() && FuelStore.SRC_REGIONAL.equals(rs.e5.src) && rs.e5.at == U0, "gleiche Zelle: A wiederverwendet (Originalzeit)");
        e.to(150); e.end(same);
        e.to(180);
        String b = e.start(fixAt(e, 2, BLAT, BLON, 10));
        e.to(299.9);
        eq(n(TK), 1, "B wartet auf die Freigabe");
        e.to(400);
        eq(at(TK), Arrays.asList(0L, 300L), "B bei 300 s");
        ok(hits.get(hits.size() - 1).contains("lat=52.52&lng=13.40") || hits.stream().anyMatch(h -> h.startsWith(TK + "@300") && h.contains("lat=52.52")), "B mit eigener Zelle");
        ok(e.rec(b).e5.fixed(), "B fest");
        times("A 0 s / gleiche Zelle 120 s / B 180 s");
    }

    // 9) B endet bei 220 s -> bei 300 s kein Live-Abruf fuer B
    static void endedBeforeRelease(File root) throws Exception {
        defaults();
        Env e = new Env(root, "b-endet");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String a = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(60); e.end(a);
        e.to(180);
        String b = e.start(fixAt(e, 2, BLAT, BLON, 10));
        e.to(220); e.end(b);
        e.to(900);
        eq(at(TK), Collections.singletonList(0L), "kein Live-Abruf fuer B nach Fahrtende");
        ok(!e.rec(b).e5.fixed() || !FuelStore.SRC_REGIONAL.equals(e.rec(b).e5.src), "B ohne Regionalpreis");
        ok(e.rec(b).e5.price > 0, "B mit Tageswert");
    }

    // 10) HTTP 503 bei 0 s, weiter online -> genau ein weiterer Versuch fruehestens bei 300 s, kein dritter
    static void retry503(File root) throws Exception {
        defaults();
        code.put(TK, 503); body.put(TK, "");
        Env e = new Env(root, "503");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(1200);
        eq(at(TK), Arrays.asList(0L, 300L), "zwei Versuche: 0 s und 300 s");
        eq(e.rec(id).attempts, 2, "Versuchszaehler 2");
        ok(e.rec(id).e5.provisional(), "Tageswert bleibt (vorlaeufig)");
        times("503");
        // Versandabbruch ebenso
        defaults();
        abort.add(TK);
        Env g = new Env(root, "abbruch");
        g.start(); g.clk.e = -10_000; g.p.net(true); g.clk.e = 0;
        g.start(fixAt(g, 2, ALAT, ALON, 10));
        g.to(1200);
        eq(at(TK), Arrays.asList(0L, 300L), "Abbruch: genau eine Wiederholung bei 300 s");
    }

    // 11) Netzzugang erst bei 600 s stabil -> kein regionaler Aufruf mehr
    static void stableAt600(File root) throws Exception {
        defaults();
        Env e = new Env(root, "600");
        e.start();
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(595); e.net(true); e.to(1200);
        eq(n(TK), 0, "kein Regionalabruf bei 600 s");
        eq(at(FC), Collections.singletonList(600L), "Tageswert bei 600 s");
        eq(e.rec(id).regional, "aus", "Regionalbedarf geschlossen");
    }

    // 12) 429 ohne Frist, App-Update und neue Fahrt -> 15 min Sperre ab Antwort; laengere Serverfrist gilt
    static void rate429(File root) throws Exception {
        for (int v = 0; v < 2; v++) {
            defaults();
            code.put(TK, 429); body.put(TK, "");
            if (v == 1) retryAfter.put(TK, "1800");
            Env e = new Env(root, "429-" + v);
            e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
            String a = e.start(fixAt(e, 2, ALAT, ALON, 10));
            e.to(100);
            eq(n(TK), 1, "429: keine weitere Anfrage dieser Fahrt");
            e.end(a);
            code.put(TK, 200); body.put(TK, tkFull()); retryAfter.remove(TK);
            e.to(200);
            e.start();                                      // App-Update: neuer Prozess, gleiche Dateien, gleicher Boot
            e.clk.e = -10_000 + 200_000; e.p.net(true); e.clk.e = 200_000;
            e.to(14 * 60);
            String b = e.start(fixAt(e, 2, BLAT, BLON, 10));
            e.to(40 * 60);
            long want = v == 0 ? 15 * 60 : 30 * 60;
            if (v == 0) eq(at(TK), Arrays.asList(0L, want), "nach 429 erst 15 min ab Antwort wieder");
            else eq(at(TK), Collections.singletonList(0L), "Retry-After 30 min: Fenster der neuen Fahrt (bis 24 min) bleibt gesperrt");
            ok(v == 1 || e.rec(b).e5.fixed(), "neue Fahrt nach der Sperre regional");
            times("429 Variante " + v);
        }
    }

    // 13) Update mit festem Preis oder mitten im Abruf -> gleiche Fahrt-ID, Festpreis unveraendert, Versuch zaehlt
    static void updateFixedAndMidFetch(File root) throws Exception {
        defaults();
        Env e = new Env(root, "update-fest");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(120);
        String before = new String(FahrdatenStore.readAll(FuelStore.file(e.dir, id)), StandardCharsets.UTF_8);
        body.put(TK, tk(st("x", 1, "2.5", "2.4", true), st("y", 1, "2.5", "2.4", true), st("z", 1, "2.5", "2.4", true)));
        e.start(); e.p.net(true); e.to(130);
        e.p.tripStart(id, 0, U0, null); e.pump();
        e.to(1000);
        FuelStore.Rec r = e.rec(id);
        eq(n(TK), 1, "kein neuer Abruf nach Update");
        eq(r.e5.price, 1_889_000L, "Festpreis unveraendert");
        eq(r.id, id, "dieselbe Fahrt-ID");
        File[] csv = e.dir.listFiles((d, nm) -> nm.endsWith(".csv.gz"));
        eq(csv == null ? -1 : csv.length, 1, "keine neue Fahrt angelegt");
        ok(before.contains("\"e5Preis\":1889000"), "Preis war vor dem Update gespeichert");

        defaults();
        Env g = new Env(root, "update-mitten");
        g.start(); g.clk.e = -10_000; g.p.net(true); g.clk.e = 0;
        g.hold = true;
        String m = g.start(fixAt(g, 2, ALAT, ALON, 10));
        eq(n(TK), 1, "Anfrage gesendet");
        g.to(100);
        FuelStore.Rec mid = g.rec(m);
        ok(mid.reserved && mid.attempts == 1, "Versuch vor dem Versand reserviert und gespeichert");
        g.q.clear(); g.hold = false;                       // Prozess stirbt, Antwort geht verloren
        g.start(); g.clk.e = 100_000 - 10_000; g.p.net(true); g.clk.e = 100_000;
        g.p.tripStart(m, 0, U0, null); g.pump();
        g.to(299);
        eq(n(TK), 1, "kein sofortiger Doppelabruf nach dem Update");
        FuelStore.Rec after = g.rec(m);
        ok(!after.reserved && after.attempts == 1, "verwaiste Reservierung geloest, Versuch zaehlt");
        g.to(700);
        eq(at(TK), Arrays.asList(0L, 300L), "Wiederholung im Restfenster nach Ablauf der Sperre");
        eq(g.rec(m).attempts, 2, "Budget: zwei Versuche");
        times("Update mitten im Abruf");
    }

    // 14) Fortsetzung ab Minute 11 oder Altfahrt ohne Abrufhistorie -> kein neues regionales Zeitfenster
    static void resumeMinute11AndLegacy(File root) throws Exception {
        defaults();
        Env e = new Env(root, "minute11");
        e.start();
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(11 * 60);
        e.start(); e.p.tripStart(id, 0, U0, null); e.pump();
        e.net(true); e.to(20 * 60);
        eq(n(TK), 0, "Fortsetzung ab Minute 11: kein Regionalabruf");
        eq(n(FC), 1, "Tageswert");

        defaults();
        Env g = new Env(root, "altfahrt");
        g.clk.u0 = U0 - 86_400_000L;
        String old = g.trip();
        g.clk.u0 = U0;
        g.start();
        g.p.tripStart(old, 0, U0 - 86_400_000L, fixAt(g, 1, ALAT, ALON, 10)); g.pump();   // laufende Altfahrt nach Update
        g.net(true); g.to(900);
        eq(n(TK), 0, "Altfahrt: kein Regionalabruf");
        FuelStore.Rec r = g.rec(old);
        ok(r.legacy && r.e5.fixed() && FuelStore.SRC_HISTORY.equals(r.e5.src), "Altfahrt: fehlender Bundeswert aus der Historie");
        eq(r.e5.price, 1_811_000L, "Historie E5 am Starttag");
        eq(r.e10.price, 1_751_000L, "Historie E10 am Starttag");
        // nach der Migration 5 min bis zur naechsten Regionalanfrage
        String fresh = g.start(fixAt(g, 1, ALAT, ALON, 10));
        g.to(1000);
        eq(at(TK), Collections.singletonList(900L), "neue Fahrt erst 5 min nach der Migration… hier schon vorbei -> sofort");
        ok(g.rec(fresh).e5.fixed(), "neue Fahrt regional");
        defaults();
        Env h = new Env(root, "altfahrt-wartet");
        h.clk.u0 = U0 - 86_400_000L; h.trip(); h.clk.u0 = U0;
        h.start(); h.clk.e = -10_000; h.p.net(true); h.clk.e = 0;
        h.to(60);
        h.start(fixAt(h, 1, ALAT, ALON, 10));
        h.to(900);
        eq(at(TK), Collections.singletonList(300L), "erste Regionalanfrage 5 min nach der Migration");
    }

    // 15) Alte Antwort fuer A trifft waehrend B ein -> nur A erhaelt sie
    static void oldAnswer(File root) throws Exception {
        defaults();
        Env e = new Env(root, "alte-antwort");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        e.hold = true;
        String a = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(30); e.end(a);
        e.to(40);
        String b = e.start(fixAt(e, 2, BLAT, BLON, 10));
        e.hold = false; e.pump();
        e.to(100);
        ok(e.rec(a).e5.fixed() && FuelStore.SRC_REGIONAL.equals(e.rec(a).e5.src), "A erhaelt die Antwort");
        ok(!FuelStore.SRC_REGIONAL.equals(e.rec(b).e5.src) && !FuelStore.SRC_REGIONAL.equals(e.rec(b).e10.src), "B erhaelt keinen fremden Preis");
        eq(e.rec(b).cell, FuelStore.CELL_EXACT, "B behaelt seine Zelle");
    }

    // 16) Zwei E5-Stationen in 5 km, vier in 10 km, drei E10-Stationen in 5 km -> E5 aus 10 km, E10 aus 5 km
    static void stations(File root) throws Exception {
        defaults();
        body.put(TK, tk(
                st("s1", 1.0, "1.800", "1.700", true),
                st("s1", 1.5, "1.100", "1.100", true),          // doppelte ID
                st("s2", 4.0, "1.820", "1.720", true),
                st("s3", 5.0, "false", "1.740", true),          // E5 false, E10 genau auf der 5-km-Grenze
                st("zu", 2.0, "1.000", "1.000", false),         // geschlossen
                st("s4", 6.0, "1.840", "0", true),              // E10 = 0
                st("s5", 10.0, "1.860", "null", true),          // E5 genau auf der 10-km-Grenze
                st("s6", 15.0, "1.500", "1.500", true)));
        List<FuelCalc.Station> s = FuelFetch.parse(body.get(TK));
        FuelCalc.FuelMean m5 = FuelCalc.fuelMean(s, false), m10 = FuelCalc.fuelMean(s, true);
        eq(m5.radiusKm, 10, "E5 aus 10 km"); eq(m5.n, 4, "vier E5-Stationen"); eq(m5.price, 1_830_000L, "Ø E5 (1,800+1,820+1,840+1,860)/4");
        eq(m10.radiusKm, 5, "E10 aus 5 km"); eq(m10.n, 3, "drei E10-Stationen"); eq(m10.price, 1_720_000L, "Ø E10 (1,700+1,720+1,740)/3");
        Env e = new Env(root, "stationen");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(60);
        FuelStore.Rec r = e.rec(id);
        ok(r.e5.radiusKm == 10 && r.e5.n == 4 && r.e10.radiusKm == 5 && r.e10.n == 3, "Radius und Stationszahl je Sorte gespeichert");
        FuelCalc.FuelMean few = FuelCalc.fuelMean(FuelFetch.parse(tk(st("a", 1, "1.8", "1.7", true), st("b", 2, "1.8", "1.7", true))), false);
        ok(few.price < 0 && few.best == 2, "unter drei Treffern kein Mittel");
    }

    // 17) Fehlender oder gesperrter Schluessel, kaputtes JSON, Teilerfolg
    static void keyAndBroken(File root) throws Exception {
        defaults();
        Env e = new Env(root, "ohne-schluessel");
        e.present = false;
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(700);
        eq(n(TK), 0, "ohne Schluessel kein Regionalabruf");
        eq(at(FC), Collections.singletonList(0L), "Tageswert sofort");
        eq(e.rec(id).e5.price, 1_905_000L, "E5 Tageswert"); eq(e.rec(id).e10.price, 1_846_000L, "E10 Tageswert");
        defaults();
        Env nc = new Env(root, "nicht-bestaetigt");
        nc.confirmed = false;
        nc.start(); nc.clk.e = -10_000; nc.p.net(true); nc.clk.e = 0;
        nc.start(fixAt(nc, 2, ALAT, ALON, 10));
        nc.to(700);
        eq(n(TK), 0, "Schluessel ohne Bestaetigung des Anwendungsfalls: kein Regionalabruf");

        defaults();
        code.put(TK, 403); body.put(TK, "");
        Env g = new Env(root, "gesperrt");
        g.start(); g.clk.e = -10_000; g.p.net(true); g.clk.e = 0;
        String a = g.start(fixAt(g, 2, ALAT, ALON, 10));
        g.to(100); g.end(a);
        ok(g.rec(a).e5.price > 0 && g.rec(a).e10.price > 0, "403: Fahrtenbuch mit Tageswert");
        code.remove(TK); body.put(TK, tkFull());
        g.to(400);
        g.start(fixAt(g, 2, BLAT, BLON, 10));
        g.to(1100);
        eq(n(TK), 1, "gesperrter Schluessel: Tankerkoenig pausiert");
        g.key = KEY2;
        g.to(1200);
        String c = g.start(fixAt(g, 2, BLAT, BLON, 10));
        g.to(1300);
        eq(n(TK), 2, "neuer Schluessel hebt die Sperre auf");
        ok(g.rec(c).e5.fixed(), "wieder regional");

        defaults();
        body.put(TK, "{\"ok\":false,\"message\":\"apikey nicht gefunden\"}");
        Env k = new Env(root, "ok-false-key");
        k.start(); k.clk.e = -10_000; k.p.net(true); k.clk.e = 0;
        k.start(fixAt(k, 2, ALAT, ALON, 10));
        k.to(700);
        eq(n(TK), 1, "ok=false: keine Wiederholung");
        ok(!k.p.st.tkLock.isEmpty(), "bestaetigte Schluesselsperre gemerkt");

        defaults();
        body.put(TK, "{\"ok\":true,\"stations\":[{\"id\":\"a\",");
        Env b = new Env(root, "kaputt");
        b.start(); b.clk.e = -10_000; b.p.net(true); b.clk.e = 0;
        String br = b.start(fixAt(b, 2, ALAT, ALON, 10));
        b.to(700);
        eq(n(TK), 1, "kaputtes JSON: regional fuer diese Fahrt beendet");
        ok(b.rec(br).e5.price == 1_905_000L && b.rec(br).e10.price == 1_846_000L, "kaputtes JSON: Tageswert fuer beide Sorten");
        eq(b.rec(br).regional, "aus", "Regionalbedarf aus");

        defaults();
        body.put(TK, tk(st("a", 1, "1.879", "1.819", true), st("b", 2, "1.889", "false", true), st("c", 3, "1.899", "false", true)));
        Env t = new Env(root, "teilerfolg");
        t.start(); t.clk.e = -10_000; t.p.net(true); t.clk.e = 0;
        String tp = t.start(fixAt(t, 2, ALAT, ALON, 10));
        t.to(700);
        FuelStore.Rec r = t.rec(tp);
        ok(r.e5.fixed() && r.e5.price == 1_889_000L, "Teilerfolg: E5 regional fest");
        ok(r.e10.provisional() && r.e10.price == 1_846_000L, "Teilerfolg: E10 aus dem Tageswert");
        eq(n(TK), 1, "keine weitere Umkreissuche");
        eq(n(FC), 1, "ein Tagesabruf fuer die fehlende Sorte");
    }

    // 18) Start 23:58, Netz ab 00:01 -> nur Starttag, fehlender Historieneintrag spaeter, zweiter Nachtrag aendert nichts
    static void midnight(File root) throws Exception {
        defaults();
        Env e = new Env(root, "mitternacht");
        e.clk.u0 = 1_804_719_480_000L;                    // 2027-03-10 23:58 MEZ bei Sekunde 0
        body.put(FC, forecast("2027-03-11", "1.999", "1.939"));
        body.put(HI, history("2027-03-09 1.811 1.751"));   // 10.03. noch nicht veroeffentlicht
        e.start();
        String id = e.start(fixAt(e, 2, ALAT, ALON, 10));
        e.to(180); e.net(true); e.to(200);
        eq(n(TK), 0, "nach Mitternacht kein Live-Abruf fuer gestern");
        eq(n(FC), 0, "kein Tageswert vom Folgetag");
        eq(at(HI), Collections.singletonList(185L), "Historie beim Online-Ereignis");
        FuelStore.Rec r = e.rec(id);
        eq(r.day, DAY, "Starttag bleibt der 10.03.");
        ok(r.e5.price < 0 && r.e10.price < 0, "Preis bleibt offen (kein Folgetag, kein Vortag als tagesaktuell)");
        e.end(id);
        e.to(3 * 3600); e.p.poke(); e.pump();
        eq(n(HI), 1, "Luecke: nicht vor 6 h erneut");
        body.put(HI, history("2027-03-09 1.811 1.751", "2027-03-10 1.905 1.846"));
        e.to(6 * 3600 + 200); e.p.poke(); e.pump();
        eq(n(HI), 2, "nach 6 h beim naechsten Ereignis");
        r = e.rec(id);
        ok(r.e5.fixed() && r.e5.price == 1_905_000L && r.e10.price == 1_846_000L && FuelStore.SRC_HISTORY.equals(r.e5.src), "Historieneintrag nachgetragen");
        String fixed = new String(FahrdatenStore.readAll(FuelStore.file(e.dir, id)), StandardCharsets.UTF_8);
        // spaete/doppelte Antwort (veralteter Stand im Speicher) verschlechtert nichts
        FuelStore.Rec stale = FuelStore.read(e.dir, id);
        stale.e5 = FuelStore.Fuel.of(2_222_000, FuelStore.SRC_DAY, DAY, FuelStore.PROV, 1, 0, 0, "");
        FuelStore.write(e.dir, stale);
        eq(FuelStore.read(e.dir, id).e5.price, 1_905_000L, "fester Wert bleibt gegen veralteten Schreiber");
        FahrdatenStore.writeAtomic(FuelStore.file(e.dir, id), fixed);
        // zweiter Nachtrag: Fahrt am 11.03., Historie am 12.03. mit geaendertem Wert fuer den 10.03.
        e.net(false);
        String t2 = e.start(null); e.to(6 * 3600 + 900); e.end(t2);
        body.put(HI, history("2027-03-09 1.811 1.751", "2027-03-10 2.222 2.111", "2027-03-11 1.933 1.873"));
        e.to(30 * 3600); e.net(true); e.to(30 * 3600 + 60);
        eq(n(HI), 3, "zweiter Nachtrag");
        ok(e.rec(t2).e5.fixed() && e.rec(t2).e5.price == 1_933_000L, "Folgefahrt nachgetragen");
        eq(new String(FahrdatenStore.readAll(FuelStore.file(e.dir, id)), StandardCharsets.UTF_8), fixed, "zweiter Nachtrag veraendert nichts");
        times("Mitternacht");
    }

    // 19) Offline ohne Cache, zwei Fahrten am selben Tag -> zunaechst offen, ein Tagesabruf versorgt beide
    static void offlineTwoTrips(File root) throws Exception {
        defaults();
        Env e = new Env(root, "zwei-fahrten");
        e.present = false;
        e.start();
        String a = e.start(null); e.to(600); e.end(a);
        e.to(900);
        String b = e.start(null); e.to(1500); e.end(b);
        ok(e.rec(a).e5.price < 0 && e.rec(b).e10.price < 0, "zunaechst offen (null)");
        TripText.View v = new TripText.View();
        FuelCalc.Result fr = TripText.fuel(FahrdatenStore.parseFlat("{\"fuelMl\":2500,\"fuelGapMs\":0}"), v, e.rec(a), null, new TripText.Model(2_500_000, 0));
        eq(fr.c5.cents, -1L, "Kosten offen");
        e.to(2000); e.net(true); e.to(2100);
        eq(n(FC), 1, "ein Tagesabruf");
        ok(e.rec(a).e5.price == 1_905_000L && e.rec(b).e5.price == 1_905_000L && e.rec(a).e10.price == 1_846_000L, "beide Fahrten versorgt");
        ok(e.rec(a).e5.provisional(), "als vorlaeufiges DE-Mittel markiert");
        // Offline-Rueckfall: letzter bekannter Wert mit Originaldatum (vorlaeufig), nie spaetere Tage
        e.net(false); e.to(86_400 + 100);
        String c = e.start(null); e.to(86_400 + 200);
        FuelStore.Rec rc = e.rec(c);
        ok(rc.e5.provisional() && rc.e5.day.equals(DAY) && FuelStore.SRC_DAY_OLD.equals(rc.e5.src), "Folgetag offline: Vortageswert vorlaeufig mit Originaldatum");
        times("Offline, zwei Fahrten");
    }

    // 20) 2,50 L bei 1,905 €/L E5 und 1,846 €/L E10 -> 4,76 € und 4,62 €
    static void money() {
        FuelStore.Rec r = new FuelStore.Rec();
        r.id = "20270310-100000-0001";
        r.e5 = FuelStore.Fuel.of(1_905_000, FuelStore.SRC_HISTORY, DAY, FuelStore.FIXED, U0, 0, 0, "");
        r.e10 = FuelStore.Fuel.of(1_846_000, FuelStore.SRC_DAY, DAY, FuelStore.PROV, U0, 0, 0, "");
        TripText.View v = new TripText.View();
        FuelCalc.Result fr = TripText.fuel(new HashMap<>(), v, r, null, new TripText.Model(2_500_000, 0));
        eq(fr.c5.cents, 476L, "E5 4,76 €"); eq(fr.c10.cents, 462L, "E10 4,62 €");
        ok(fr.c5.exact.compareTo(new BigDecimal("4.7625")) == 0 && fr.c10.exact.compareTo(new BigDecimal("4.615")) == 0, "dezimal exakt, erst dann gerundet");
        eq(fr.amountText, "4,62–4,76 €", "beide Kosten (Sorte unbekannt)");
        ok(fr.c10.provisional && !fr.c5.provisional, "vorlaeufig je Sorte");
        List<String> o = new ArrayList<>();
        v.m = new HashMap<>();
        TripText.fuelLines(o, v, fr, r, null);
        ok(o.contains("F\tE5 · fest\t4,76 € · 1,905 €/L\t1"), "E5-Zeile");
        ok(o.contains("F\tE10 · vorläufig\t4,62 € · 1,846 €/L\t1"), "E10-Zeile vorlaeufig");
        ok(o.stream().anyMatch(l -> l.startsWith("FS\tRechenweg: 2,50 L") && l.contains("1,905 €/L = 4,7625 € → 4,76 € (E5)") && l.contains("4,615 € → 4,62 € (E10)")), "Rechenweg");
        ok(o.stream().anyMatch(l -> l.startsWith("FP\tQuellen\t") && l.contains("Tankorakel") && l.contains("MTS-K") && l.contains("CC BY 4.0") && l.contains("creativecommons.org/licenses/by/4.0/deed.de") && l.contains("eigene Mittelwert- und Kostenberechnung")), "Quellen und Lizenz");
        ok(o.stream().anyMatch(l -> l.startsWith("FP\tTankerkönig-Schlüssel\t")), "Schluesselzeile");
        long fp = o.stream().filter(l -> l.startsWith("FP\t")).count();
        ok(fp <= 8, "Preisblatt hoechstens 8 Zeilen (" + fp + ")");
        String row = TripText.listRow(v, new String[]{"gps", "GPS-Spur", "", "0"}, fr, "");
        ok(row.contains("\t4,62–4,76 €\tca. 2,50 L · vorläufig\t"), "Liste: beide Betraege, vorlaeufig gekennzeichnet: " + row);
        // nur eine Sorte bekannt
        r.e10 = new FuelStore.Fuel();
        FuelCalc.Result one = TripText.fuel(new HashMap<>(), v, r, null, new TripText.Model(2_500_000, 0));
        eq(one.amountText, "ca. 4,76 €", "eine Sorte: ein Betrag");
        // Teilwert: kein Betrag
        FuelCalc.Result part = TripText.fuel(new HashMap<>(), v, r, null, new TripText.Model(2_500_000, 48_000));
        eq(part.c5.cents, -1L, "Teilwert ohne Betrag");
    }

    // Uhr/Neustart: unklare Uhr -> kein Live-Fenster, Tageszuordnung zurueckgestellt; Neustart mit unklarer Uhr -> volle Sperre
    static void clockAndReboot(File root) throws Exception {
        defaults();
        Env e = new Env(root, "uhr");
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        e.clk.bad = true;
        String id = FahrdatenStore.newTrip(e.dir, U0, e.rnd);
        e.p.tripStart(id, 0, -1, fixAt(e, 1, ALAT, ALON, 10)); e.pump();
        e.to(100);
        eq(hits.size(), 0, "unklare Uhr: keine Anfrage");
        eq(e.rec(id).day, "", "Tageszuordnung zurueckgestellt");
        e.clk.bad = false; e.p.poke(); e.pump(); e.to(200);
        eq(e.rec(id).day, DAY, "Tag nach plausibler Uhr nachgetragen");
        eq(n(TK), 0, "kein Live-Fenster");
        eq(n(FC), 1, "Tageswert");

        defaults();
        Env g = new Env(root, "neustart");
        g.start(); g.clk.e = -10_000; g.p.net(true); g.clk.e = 0;
        String a = g.start(fixAt(g, 1, ALAT, ALON, 10));
        g.to(60); g.end(a);
        eq(n(TK), 1, "erster Abruf");
        g.clk.boot = "boot-2"; g.clk.bad = true; g.clk.e = 30_000;   // Neustart, Uhr unklar
        g.start(); g.p.net(true);
        g.clk.bad = false;                                  // Uhr kurz danach plausibel, Sperre bleibt ab Neustart
        g.to(40);
        String b = g.start(fixAt(g, 1, BLAT, BLON, 10));
        g.to(329);
        eq(n(TK), 1, "nach Neustart mit unklarer Uhr volle Sperrzeit");
        g.to(400);
        eq(n(TK), 2, "danach wieder erlaubt");
        ok(g.rec(b).e5.fixed(), "B regional");
    }

    // Migration Schema 1 -> 2: verlustfrei, kein Mischpreis als E5/E10, Altfahrt ohne Regionalfenster
    static void migration(File root) throws Exception {
        defaults();
        Env e = new Env(root, "migration");
        e.clk.u0 = U0 - 86_400_000L;
        String withMean = e.trip(), noKey = e.trip();
        e.clk.u0 = U0;
        String v1 = "{\"schema\":1,\"id\":\"" + withMean + "\",\"state\":\"fertig\",\"attempts\":1,\"priceSource\":\"markt-start\",\"tripStartUtc\":" + (U0 - 86_400_000L)
                + ",\"radiusM\":5000,\"stationCount\":8,\"e5Mean\":1819000,\"e10Mean\":1759000,\"effectivePrice\":1789000,\"fetchedAt\":" + (U0 - 86_390_000L) + ",\"provider\":\"Tankerkönig (CC BY 4.0)\"}";
        FahrdatenStore.writeAtomic(FuelStore.file(e.dir, withMean), v1);
        FahrdatenStore.writeAtomic(FuelStore.file(e.dir, noKey), "{\"schema\":1,\"id\":\"" + noKey + "\",\"state\":\"fertig\",\"reason\":\"Tankerkönig-Schlüssel fehlt\",\"tripStartUtc\":" + (U0 - 86_400_000L) + ",\"effectivePrice\":-1,\"e5Mean\":-1,\"e10Mean\":-1}");
        e.start(); e.net(true); e.to(60);
        FuelStore.Rec r = e.rec(withMean);
        ok(r.e5.fixed() && r.e5.price == 1_819_000L && r.e10.price == 1_759_000L && FuelStore.SRC_V215.equals(r.e5.src), "v2.15-Mittel je Sorte fest uebernommen");
        ok(r.e5.calc.contains("gleicher Stationssatz"), "Berechnungsart bewahrt");
        ok(r.e5.price != 1_789_000L && r.e10.price != 1_789_000L, "Mischpreis nie als E5/E10");
        String txt = new String(FahrdatenStore.readAll(FuelStore.file(e.dir, withMean)), StandardCharsets.UTF_8);
        ok(txt.contains("\"schema\":2") && txt.contains("effectivePrice") && txt.contains("\\\"e5Mean\\\":1819000"), "Schema 1 verlustfrei im Feld v1");
        FuelStore.Rec k = e.rec(noKey);
        ok(k.legacy && !k.live && k.e5.fixed() && FuelStore.SRC_HISTORY.equals(k.e5.src), "Altfahrt ohne Preis: Bundeswert aus der Historie");
        eq(n(TK), 0, "Migration: kein Regionalabruf");
        eq(n(HI), 1, "ein gemeinsamer Historienabruf fuer alle Altfahrten");
        ok(!txt.contains("50.1") && !txt.contains("8.68"), "keine Koordinaten im migrierten Datensatz");
        // erneuter Start migriert nicht noch einmal
        String again = new String(FahrdatenStore.readAll(FuelStore.file(e.dir, withMean)), StandardCharsets.UTF_8);
        e.start(); e.to(120);
        eq(new String(FahrdatenStore.readAll(FuelStore.file(e.dir, withMean)), StandardCharsets.UTF_8), again, "zweiter Start aendert nichts");
        // geloeschte Fahrt: kein verwaister Zusatzdatensatz
        FuelStore.Rec orphan = new FuelStore.Rec(); orphan.id = "20270310-100000-00ff";
        ok(!FuelStore.write(e.dir, orphan), "kein Zusatzdatensatz ohne Fahrtarchiv");
    }

    // HTTP-Client: genau ein Versand, keine Weiterleitung, Retry-After, Zeitlimit, nur https ausser im Test
    static void http() throws Exception {
        reset();
        code.put(FC, 302); body.put(FC, "");
        FuelPlan.Resp r = new FuelHttp(base + FC, 10_000, true).run();
        eq(r.code, 302, "Weiterleitung wird nicht verfolgt");
        eq(n(FC), 1, "genau eine Anfrage");
        reset();
        abort.add(HI);
        eq(new FuelHttp(base + HI, 10_000, true).run().code, -1, "Abbruch = -1");
        eq(n(HI), 1, "Abbruch ohne automatische Wiederholung");
        reset();
        code.put(TK, 429); retryAfter.put(TK, "120"); body.put(TK, "x");
        r = new FuelHttp(base + TK + "?apikey=" + KEY, 10_000, true).run();
        ok(r.code == 429 && r.retryAfterMs == 120_000 && "x".equals(r.body), "429 mit Retry-After 120 s");
        eq(new FuelHttp(base + FC, 10_000, false).run().code, -1, "Klartext-HTTP im Radio abgelehnt");
        eq(FuelHttp.retryAfter("Wed, 21 Oct 2037 07:28:00 GMT", 2_139_722_880_000L - 60_000), 60_000L, "Retry-After als HTTP-Datum");
        // Zeitlimit: Server antwortet nicht
        java.net.ServerSocket mute = new java.net.ServerSocket(0, 1, java.net.InetAddress.getByName("127.0.0.1"));
        long t0 = System.nanoTime();
        eq(new FuelHttp("http://127.0.0.1:" + mute.getLocalPort() + "/api/forecast", 700, true).run().code, -1, "Zeitlimit");
        long ms = (System.nanoTime() - t0) / 1_000_000;
        ok(ms >= 600 && ms < 3000, "Gesamtzeitlimit eingehalten (" + ms + " ms)");
        mute.close();
        // chunked
        reset();
        body.put(FC, forecast(DAY, "1.905", "1.846"));
        FuelPlan.Resp c = new FuelHttp(base + FC, 10_000, true).run();
        FuelFetch.Daily d = FuelFetch.forecast(c.body);
        ok(d != null && d.e5 == 1_905_000L && d.e10Day.equals(DAY), "Tageswert gelesen (ohne serie[])");
    }

    // Fehlender Tageswert: fruehestens nach 15 min, bei aktiver Fahrt genau ein Termin, danach nur bei neuem Ereignis
    static void dailyRetry(File root) throws Exception {
        defaults();
        body.put(FC, forecast(PREV, "1.811", "1.751"));            // Stand noch vom Vortag (frueh am Morgen)
        Env e = new Env(root, "tageswert-fehlt");
        e.present = false;
        e.start(); e.clk.e = -10_000; e.p.net(true); e.clk.e = 0;
        String id = e.start(null);
        e.to(60);
        eq(at(FC), Collections.singletonList(0L), "erster Tagesabruf");
        FuelStore.Rec r = e.rec(id);
        ok(r.e5.provisional() && r.e5.day.equals(PREV) && FuelStore.SRC_DAY_OLD.equals(r.e5.src), "Vortageswert vorlaeufig mit Originaldatum, nicht als tagesaktuell");
        e.to(3600);
        eq(at(FC), Arrays.asList(0L, 900L), "genau ein Termin nach 15 min");
        e.p.poke(); e.pump(); e.to(3700);
        eq(n(FC), 3, "danach beim naechsten Ereignis (>= 15 min Abstand)");
        e.p.poke(); e.pump();
        eq(n(FC), 3, "nicht oefter als alle 15 min");
        body.put(FC, forecast(DAY, "1.905", "1.846"));
        e.to(3700 + 900); e.p.poke(); e.pump();
        eq(n(FC), 4, "nach 15 min erneut");
        ok(e.rec(id).e5.price == 1_905_000L && e.rec(id).e5.day.equals(DAY), "tagesaktueller Wert ersetzt den vorlaeufigen Vortageswert");
        e.p.poke(); e.pump(); e.end(id); e.net(false); e.net(true); e.to(5000);
        eq(n(FC), 4, "ein gueltiger Tagesabruf je Tag");
        times("Tageswert fehlt");
    }
}
