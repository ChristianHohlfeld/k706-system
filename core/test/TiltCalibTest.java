package local.k706.guard;

import java.util.Random;

/**
 * v2.15 (Design 4b): Einmessung des Einbaus und Achsenprojektion – nur synthetische Daten.
 *   bash core/test/run.sh
 */
public class TiltCalibTest {
    static int fails, checks;
    static final double G = TiltCalib.G;
    static final TiltCalib.Ident ID = new TiltCalib.Ident("Test Accelerometer", "K706 Test", 1, 1);

    static void check(boolean c, String what) {
        checks++;
        if (!c) { fails++; System.out.println("  FAIL " + what); }
    }

    public static void main(String[] a) {
        vectors();
        idealVertical();
        checkTable();
        rest();
        dvdt();
        for (int k = 0; k < BASES.length; k++) calibrate(k);
        scatter();
        small();
        reverseIgnored();
        mirrored();
        persist();
        remap();
        if (fails > 0) { System.out.println("TiltCalibTest: " + fails + " Fehler von " + checks); System.exit(1); }
        System.out.println("TiltCalibTest OK — " + checks + " checks");
    }

    // ------------------------------------------------------------------ Basen
    static final double[] X = {1, 0, 0}, Y = {0, 1, 0}, Z = {0, 0, 1}, NZ = {0, 0, -1};

    /** Rodrigues-Drehung (Achse, Grad) als 3x3. */
    static double[][] rot(double[] axis, double deg) {
        double[] k = TiltCalib.normalize(axis);
        double c = Math.cos(Math.toRadians(deg)), s = Math.sin(Math.toRadians(deg)), v = 1 - c;
        return new double[][]{
                {c + k[0] * k[0] * v, k[0] * k[1] * v - k[2] * s, k[0] * k[2] * v + k[1] * s},
                {k[1] * k[0] * v + k[2] * s, c + k[1] * k[1] * v, k[1] * k[2] * v - k[0] * s},
                {k[2] * k[0] * v - k[1] * s, k[2] * k[1] * v + k[0] * s, c + k[2] * k[2] * v}};
    }
    static double[] mul(double[][] m, double[] x) {
        return new double[]{m[0][0] * x[0] + m[0][1] * x[1] + m[0][2] * x[2], m[1][0] * x[0] + m[1][1] * x[1] + m[1][2] * x[2],
                m[2][0] * x[0] + m[2][1] * x[1] + m[2][2] * x[2]};
    }
    /** {R, F, U} in Sensorkoordinaten. */
    static double[][] basis(double[][] m) { return new double[][]{mul(m, X), mul(m, NZ), mul(m, Y)}; }
    static final double[][] I3 = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    static final String[] NAMES = {"vertikal R=X F=-Z U=Y", "30° um X geneigt", "90° um Displaynormale", "beliebig (1,2,3) 47°", "flach liegend"};
    static final double[][][] BASES = {
            basis(I3), basis(rot(X, 30)), basis(rot(Z, 90)), basis(rot(new double[]{1, 2, 3}, 47)),
            {X.clone(), Y.clone(), Z.clone()}};

    /** Rohwert = sR*R + sF*F + sU*U (Fahrzeugkraft in m/s²). */
    static double[] raw(double[][] b, double fR, double fF, double fU) {
        double[] r = new double[3];
        for (int i = 0; i < 3; i++) r[i] = fR * b[0][i] + fF * b[1][i] + fU * b[2][i];
        return r;
    }

    static void vectors() {
        check(TiltCalib.basisOk(X, NZ, Y), "R=X, F=-Z, U=Y rechtshaendig");
        check(!TiltCalib.basisOk(new double[]{-1, 0, 0}, NZ, Y), "gespiegelte Basis abgelehnt (det -1)");
        double[] c = TiltCalib.cross(NZ, Y);
        check(Math.abs(c[0] - 1) < 1e-12 && Math.abs(c[1]) < 1e-12 && Math.abs(c[2]) < 1e-12, "F x U = R");
        c = TiltCalib.cross(X, NZ);
        check(Math.abs(c[1] - 1) < 1e-12, "R x F = U");
        for (int k = 0; k < BASES.length; k++)
            check(TiltCalib.basisOk(BASES[k][0], BASES[k][1], BASES[k][2]), "Testbasis orthonormal, det +1: " + NAMES[k]);
    }

