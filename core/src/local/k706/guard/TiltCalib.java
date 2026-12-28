package local.k706.guard;

import java.util.Locale;

/**
 * v2.15 (Design 4b): einmalige Einmessung des Einbaus und Projektion der spezifischen Kraft (a - g) in die Fahrzeugbasis
 * R (rechts), F (vorn), U (oben), rechtshaendig R x F = U. Rein rechnerisch, ohne Android – Hosttest core/test/TiltCalibTest.java.
 *
 * Ablauf (Zustaende):
 *  NEED_REST    – stehender Wagen (CAN-Tempo 0 seit >= 2 s, frische Daten): 2-s-Fenster, >= 30 Samples, |mean| 9,3..10,3 m/s²,
 *                 Standardabweichung je Achse <= 0,12 m/s²  =>  b = mean, U = normalize(b). Genau einmal, keine Nullung am Hang.
 *  NEED_FORWARD – bei normaler gerader Fahrt Anfahr-/Bremsphasen (|dv/dt| >= 0,8 m/s² fuer >= 0,6 s, Kursrate < 2°/s, kein
 *                 Rueckwaertsgang). p = mean(s) - mean(s ruhige Phase davor), p = sign(dv/dt)(p - U dot(U,p)), |p| < 0,5 verworfen.
 *                 >= 2 Anfahr- UND >= 2 Bremsereignisse, alle Einheitsvektoren <= 12° zur gemeinsamen Richtung (sonst alles neu),
 *                 F0 = normalize(mean(normalize(p))), R = normalize(F0 x U), F = normalize(U x R), orthonormal, det([R,F,U]) = +1.
 *  CALIBRATED   – jedes Sample: sR = dot(raw,R), sF = dot(raw,F), sU = dot(raw,U); b wird NICHT abgezogen. Bis zur vollstaendigen
 *                 Vorzeichenpruefung (Rechts-/Linkskurve, Anfahren, Bremsen je einmal bestaetigt) laufen die Pruefereignisse weiter;
 *                 MAX_CONTRA Widersprueche verwerfen die Vorwaertsbasis (kein blindes Spiegeln), nach MAX_DISCARDS Verwerfungen
 *  REJECTED     – endgueltig bis recalibrate (z. B. gespiegelte Sensorachsen).
 *
 * Zeitbasis: alle Zeiten in ns derselben Uhr (SensorEvent.timestamp). Das CAN-Tempo kommt mit eigener Zeitmarke; ein Sensorsample
 * wird erst ausgewertet, wenn Tempodaten bis t + DV_HALF vorliegen (zentrierte dv/dt-Ausgleichsgerade, zeitlich angepasst).
 */
final class TiltCalib {
    static final double G = 9.80665;
    static final int NEED_REST = 0, NEED_FORWARD = 1, CALIBRATED = 2, REJECTED = 3;

    // Ruhe
    static final long REST_WINDOW_NS = 2_000_000_000L;
    static final int REST_MIN_N = 30;
    static final double REST_MIN = 9.3, REST_MAX = 10.3, REST_STD = 0.12;
    // Vorwaerts
    static final double EV_DVDT = 0.8, CALM_DVDT = 0.25, STRAIGHT_DEG_S = 2.0, P_MIN = 0.5, SCATTER_DEG = 12.0;
    static final long EV_MIN_NS = 600_000_000L, CALM_MIN_NS = 500_000_000L, CALM_MAX_NS = 2_000_000_000L, CALM_GAP_NS = 4_000_000_000L;
    static final int EV_MIN_N = 6, CALM_MIN_N = 5, NEED_EACH = 2, MAX_EVENTS = 8;
    // Tempo
    static final long DV_HALF_NS = 300_000_000L, SPEED_GAP_NS = 1_000_000_000L, STALE_NS = 1_500_000_000L;
    static final double V_ZERO = 0.05 / 3.6;            // m/s: CAN-Aufloesung 0,01 km/h -> "0"
    // Vorzeichenpruefung
    static final double TURN_LAT = 1.5, TURN_V = 15 / 3.6, CHECK_MIN = 0.5;
    static final long TURN_MIN_NS = 1_000_000_000L, TURN_GAP_NS = 5_000_000_000L;
    static final int MAX_CONTRA = 2, MAX_DISCARDS = 2;
    static final int OK_RIGHT = 1, OK_LEFT = 2, OK_ACCEL = 4, OK_BRAKE = 8, OK_ALL = 15;

