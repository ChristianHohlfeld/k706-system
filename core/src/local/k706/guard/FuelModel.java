package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.Map;

/**
 * v2.16 Verbrauch aus den Motordaten (Chris: "Muss ich ... ein Verbrauchsprofil manuell angeben? ... Wir haben alle Daten.")
 * Reine Rechenlogik ohne Android (Host-Test FuelModelTest). Keine CAN-Anfrage: Drehzahl (0x41/02) und die schon
 * aufgezeichnete Motorleistung (Torque, Leistungsbilanz am Rad) genuegen.
 *
 * Erste Prinzipien (Ottomotor, Willans-Gerade):
 *   P_Reib  = FMEP(n) * V_H * n / 120,  FMEP = 0,97 + 0,15 (n/1000) + 0,05 (n/1000)^2 bar   (Heywood, Pkw-Ottomotor)
 *   P_innen = max(0, P_Motor) + P_Reib + P_Neben            (P_Neben: Lichtmaschine, Pumpen, ~0,6 kW)
 *   Kraftstoff [mL/s] = P_innen / eta_i / H_u               (eta_i 0,36 inkl. Ladungswechsel, H_u 32 MJ/L fuer E5/E10)
 *   Schub (P_Motor < -0,5 kW bei > 1100 U/min): Schubabschaltung -> 0.  Motor aus (< 300 U/min): 0.
 * Probe: Leerlauf 800 U/min, 1,6 L -> 0,56 L/h; 100 km/h (14,9 kW, 2700 U/min) -> 6,6 L/100 km.
 *
 * Integration je Drehzahlprobe (ca. 10 Hz) mit der letzten Leistung (hoechstens 3 s alt, sonst 0 = Leerlauf-/Kriechanteil).
 * Kurze Datenluecken (<= 10 s) werden mit dem letzten Zustand ueberbrueckt, laengere bei laufendem Motor als Luecke gezaehlt
 * (-> Teilwert, kein Betrag).
 *
 * Abgleich am Tank: Ueber alle Fahrten mit Tankstand Anfang/Ende (CAN, ganze Liter) und Modellwert wird der Faktor
 * k = Summe Tankabnahme / Summe Modell gebildet. Angewandt erst ab 15 L Tankabnahme (Rundung +-1 L -> < 7 %) und nur
 * im plausiblen Bereich 0,7..1,4 – sonst bleibt das reine Modell (mit Hinweis). So korrigiert sich Hubraum/Wirkungsgrad
 * des echten Autos selbst, ohne Eingabe.
 *
 * Parameter ueberschreibbar (settings global, ohne Release): k706_sprit_hubraum (L, 1,6) · k706_sprit_eta (0,36) ·
 * k706_sprit_heizwert (MJ/L, 32) · k706_sprit_neben (kW, 0,6).
 */
final class FuelModel {
    static final int VERSION = 1;
    static final long BRIDGE_MS = 10_000, KW_MAX_AGE_MS = 3_000;
    static final double CAL_MIN_L = 15, CAL_LO = 0.7, CAL_HI = 1.4;

    static final float DEF_DISPL = 1.6f, DEF_ETA = 0.36f, DEF_LHV = 32f, DEF_AUX = 0.6f;
    static volatile float displL = DEF_DISPL, eta = DEF_ETA, lhvMJ = DEF_LHV, auxKw = DEF_AUX;

    private FuelModel() {}

    /** Reibleistung (kW) bei n U/min. */
    static double frictionKw(double rpm) {
        double k = rpm / 1000.0, fmepBar = 0.97 + 0.15 * k + 0.05 * k * k;
        return fmepBar * displL * rpm / 1200.0;                  // bar*100 kPa * L/1000 m3 * n/120 1/s
    }

    /** Kraftstoffstrom mL/s; kw = Motorleistung (NaN = unbekannt -> 0, also Leerlauf-/Kriechanteil). */
    static double rateMlS(float rpm, float kw) {
        if (!(rpm >= 300)) return 0;
        boolean kwOk = !Float.isNaN(kw) && !Float.isInfinite(kw);
        if (kwOk && kw < -0.5f && rpm > 1100) return 0;          // Schubabschaltung
        double pb = kwOk ? Math.max(0, kw) : 0;
        double pin = pb + frictionKw(rpm) + auxKw;
        return pin / eta / lhvMJ;                                  // kW = kJ/s; MJ/L = kJ/mL
    }

    /** Integrator je Fahrt (Fahrdaten live, TripReader beim Lesen alter Fahrten – gleiche Rechnung). */
    static final class Acc {
        double ml; long coveredMs, gapMs;
        long lastT = -1; float lastRpm = -1;
        float kw = Float.NaN; long kwT = -1;

        /** Leistung aus der 1-Hz-Zeile (gleiche Zeitbasis wie sample). */
        void power(long t, float kwNow) {
            if (Float.isNaN(kwNow) || Float.isInfinite(kwNow)) return;
            kw = kwNow; kwT = t;
        }

        /** Drehzahlprobe; rpm < 0 = unbekannt (Zeit laeuft mit dem letzten Zustand weiter). */
        void sample(long t, float rpm) {
            if (lastT >= 0 && t > lastT) {
                long dt = t - lastT;
                if (lastRpm >= 0) {
                    if (dt <= BRIDGE_MS) {
                        float k = kwT >= 0 && Math.abs(lastT - kwT) <= KW_MAX_AGE_MS ? kw : Float.NaN;
                        ml += rateMlS(lastRpm, k) * dt / 1000.0;
                        coveredMs += dt;
                    } else if (lastRpm >= 300) gapMs += dt;
                }
            }
            if (t > lastT) lastT = t;
            if (rpm >= 0) lastRpm = rpm;
        }

