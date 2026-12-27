package local.k706.guard;

import android.os.SystemClock;

/**
 * v2.5.12 Tempowarnung: fuehrt CAN- und GPS-Messungen seriell zusammen, bewertet sie mit LimitGate gegen das
 * bestaetigte Kartenlimit und veroeffentlicht EINEN unveraenderlichen Zustand fuer das naechste Bild.
 * Nur Anzeige: kein Ton, keine Sperre, keine Regelung. CAN bleibt read-only (nur gelesene Werte).
 *
 * Schreiben: Car-/GPS-Callbacks (synchronisiert). Lesen: UI-Thread genau einmal je Bild ueber current(now).
 * Das Rendering schreibt hier nichts fort; ein abgelaufener Zustand wird beim Lesen nur maskiert.
 */
final class LimitWarn {

    /** Ein Bildzustand: Warnung + neutrales Schild aus demselben Durchlauf. */
    static final class State {
        static final State EMPTY = new State(LimitGate.Frame.EMPTY, -1, false, false, -1, LimitGate.NONE, "–");
        final LimitGate.Frame frame;
        final int sign;               // bestaetigtes Kartenlimit fuer das neutrale Schild, -1 = keins
        final boolean signHeld, zone; // Schild gehalten (aktuell nicht frisch gestuetzt) / Zone
        final long until;             // Warnung gilt hoechstens bis hier (elapsedRealtime), -1 = keine
        final int source;
        final String why;

        State(LimitGate.Frame frame, int sign, boolean signHeld, boolean zone, long until, int source, String why) {
            this.frame = frame; this.sign = sign; this.signHeld = signHeld; this.zone = zone;
            this.until = until; this.source = source; this.why = why;
        }
    }

    private static volatile State state = State.EMPTY;
    private static final LimitGate.Gate gate = new LimitGate.Gate();

    // letzte echte Messungen je Quelle (unter dem Klassen-Lock)
    private static long canT, gpsT;
    private static float canV = -1, gpsV = -1, canPeriod = 1_000;
    private static boolean gpsOk;
    private static long lastDistT; private static float lastDistV = -1;

    /** Car-Thread: akzeptierter CAN-Wert 0x41/02 (nach Plausibilitaetspruefung), t = elapsedRealtime. */
    static synchronized void onCan(long t, float kmh) {
        if (canT > 0 && t > canT && t - canT <= 2_000) canPeriod = canPeriod * 0.8f + 0.2f * (t - canT);
        canT = t; canV = kmh;
        evaluate(SystemClock.elapsedRealtime());
    }

    /**
     * GPS-Callback nach SpeedLimit.onFix: Geschwindigkeit nur mit Positionsgenauigkeit <= 25 m und, falls
     * gemeldet, Geschwindigkeitsgenauigkeit <= 2 m/s. Wird nur genutzt, wenn CAN ausfaellt.
     */
    static synchronized void onGps(long fixT, float kmh, float acc, float speedAcc) {
        if (fixT > gpsT) {
            gpsT = fixT; gpsV = kmh;
            gpsOk = kmh >= 0 && acc >= 0 && acc <= 25 && (speedAcc < 0 || speedAcc <= 2f);
        }
        evaluate(SystemClock.elapsedRealtime());
    }

    private static void evaluate(long now) {
        long canTtl = LimitGate.canTtl(canPeriod);
        int src; float v; long at, ttl;
        if (canT > 0 && canV >= 0 && now - canT < canTtl) { src = LimitGate.CAN; v = canV; at = canT; ttl = canTtl; }
        else if (gpsOk && gpsT > 0 && now - gpsT < LimitGate.GPS_TTL) { src = LimitGate.GPS; v = gpsV; at = gpsT; ttl = LimitGate.GPS_TTL; }
        else { src = LimitGate.NONE; v = Float.NaN; at = 0; ttl = 0; }
        // Strecke seit der letzten Stuetze aus frischen Messungen (auch ohne GPS-Callback)
        if (src != LimitGate.NONE && at > lastDistT) {
            SpeedLimit.onSpeed(lastDistT, lastDistV, at, v);
            lastDistT = at; lastDistV = v;
        } else if (src == LimitGate.NONE) { lastDistT = 0; lastDistV = -1; }
        SpeedLimit.Snap s = SpeedLimit.snap(now);
        long gen = ((long) Car.session << 32) ^ s.generation;
        LimitGate.Frame f = gate.eval(now, src, v, at, ttl, s.limit, s.usable, gen);
        long until = f.warning ? Math.min(gate.expires(), s.usableUntil) : -1;
        state = new State(f, s.sign, s.held, s.zone, until, src, s.why);
    }

    // ---------------------------------------------------------------- v2.6: nativer Kern
    private static final long[] sl = new long[4];
    private static final float[] sf = new float[2];
    private static final int[] ni = new int[8];
    private static final long[] nl = new long[1];

    /**
     * Nativer Pfad (Car-Thread, nach CAN 0x41/02 bzw. GPS-Fix): Quellenwahl und Bewertung laufen in libk706,
     * die Kartenzuordnung bleibt hier (SpeedLimit). Gleiche Reihenfolge wie evaluate(): Quelle waehlen,
     * Strecke an SpeedLimit, Schnappschuss, LimitGate.
     */
    static synchronized void nativeEvaluate() {
        long now = SystemClock.elapsedRealtime();
        int src = Native.limitSelect(now, sl, sf);
        if (sl[3] != 0) SpeedLimit.onSpeed(sl[2], sf[1], sl[0], sf[0]);
        SpeedLimit.Snap s = SpeedLimit.snap(now);
        Native.limitEvaluate(now, src, sf[0], sl[0], sl[1], s.limit, s.sign, s.usable, s.held, s.zone, s.generation, s.usableUntil, s.why, Car.session);
    }

    /** UI-Thread: genau einmal je Bild lesen. Abgelaufene Warnung (Datenstopp) ist sofort aus. */
    static State current(long now) {
        if (Native.active) {
            synchronized (ni) {
                String why = Native.limitState(now, ni, nl);
                LimitGate.Frame f = new LimitGate.Frame(ni[0], ni[1], ni[3] != 0);
                return new State(f, ni[4], ni[5] != 0, ni[6] != 0, nl[0], ni[7], why);
            }
        }
        State s = state;
        if (s.frame.warning && now >= s.until)
            return new State(s.frame.withoutWarning(), s.sign, true, s.zone, -1, s.source, "Frist abgelaufen");
        return s;
    }

    /** Diagnose: Messperiode CAN und daraus abgeleitete Frist. */
    static synchronized String describe(long now) {
        if (Native.active) return Native.limitDescribe(now);
        State s = current(now);
        String src = s.source == LimitGate.CAN ? "CAN" : s.source == LimitGate.GPS ? "GPS" : "keine";
        LimitGate.Frame f = s.frame;
        return "Warnung " + (f.warning ? "an +" + f.excess : "aus") + " · Quelle " + src
                + (f.speed == LimitGate.MISSING ? "" : " " + f.speed + " km/h")
                + " · Limit " + (f.limit > 0 ? f.limit : "–") + " · Freigabe " + s.why
                + " · CAN-Frist " + LimitGate.canTtl(canPeriod) + " ms";
    }

    private LimitWarn() {}
}