    /** Sensoridentitaet: eine andere Identitaet macht eine gespeicherte Einmessung ungueltig. */
    static final class Ident {
        final String name, vendor; final int type, version;
        Ident(String name, String vendor, int type, int version) {
            this.name = name == null ? "" : name; this.vendor = vendor == null ? "" : vendor; this.type = type; this.version = version;
        }
        @Override public boolean equals(Object o) {
            if (!(o instanceof Ident)) return false;
            Ident i = (Ident) o;
            return name.equals(i.name) && vendor.equals(i.vendor) && type == i.type && version == i.version;
        }
        @Override public int hashCode() { return name.hashCode() * 31 + vendor.hashCode() * 7 + type * 3 + version; }
        @Override public String toString() { return name + " (" + vendor + ", Typ " + type + ", v" + version + ")"; }
    }

    final Ident id;
    private final double[] remap;                       // 3x3 zeilenweise oder null: genau einmal vor allem anderen angewandt
    private boolean forwardFromEvents = true;            // false fuer Gravity-Sensor (kennt keine Fahrimpulse)
    private boolean adopted;

    private int state = NEED_REST;
    private final double[] b = new double[3], U = new double[3], R = new double[3], F = new double[3];
    private String reason = "";
    private boolean changed;
    private int okFlags, contra, discards, smallRejects, scatterRejects;

    TiltCalib(Ident id, double[] remap) {
        this.id = id;
        if (remap != null && (remap.length != 9 || !finite(remap))) throw new IllegalArgumentException("remap 3x3");
        this.remap = remap == null ? null : remap.clone();
    }

    /** Bekannte Basis direkt (Testvektor, vorab vermessene Montage). null bei nicht orthonormaler / linkshaendiger Basis. */
    static TiltCalib fromBasis(Ident id, double[] remap, double[] r, double[] f, double[] u, double[] bRest) {
        if (!basisOk(r, f, u)) return null;
        TiltCalib c = new TiltCalib(id, remap);
        System.arraycopy(r, 0, c.R, 0, 3); System.arraycopy(f, 0, c.F, 0, 3); System.arraycopy(u, 0, c.U, 0, 3);
        if (bRest != null) System.arraycopy(bRest, 0, c.b, 0, 3); else for (int i = 0; i < 3; i++) c.b[i] = u[i] * G;
        c.state = CALIBRATED;
        return c;
    }

    void setForwardFromEvents(boolean on) { forwardFromEvents = on; }

    // ------------------------------------------------------------------ Status
    int state() { return state; }
    boolean ready() { return state == CALIBRATED; }
    boolean restDone() { return state != NEED_REST && norm(U) > 0.5; }
    boolean verified() { return (okFlags & OK_ALL) == OK_ALL; }
    boolean adopted() { return adopted; }
    int okFlags() { return okFlags; }
    int accelEvents() { return nAcc; }
    int brakeEvents() { return nBrk; }
    int contradictions() { return contra; }
    int discards() { return discards; }
    int smallRejects() { return smallRejects; }
    int scatterRejects() { return scatterRejects; }
    String reason() { return reason; }
    double[] basisR() { return R.clone(); }
    double[] basisF() { return F.clone(); }
    double[] basisU() { return U.clone(); }
    double[] restMean() { return b.clone(); }
    /** true einmal nach jeder speicherwuerdigen Aenderung (Ruhe ok, kalibriert, Pruefung, Verwerfung). */
    boolean takeChanged() { boolean c = changed; changed = false; return c; }

