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
    static volatile boolean braking;
    static volatile float dragBase = 12f, dragPerRpm = 0.008f;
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

    // Fenster der letzten echten 0x41/02-Proben (v2.5.1: bis 10 Hz)
    private static final long[] wt = new long[64];
    private static final float[] wv = new float[64], wr = new float[64];
    private static int wn;

    /**
     * a = Steigung der Regressionsgeraden v(t) ueber ~1 s (statt Zweipunkt-Differenz): bei 10 Hz deutlich
     * rauschaermer. Gang-/Kupplungspruefung: U/min pro km/h am Fensteranfang und -ende innerhalb 4 %.
     */
    static synchronized void onCan(long t, float rpm, float vKmh, float outC, float fuelL) {
        config();
        if (pT != 0 && t > pT) dist += (t - pT) / 1000.0 * (vKmh + Math.max(0, pV)) / 2 / 3.6;
        if (gradeFromGps && t - gradeAt > 60_000) { grade = 0; gradeFromGps = false; }
        if (pT != 0 && t - pT > 2500) wn = 0;                    // Luecke -> Fenster neu
        pT = t; pRpm = rpm; pV = vKmh;
        if (wn == wt.length) { System.arraycopy(wt, 1, wt, 0, wn - 1); System.arraycopy(wv, 1, wv, 0, wn - 1); System.arraycopy(wr, 1, wr, 0, wn - 1); wn--; }
        wt[wn] = t; wv[wn] = vKmh; wr[wn] = rpm; wn++;
        int i0 = 0;
        while (i0 < wn - 1 && t - wt[i0] > 1_000) i0++;
        int m0 = wn - i0;
        long span = t - wt[i0];
        if (m0 < 2 || span < 400) { invalid("sammelt Proben"); return; }
        float vMin = 1e9f, rMin = 1e9f;
        double st = 0, sv = 0, stt = 0, stv = 0, sr = 0;
        for (int i = i0; i < wn; i++) {
            double x = (wt[i] - t) / 1000.0;
            st += x; sv += wv[i]; stt += x * x; stv += x * wv[i]; sr += wr[i];
            vMin = Math.min(vMin, wv[i]); rMin = Math.min(rMin, wr[i]);
        }
        if (vMin < 10) { invalid("unter 10 km/h"); return; }
        if (rMin < 900) { invalid("Leerlauf/unter 900 U/min"); return; }
        float q0 = wr[i0] / wv[i0], q1 = rpm / vKmh;
        if (Math.abs(q1 - q0) / q0 > 0.04f) { invalid("Schalten/Kupplung"); return; }
        double den = m0 * stt - st * st;
        if (Math.abs(den) < 1e-9) { invalid("Fenster"); return; }
        float a = (float) ((m0 * stv - st * sv) / den) / 3.6f;   // m/s^2
        float v = (float) (sv / m0) / 3.6f;
        float w = (float) (sr / m0) * (float) (2 * Math.PI / 60);
        float dt = span / 1000f;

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
        // v2.5.3: Im Schub kann der Motor nur sein Schleppmoment aufnehmen (Reibung + Pumpverluste,
        // Benziner ~ -(12 + 0,008 * U/min) Nm). Staerkere Verzoegerung kommt von der Betriebsbremse ->
        // nicht dem Motor zuschreiben (vorher "extrem negativ" beim Bremsen hinter Vorausfahrenden).
        float rpmAvg = w / (float) (2 * Math.PI / 60);
        float drag = -(dragBase + dragPerRpm * rpmAvg);
        braking = tq < drag;
        if (braking) tq = drag;
        // Unsicherheit: Tacho-Aufloesung/Quantisierung (+-0,1 km/h je Probe) + Steigung +-1 % + Parameter 5 %
        float sa = (0.14f / 3.6f) / dt / (float) Math.sqrt(Math.max(1, m0 / 2f));
        float sT = (float) Math.sqrt(sq(m * delta * sa * rdyn / i / eta) + sq(m * G * 0.01f * rdyn / i / eta) + sq(0.05f * tq));

        lastN = Math.min(3, lastN + 1);
        last3[0] = last3[1]; last3[1] = last3[2]; last3[2] = tq;
        nm = median(); kw = nm * w / 1000f; sigmaNm = sT; accel = a; rho = rh; ratio = i; massNow = m;
        at = SystemClock.elapsedRealtime();
        why = braking ? "Schub + Bremse" : "gueltig";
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

    private static final float[] of = new float[8];
    private static final long[] ol = new long[3];

    /** v2.6 nativer Pfad: Parameter (60-s-Takt) an libk706, Ergebnis in die bisherigen Felder spiegeln. */
    static synchronized void nativeMirror() {
        config();
        why = Native.torqueOut(of, ol);
        nm = of[0]; kw = of[1]; sigmaNm = of[2]; accel = of[3]; grade = of[4]; rho = of[5]; ratio = of[6]; massNow = of[7];
        at = ol[0]; braking = ol[1] != 0; gradeFromGps = ol[2] != 0;
    }

    private static void config() {
        long now = SystemClock.elapsedRealtime();
        if (cfgAt != 0 && now - cfgAt < 60_000) return;
        cfgAt = now;
        Context c = GuardServiceRef.app;
        if (c == null) return;
        mass = f(c, "k706_tq_mass", 1310); load = f(c, "k706_tq_load", 80); cw = f(c, "k706_tq_cw", 0.32f);
        area = f(c, "k706_tq_area", 2.22f); crr = f(c, "k706_tq_crr", 0.011f); rdyn = f(c, "k706_tq_rdyn", 0.308f);
        dragBase = f(c, "k706_tq_drag0", 12f); dragPerRpm = f(c, "k706_tq_drag_rpm", 0.008f);
        eta = f(c, "k706_tq_eta", 0.90f); jEng = f(c, "k706_tq_jeng", 0.16f); jWheels = f(c, "k706_tq_jwheels", 3.6f);
        if (Native.active) Native.torqueParams(new float[]{mass, load, cw, area, crr, rdyn, eta, jEng, jWheels, dragBase, dragPerRpm});
        FuelModel.configure(s(c, "k706_sprit_hubraum"), s(c, "k706_sprit_eta"), s(c, "k706_sprit_heizwert"), s(c, "k706_sprit_neben"));   // v2.16
    }

    private static String s(Context c, String k) {
        try { return Settings.Global.getString(c.getContentResolver(), k); } catch (RuntimeException e) { return null; }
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