    /** Testvektor aus 4b: ideal vertikal, zum Fahrer blickend, natuerliche Lage -> R = X, F = -Z, U = Y. */
    static void idealVertical() {
        TiltCalib c = TiltCalib.fromBasis(ID, null, X, NZ, Y, null);
        check(c != null && c.ready(), "ideal vertikal: Basis direkt uebernommen");
        if (c == null) return;
        double[] o = new double[3];
        c.project(0, G, 0, o);
        check(near(o[0], 0, 1e-12) && near(o[1], 0, 1e-12) && near(o[2], G, 1e-12), "Ruhe: +Y = oben -> sU = g");
        c.project(0.25 * G, G, 0, o);
        check(o[0] > 0 && near(o[0], 0.25 * G, 1e-12), "+X = rechts -> sR > 0");
        c.project(0, G, -0.25 * G, o);
        check(o[1] > 0 && near(o[1], 0.25 * G, 1e-12), "-Z (vom Fahrer weg) = vorn -> sF > 0");
        c.project(0, G, 0.25 * G, o);
        check(o[1] < 0, "+Z (zum Fahrer) = Bremsen -> sF < 0");
        check(TiltCalib.fromBasis(ID, null, new double[]{-1, 0, 0}, NZ, Y, null) == null, "linkshaendige Basis nicht uebernommen");
    }

    /** 4b-Pruefabelle in Fahrzeugachsen fuer jede Testbasis (exakte Basis). */
    static void checkTable() {
        double s5 = Math.sin(Math.toRadians(5)), c5 = Math.cos(Math.toRadians(5));
        for (int k = 0; k < BASES.length; k++) {
            double[][] b = BASES[k];
            TiltCalib c = TiltCalib.fromBasis(ID, null, b[0], b[1], b[2], null);
            check(c != null, "Pruefabelle Basis " + NAMES[k]);
            if (c == null) continue;
            String n = " [" + NAMES[k] + "]";
            double[] o = new double[3];
            p(c, b, 0, 0, 1, o);
            check(near(o[0], 0, 1e-9) && near(o[1], 0, 1e-9) && near(o[2], G, 1e-9), "Ruhestand 0/0/1" + n);
            p(c, b, 0.25, 0, 1, o); check(o[0] > 0 && near(o[1], 0, 1e-9) && near(o[0] / o[2], 0.25, 1e-9), "Rechtskurve sR > 0" + n);
            p(c, b, -0.25, 0, 1, o); check(o[0] < 0 && near(o[1], 0, 1e-9), "Linkskurve sR < 0" + n);
            p(c, b, 0, 0.25, 1, o); check(o[1] > 0 && near(o[0], 0, 1e-9), "Gas sF > 0" + n);
            p(c, b, 0, -0.25, 1, o); check(o[1] < 0 && near(o[0], 0, 1e-9), "Bremsen sF < 0" + n);
            p(c, b, 0, s5, c5, o); check(near(o[1] / o[2], 0.08749, 1e-4), "5° bergauf sF/sU = +0,08749" + n);
            p(c, b, 0, -s5, c5, o); check(near(o[1] / o[2], -0.08749, 1e-4), "5° bergab sF/sU = -0,08749" + n);
            p(c, b, -s5, 0, c5, o); check(near(o[0] / o[2], -0.08749, 1e-4), "rechte Seite 5° tiefer sR/sU = -0,08749" + n);
            p(c, b, 0.20, -0.15, 1, o); check(o[0] > 0 && o[1] < 0 && near(o[0] / o[2], 0.20, 1e-9) && near(o[1] / o[2], -0.15, 1e-9),
                    "Rechtskurve mit Bremsung: sR > 0, sF < 0" + n);
        }
    }
    static void p(TiltCalib c, double[][] b, double gR, double gF, double gU, double[] o) {
        double[] r = raw(b, gR * G, gF * G, gU * G);
        c.project(r[0], r[1], r[2], o);
    }