    /** Kurzfassung fuer die Diagnose. */
    String summary() {
        switch (state) {
            case NEED_REST: return "Einmessen: Ruhe offen" + (reason.isEmpty() ? "" : " (" + reason + ")");
            case NEED_FORWARD:
                if (!forwardFromEvents) return "Ruhe ok, Vorwaertsbasis fehlt (Schwerkraftsensor)";
                return "Einmessen: Ruhe ok, " + Math.min(nAcc, NEED_EACH) + "/" + NEED_EACH + " Anfahren, "
                        + Math.min(nBrk, NEED_EACH) + "/" + NEED_EACH + " Bremsen" + (reason.isEmpty() ? "" : " (" + reason + ")");
            case CALIBRATED:
                if (verified()) return "kalibriert, Vorzeichen geprueft" + (adopted ? " (Basis vom Beschleunigungssensor)" : "");
                return "kalibriert, Pruefung: rechts " + mark(OK_RIGHT) + " links " + mark(OK_LEFT) + " Gas " + mark(OK_ACCEL)
                        + " Bremse " + mark(OK_BRAKE) + (contra > 0 ? ", Widerspruch " + contra + "/" + MAX_CONTRA : "")
                        + (adopted ? " (Basis vom Beschleunigungssensor)" : "");
            default: return "verworfen: " + reason;
        }
    }
    private String mark(int f) { return (okFlags & f) != 0 ? "ok" : "–"; }

    // ------------------------------------------------------------------ Projektion
    /** Rohwert (Sensorachsen, m/s²) -> {sR, sF, sU}. false, solange nicht kalibriert. */
    boolean project(double x, double y, double z, double[] out) {
        if (state != CALIBRATED) return false;
        double[] v = remapped(x, y, z, tmpP);
        out[0] = dot(v, R); out[1] = dot(v, F); out[2] = dot(v, U);
        return true;
    }
    private final double[] tmpP = new double[3], tmpS = new double[3];

    private double[] remapped(double x, double y, double z, double[] o) {
        if (remap == null) { o[0] = x; o[1] = y; o[2] = z; return o; }
        o[0] = remap[0] * x + remap[1] * y + remap[2] * z;
        o[1] = remap[3] * x + remap[4] * y + remap[5] * z;
        o[2] = remap[6] * x + remap[7] * y + remap[8] * z;
        return o;
    }

    // ------------------------------------------------------------------ Eingaben
    private static final int SPD = 128;
    private final long[] st = new long[SPD]; private final double[] sv = new double[SPD];
    private int sHead, sN;
    private long zeroRunStart = Long.MIN_VALUE;

    /** CAN-Tempo in m/s (NaN/negativ = unbekannt) mit Zeitmarke in der Sensoruhr (ns). */
    void speed(long tNs, double vMps) {
        if (Double.isNaN(vMps) || vMps < 0 || Double.isInfinite(vMps)) return;
        long last = sN == 0 ? Long.MIN_VALUE : st[(sHead - 1 + SPD) % SPD];
        if (sN > 0 && tNs <= last) return;
        boolean gap = sN == 0 || tNs - last > SPEED_GAP_NS;
        if (vMps <= V_ZERO) { if (gap || zeroRunStart == Long.MIN_VALUE) zeroRunStart = tNs; }
        else zeroRunStart = Long.MIN_VALUE;
        st[sHead] = tNs; sv[sHead] = vMps; sHead = (sHead + 1) % SPD; if (sN < SPD) sN++;
        drain();
    }

    private static final int PEND = 192;
    private final long[] pt = new long[PEND]; private final double[] px = new double[PEND], py = new double[PEND], pz = new double[PEND],
            prate = new double[PEND];
    private final boolean[] prev = new boolean[PEND];
    private int pHead, pN;
    private long lastSampleT = Long.MIN_VALUE;

    /**
     * Ein gueltiges Rohsample (m/s², Sensorachsen) fuer die Einmessung. courseRateDegS: Kursrate im Uhrzeigersinn positiv
     * (NaN = unbekannt, z. B. ohne verlaesslichen Fix); reverse: Rueckwaertsgang. Nicht-monotone Zeiten werden ignoriert.
     */
    void sample(long tNs, double x, double y, double z, double courseRateDegS, boolean reverse) {
        if (state == REJECTED || state == CALIBRATED && verified()) return;
        if (tNs <= lastSampleT || !(finite(x) && finite(y) && finite(z))) return;
        lastSampleT = tNs;
        double[] v = remapped(x, y, z, tmpS);
        if (pN == PEND) processOldest(false);
        int i = (pHead + pN) % PEND;
        pt[i] = tNs; px[i] = v[0]; py[i] = v[1]; pz[i] = v[2]; prate[i] = courseRateDegS; prev[i] = reverse;
        pN++;
        drain();
    }

