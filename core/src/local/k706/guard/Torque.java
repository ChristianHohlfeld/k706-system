package local.k706.guard;

import android.content.Context;
import android.os.SystemClock;
import android.provider.Settings;
import java.util.Locale;

/**
 * Berechnetes Motordrehmoment (v2.5) – rein aus gelesenen Werten, kein Sensor, keine CAN-Anfrage.
 *
 * Leistungsbilanz am Rad zwischen zwei echten 0x41/02-Proben (CAN-Tempo, Drehzahl), Mitte des Intervalls:
 *
 *   a        = dv / dt                                   (CAN-Tacho, 0,01 km/h Aufloesung)
 *   i_ges    = omega_Motor * r_dyn / v                   (Gesamtuebersetzung direkt aus Drehzahl/Tempo;
 *                                                         nur gueltig, wenn sie in beiden Proben gleich ist
 *                                                         -> Gang eingelegt, Kupplung geschlossen)
 *   delta    = 1 + (J_Raeder + J_Motor * i_ges^2) / (m * r_dyn^2)     (Drehmassenzuschlag, gangabhaengig)
 *   m        = Leergewicht + Zuladung + Tankinhalt * 0,745 kg/L       (Tank live vom CAN)
 *   rho      = p(h) / (287,05 * (T_aussen + 273,15)),  p(h) Barometerformel, h = GPS-Hoehe
 *   theta    = atan(dh / ds)                             (GPS-Hoehe ueber >= 40 m Strecke, geglaettet)
 *   F_Rad    = m*delta*a + m*g*(c_r*cos theta + sin theta) + 0,5*rho*c_w*A*v^2
 *   P_Rad    = F_Rad * v
 *   M_Motor  = P_Rad / (omega_Motor * eta)   bei Zug,   P_Rad * eta / omega_Motor bei Schub (negativ)
 *
 * Die Gangschaltung muss nicht bekannt sein: P/omega ist unabhaengig von der Uebersetzung.
 * Ungueltig bei Schaltvorgang/Kupplung (Uebersetzung springt > 4 %), unter 10 km/h oder 900 U/min,
 * Probenabstand ausserhalb 0,4–2,5 s. Ausgabe: Median der letzten 3 gueltigen Werte + Unsicherheit.
 *
 * Parameter ueberschreibbar:  adb shell settings put global k706_tq_mass 1310  (kg, leer inkl. Fahrer: siehe load)
 *   k706_tq_load (kg, 80) · k706_tq_cw (0,32) · k706_tq_area (2,22 m2) · k706_tq_crr (0,011)
 *   k706_tq_rdyn (0,308 m, 205/55 R16) · k706_tq_eta (0,90) · k706_tq_jeng (0,16 kg m2) · k706_tq_jwheels (3,6 kg m2)
 */
final class Torque {
    static final float G = 9.80665f;
    // Golf V (1K, 2003–2008), Werks-/Literaturwerte; per settings anpassbar.
    static volatile float mass = 1310, load = 80, cw = 0.32f, area = 2.22f, crr = 0.011f,
            rdyn = 0.308f, eta = 0.90f, jEng = 0.16f, jWheels = 3.6f;

    /** Ergebnis (volatile Snapshot). nm = NaN -> ungueltig. */
    static volatile float nm = Float.NaN, kw = Float.NaN, sigmaNm = Float.NaN, accel = Float.NaN,
            grade = 0, rho = 1.2f, ratio = Float.NaN, massNow = Float.NaN;
    static volatile long at;                    // elapsedRealtime des Ergebnisses
    static volatile String why = "noch keine Probe";
    static volatile boolean gradeFromGps;

    private static long pT = 0; private static float pRpm = -1, pV = -1;
    private static final float[] last3 = new float[3];
    private static int lastN;
    // Steigung: geglaettete GPS-Hoehe gegen gefahrene Strecke (aus CAN-Tempo integriert)
    private static double dist, altEma = Double.NaN, refAlt = Double.NaN, refDist;
    private static long gradeAt;
    private static long cfgAt;

    static synchronized void onGps(long t, double alt, float vAcc) {
        if (Double.isNaN(alt) || (vAcc >= 0 && vAcc > 6)) return;
        altEma = Double.isNaN(altEma) ? alt : altEma + 0.25 * (alt - altEma);
        if (Double.isNaN(refAlt)) { refAlt = altEma; refDist = dist; return; }
        double ds = dist - refDist;
        if (ds >= 40) {
            float g = (float) Math.max(-0.15, Math.min(0.15, (altEma - refAlt) / ds));
            grade = grade + 0.5f * (g - grade);
            gradeFromGps = true; gradeAt = t;
            refAlt = altEma; refDist = dist;
        }
    }