        void put(StringBuilder b) {
            FahrdatenStore.q(b, "spritModellMl", Math.round(ml * 10) / 10.0);
            FahrdatenStore.q(b, "spritModellAbdeckungMs", coveredMs);
            FahrdatenStore.q(b, "spritModellLueckeMs", gapMs);
            FahrdatenStore.q(b, "spritModellVersion", VERSION);
        }

        void from(Map<String, String> m) {
            ml = Math.max(0, FahrdatenStore.dbl(m, "spritModellMl", 0));
            coveredMs = Math.max(0, FahrdatenStore.lng(m, "spritModellAbdeckungMs", 0));
            gapMs = Math.max(0, FahrdatenStore.lng(m, "spritModellLueckeMs", 0));
        }
    }

    /** Modellwert einer Zusammenfassung (µL), -1 = keiner (Fahrt vor 2.16 oder ohne Drehzahl). */
    static long summaryUL(Map<String, String> m) {
        if (m == null || !m.containsKey("spritModellMl") || FahrdatenStore.lng(m, "spritModellAbdeckungMs", 0) <= 0) return -1;
        double ml = FahrdatenStore.dbl(m, "spritModellMl", -1);
        return ml >= 0 ? Math.round(ml * 1000) : -1;
    }

    static long summaryGapMs(Map<String, String> m) { return m == null ? 0 : Math.max(0, FahrdatenStore.lng(m, "spritModellLueckeMs", 0)); }

    // ------------------------------------------------------------------ Tankabgleich
    static final class Cal {
        double tankL, modelL; int trips;
        /** Angewandter Faktor oder NaN (noch zu wenig Tankabnahme / unplausibel). */
        double factor() {
            if (tankL < CAL_MIN_L || modelL <= 0) return Double.NaN;
            double k = tankL / modelL;
            return k >= CAL_LO && k <= CAL_HI ? k : Double.NaN;
        }
        boolean implausible() { return tankL >= CAL_MIN_L && modelL > 0 && Double.isNaN(factor()); }
        /** Text fuer die Verbrauchsquelle. */
        String text() {
            double k = factor();
            if (!Double.isNaN(k)) return "×" + de(k, 2) + " aus " + de(tankL, 0) + " L Tankabnahme · " + trips + (trips == 1 ? " Fahrt" : " Fahrten");
            if (implausible()) return "Nicht angewandt · Tank " + de(tankL, 0) + " L zu Modell " + de(modelL, 0) + " L unplausibel";
            return "Sammelt · " + de(tankL, 0) + " von " + de(CAL_MIN_L, 0) + " L Tankabnahme";
        }
    }

    /** Dezimal mit Komma (eigenstaendig, damit FahrdatenStore-Tests ohne TripFmt kompilieren). */
    static String de(double v, int dec) { return String.format(Locale.ROOT, "%." + dec + "f", v).replace('.', ','); }

    /** Beitrag einer Fahrt: nur mit Tank Anfang/Ende, ohne Nachtanken in der Fahrt, mit vollstaendigem Modell. */
    static void add(Cal c, Map<String, String> m) {
        if (c == null || m == null) return;
        long ul = summaryUL(m);
        double t0 = FahrdatenStore.dbl(m, "tankStartL", -1), t1 = FahrdatenStore.dbl(m, "tankEndeL", -1);
        if (ul <= 0 || t0 < 0 || t1 < 0 || summaryGapMs(m) > 0 || FahrdatenStore.lng(m, "lueckeMs", 0) > 0) return;
        double drop = t0 - t1;
        if (drop < -0.5 || drop > 80) return;                     // Nachtanken/Fehlwert
        c.tankL += Math.max(0, drop); c.modelL += ul / 1e6; c.trips++;
    }

    /** Alle Zusammenfassungen des Ordners (hoechstens maxTrips, je Datei <= 256 KiB). */
    static Cal calibrate(File dir, int maxTrips) {
        Cal c = new Cal();
        File[] fs = dir == null ? null : dir.listFiles();
        if (fs == null) return c;
        int n = 0;
        for (File f : fs) {
            String name = f.getName();
            if (!name.endsWith(FahrdatenStore.JSON)) continue;
            String id = name.substring(0, name.length() - FahrdatenStore.JSON.length());
            if (!FahrdatenStore.validId(id) || !f.isFile() || f.length() > 256 * 1024) continue;   // auch <id>.sprit.json faellt hier raus
            if (++n > maxTrips) break;
            try { add(c, FahrdatenStore.parseFlat(new String(FahrdatenStore.readAll(f), StandardCharsets.UTF_8))); }
            catch (IOException ignored) {}
        }
        return c;
    }

    /** Parameter aus settings (Text); fehlend/ungueltig -> Standard. */
    static void configure(String vd, String e, String hu, String aux) {
        displL = pick(vd, DEF_DISPL, 0.6f, 6f); eta = pick(e, DEF_ETA, 0.2f, 0.5f); lhvMJ = pick(hu, DEF_LHV, 25f, 40f); auxKw = pick(aux, DEF_AUX, 0f, 3f);
    }

    private static float pick(String s, float def, float lo, float hi) {
        if (s == null) return def;
        try { float v = Float.parseFloat(s.trim().replace(',', '.')); return v >= lo && v <= hi ? v : def; }
        catch (NumberFormatException ex) { return def; }
    }

    static String paramText() {
        return de(displL, 1) + " L Hubraum · η " + Math.round(eta * 100) + " % · " + de(lhvMJ, 0) + " MJ/L";
    }
}