    private void drain() {
        long spLast = sN == 0 ? Long.MIN_VALUE : st[(sHead - 1 + SPD) % SPD];
        while (pN > 0) {
            long t = pt[pHead];
            if (spLast != Long.MIN_VALUE && spLast >= t + DV_HALF_NS) processOldest(true);
            else if (lastSampleT - t > STALE_NS) processOldest(false);
            else break;
        }
    }

    private void processOldest(boolean withSpeed) {
        int i = pHead;
        pHead = (pHead + 1) % PEND; pN--;
        double dv = withSpeed ? dvdt(pt[i]) : Double.NaN, v = withSpeed ? speedAt(pt[i]) : Double.NaN;
        process(pt[i], px[i], py[i], pz[i], dv, v, prate[i], prev[i]);
    }

    /** Ausgleichsgerade ueber [t - DV_HALF, t + DV_HALF]; NaN ohne ausreichend dichte Tempodaten auf beiden Seiten. */
    double dvdt(long t) {
        int n = 0; double sx = 0, sy = 0, sxx = 0, sxy = 0; long first = 0, prevT = 0, lastT = 0;
        for (int k = 0; k < sN; k++) {
            int j = (sHead - sN + k + SPD) % SPD;
            long tt = st[j];
            if (tt < t - DV_HALF_NS || tt > t + DV_HALF_NS) continue;
            if (n > 0 && tt - prevT > SPEED_GAP_NS / 2) return Double.NaN;
            if (n == 0) first = tt;
            double x = (tt - t) * 1e-9;
            sx += x; sy += sv[j]; sxx += x * x; sxy += x * sv[j]; n++; prevT = tt; lastT = tt;
        }
        if (n < 3 || first > t - DV_HALF_NS / 3 || lastT < t + DV_HALF_NS / 3) return Double.NaN;
        double den = n * sxx - sx * sx;
        return den <= 1e-12 ? Double.NaN : (n * sxy - sx * sy) / den;
    }

    double speedAt(long t) {
        long pt0 = 0; double pv = Double.NaN; boolean have = false;
        for (int k = 0; k < sN; k++) {
            int j = (sHead - sN + k + SPD) % SPD;
            if (st[j] >= t) {
                if (!have) return st[j] - t <= SPEED_GAP_NS / 2 ? sv[j] : Double.NaN;
                if (st[j] - pt0 > SPEED_GAP_NS) return Double.NaN;
                return pv + (sv[j] - pv) * (t - pt0) / (double) (st[j] - pt0);
            }
            pt0 = st[j]; pv = sv[j]; have = true;
        }
        return have && t - pt0 <= SPEED_GAP_NS / 2 ? pv : Double.NaN;
    }

    // ------------------------------------------------------------------ Auswertung je Sample (zeitlich angepasst)
    private final Acc rest = new Acc(160), calm = new Acc(160);
    private final double[] calmMean = new double[3], turnRefMean = new double[3];
    private long calmEnd = Long.MIN_VALUE, turnRefEnd = Long.MIN_VALUE;
    private boolean calmValid, turnRefValid;
    // laufendes Laengsereignis
    private int evSign; private long evFirst, evLast; private int evN; private final double[] evSum = new double[3], evRef = new double[3];
    private boolean evRefOk;
    // laufendes Kurvenereignis
    private int tuSign; private long tuFirst, tuLast; private int tuN; private final double[] tuSum = new double[3], tuRef = new double[3];
    private boolean tuRefOk;
    // gesammelte Einheitsvektoren
    private final double[][] acc = new double[MAX_EVENTS][3], brk = new double[MAX_EVENTS][3];
    private int nAcc, nBrk;