    // ------------------------------------------------------------------ Simulation
    /** Fahrt mit 50-Hz-Sensor und 10-Hz-CAN-Tempo; Kursrate wie TiltSensor (Stand 0, < 15 km/h unbekannt). */
    static final class Sim {
        final TiltCalib c; final double[][] b; final Random rnd;
        long t = 5_000_000_000L; double v; double noise = 0.03; long sensorStepNs = 20_000_000L; double magScale = 1;
        long nextSpeed = t;
        Sim(TiltCalib c, double[][] b, long seed) { this.c = c; this.b = b; rnd = new Random(seed); }

        /** dauer s; dvdt m/s² (CAN); sensorLong: an den Sensor gehende Laengskraft-Skala; latExtra m/s²; Steigung °; Kursrate °/s. */
        Sim run(double sec, double dvdt, double sensorLong, double latExtra, double slopeDeg, double rate, boolean reverse) {
            long end = t + (long) (sec * 1e9);
            double sl = Math.toRadians(slopeDeg);
            while (t < end) {
                t += sensorStepNs;
                double dt = sensorStepNs * 1e-9;
                v = Math.max(0, v + dvdt * dt);
                double a = v > 0 || dvdt > 0 ? dvdt : 0;
                while (nextSpeed <= t) { c.speed(nextSpeed, v); nextSpeed += 100_000_000L; }
                double lat = v * Math.toRadians(rate) + latExtra;
                double fR = lat, fF = (reverse ? -a : a) * sensorLong + G * Math.sin(sl), fU = G * Math.cos(sl);
                double[] r = raw(b, fR, fF, fU);
                for (int i = 0; i < 3; i++) r[i] = r[i] * magScale + noise * rnd.nextGaussian();
                double cr = v <= TiltCalib.V_ZERO ? 0 : v < 15 / 3.6 ? Double.NaN : rate;
                c.sample(t, r[0], r[1], r[2], cr, reverse);
            }
            return this;
        }
        Sim cruise(double sec) { return run(sec, 0, 1, 0, 0, 0, false); }
        Sim acc(double sec, double a) { return run(sec, a, 1, 0, 0, 0, false); }
    }

