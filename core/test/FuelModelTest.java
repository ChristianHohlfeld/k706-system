package local.k706.guard;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.16 Verbrauch aus Motordaten (FuelModel) und Fahrt loeschen (FahrdatenStore.deletePair): Physik-Kontrollwerte,
 * Integrator (Ueberbrueckung, Luecken, veraltete Leistung, Schubabschaltung), Zusammenfassung, Tankabgleich, Liter/Betrag
 * ohne Nutzereingabe, Loeschen nur der eigenen ID und nie der laufenden Fahrt. Synthetische Daten im Temp-Ordner.
 *   bash core/test/run.sh
 */
public class FuelModelTest {
    static int fails, checks;

    static void ok(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    static void eq(Object a, Object b, String what) { ok(Objects.equals(a, b), what + " (ist: " + a + ", soll: " + b + ")"); }

    static void near(double a, double b, double tol, String what) { ok(Math.abs(a - b) <= tol, what + " (ist: " + a + ", soll: " + b + " ± " + tol + ")"); }

    public static void main(String[] a) throws Exception {
        TimeZone.setDefault(TimeZone.getTimeZone("Europe/Berlin"));
        physics();
        integrator();
        summary();
        File d = java.nio.file.Files.createTempDirectory("k706-sprit").toFile();
        try {
            calibration(new File(d, "abgleich"));
            liters();
            deletion(new File(d, "loeschen"));
        } finally { rm(d); }
        if (fails > 0) { System.out.println("FuelModelTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("FuelModelTest OK — " + checks + " checks");
    }

    static void rm(File f) { File[] c = f.listFiles(); if (c != null) for (File x : c) rm(x); f.delete(); }

    // ------------------------------------------------------------------ Physik
    static void physics() {
        FuelModel.configure(null, null, null, null);
        double idleLh = FuelModel.rateMlS(800, Float.NaN) * 3.6;
        ok(idleLh > 0.45 && idleLh < 0.75, "Leerlauf 800 U/min, 1,6 L: " + idleLh + " L/h (Golf V Benziner 0,5–0,7)");
        double l100 = FuelModel.rateMlS(2700, 14.9f) * 3.6;          // L/h bei 100 km/h = L/100 km
        ok(l100 > 6.0 && l100 < 7.3, "100 km/h (14,9 kW, 2700 U/min): " + l100 + " L/100 km");
        double city = FuelModel.rateMlS(2000, 6f) * 3.6 / 50 * 100;   // 50 km/h, 6 kW
        ok(city > 5.5 && city < 9.5, "50 km/h (6 kW, 2000 U/min): " + city + " L/100 km");
        eq(FuelModel.rateMlS(2000, -5f), 0.0, "Schubabschaltung ueber 1100 U/min");
        ok(FuelModel.rateMlS(1000, -5f) > 0, "unter 1100 U/min keine Schubabschaltung (Leerlaufregler)");
        eq(FuelModel.rateMlS(0, 20f), 0.0, "Motor aus");
        eq(FuelModel.rateMlS(250, Float.NaN), 0.0, "unter 300 U/min = Motor aus");
        ok(FuelModel.rateMlS(2000, 30f) > FuelModel.rateMlS(2000, 10f) && FuelModel.rateMlS(3000, 10f) > FuelModel.rateMlS(2000, 10f),
           "steigt mit Leistung und Drehzahl");
        eq(FuelModel.rateMlS(2000, Float.NaN), FuelModel.rateMlS(2000, 0f), "unbekannte Leistung = 0 kW (kein erfundener Zuschlag)");
        // Parameter aus settings: ungueltig -> Standard, fehlend -> Standard
        FuelModel.configure("2,0", "0.33", "31", "0.4");
        ok(FuelModel.displL == 2.0f && FuelModel.eta == 0.33f && FuelModel.lhvMJ == 31f && FuelModel.auxKw == 0.4f, "Parameter aus settings");
        ok(FuelModel.rateMlS(2000, 10f) > 0, "andere Parameter rechnen");
        FuelModel.configure("abc", "0.9", "-1", null);
        ok(FuelModel.displL == 1.6f && FuelModel.eta == 0.36f && FuelModel.lhvMJ == 32f && FuelModel.auxKw == 0.6f, "ungueltig/fehlend -> Standard");
        eq(FuelModel.paramText(), "1,6 L Hubraum · η 36 % · 32 MJ/L", "Parametertext");
    }

    // ------------------------------------------------------------------ Integrator
    static void integrator() {
        // 60 s, 10 Hz, 2000 U/min, 10 kW je Sekunde -> rate * 59,9 s (erstes Intervall ab erster Probe)
        FuelModel.Acc c = new FuelModel.Acc();
        for (int t = 0; t < 600; t++) {
            if (t % 10 == 0) c.power(t * 100L + 50, 10f);
            c.sample(t * 100L + 60, 2000);
        }
        double exp = FuelModel.rateMlS(2000, 10f) * 59.9;
        near(c.ml, exp, exp * 1e-6 + 1e-6, "konstanter Betrieb integriert");
        eq(c.coveredMs, 59_900L, "Abdeckung");
        eq(c.gapMs, 0L, "keine Luecke");
        // Luecke 8 s ueberbrueckt, 12 s bei laufendem Motor = Luecke, 30 s Motor aus = keine Luecke
        FuelModel.Acc g = new FuelModel.Acc();
        g.power(0, 5f);
        g.sample(0, 1500); g.sample(1000, 1500);
        g.power(9000, 5f); g.sample(9000, 1500);                 // 8 s ueberbrueckt
        g.sample(21000, 1500);                                    // 12 s -> Luecke
        g.sample(21100, 0); g.sample(51100, 0); g.sample(51200, 900);
        eq(g.gapMs, 12_000L, "12 s ohne Daten bei laufendem Motor = Luecke");
        eq(g.coveredMs, 1000L + 8000L + 100L + 100L, "8 s ueberbrueckt; 30 s Motor aus weder Luecke noch Verbrauch");
        // 1 s mit 5 kW; die 8 s Ueberbrueckung mit der Drehzahl, aber ohne die dann > 3 s alte Leistung; danach 0,1 s Leerlauf
        double eg = FuelModel.rateMlS(1500, 5f) * 1.0 + FuelModel.rateMlS(1500, Float.NaN) * 8.1;
        near(g.ml, eg, 1e-9, "ueberbrueckt mit letzter Drehzahl, alte Leistung verfaellt, Motor aus = 0");
        // veraltete Leistung (> 3 s) zaehlt nicht mehr
        FuelModel.Acc s = new FuelModel.Acc();
        s.power(0, 40f);
        for (int t = 0; t <= 60; t++) s.sample(t * 100L, 3000);
        double es = FuelModel.rateMlS(3000, 40f) * 3.1 + FuelModel.rateMlS(3000, Float.NaN) * 2.9;
        near(s.ml, es, 1e-9, "Leistung hoechstens 3 s alt");
        // unbekannte Drehzahl: Zeit laeuft mit der letzten Drehzahl
        FuelModel.Acc u = new FuelModel.Acc();
        u.sample(0, 2000); u.sample(100, -1); u.sample(200, -1);
        near(u.ml, FuelModel.rateMlS(2000, Float.NaN) * 0.2, 1e-9, "fehlende Drehzahl ueberbrueckt");
        FuelModel.Acc z = new FuelModel.Acc();
        z.sample(0, -1); z.sample(100, -1);
        ok(z.ml == 0 && z.coveredMs == 0, "ohne jede Drehzahl kein Wert");
        // Schub: 0 L
        FuelModel.Acc sb = new FuelModel.Acc();
        sb.power(0, -12f);
        for (int t = 0; t <= 20; t++) sb.sample(t * 100L, 2500);
        eq(sb.ml, 0.0, "Schubabschaltung integriert 0");
    }

    // ------------------------------------------------------------------ Zusammenfassung
    static void summary() {
        FahrdatenStore.Summary s = new FahrdatenStore.Summary();
        s.id = "20261229-010000-ab12";
        for (int t = 0; t < 300; t++) {
            if (t % 10 == 0) s.power(t * 100L + 5, 12f);
            s.sample(t * 100L + 10, 40, 1800);
        }
        String j = s.json();
        Map<String, String> m = FahrdatenStore.parseFlat(j);
        ok(m.containsKey("spritModellMl") && m.containsKey("spritModellAbdeckungMs") && m.containsKey("spritModellVersion"), "Modellwerte in der Zusammenfassung");
        long ul = FuelModel.summaryUL(m);
        near(ul, Math.round(s.fuel.ml * 10) / 10.0 * 1000, 0.5, "µL aus der Zusammenfassung (0,1 mL)");
        FahrdatenStore.Summary b = FahrdatenStore.Summary.fromJson(m);
        near(b.fuel.ml, s.fuel.ml, 0.05, "Fortsetzen uebernimmt den Modellwert");
        eq(b.fuel.coveredMs, s.fuel.coveredMs, "Fortsetzen uebernimmt die Abdeckung");
        Map<String, String> old = FahrdatenStore.parseFlat("{\"id\":\"20261201-080000\",\"km\":3.0}");
        eq(FuelModel.summaryUL(old), -1L, "Fahrt vor 2.16: kein Modellwert in der Zusammenfassung");
        eq(FuelModel.summaryUL(null), -1L, "ohne Zusammenfassung");
    }

    // ------------------------------------------------------------------ Tankabgleich
    static String sumJson(String id, double ml, double t0, double t1, long gap, long lueckeMs) {
        return "{\"id\":\"" + id + "\",\"spritModellMl\":" + ml + ",\"spritModellAbdeckungMs\":600000,\"spritModellLueckeMs\":" + gap
                + ",\"lueckeMs\":" + lueckeMs + (t0 >= 0 ? ",\"tankStartL\":" + t0 : "") + (t1 >= 0 ? ",\"tankEndeL\":" + t1 : "") + "}";
    }

    static void write(File f, String s) throws IOException {
        try (OutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); }
    }

    static void calibration(File d) throws IOException {
        d.mkdirs();
        FuelModel.Cal c = new FuelModel.Cal();
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261201-080000", 4000, 40, 36, 0, 0)));
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261202-080000", 3000, 36, 33, 0, 0)));
        ok(Double.isNaN(c.factor()) && !c.implausible(), "unter 15 L Tankabnahme kein Faktor");
        eq(c.text(), "Sammelt · 7 von 15 L Tankabnahme", "Text sammelt");
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261203-080000", 5000, 20, 50, 0, 0)));   // nachgetankt in der Fahrt
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261204-080000", 5000, 50, 45, 3000, 0)));  // Modell-Luecke
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261205-080000", 5000, 50, 45, 0, 9000)));  // Aufzeichnungsluecke
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261206-080000", 5000, -1, 45, 0, 0)));     // Tank unbekannt
        eq(c.trips, 2, "Nachtanken, Luecken, unbekannter Tank zaehlen nicht");
        FuelModel.add(c, FahrdatenStore.parseFlat(sumJson("20261207-080000", 7500, 45, 37, 0, 0)));
        // Tank 4+3+8 = 15 L, Modell 4+3+7,5 = 14,5 L -> k = 1,0345
        near(c.factor(), 15 / 14.5, 1e-9, "Faktor = Tankabnahme / Modell ab 15 L");
        eq(c.text(), "×1,03 aus 15 L Tankabnahme · 3 Fahrten", "Text Abgleich");
        FuelModel.Cal bad = new FuelModel.Cal();
        FuelModel.add(bad, FahrdatenStore.parseFlat(sumJson("20261201-080000", 8000, 40, 20, 0, 0)));
        ok(Double.isNaN(bad.factor()) && bad.implausible(), "Faktor 2,5 unplausibel -> reines Modell");
        ok(bad.text().startsWith("Nicht angewandt"), "Text unplausibel");
        // Ordner: Zusammenfassungen ja, offen.json und Sprit-Zusatzdatensatz nein
        write(new File(d, "20261201-080000.json"), sumJson("20261201-080000", 10000, 50, 40, 0, 0));
        write(new File(d, "20261202-080000-ab12.json"), sumJson("20261202-080000-ab12", 6000, 40, 34, 0, 0));
        write(new File(d, "offen.json"), sumJson("20261203-080000", 90000, 60, 0, 0, 0));
        write(new File(d, "20261202-080000-ab12.sprit.json"), sumJson("20261202-080000-ab12", 90000, 60, 0, 0, 0));
        FuelModel.Cal fc = FuelModel.calibrate(d, 100);
        ok(fc.trips == 2 && Math.abs(fc.tankL - 16) < 1e-9 && Math.abs(fc.modelL - 16) < 1e-9, "Ordner: nur Fahrt-Zusammenfassungen (" + fc.trips + ")");
        eq(FuelModel.calibrate(d, 1).trips, 1, "hoechstens maxTrips");
        eq(FuelModel.calibrate(null, 10).trips, 0, "ohne Ordner");
    }

    // ------------------------------------------------------------------ Liter und Betrag ohne Nutzereingabe
    static void liters() {
        FuelCalc.Distance dist = FuelCalc.distance(FahrdatenStore.parseFlat("{\"kmIntegriert\":32.0,\"km\":32.0,\"kmQuelle\":\"integriert\"}"));
        FuelCalc.Price mk = new FuelCalc.Price();
        mk.microPerL = 1_789_000L; mk.quality = FuelCalc.Q_ESTIMATE; mk.label = "Markt";
        FuelCalc.Quantity q = FuelCalc.byModel(dist, 2_200_000L, 0, Double.NaN);
        FuelCalc.Result r = FuelCalc.compute(q, null, mk);
        eq(r.litersText, "ca. 2,20 L", "Liter aus Motordaten");
        eq(r.l100Text, "6,9 L/100 km", "Durchschnitt aus Litern und Strecke");
        eq(r.amountText, "ca. 3,94 €", "Betrag 2,2 L × 1,789 €/L = 3,9358 €");
        eq(r.status, "Schätzung · Motordaten und Markt", "Status");
        eq(TripText.rechenweg(r), "2,20 L (Motordaten) × 1,789 €/L = 3,9358 € → ca. 3,94 €", "Rechenweg Modell");
        FuelCalc.Result rk = FuelCalc.compute(FuelCalc.byModel(dist, 2_200_000L, 0, 1.05), null, mk);
        eq(rk.litersText, "ca. 2,31 L", "Tankabgleich ×1,05");
        ok(TripText.rechenweg(rk).startsWith("2,31 L (Motordaten ×1,05) × 1,789 €/L"), "Rechenweg mit Faktor: " + TripText.rechenweg(rk));
        FuelCalc.Result rg = FuelCalc.compute(FuelCalc.byModel(dist, 2_200_000L, 48_000, Double.NaN), null, mk);
        ok(rg.amountText.equals("—") && rg.status.startsWith("Teilwert"), "Luecke -> Teilwert ohne Betrag (" + rg.status + ")");
        FuelCalc.Result rn = FuelCalc.compute(FuelCalc.byModel(dist, -1, 0, Double.NaN), null, mk);
        ok(rn.litersText.equals("—") && rn.amountText.equals("—") && rn.status.equals("Keine Motordaten"), "ohne Motordaten keine Liter, kein erfundener Wert");
        // Sprit-Zeilen: Verbrauchsquelle statt Profil
        TripText.View v = new TripText.View();
        List<String> fl = new ArrayList<>();
        FuelModel.Cal cal = new FuelModel.Cal(); cal.tankL = 20; cal.modelL = 19.0476; cal.trips = 4;
        TripText.fuelLines(fl, v, rk, null, cal);
        ok(fl.contains("FM\tMotordaten · Tankabgleich ×1,05"), "Verbrauchsquelle mit Abgleich");
        ok(fl.contains("FQ\tQuelle\tMotordaten · Drehzahl × Leistung + Reibung, Schubabschaltung"), "Quelle");
        ok(fl.contains("FQ\tTankabgleich\t×1,05 aus 20 L Tankabnahme · 4 Fahrten"), "Tankabgleich");
        boolean prof = false;
        for (String l : fl) if (l.contains("Verbrauchsprofil")) prof = true;
        ok(!prof, "kein Verbrauchsprofil mehr");
        List<String> f2 = new ArrayList<>();
        TripText.fuelLines(f2, v, r, null, new FuelModel.Cal());
        ok(f2.contains("FM\tMotordaten · Tankabgleich sammelt"), "Verbrauchsquelle sammelt");
    }

    // ------------------------------------------------------------------ Loeschen
    static void deletion(File d) throws IOException {
        d.mkdirs();
        String a = "20261228-160000-aa11", b = "20261228-170000-bb22", run = "20261229-080000-cc33";
        for (String id : new String[]{a, b, run}) {
            write(new File(d, id + FahrdatenStore.CSV), "x");
            write(new File(d, id + FahrdatenStore.JSON), "{\"id\":\"" + id + "\"}");
        }
        write(new File(d, a + FuelStore.SUFFIX), "{}");
        write(new File(d, FahrdatenStore.OPEN), "{}");
        eq(FahrdatenStore.deletePair(d, a, Collections.singleton(run)), FahrdatenStore.DEL_OK, "Fahrt geloescht");
        ok(!new File(d, a + FahrdatenStore.CSV).exists() && !new File(d, a + FahrdatenStore.JSON).exists() && !new File(d, a + FuelStore.SUFFIX).exists(),
           "Archiv, Zusammenfassung und Sprit-Datensatz weg");
        ok(new File(d, b + FahrdatenStore.CSV).exists() && new File(d, b + FahrdatenStore.JSON).exists() && new File(d, FahrdatenStore.OPEN).exists(),
           "andere Fahrt und offen.json bleiben");
        eq(FahrdatenStore.deletePair(d, run, Collections.singleton(run)), FahrdatenStore.DEL_RUNNING, "laufende Fahrt nie");
        ok(new File(d, run + FahrdatenStore.CSV).exists(), "laufende Fahrt bleibt");
        eq(FahrdatenStore.deletePair(d, a, null), FahrdatenStore.DEL_MISSING, "schon weg");
        eq(FahrdatenStore.deletePair(d, "../" + b, null), FahrdatenStore.DEL_INVALID, "Pfad aus der ID abgelehnt");
        eq(FahrdatenStore.deletePair(d, "offen", null), FahrdatenStore.DEL_INVALID, "offen.json nicht loeschbar");
        ok(new File(d, b + FahrdatenStore.CSV).exists(), "nichts anderes geloescht");
        eq(TripText.deleteNotice(FahrdatenStore.DEL_OK), "Fahrt gelöscht", "Hinweis geloescht");
        eq(TripText.deleteNotice(FahrdatenStore.DEL_RUNNING), "Laufende Fahrt wird nicht gelöscht", "Hinweis laufend");
        eq(TripText.deleteNotice(FahrdatenStore.DEL_FAILED), "Fahrt konnte nicht gelöscht werden", "Hinweis Fehler");
    }
}