    private void process(long t, double x, double y, double z, double dv, double v, double rate, boolean reverse) {
        if (state == NEED_REST) { restSample(t, x, y, z); return; }
        boolean drive = state == NEED_FORWARD && forwardFromEvents || state == CALIBRATED && !verified();
        if (!drive) return;
        boolean known = !Double.isNaN(dv);
        boolean standing = !Double.isNaN(v) && v <= V_ZERO;
        boolean straight = !reverse && (standing || !Double.isNaN(rate) && Math.abs(rate) < STRAIGHT_DEG_S);
        boolean isCalm = straight && known && Math.abs(dv) < CALM_DVDT;
        boolean isAct = straight && known && Math.abs(dv) >= EV_DVDT && !Double.isNaN(v) && v > V_ZERO;

        // ruhige Phase auf der Geraden (Referenz fuer das folgende Ereignis)
        if (isCalm) {
            calm.add(t, x, y, z);
            calm.dropOlder(t - CALM_MAX_NS);
            if (calm.n >= CALM_MIN_N && calm.last() - calm.first() >= CALM_MIN_NS) {
                calm.mean(calmMean); calmEnd = t; calmValid = true; turnRefValid = false;
            }
        } else calm.clear();
        if (!straight) {
            if (calmValid && !turnRefValid) { System.arraycopy(calmMean, 0, turnRefMean, 0, 3); turnRefEnd = calmEnd; turnRefValid = true; }
            calmValid = false;
        }

        // Laengsereignis
        int sgn = isAct ? (dv > 0 ? 1 : -1) : 0;
        if (evN > 0 && sgn != evSign) finishLong();
        if (sgn != 0) {
            if (evN == 0) {
                evSign = sgn; evFirst = t; evSum[0] = evSum[1] = evSum[2] = 0;
                evRefOk = calmValid && t - calmEnd <= CALM_GAP_NS;
                if (evRefOk) System.arraycopy(calmMean, 0, evRef, 0, 3);
            }
            evSum[0] += x; evSum[1] += y; evSum[2] += z; evN++; evLast = t;
        }

        // Kurvenereignis (nur Vorzeichenpruefung nach der Kalibrierung)
        int ts = 0;
        if (state == CALIBRATED && !reverse && known && Math.abs(dv) < EV_DVDT && !Double.isNaN(rate) && !Double.isNaN(v) && v >= TURN_V) {
            double lat = v * Math.toRadians(rate);
            if (Math.abs(lat) >= TURN_LAT) ts = lat > 0 ? 1 : -1;
        }
        if (tuN > 0 && ts != tuSign) finishTurn();
        if (ts != 0) {
            if (tuN == 0) {
                tuSign = ts; tuFirst = t; tuSum[0] = tuSum[1] = tuSum[2] = 0;
                tuRefOk = turnRefValid && t - turnRefEnd <= TURN_GAP_NS;
                if (tuRefOk) System.arraycopy(turnRefMean, 0, tuRef, 0, 3);
            }
            tuSum[0] += x; tuSum[1] += y; tuSum[2] += z; tuN++; tuLast = t;
        }
    }

    private void restSample(long t, double x, double y, double z) {
        boolean still = zeroRunStart != Long.MIN_VALUE && zeroRunStart <= t;
        if (!still) { rest.clear(); return; }
        rest.add(t, x, y, z);
        rest.dropOlder(t - REST_WINDOW_NS);
        if (t - zeroRunStart < REST_WINDOW_NS || rest.last() - rest.first() < REST_WINDOW_NS * 95 / 100) return;
        double[] m = new double[3], sd = new double[3];
        String why = restCheck(rest, m, sd);
        if (why != null) { reason = why; return; }
        System.arraycopy(m, 0, b, 0, 3);
        double nb = norm(m);
        for (int i = 0; i < 3; i++) U[i] = m[i] / nb;
        state = NEED_FORWARD; reason = ""; changed = true;
        rest.clear(); calm.clear();
    }

    /** Ruhekriterien; null = erfuellt (m/sd gefuellt), sonst Grund. */
    static String restCheck(Acc a, double[] m, double[] sd) {
        if (a.n < REST_MIN_N) return "Ruhe: zu wenige Samples (" + a.n + ")";
        a.mean(m); a.std(m, sd);
        double nm = norm(m);
        if (nm < REST_MIN || nm > REST_MAX) return String.format(Locale.ROOT, "Ruhe: Betrag %.2f m/s²", nm);
        double mx = Math.max(sd[0], Math.max(sd[1], sd[2]));
        if (mx > REST_STD) return String.format(Locale.ROOT, "Ruhe: Rauschen %.3f m/s²", mx);
        return null;
    }