    static void rest() {
        // zu wenige Samples: 10 Hz -> 20 im 2-s-Fenster
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, BASES[0], 1); s.sensorStepNs = 100_000_000L; s.cruise(4);
        check(c.state() == TiltCalib.NEED_REST && c.reason().contains("zu wenige"), "Ruhe: zu wenige Samples abgelehnt (" + c.reason() + ")");
        // zu verrauscht
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 2); s.noise = 0.25; s.cruise(4);
        check(c.state() == TiltCalib.NEED_REST && c.reason().contains("Rauschen"), "Ruhe: Rauschen abgelehnt (" + c.reason() + ")");
        // falscher Betrag (z. B. Einheit/Skala)
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 3); s.magScale = 0.92; s.cruise(4);
        check(c.state() == TiltCalib.NEED_REST && c.reason().contains("Betrag"), "Ruhe: Betrag 9,02 abgelehnt (" + c.reason() + ")");
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 3); s.magScale = 1.06; s.cruise(4);
        check(c.state() == TiltCalib.NEED_REST && c.reason().contains("Betrag"), "Ruhe: Betrag 10,4 abgelehnt");
        // kein Stillstand: Tempo > 0
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 4); s.v = 3; s.cruise(5);
        check(c.state() == TiltCalib.NEED_REST, "Ruhe: rollender Wagen nie Ruhe");
        // Stillstand erst 1,5 s
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 5); s.cruise(1.5);
        check(c.state() == TiltCalib.NEED_REST, "Ruhe: 1,5 s Stillstand reichen nicht");
        // ohne Tempodaten keine Ruhe
        c = new TiltCalib(ID, null);
        for (int i = 0; i < 300; i++) c.sample(1_000_000_000L + i * 20_000_000L, 0, G, 0, 0, false);
        check(c.state() == TiltCalib.NEED_REST, "Ruhe: ohne CAN-Tempo keine Einmessung");
        // gut: 2 s, 50 Hz
        c = new TiltCalib(ID, null); s = new Sim(c, BASES[0], 6); s.cruise(3);
        check(c.state() == TiltCalib.NEED_FORWARD && c.restDone(), "Ruhe ok -> Vorwaerts sammeln");
        double[] u = c.basisU();
        check(TiltCalib.angleDeg(u, Y) < 0.1, "U = normalize(b) ~ +Y");
        check(c.takeChanged() && !c.takeChanged(), "Ruhe ok meldet einmal Aenderung");
        // einmalig: spaeteres Parken am Hang nullt nicht neu
        s.run(4, 0, 1, 0, 8, 0, false);
        check(TiltCalib.angleDeg(c.basisU(), u) < 1e-9, "Ruhe nur einmal (kein Nachnullen am Hang)");
        check(c.summary().contains("0/2 Anfahren") && c.summary().contains("0/2 Bremsen"), "Diagnose: " + c.summary());
    }

    static void dvdt() {
        TiltCalib c = new TiltCalib(ID, null);
        for (int i = 0; i < 30; i++) c.speed(1_000_000_000L + i * 100_000_000L, 5 + 1.5 * i * 0.1);
        check(near(c.dvdt(2_000_000_000L), 1.5, 1e-9), "dv/dt zentriert = 1,5 m/s²");
        check(Double.isNaN(c.dvdt(3_900_000_000L)), "dv/dt am Rand ohne Folgedaten unbekannt");
        check(near(c.speedAt(2_050_000_000L), 5 + 1.5 * 1.05, 1e-9), "Tempo interpoliert");
    }

    /** Ruhe + Hochfahren (Anfahren aus dem Stand zaehlt nicht: Kurs < 15 km/h unbekannt) + 2 Anfahr- + 2 Bremsphasen. */
    static void drive(Sim s, boolean withSlope) {
        s.cruise(3);                       // Stand
        s.acc(8, 1.5);                     // 0 -> 43 km/h (keine ruhige Phase davor auf der Geraden mit bekanntem Kurs)
        s.cruise(3);
        if (withSlope) { s.run(3, 0, 1, 0.4, 4, 0, false); s.run(2, 1.5, 1, 0.4, 4, 0, false); }   // am 4°-Hang mit Querneigung
        else s.acc(2, 1.5);
        s.cruise(3).acc(2, -2.0).cruise(3).acc(2.5, 1.2).cruise(3).acc(2, -1.5).cruise(3);
    }

    static void calibrate(int k) {
        double[][] b = BASES[k];
        String n = " [" + NAMES[k] + "]";
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, b, 100 + k);
        drive(s, k % 2 == 1);
        check(c.state() == TiltCalib.CALIBRATED, "kalibriert nach 2 Anfahr- + 2 Bremsphasen" + n + " -> " + c.summary());
        if (!c.ready()) return;
        double eR = TiltCalib.angleDeg(c.basisR(), b[0]), eF = TiltCalib.angleDeg(c.basisF(), b[1]), eU = TiltCalib.angleDeg(c.basisU(), b[2]);
        check(eR < 1 && eF < 1 && eU < 1, String.format("R/F/U innerhalb 1° (%.3f/%.3f/%.3f)%s", eR, eF, eU, n));
        check(Math.abs(TiltCalib.det(c.basisR(), c.basisF(), c.basisU()) - 1) < 1e-6, "det([R,F,U]) = +1" + n);
        check(TiltCalib.basisOk(c.basisR(), c.basisF(), c.basisU()), "orthonormal" + n);
        // Pruefabelle-Vorzeichen mit der eingemessenen Basis
        double[] o = new double[3];
        p(c, b, 0.25, 0, 1, o); check(o[0] > 0, "eingemessen: Rechtskurve sR > 0" + n);
        p(c, b, -0.25, 0, 1, o); check(o[0] < 0, "eingemessen: Linkskurve sR < 0" + n);
        p(c, b, 0, 0.25, 1, o); check(o[1] > 0, "eingemessen: Gas sF > 0" + n);
        p(c, b, 0, -0.25, 1, o); check(o[1] < 0, "eingemessen: Bremsen sF < 0" + n);
        p(c, b, 0.20, -0.15, 1, o); check(o[0] > 0 && o[1] < 0, "eingemessen: Rechtskurve+Bremsung" + n);
        p(c, b, 0, 0, 1, o); check(Math.abs(o[0] / o[2]) < 0.02 && Math.abs(o[1] / o[2]) < 0.02, "eingemessen: Ruhe waagerecht" + n);
        // Vorzeichenpruefung im Betrieb: Rechts-, Linkskurve, Anfahren, Bremsen
        check(!c.verified(), "vor der Pruefung nicht geprueft" + n);
        s.cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3).run(3, 0, 1, 0, 0, -20, false).cruise(3)
                .acc(2, 1.5).cruise(3).acc(2, -1.5).cruise(3);
        check(c.verified() && c.state() == TiltCalib.CALIBRATED, "Vorzeichen bestaetigt" + n + " -> " + c.summary());
    }

    static void scatter() {
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, BASES[3], 200);
        s.cruise(3).acc(8, 1.5).cruise(3);
        s.run(2, 1.5, 1, 1.0, 0, 0, false).cruise(3);     // Anfahren mit Querkraft (~34° daneben)
        s.acc(2, -2).cruise(3).acc(2, 1.5).cruise(3).acc(2, -2).cruise(3);
        check(c.state() == TiltCalib.NEED_FORWARD && c.scatterRejects() == 1 && c.reason().contains("Streuung"),
                "Streuung > 12° verworfen, neu messen (" + c.summary() + ")");
        s.acc(2, 1.5).cruise(3).acc(2, -2).cruise(3).acc(2, 1.5).cruise(3).acc(2, -2).cruise(3);
        check(c.state() == TiltCalib.CALIBRATED && TiltCalib.angleDeg(c.basisF(), BASES[3][1]) < 1, "nach Neumessung kalibriert");
    }

    static void small() {
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, BASES[1], 300);
        s.cruise(3).acc(8, 1.5).cruise(3);
        s.run(2, 1.5, 0.2, 0, 0, 0, false).cruise(3);      // Sensor sieht nur 0,3 m/s²
        s.run(2, -2, 0.2, 0, 0, 0, false).cruise(3);
        check(c.smallRejects() == 2 && c.accelEvents() == 0 && c.brakeEvents() == 0, "Projektion < 0,5 m/s² verworfen");
        s.run(0.4, 1.5, 1, 0, 0, 0, false).cruise(3);      // zu kurz (< 0,6 s)
        check(c.accelEvents() == 0, "Ereignis < 0,6 s verworfen");
        s.run(2, 1.5, 1, 0, 0, 5, false).cruise(3);        // Kursrate 5°/s: nicht gerade
        check(c.accelEvents() == 0, "Ereignis mit Kursaenderung >= 2°/s verworfen");
        s.acc(2, 1.5).cruise(3);
        check(c.accelEvents() == 1, "gueltiges Anfahren gezaehlt");
    }

    static void reverseIgnored() {
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, BASES[2], 400);
        s.cruise(3).run(8, 1.5, 1, 0, 0, 0, true).run(3, 0, 1, 0, 0, 0, true).run(2, 1.5, 1, 0, 0, 0, true).run(3, 0, 1, 0, 0, 0, true)
                .run(2, -2, 1, 0, 0, 0, true).run(3, 0, 1, 0, 0, 0, true);
        check(c.accelEvents() == 0 && c.brakeEvents() == 0, "Rueckwaertsfahrt ausgeschlossen");
    }

    /** Linkshaendig gemeldete Sensorachsen: Einmessung gelingt, die Kurvenpruefung widerspricht -> verwerfen, nie spiegeln. */
    static void mirrored() {
        double[][] b = {{-1, 0, 0}, NZ.clone(), Y.clone()};      // physisch rechts = -X, aber X x Y = Z gemeldet -> det -1
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, b, 500);
        drive(s, false);
        check(c.ready(), "gespiegelt: zunaechst kalibriert");
        double[] o = new double[3];
        p(c, b, 0.25, 0, 1, o);
        check(o[0] < 0, "gespiegelt: Rechtskurve ergaebe sR < 0 (Widerspruch erwartet)");
        s.cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3);
        check(c.contradictions() == 1 && c.ready(), "ein Widerspruch: noch nicht verworfen");
        s.run(3, 0, 1, 0, 0, 20, false).cruise(3);
        check(c.state() == TiltCalib.NEED_FORWARD && c.discards() == 1 && !c.ready(), "zwei Widersprueche: Kalibrierung verworfen (" + c.summary() + ")");
        check(c.restDone(), "Ruhebasis bleibt");
        s.acc(2, 1.5).cruise(3).acc(2, -2).cruise(3).acc(2, 1.5).cruise(3).acc(2, -2).cruise(3);
        check(c.ready(), "neu eingemessen");
        s.run(3, 0, 1, 0, 0, -20, false).cruise(3).run(3, 0, 1, 0, 0, -20, false).cruise(3);
        check(c.state() == TiltCalib.REJECTED && !c.ready() && c.summary().startsWith("verworfen"), "zweite Verwerfung endgueltig: " + c.summary());
        int n = c.discards();
        s.acc(2, 1.5).cruise(3).acc(2, -2).cruise(3).acc(2, 1.5).cruise(3).acc(2, -2).cruise(3);
        check(c.state() == TiltCalib.REJECTED && c.discards() == n, "verworfen bleibt verworfen (kein Endlos-Neumessen)");
    }

    static void persist() {
        TiltCalib.Ident id = new TiltCalib.Ident("BMI;160, \"acc\"%", "Bosch\nSensortec", 1, 2);
        TiltCalib c = new TiltCalib(id, null);
        Sim s = new Sim(c, BASES[3], 600);
        drive(s, false);
        check(c.ready(), "persist: kalibriert");
        s.cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3);
        String str = c.serialize(1);
        check(!str.contains("\n"), "eine Zeile");
        TiltCalib r = TiltCalib.restore(str, new TiltCalib.Ident("BMI;160, \"acc\"%", "Bosch\nSensortec", 1, 2), 1, null);
        check(r != null && r.ready(), "Roundtrip: kalibriert");
        if (r != null) {
            check(TiltCalib.angleDeg(r.basisR(), c.basisR()) < 1e-9 && TiltCalib.angleDeg(r.basisF(), c.basisF()) < 1e-9
                    && TiltCalib.angleDeg(r.basisU(), c.basisU()) < 1e-9 && TiltCalib.norm(r.restMean()) == TiltCalib.norm(c.restMean()), "Roundtrip: Basis und b gleich");
            check(r.okFlags() == c.okFlags() && (r.okFlags() & TiltCalib.OK_RIGHT) != 0, "Roundtrip: Pruefstand gleich");
            double[] o1 = new double[3], o2 = new double[3];
            r.project(1, 2, 9, o1); c.project(1, 2, 9, o2);
            check(o1[0] == o2[0] && o1[1] == o2[1] && o1[2] == o2[2], "Roundtrip: Projektion identisch");
        }
        check(TiltCalib.restore(str, new TiltCalib.Ident("BMI160", "Bosch\nSensortec", 1, 2), 1, null) == null, "anderer Name -> ungueltig");
        check(TiltCalib.restore(str, new TiltCalib.Ident("BMI;160, \"acc\"%", "Bosch", 1, 2), 1, null) == null, "anderer Anbieter -> ungueltig");
        check(TiltCalib.restore(str, new TiltCalib.Ident("BMI;160, \"acc\"%", "Bosch\nSensortec", 9, 2), 1, null) == null, "anderer Typ -> ungueltig");
        check(TiltCalib.restore(str, new TiltCalib.Ident("BMI;160, \"acc\"%", "Bosch\nSensortec", 1, 3), 1, null) == null, "andere Version -> ungueltig");
        check(TiltCalib.restore(str, id, 2, null) == null, "andere Einbaurevision -> ungueltig");
        check(TiltCalib.restore(str, id, 1, flat(I3)) == null, "andere Remap-Matrix -> ungueltig");
        check(TiltCalib.restore("murks", id, 1, null) == null && TiltCalib.restore(null, id, 1, null) == null
                && TiltCalib.restore(str.replace("k706tilt1", "k706tilt9"), id, 1, null) == null, "Formatfehler -> ungueltig");
        check(TiltCalib.restore(str.substring(0, str.length() / 2), id, 1, null) == null, "abgeschnitten -> ungueltig");
        // Teilstand (nur Ruhe) bleibt erhalten: Ruhe nur einmal
        TiltCalib h = new TiltCalib(id, null); new Sim(h, BASES[0], 601).cruise(3);
        TiltCalib hr = TiltCalib.restore(h.serialize(1), id, 1, null);
        check(hr != null && hr.state() == TiltCalib.NEED_FORWARD && TiltCalib.angleDeg(hr.basisU(), Y) < 0.1, "Teilstand Ruhe ok gespeichert");
        // Gravity-Sensor uebernimmt die fertige Basis (gemeinsames Geraeteachsensystem)
        TiltCalib.Ident gid = new TiltCalib.Ident("Gravity", "AOSP", 9, 1);
        TiltCalib g = TiltCalib.adopt(str, gid, 1, null);
        check(g != null && g.ready() && g.adopted() && TiltCalib.angleDeg(g.basisF(), c.basisF()) < 1e-9, "Gravity uebernimmt Basis");
        check(TiltCalib.adopt(h.serialize(1), gid, 1, null) == null, "Gravity ohne fertige Basis -> nichts");
        // verworfener Zustand bleibt ueber den Neustart verworfen
        TiltCalib rej = TiltCalib.restore(rejected(), ID, 1, null);
        check(rej != null && rej.state() == TiltCalib.REJECTED && !rej.ready(), "verworfen ueberlebt Neustart");
        check(TiltCalib.unesc(TiltCalib.esc("a;b,c%d\ne")).equals("a;b,c%d\ne"), "Escape-Roundtrip");
    }

    static String rejected() {
        double[][] b = {{-1, 0, 0}, NZ.clone(), Y.clone()};
        TiltCalib c = new TiltCalib(ID, null);
        Sim s = new Sim(c, b, 700);
        drive(s, false);
        s.cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3);
        s.acc(2, 1.5).cruise(3).acc(2, -2).cruise(3).acc(2, 1.5).cruise(3).acc(2, -2).cruise(3);
        s.run(3, 0, 1, 0, 0, 20, false).cruise(3).run(3, 0, 1, 0, 0, 20, false).cruise(3);
        return c.serialize(1);
    }

    /** Bekannte Remap-Matrix wird genau einmal angewandt (vor Einmessung und Projektion). */
    static void remap() {
        double[][] m = rot(new double[]{0, 1, 1}, 63);
        // Sensor liefert raw = M^T * ideal  ->  M * raw = ideal (R=X, F=-Z, U=Y)
        double[][] mt = {{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}};
        TiltCalib c = TiltCalib.fromBasis(ID, flat(m), X, NZ, Y, null);
        double[] r = mul(mt, new double[]{0.25 * G, G, -0.1 * G}), o = new double[3];
        c.project(r[0], r[1], r[2], o);
        check(near(o[0], 0.25 * G, 1e-9) && near(o[1], 0.1 * G, 1e-9) && near(o[2], G, 1e-9), "Remap einmal angewandt");
        // Einmessung im remappten System
        double[][] raw = {mul(mt, X), mul(mt, NZ), mul(mt, Y)};
        TiltCalib e = new TiltCalib(ID, flat(m));
        drive(new Sim(e, raw, 800), false);
        check(e.ready() && TiltCalib.angleDeg(e.basisR(), X) < 1 && TiltCalib.angleDeg(e.basisF(), NZ) < 1 && TiltCalib.angleDeg(e.basisU(), Y) < 1,
                "Einmessung mit Remap -> Basis im Remap-System");
        TiltCalib er = TiltCalib.restore(e.serialize(1), ID, 1, flat(m));
        check(er != null && er.ready(), "Remap-Roundtrip");
        check(TiltCalib.restore(e.serialize(1), ID, 1, null) == null, "Remap entfernt -> ungueltig");
        boolean threw = false;
        try { new TiltCalib(ID, new double[]{1, 2}); } catch (IllegalArgumentException x) { threw = true; }
        check(threw, "Remap muss 3x3 sein");
    }

    static double[] flat(double[][] m) { return new double[]{m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]}; }
    static boolean near(double a, double b, double e) { return Math.abs(a - b) <= e; }
}
