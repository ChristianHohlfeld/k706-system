package local.k706.guard;

import java.io.*;
import java.math.BigDecimal;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.15 Sprit je Fahrt (K706-Design §5 Sprit A/B/C): Festkomma, Profil, Belegbestand, E5/E10-Mittel, eingefrorener
 * Zusatzdatensatz, Abruf-Vorbedingungen. Nur frei gewaehlte Testdaten, keine echten Fahrten oder Positionen.
 *   bash core/test/run.sh
 */
public class FuelCalcTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    static void eq(Object a, Object b, String what) { ok(Objects.equals(a, b), what + " (ist: " + a + ", soll: " + b + ")"); }

    public static void main(String[] a) throws Exception {
        TimeZone.setDefault(TimeZone.getTimeZone("Europe/Berlin"));
        File d = java.nio.file.Files.createTempDirectory("k706-sprit").toFile();
        try {
            numbers();
            specTable(d);
            stations();
            history();
            frozen(d);
            fetch(d);
            germany();
            retention(d);
        } finally { rm(d); }
        if (fails > 0) { System.out.println("FuelCalcTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("FuelCalcTest OK — " + checks + " checks");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    static Map<String, String> sum(String json) { return FahrdatenStore.parseFlat(json); }

    /** Tankerkoenig-artige Antwort mit synthetischen Stationen (ohne Koordinaten). */
    static String body(String... st) {
        StringBuilder b = new StringBuilder("{\"ok\":true,\"license\":\"CC BY 4.0\",\"data\":\"MTS-K\",\"status\":\"ok\",\"stations\":[");
        for (int i = 0; i < st.length; i++) { if (i > 0) b.append(','); b.append(st[i]); }
        return b.append("]}").toString();
    }

    static String st(String id, double dist, String e5, String e10, boolean open) {
        return "{\"id\":\"" + id + "\",\"name\":\"Test {" + id + "}\",\"brand\":\"X\",\"dist\":" + dist + ",\"diesel\":1.659,\"e5\":" + e5
                + ",\"e10\":" + e10 + ",\"isOpen\":" + open + ",\"houseNumber\":\"\",\"postCode\":12345}";
    }

    // ------------------------------------------------------------------
    static void numbers() {
        eq(FuelCalc.micro("1.819"), 1_819_000L, "µEUR aus Text");
        eq(FuelCalc.micro("false"), -1L, "false = kein Preis");
        eq(FuelCalc.micro(null), -1L, "null = kein Preis");
        eq(FuelCalc.profile(6.7f), 6_700_000L, "Profil 6,7 ohne Binaerrest");
        eq(FuelCalc.profile(Float.NaN), -1L, "Profil fehlt");
        eq(FuelCalc.profile(0f), -1L, "Profil 0 ungueltig");
        eq(TripFmt.eur(384), "3,84 €", "Euro-Format");
        eq(TripFmt.eur(-1), "—", "fehlender Betrag = Gedankenstrich");
        eq(TripFmt.num(2240, 0), "2.240", "Tausenderpunkt");
        eq(TripFmt.num(-1.5, 1), "−1,5", "Minuszeichen");
        eq(TripFmt.dur(37 * 60_000L), "37 min", "Dauer min");
        eq(TripFmt.dur(48_000), "48 s", "Dauer s");
        eq(TripFmt.dur(72 * 60_000L), "1 h 12 min", "Dauer h");
        eq(TripFmt.rel(220_000), "+03:40", "Relativzeit");
    }

    static void specTable(File d) throws Exception {
        // 1) 32 km, Profil 6,7 L/100 km, acht Stationen im selben Satz, Ø E5 1,819 und Ø E10 1,759 €/L -> ca. 3,84 €
        Map<String, String> s = sum("{\"kmIntegriert\":32.2,\"kmStandStart\":1000,\"kmStandEnde\":1032,\"km\":32.0,\"kmQuelle\":\"kmStand\",\"lueckeMs\":0}");
        FuelCalc.Distance dist = FuelCalc.distance(s);
        eq(dist.meters, 32_000L, "Strecke aus Kilometerstand");
        eq(dist.label, "Kilometerstand", "Streckenquelle");
        FuelCalc.Quantity q = FuelCalc.byProfile(dist, FuelCalc.profile(6.7f), 0);
        eq(q.litersUL, 2_144_000L, "2,144 L");
        String[] e5 = {"1.799", "1.839", "1.809", "1.829", "1.819", "1.819", "1.789", "1.849"};
        String[] e10 = {"1.739", "1.779", "1.749", "1.769", "1.759", "1.759", "1.729", "1.789"};
        String[] all = new String[8];
        for (int i = 0; i < 8; i++) all[i] = st("s" + i, 0.5 + i * 0.5, e5[i], e10[i], true);
        List<FuelCalc.Station> stations = FuelFetch.parse(body(all));
        ok(stations != null && stations.size() == 8, "Antwort gelesen (verschachtelte Klammern im Namen)");
        FuelCalc.FuelMean m5 = FuelCalc.fuelMean(stations, false), m10 = FuelCalc.fuelMean(stations, true);
        eq(m5.radiusKm, 5, "kleinster Radius 5 km");
        eq(m5.n, 8, "acht Stationen");
        eq(m10.n, 8, "acht Stationen E10");
        eq(m5.price, 1_819_000L, "Ø E5");
        eq(m10.price, 1_759_000L, "Ø E10");
        // Vergleichspreis 1,789 €/L fuer die Rechenkette (compute bleibt preisquellenneutral)
        FuelCalc.Price mk = new FuelCalc.Price();
        mk.source = "markt-start"; mk.microPerL = 1_789_000; mk.quality = FuelCalc.Q_ESTIMATE; mk.label = "Vergleich"; mk.reason = "";
        FuelCalc.Result r = FuelCalc.compute(q, null, mk);
        ok(r.exact != null && r.exact.compareTo(new BigDecimal("3.835616")) == 0, "3,835616 € exakt");
        eq(r.amountCents, 384L, "kaufmaennisch 3,84");
        eq(r.amountText, "ca. 3,84 €", "Anzeige ca. 3,84 €");
        eq(r.qualityText, "Schätzung", "Qualitaet Schaetzung");
        eq(r.l100Text, "6,7 L/100 km", "L/100 km");
        eq(r.litersText, "ca. 2,14 L", "Liter als Schaetzung");
        ok(r.status.contains("Profil") && r.status.contains("Markt"), "Herkunft Profil und Markt");
        // v2.17: Kosten je Sorte aus dem Zusatzdatensatz (2,144 L × 1,819 = 3,899936 -> 3,90; × 1,759 = 3,771296 -> 3,77)
        FuelStore.Rec rec = new FuelStore.Rec();
        rec.id = "20000101-000000-0001"; rec.cell = FuelStore.CELL_EXACT; rec.regional = "fertig";
        rec.e5 = FuelStore.Fuel.of(m5.price, FuelStore.SRC_REGIONAL, "2000-01-01", FuelStore.FIXED, 946_684_800_000L, m5.radiusKm, m5.n, FuelPlan.CALC_REGIONAL);
        rec.e10 = FuelStore.Fuel.of(m10.price, FuelStore.SRC_REGIONAL, "2000-01-01", FuelStore.FIXED, 946_684_800_000L, m10.radiusKm, m10.n, FuelPlan.CALC_REGIONAL);
        TripText.View v = new TripText.View();
        v.m = s;
        FuelCalc.Result rf = TripText.fuel(s, v, rec, null, new TripText.Model(2_144_000L, 0));
        ok(rf.c5.exact != null && rf.c5.exact.compareTo(new BigDecimal("3.899936")) == 0 && rf.c5.cents == 390, "E5 3,899936 € -> 3,90 €");
        ok(rf.c10.exact != null && rf.c10.exact.compareTo(new BigDecimal("3.771296")) == 0 && rf.c10.cents == 377, "E10 3,771296 € -> 3,77 €");
        eq(rf.amountText, "3,77–3,90 €", "beide Betraege");
        String way = TripText.rechenweg(rf);
        ok(way != null && way.startsWith("2,14 L (Motordaten) × 1,819 €/L = 3,899936 € → 3,90 € (E5); 2,14 L × 1,759 €/L = 3,771296 € → 3,77 € (E10)"), "Rechenweg: " + way);
        List<String> fl = new ArrayList<>();
        TripText.fuelLines(fl, v, rf, rec, null);
        ok(fl.contains("F\tE5 · fest\t3,90 € · 1,819 €/L\t1"), "E5 mit Akzent");
        ok(fl.contains("F\tE10 · fest\t3,77 € · 1,759 €/L\t1"), "E10 mit Akzent");
        ok(fl.contains("FS\t" + FuelCalc.ATTRIBUTION), "Quellenhinweis");
        ok(fl.contains("FB\t3,77–3,90 €\tSchätzung · E5 3,90 € · E10 3,77 €"), "Betrag mit Qualitaet");
        ok(fl.contains("FP\tE5\t1,819 €/L · fest · Tankerkönig · Ø 8 Stationen im 5-km-Kreis am Start"), "Herkunft mit Radius und Stationszahl");
        boolean zone = false;
        for (String l : fl) if (l.startsWith("FP\tStand\t01.01.2000 · Abruf 01.01.2000 01:00 MEZ")) zone = true;
        ok(zone, "Zeitpunkt mit Zeitzone");

        // 2) 4,2 km, 0,294 L vollstaendig gemessen, Tankbestand 52,17 € / 30 L -> 0,51 € zugeordnet
        FuelCalc.Distance d42 = FuelCalc.distance(sum("{\"kmIntegriert\":4.2,\"km\":4.2,\"kmQuelle\":\"integriert\"}"));
        eq(d42.meters, 4_200L, "4,2 km integriert");
        FuelCalc.Stock stock = new FuelCalc.Stock(true, 30_000_000L, 5217);
        eq(stock.priceMicro(), 1_739_000L, "1,739 €/L Einstandspreis");
        FuelCalc.Quantity mq = FuelCalc.measured(294_000L, 0, false, d42);
        FuelCalc.Result r2 = FuelCalc.compute(mq, FuelCalc.receiptPrice(stock), null);
        ok(r2.exact != null && r2.exact.compareTo(new BigDecimal("0.511266")) == 0, "0,511266 €");
        eq(r2.amountText, "0,51 €", "0,51 € ohne ca.");
        eq(r2.quality, FuelCalc.Q_ASSIGNED, "zugeordnet");
        eq(r2.qualityText, "Zugeordnet", "Qualitaet zugeordnet");
        eq(r2.l100Text, "7,0 L/100 km", "7,0 L/100 km");
        BigDecimal part = stock.consume(294_000L, false);
        ok(part != null && part.compareTo(new BigDecimal("51.1266")) == 0, "Bestandswert proportional gemindert");

        // 3) 10 L zu 1,90 und danach 30 L zu 1,70 bei bekanntem Bestand -> 1,75 €/L, 2 L = 3,50 €
        FuelCalc.Stock s3 = new FuelCalc.Stock(true, 0, 0);
        s3.buy(10_000_000L, 1900); s3.buy(30_000_000L, 5100);
        eq(s3.priceMicro(), 1_750_000L, "gleitender Einstandspreis 1,75");
        BigDecimal c3 = s3.consume(2_000_000L, false);
        ok(c3 != null && c3.compareTo(new BigDecimal("350")) == 0, "2 L = 3,50 €");
        eq(s3.litersUL, 38_000_000L, "Restbestand 38 L");
        ok(s3.consume(50_000_000L, false) == null && s3.litersUL == 0, "kein negativer Bestand");
        FuelCalc.Stock unk = new FuelCalc.Stock(false, 0, 0);
        unk.buy(40_000_000L, 7000);
        FuelCalc.Price up = FuelCalc.receiptPrice(unk);
        eq(up.label, "ca. · letzter Beleg", "unbekannter Startbestand -> letzter Beleg");
        eq(up.quality, FuelCalc.Q_ESTIMATE, "letzter Beleg ist Schaetzung");

        // 4) 48 s fehlen und kein durchgaengiger Zaehler -> "Teilwert · 48 s fehlen", keine Gesamtsumme
        FuelCalc.Result r4 = FuelCalc.compute(FuelCalc.measured(300_000L, 48_000, false, d42), FuelCalc.receiptPrice(stock), mk);
        eq(r4.status, "Teilwert · 48 s fehlen", "Teilwert-Status");
        eq(r4.amountCents, -1L, "keine Gesamtsumme");
        eq(r4.amountText, "—", "keine 0,00 € als Ersatz");
        FuelCalc.Result r4b = FuelCalc.compute(FuelCalc.byProfile(d42, FuelCalc.profile(6.7f), 48_000), null, mk);
        eq(r4b.status, "Teilwert · 48 s fehlen", "integrierte Strecke mit Luecke = Teilwert");
        eq(r4b.amountText, "—", "Teilwert ohne Betrag");
        FuelCalc.Result r4c = FuelCalc.compute(FuelCalc.byProfile(dist, FuelCalc.profile(6.7f), 48_000), null, mk);
        eq(r4c.amountText, "ca. 3,84 €", "Kilometerstand ueberbrueckt die Luecke (durchgaengiger Zaehler)");

        // 7) Kein GPS, kein Beleg oder keine Historie
        FuelCalc.Result r7 = FuelCalc.compute(q, null, null);
        eq(r7.litersText, "ca. 2,14 L", "Liter ohne Preis weiter sichtbar");
        eq(r7.amountText, "—", "Preis offen");
        ok(r7.status.startsWith("Preis fehlt"), "Status Preis fehlt");
        FuelCalc.Result r7b = FuelCalc.compute(mq, FuelCalc.receiptPrice(new FuelCalc.Stock(true, 30_000_000L, 5217)), null);
        eq(r7b.amountText, "0,51 €", "vollstaendiger Beleg ohne GPS");
        FuelStore.Rec noKey = new FuelStore.Rec();
        noKey.id = "20000101-000000-0001"; noKey.regional = "aus"; noKey.why = "Tankerkönig nicht freigeschaltet";
        FuelCalc.Result r7c = TripText.fuel(s, v, noKey, null, new TripText.Model(2_144_000L, 0));
        eq(r7c.status, "Preis offen · Tankerkönig nicht freigeschaltet", "Grund sichtbar");
        eq(r7c.amountText, "—", "offener Preis: kein Betrag (null, keine 0,00 €)");
        // ohne Profil keine Liter, kein erfundener Standardwert
        FuelCalc.Result r8 = FuelCalc.compute(FuelCalc.byProfile(dist, FuelCalc.profile(Float.NaN), 0), null, mk);
        eq(r8.status, "Verbrauchsprofil fehlt", "Profil fehlt");
        eq(r8.litersText, "—", "ohne Profil keine Liter");
        eq(r8.amountText, "—", "ohne Profil kein Betrag");
        // 0 km: L/100 km leer, reine Standzeit liefert ohne Messung keine Liter
        FuelCalc.Distance zero = FuelCalc.distance(sum("{\"kmIntegriert\":0,\"km\":0,\"kmQuelle\":\"integriert\"}"));
        FuelCalc.Result r9 = FuelCalc.compute(FuelCalc.byProfile(zero, FuelCalc.profile(6.7f), 0), null, mk);
        eq(r9.l100Text, "—", "L/100 km bei 0 km leer");
        eq(r9.amountText, "—", "Standzeit ohne Messung: kein Betrag");
        // Kilometerstand nur bei 5 <= Differenz < 2000
        eq(FuelCalc.distance(sum("{\"kmIntegriert\":3.4,\"kmStandStart\":10,\"kmStandEnde\":13,\"kmQuelle\":\"integriert\"}")).source, "integriert", "kurze Strecke integriert");
        eq(FuelCalc.distance(sum("{\"kmIntegriert\":3.4,\"kmStandStart\":10,\"kmStandEnde\":2510,\"kmQuelle\":\"kmStand\"}")).source, "integriert", "Sprung >= 2000 km integriert");
    }

    // 5) v2.17 je Sorte einzeln: E5 hat drei Stationen im 5-km-Kreis, E10 erst im 10-km-Kreis; jede Station genau einmal
    static void stations() {
        List<FuelCalc.Station> st = FuelFetch.parse(body(
                st("a", 1.0, "1.800", "1.700", true),
                st("a", 2.0, "1.900", "1.800", true),           // doppelte Meldung derselben Station
                st("b", 3.0, "1.820", "1.720", true),
                st("c", 4.0, "1.830", "null", true),            // nur E5
                st("x", 4.5, "1.700", "1.600", false),          // geschlossen
                st("d", 7.0, "1.840", "1.740", true),
                st("e", 9.0, "1.860", "1.760", true),
                st("f", 15.0, "1.500", "1.400", true)));
        FuelCalc.FuelMean m5 = FuelCalc.fuelMean(st, false), m10 = FuelCalc.fuelMean(st, true);
        eq(m5.radiusKm, 5, "E5 aus dem 5-km-Kreis");
        eq(m5.n, 3, "drei E5-Stationen (a einmal, x geschlossen)");
        eq(m5.price, 1_816_667L, "Ø E5 (1,800+1,820+1,830)/3, HALF_UP");
        eq(m10.radiusKm, 10, "E10 aus dem 10-km-Kreis");
        eq(m10.n, 4, "vier E10-Stationen");
        eq(m10.price, 1_730_000L, "Ø E10 (erste Meldung von a)");
        FuelCalc.FuelMean none = FuelCalc.fuelMean(FuelFetch.parse(body(st("a", 1, "1.8", "1.7", true), st("b", 2, "1.8", "1.7", true))), true);
        ok(none.price < 0 && none.best == 2, "unter drei Stationen kein Mittel");
        ok(FuelFetch.parse("{\"ok\":false,\"message\":\"apikey nicht gefunden\",\"stations\":[]}") == null, "ok:false abgelehnt");
        ok(FuelFetch.keyRejected("{\"ok\":false,\"message\":\"apikey nicht gefunden\"}"), "ok:false mit Schluesselhinweis = Sperre");
        ok(!FuelFetch.keyRejected("{\"ok\":false,\"message\":\"parameter error\"}"), "anderer ok:false-Grund ist keine Sperre");
        ok(FuelFetch.parse("{\"ok\":true,\"stations\":[{\"id\":\"a\",") == null, "kaputtes JSON abgelehnt");
    }

    // 6) Preis springt um 12 Uhr, Fahrt startet um 11:59:59 -> vorheriger Preis bleibt
    static void history() {
        long noon = 946_724_400_000L;                         // synthetisch: 2000-01-01 12:00 MEZ
        List<FuelCalc.PricePoint> h = Arrays.asList(new FuelCalc.PricePoint(noon, 1_859_000), new FuelCalc.PricePoint(noon - 86_400_000L, 1_799_000));
        eq(FuelCalc.priceAt(h, noon - 1000), 1_799_000L, "11:59:59 -> vorheriger Preis (auch Vortag)");
        eq(FuelCalc.priceAt(h, noon), 1_859_000L, "12:00 -> neuer Preis");
        List<FuelCalc.PricePoint> e = Arrays.asList(new FuelCalc.PricePoint(noon - 7200_000, 1_799_000), new FuelCalc.PricePoint(noon - 3600_000, 0));
        eq(FuelCalc.priceAt(e, noon), -1L, "Ende-/Nullpreis beendet den Zustand");
        List<FuelCalc.PricePoint> u = Arrays.asList(new FuelCalc.PricePoint(noon - 60_000, 1_799_000), new FuelCalc.PricePoint(noon - 60_000, 1_809_000));
        eq(FuelCalc.priceAt(u, noon), -1L, "unklare Reihenfolge -> Station auslassen");
    }

    // v2.17 Feste Preise (regional/historisch) werden nie ueberschrieben; vorlaeufige nur verbessert
    static void frozen(File root) throws Exception {
        File d = new File(root, "frozen"); d.mkdirs();
        String id = FahrdatenStore.newTrip(d, 946_688_523_000L, new Random(3));
        FuelStore.Rec a = new FuelStore.Rec();
        a.id = id; a.day = "2000-01-01";
        a.e5 = FuelStore.Fuel.of(1_819_000, FuelStore.SRC_REGIONAL, "2000-01-01", FuelStore.FIXED, 5, 5, 8, "x");
        a.e10 = FuelStore.Fuel.of(1_759_000, FuelStore.SRC_DAY, "2000-01-01", FuelStore.PROV, 5, 0, 0, "");
        ok(FuelStore.write(d, a), "erster Stand geschrieben");
        FuelStore.Rec b = FuelStore.read(d, id);
        b.e5 = FuelStore.Fuel.of(2_000_000, FuelStore.SRC_DAY, "2000-01-01", FuelStore.PROV, 9, 0, 0, "");
        b.e10 = FuelStore.Fuel.of(1_700_000, FuelStore.SRC_HISTORY, "2000-01-01", FuelStore.FIXED, 9, 0, 0, "");
        ok(FuelStore.write(d, b), "spaeterer Stand geschrieben");
        FuelStore.Rec back = FuelStore.read(d, id);
        ok(back != null && back.e5.price == 1_819_000 && back.e5.n == 8 && back.e5.fixed(), "fester Wert unveraendert");
        ok(back.e10.fixed() && back.e10.price == 1_700_000, "vorlaeufiger Wert durch historischen ersetzt");
        ok(!back.e10.worseThan(FuelStore.Fuel.of(1_600_000, FuelStore.SRC_HISTORY, "2000-01-01", FuelStore.FIXED, 1, 0, 0, ""), "2000-01-01"), "fest bleibt fest");
        FuelStore.Fuel prov = FuelStore.Fuel.of(1_700_000, FuelStore.SRC_DAY_OLD, "1999-12-30", FuelStore.PROV, 1, 0, 0, "");
        ok(prov.worseThan(FuelStore.Fuel.of(1_800_000, FuelStore.SRC_DAY, "1999-12-31", FuelStore.PROV, 1, 0, 0, ""), "2000-01-01"), "naeherer Tag verbessert");
        ok(!prov.worseThan(FuelStore.Fuel.of(1_800_000, FuelStore.SRC_DAY, "2000-01-02", FuelStore.PROV, 1, 0, 0, ""), "2000-01-01"), "keine spaeteren Tage");
        FuelStore.Rec p = new FuelStore.Rec(); p.id = "20000101-000000-00ff";
        ok(!FuelStore.write(d, p), "kein Zusatzdatensatz ohne Fahrtarchiv");
        ok(FuelStore.file(d, "../x") == null && FuelStore.read(d, "../x") == null, "ungueltige ID abgewiesen");
        ok(!new File(d, id + ".sprit.json.tmp").exists(), "atomar (kein Rest)");
        String txt = new String(FahrdatenStore.readAll(FuelStore.file(d, id)), StandardCharsets.UTF_8);
        for (String f : new String[]{"schema", "startUtc", "startElapsed", "boot", "starttag", "startort", "regional", "versuche", "versuchId", "reserviert",
                "beendet", "terminUtc", "e5Preis", "e5Quelle", "e5Tag", "e5Status", "e5Abruf", "e5RadiusKm", "e5Stationen", "e5Berechnung",
                "e10Preis", "e10Quelle", "e10Tag", "e10Status", "e10Abruf", "e10RadiusKm", "e10Stationen", "algorithmVersion"})
            ok(txt.contains("\"" + f + "\":"), "Feld " + f);
        ok(txt.contains("\"zelleLat\":null") && !txt.contains("lon\":"), "ohne Startzelle keine Koordinaten");
    }

    // Schluessel-Import (Text der USB-Datei) und Anfrage-URL
    static void fetch(File root) throws Exception {
        String key = "00000000-0000-0000-0000-000000000002";
        String u = FuelFetch.url(51.0049, 10.0051, key);
        ok(u.equals("https://creativecommons.tankerkoenig.de/json/list.php?lat=51.00&lng=10.01&rad=20&type=all&apikey=" + key), "URL mit 0,01° gerundet: " + u.replace(key, "KEY"));
        eq(FuelFetch.findKey("apikey=" + key + "\n"), key, "Schluessel aus Importdatei");
        eq(FuelFetch.findKey("  " + key.toUpperCase(Locale.ROOT) + "  "), key, "Grossbuchstaben normalisiert");
        eq(FuelFetch.findKey(key + "\n00000000-0000-0000-0000-000000000003"), null, "zwei verschiedene Schluessel abgelehnt");
        eq(FuelFetch.findKey("kein schluessel"), null, "ohne Schluessel null");
        eq(FuelFetch.findKey("x" + key + "0"), null, "kein Teilstueck");
        // v2.16-Klartextdatei (nur Uebernahme)
        File f = new File(root, "keys"); f.mkdirs();
        ok(FuelFetch.readKey(f) == null, "keine Schluesseldatei");
        try (FileOutputStream o = new FileOutputStream(new File(f, FuelFetch.KEY_FILE))) { o.write("kein schluessel".getBytes(StandardCharsets.US_ASCII)); }
        ok(FuelFetch.readKey(f) == null, "ungueltiger Schluessel");
        try (FileOutputStream o = new FileOutputStream(new File(f, FuelFetch.KEY_FILE))) { o.write((key + "\n").getBytes(StandardCharsets.US_ASCII)); }
        eq(FuelFetch.readKey(f), key, "Schluessel gelesen");
        ok(FuelPlan.fp(key).length() == 16 && !FuelPlan.fp(key).contains(key.substring(0, 8)), "Sperrvermerk nur als Fingerabdruck");
    }

    static void germany() {
        // grobe, oeffentlich bekannte Referenzpunkte (eine Nachkommastelle), keine Fahrtdaten
        double[][] in = {{52.5, 13.4}, {48.1, 11.6}, {53.6, 10.0}, {50.9, 6.9}, {50.1, 8.7}, {51.3, 12.4}, {48.8, 9.2}, {51.0, 10.0}, {54.3, 10.1}, {51.0, 13.7}, {47.5, 11.1}};
        double[][] out = {{47.4, 8.5}, {47.56, 7.59}, {48.58, 7.75}, {47.8, 13.04}, {48.2, 16.4}, {52.4, 4.9}, {55.7, 12.6}, {50.1, 14.4},
                {52.2, 21.0}, {49.6, 6.1}, {50.8, 4.4}, {48.9, 2.4}, {50.22, 12.19}, {47.7, 8.63}, {47.65, 9.17}, {0, 0}, {47.27, 11.4}};
        for (double[] p : in) ok(FuelFetch.inGermany(p[0], p[1]), "in Deutschland " + p[0] + "/" + p[1]);
        for (double[] p : out) ok(!FuelFetch.inGermany(p[0], p[1]), "nicht Deutschland " + p[0] + "/" + p[1]);
    }

    // Aufbewahrung loescht den Zusatzdatensatz mit der Fahrt; verwaister Zusatzdatensatz wird entfernt
    static void retention(File root) throws Exception {
        File d = new File(root, "ret"); d.mkdirs();
        String old = FahrdatenStore.newTrip(d, 946_688_523_000L, new Random(5));
        String young = FahrdatenStore.newTrip(d, 946_688_623_000L, new Random(6));
        FahrdatenStore.appendMember(new File(d, old + ".csv.gz"), "x\n".getBytes(StandardCharsets.UTF_8));
        FahrdatenStore.appendMember(new File(d, young + ".csv.gz"), "y\n".getBytes(StandardCharsets.UTF_8));
        FahrdatenStore.writeAtomic(new File(d, old + ".json"), "{\"id\":\"" + old + "\"}");
        for (String id : new String[]{old, young}) { FuelStore.Rec r = new FuelStore.Rec(); r.id = id; FuelStore.write(d, r); }
        FahrdatenStore.writeAtomic(new File(d, "20000101-000000-abcd" + FuelStore.SUFFIX), "{\"schema\":1,\"id\":\"20000101-000000-abcd\"}");
        FahrdatenStore.Bilanz b = FahrdatenStore.retention(d, 1L << 30, 1, 0, 0, Collections.emptyList());
        ok(!new File(d, old + ".csv.gz").exists() && !new File(d, old + ".json").exists(), "alte Fahrt geloescht");
        ok(!FuelStore.exists(d, old), "Zusatzdatensatz mit der Fahrt geloescht");
        ok(FuelStore.exists(d, young), "Zusatzdatensatz der bleibenden Fahrt erhalten");
        ok(!new File(d, "20000101-000000-abcd" + FuelStore.SUFFIX).exists(), "verwaister Zusatzdatensatz entfernt");
        eq(b.trips, 1, "eine Fahrt bleibt");
    }
}