    private void finishLong() {
        int n = evN; evN = 0;
        if (n < EV_MIN_N || evLast - evFirst < EV_MIN_NS || !evRefOk) return;
        double[] p = new double[3];
        for (int i = 0; i < 3; i++) p[i] = evSum[i] / n - evRef[i];
        double d = dot(U, p);
        for (int i = 0; i < 3; i++) p[i] = evSign * (p[i] - U[i] * d);
        double np = norm(p);
        if (np < P_MIN) { smallRejects++; return; }
        for (int i = 0; i < 3; i++) p[i] /= np;
        if (state == NEED_FORWARD) {
            if (evSign > 0) push(acc, nAcc++, p); else push(brk, nBrk++, p);
            combine();
        } else if (state == CALIBRATED) {
            double c = dot(p, F);
            if (c >= Math.cos(Math.toRadians(30))) confirm(evSign > 0 ? OK_ACCEL : OK_BRAKE);
            else if (c < 0) contradiction(evSign > 0 ? "Anfahren senkt sF" : "Bremsen hebt sF");
        }
    }

    private void finishTurn() {
        int n = tuN; tuN = 0;
        if (state != CALIBRATED || n < EV_MIN_N || tuLast - tuFirst < TURN_MIN_NS || !tuRefOk) return;
        double[] d = new double[3];
        for (int i = 0; i < 3; i++) d[i] = tuSum[i] / n - tuRef[i];
        double dsR = tuSign * dot(d, R);
        if (dsR >= CHECK_MIN) confirm(tuSign > 0 ? OK_RIGHT : OK_LEFT);
        else if (dsR <= -CHECK_MIN) contradiction(tuSign > 0 ? "Rechtskurve ergibt sR < 0" : "Linkskurve ergibt sR > 0");
        turnRefValid = false;
    }

    private static void push(double[][] list, int idx, double[] p) {
        if (idx >= MAX_EVENTS) { System.arraycopy(list, 1, list, 0, MAX_EVENTS - 1); list[MAX_EVENTS - 1] = new double[3]; idx = MAX_EVENTS - 1; }
        System.arraycopy(p, 0, list[idx], 0, 3);
    }

    private void combine() {
        nAcc = Math.min(nAcc, MAX_EVENTS); nBrk = Math.min(nBrk, MAX_EVENTS);
        if (nAcc < NEED_EACH || nBrk < NEED_EACH) return;
        double[] m = new double[3];
        for (int k = 0; k < nAcc; k++) for (int i = 0; i < 3; i++) m[i] += acc[k][i];
        for (int k = 0; k < nBrk; k++) for (int i = 0; i < 3; i++) m[i] += brk[k][i];
        double nm = norm(m);
        double worst = 180;
        if (nm > 1e-9) {
            for (int i = 0; i < 3; i++) m[i] /= nm;
            worst = 0;
            for (int k = 0; k < nAcc; k++) worst = Math.max(worst, angleDeg(acc[k], m));
            for (int k = 0; k < nBrk; k++) worst = Math.max(worst, angleDeg(brk[k], m));
        }
        if (worst > SCATTER_DEG) {
            scatterRejects++; nAcc = nBrk = 0;
            reason = String.format(Locale.ROOT, "Streuung %.1f° > %.0f°, neu messen", worst, SCATTER_DEG);
            changed = true;
            return;
        }
        double[] r = normalize(cross(m, U)), f = normalize(cross(U, r));
        if (!basisOk(r, f, U)) { nAcc = nBrk = 0; reason = "Basis nicht orthonormal"; return; }
        System.arraycopy(r, 0, R, 0, 3); System.arraycopy(f, 0, F, 0, 3);
        state = CALIBRATED; reason = ""; okFlags = 0; contra = 0; changed = true;
        nAcc = nBrk = 0;
    }

    private void confirm(int flag) {
        if ((okFlags & flag) != 0) return;
        okFlags |= flag; changed = true;
    }

    private void contradiction(String why) {
        contra++; changed = true;
        reason = why;
        if (contra >= MAX_CONTRA) discard(why);
    }

    /** Vorwaertsbasis verwerfen (Ruhe b/U bleibt – sie wird nur einmal bestimmt); nach MAX_DISCARDS endgueltig. */
    private void discard(String why) {
        discards++;
        R[0] = R[1] = R[2] = F[0] = F[1] = F[2] = 0;
        okFlags = 0; contra = 0; nAcc = nBrk = 0; evN = tuN = 0; calmValid = turnRefValid = false; calm.clear();
        state = discards >= MAX_DISCARDS ? REJECTED : NEED_FORWARD;
        reason = why + (state == REJECTED ? " (endgueltig, neu einmessen)" : " – verworfen, neu messen");
        changed = true;
    }