    static synchronized void onCan(long t, float rpm, float vKmh, float outC, float fuelL) {
        config();
        if (pT != 0 && t > pT) dist += (t - pT) / 1000.0 * (vKmh + Math.max(0, pV)) / 2 / 3.6;
        if (gradeFromGps && t - gradeAt > 60_000) { grade = 0; gradeFromGps = false; }
        long dtMs = t - pT;
        float r0 = pRpm, v0 = pV;
        pT = t; pRpm = rpm; pV = vKmh;
        if (r0 < 0 || v0 < 0) { invalid("erste Probe"); return; }
        if (dtMs < 400 || dtMs > 2500) { invalid("Probenabstand " + dtMs + " ms"); return; }
        if (vKmh < 10 || v0 < 10) { invalid("unter 10 km/h"); return; }
        if (rpm < 900 || r0 < 900) { invalid("Leerlauf/unter 900 U/min"); return; }
        float q0 = r0 / v0, q1 = rpm / vKmh;
        if (Math.abs(q1 - q0) / q0 > 0.04f) { invalid("Schalten/Kupplung"); return; }

        float dt = dtMs / 1000f;
        float v = (v0 + vKmh) / 2 / 3.6f;                       // m/s, Intervallmitte
        float a = (vKmh - v0) / 3.6f / dt;                      // m/s^2
        float w = (r0 + rpm) / 2 * (float) (2 * Math.PI / 60);  // rad/s
        float i = w * rdyn / v;                                  // Gesamtuebersetzung
        float m = mass + load + (fuelL >= 0 && fuelL < 90 ? fuelL * 0.745f : 30);
        float delta = 1 + (jWheels + jEng * i * i) / (m * rdyn * rdyn);
        double h = Double.isNaN(altEma) ? 250 : altEma;
        double p = 101325 * Math.pow(1 - 2.25577e-5 * h, 5.25588);
        float tk = (Float.isNaN(outC) ? 15 : outC) + 273.15f;
        float rh = (float) (p / (287.05 * tk));
        float th = (float) Math.atan(grade);
        float f = m * delta * a + m * G * (crr * (float) Math.cos(th) + (float) Math.sin(th)) + 0.5f * rh * cw * area * v * v;
        float pw = f * v;
        float tq = pw >= 0 ? pw / (w * eta) : pw * eta / w;
        // Unsicherheit: Tacho-Aufloesung/Quantisierung (+-0,1 km/h je Probe) + Steigung +-1 % + Parameter 5 %
        float sa = (0.14f / 3.6f) / dt;
        float sT = (float) Math.sqrt(sq(m * delta * sa * rdyn / i / eta) + sq(m * G * 0.01f * rdyn / i / eta) + sq(0.05f * tq));

        lastN = Math.min(3, lastN + 1);
        last3[0] = last3[1]; last3[1] = last3[2]; last3[2] = tq;
        nm = median(); kw = nm * w / 1000f; sigmaNm = sT; accel = a; rho = rh; ratio = i; massNow = m;
        at = SystemClock.elapsedRealtime();
        why = "gueltig";
    }

    private static void invalid(String r) { why = r; lastN = 0; }

    /** Anzeigewert gilt 3 s nach der letzten gueltigen Berechnung. */
    static boolean valid() { return !Float.isNaN(nm) && at != 0 && SystemClock.elapsedRealtime() - at < 3_000; }

    private static float median() {
        if (lastN < 3) return last3[2];
        float a = last3[0], b = last3[1], c = last3[2];
        return Math.max(Math.min(a, b), Math.min(Math.max(a, b), c));
    }

    private static float sq(float x) { return x * x; }

    private static void config() {
        long now = SystemClock.elapsedRealtime();
        if (cfgAt != 0 && now - cfgAt < 60_000) return;
        cfgAt = now;
        Context c = GuardServiceRef.app;
        if (c == null) return;
        mass = f(c, "k706_tq_mass", 1310); load = f(c, "k706_tq_load", 80); cw = f(c, "k706_tq_cw", 0.32f);
        area = f(c, "k706_tq_area", 2.22f); crr = f(c, "k706_tq_crr", 0.011f); rdyn = f(c, "k706_tq_rdyn", 0.308f);
        eta = f(c, "k706_tq_eta", 0.90f); jEng = f(c, "k706_tq_jeng", 0.16f); jWheels = f(c, "k706_tq_jwheels", 3.6f);
    }

    private static float f(Context c, String k, float d) {
        try {
            String s = Settings.Global.getString(c.getContentResolver(), k);
            return s == null ? d : Float.parseFloat(s.replace(',', '.'));
        } catch (RuntimeException e) { return d; }
    }

    static String describe() {
        return String.format(Locale.GERMANY, "%s · a %.2f m/s² · i %.2f · m %.0f kg · ρ %.3f · Steigung %.1f %%%s · ±%.0f Nm",
                valid() ? String.format(Locale.GERMANY, "%.0f Nm / %.0f kW", nm, kw) : "– (" + why + ")",
                accel, ratio, massNow, rho, grade * 100, gradeFromGps ? " GPS" : " (0 angenommen)", sigmaNm);
    }

    /** Kontext-Halter, damit Torque/SpeedLimit ohne Aufrufer-Kontext an Settings kommen. */
    static final class GuardServiceRef { static volatile Context app; }
}