    // ------------------------------------------------------------------ Speichern
    private static final String MAGIC = "k706tilt1";

    /** Basis, b, Sensoridentitaet, Einbaurevision und Pruefstand als eine Zeile (privat speichern). */
    String serialize(int mountRev) {
        StringBuilder s = new StringBuilder(MAGIC);
        s.append(';').append(mountRev).append(';').append(esc(id.name)).append(';').append(esc(id.vendor)).append(';').append(id.type)
                .append(';').append(id.version).append(';').append(remap == null ? "-" : vec(remap)).append(';').append(state)
                .append(';').append(vec(b)).append(';').append(vec(R)).append(';').append(vec(F)).append(';').append(vec(U))
                .append(';').append(okFlags).append(';').append(discards).append(';').append(esc(reason));
        return s.toString();
    }

    /** Gespeicherte Einmessung; null bei Formatfehler, anderer Sensoridentitaet, anderer Einbaurevision oder anderer Remap-Matrix. */
    static TiltCalib restore(String s, Ident id, int mountRev, double[] remap) {
        TiltCalib c = parse(s, mountRev, remap);
        return c != null && c.id.equals(id) ? c : null;
    }

    /**
     * Fuer den Gravity-Sensor: Android-Sensoren teilen dasselbe Geraeteachsensystem, daher gilt eine fertige Basis des
     * Beschleunigungssensors (gleiche Einbaurevision/Remap) auch fuer ihn. null ohne kalibrierte Basis.
     */
    static TiltCalib adopt(String s, Ident id, int mountRev, double[] remap) {
        TiltCalib src = parse(s, mountRev, remap);
        if (src == null || src.state != CALIBRATED) return null;
        TiltCalib c = fromBasis(id, remap, src.R, src.F, src.U, src.b);
        if (c == null) return null;
        c.okFlags = src.okFlags; c.adopted = true; c.forwardFromEvents = false;
        return c;
    }

    private static TiltCalib parse(String s, int mountRev, double[] remap) {
        if (s == null) return null;
        String[] a = s.split(";", -1);
        if (a.length != 15 || !MAGIC.equals(a[0])) return null;
        try {
            if (Integer.parseInt(a[1]) != mountRev) return null;
            Ident id = new Ident(unesc(a[2]), unesc(a[3]), Integer.parseInt(a[4]), Integer.parseInt(a[5]));
            double[] rm = "-".equals(a[6]) ? null : parseVec(a[6], 9);
            if ((rm == null) != (remap == null)) return null;
            if (rm != null) for (int i = 0; i < 9; i++) if (Math.abs(rm[i] - remap[i]) > 1e-9) return null;
            int st = Integer.parseInt(a[7]);
            double[] b = parseVec(a[8], 3), r = parseVec(a[9], 3), f = parseVec(a[10], 3), u = parseVec(a[11], 3);
            int ok = Integer.parseInt(a[12]), disc = Integer.parseInt(a[13]);
            TiltCalib c = new TiltCalib(id, remap);
            if (st == NEED_REST) return c;
            double nb = norm(b);
            if (nb < REST_MIN || nb > REST_MAX || Math.abs(norm(u) - 1) > 1e-6 || angleDeg(b, u) > 0.01) return null;
            System.arraycopy(b, 0, c.b, 0, 3); System.arraycopy(u, 0, c.U, 0, 3);
            c.discards = disc; c.reason = unesc(a[14]);
            if (st == CALIBRATED) {
                if (!basisOk(r, f, u)) return null;
                System.arraycopy(r, 0, c.R, 0, 3); System.arraycopy(f, 0, c.F, 0, 3);
                c.okFlags = ok & OK_ALL;
            } else if (st != NEED_FORWARD && st != REJECTED) return null;
            c.state = st;
            return c;
        } catch (RuntimeException e) { return null; }
    }

    private static String vec(double[] v) {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < v.length; i++) s.append(i == 0 ? "" : ",").append(v[i]);
        return s.toString();
    }
    private static double[] parseVec(String s, int n) {
        String[] a = s.split(",");
        if (a.length != n) throw new IllegalArgumentException("vec");
        double[] v = new double[n];
        for (int i = 0; i < n; i++) { v[i] = Double.parseDouble(a[i]); if (!finite(v[i])) throw new IllegalArgumentException("vec"); }
        return v;
    }
    static String esc(String s) {
        return s.replace("%", "%25").replace(";", "%3B").replace(",", "%2C").replace("\n", "%0A").replace("\r", "%0D");
    }
    static String unesc(String s) {
        return s.replace("%0D", "\r").replace("%0A", "\n").replace("%2C", ",").replace("%3B", ";").replace("%25", "%");
    }

    // ------------------------------------------------------------------ Vektoren (double[3])
    static double dot(double[] a, double[] b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static double[] cross(double[] a, double[] b) {
        return new double[]{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }
    static double norm(double[] a) { return Math.sqrt(dot(a, a)); }
    static double[] normalize(double[] a) {
        double n = norm(a);
        return n < 1e-12 ? new double[3] : new double[]{a[0] / n, a[1] / n, a[2] / n};
    }
    /** det([R,F,U]) mit R, F, U als Spalten = R . (F x U). */
    static double det(double[] r, double[] f, double[] u) { return dot(r, cross(f, u)); }
    static double angleDeg(double[] a, double[] b) {
        double na = norm(a), nb = norm(b);
        if (na < 1e-12 || nb < 1e-12) return 180;
        double c = dot(a, b) / (na * nb);
        return Math.toDegrees(Math.acos(Math.max(-1, Math.min(1, c))));
    }
    static boolean basisOk(double[] r, double[] f, double[] u) {
        if (r == null || f == null || u == null || r.length != 3 || f.length != 3 || u.length != 3) return false;
        if (!finite(r) || !finite(f) || !finite(u)) return false;
        final double e = 1e-6;
        return Math.abs(norm(r) - 1) < e && Math.abs(norm(f) - 1) < e && Math.abs(norm(u) - 1) < e
                && Math.abs(dot(r, f)) < e && Math.abs(dot(r, u)) < e && Math.abs(dot(f, u)) < e
                && Math.abs(det(r, f, u) - 1) < e;
    }
    static boolean finite(double v) { return !Double.isNaN(v) && !Double.isInfinite(v); }
    static boolean finite(double[] v) { for (double d : v) if (!finite(d)) return false; return true; }

    /** Gleitendes Fenster (Zeit + 3 Achsen) mit laufenden Summen. */
    static final class Acc {
        final long[] t; final double[] x, y, z; int head, n; double sx, sy, sz;
        Acc(int cap) { t = new long[cap]; x = new double[cap]; y = new double[cap]; z = new double[cap]; }
        void clear() { n = 0; head = 0; sx = sy = sz = 0; }
        void add(long tt, double a, double b, double c) {
            if (n == t.length) drop();
            int i = (head + n) % t.length;
            t[i] = tt; x[i] = a; y[i] = b; z[i] = c; sx += a; sy += b; sz += c; n++;
        }
        private void drop() { sx -= x[head]; sy -= y[head]; sz -= z[head]; head = (head + 1) % t.length; n--; if (n == 0) sx = sy = sz = 0; }
        void dropOlder(long tMin) { while (n > 0 && t[head] < tMin) drop(); }
        long first() { return t[head]; }
        long last() { return t[(head + n - 1) % t.length]; }
        void mean(double[] m) {
            // frisch summiert (Rundungsdrift der laufenden Summen vermeiden)
            double a = 0, b = 0, c = 0;
            for (int k = 0; k < n; k++) { int i = (head + k) % t.length; a += x[i]; b += y[i]; c += z[i]; }
            m[0] = a / n; m[1] = b / n; m[2] = c / n;
        }
        void std(double[] m, double[] sd) {
            double a = 0, b = 0, c = 0;
            for (int k = 0; k < n; k++) {
                int i = (head + k) % t.length;
                a += (x[i] - m[0]) * (x[i] - m[0]); b += (y[i] - m[1]) * (y[i] - m[1]); c += (z[i] - m[2]) * (z[i] - m[2]);
            }
            sd[0] = Math.sqrt(a / n); sd[1] = Math.sqrt(b / n); sd[2] = Math.sqrt(c / n);
        }
    }
}
