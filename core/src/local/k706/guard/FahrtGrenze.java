package local.k706.guard;

/**
 * v2.12 Wann eine Fahrtenbuch-Fahrt beginnt und endet – reine Logik ohne Android (Host-Test FahrtGrenzeTest).
 *
 * Entscheidung (Chris: "Das entscheidet Claude"): Eine Fahrt laeuft von MOTOR AN bis MOTOR AUS.
 *  - Beginn: erste CAN-Messung 0x41/02 bei eingeschaltetem Kombi, in der der Motor laeuft (Drehzahl >= 400 U/min) oder das
 *    Auto rollt (>= 3 km/h). Zuendung an ohne Motor (Radio hoeren, Tueren, Gurte) ist keine Fahrt.
 *  - Ende: Zeitpunkt, an dem der Motor ausging. Erkannt, sobald
 *      a) das Kombi 5 s aus ist (Zuendung aus) -> Ende = Motor-Stillstand davor, sonst Kombi-aus-Zeitpunkt,
 *      b) Motor steht und Auto steht 3 min lang bei eingeschalteter Zuendung -> Ende = Beginn des Stillstands
 *         (Start-Stopp an der Ampel, Abwuergen und Neustart bleiben dieselbe Fahrt),
 *      c) 60 s keine CAN-Daten -> Ende = Motor-Stillstand davor, sonst letzte Messung.
 *  - GPS startet und beendet keine Fahrt (Drift im Stand, sieht den Motor nicht); es wird mitgeschrieben und liefert
 *    Start- und Zielposition der Zusammenfassung.
 *
 * Fortsetzen: Eine begonnene Fahrt wird regelmaessig gesichert (Fahrdaten, Datei offen.json). Endet der Prozess (Selbst-
 * Update, Absturz, Neustart), setzt der naechste Prozess dieselbe Fahrt fort, wenn der Motor innerhalb von RESUME_MS
 * wieder laeuft und dazwischen weder die Zuendung aus war noch der Motor 3 min stand. Sonst wird die Fahrt mit dem
 * gesicherten Stand abgeschlossen. Die Pruefung dafuer steht in decide().
 */
final class FahrtGrenze {
    static final float RPM_LAUF = 400f, KMH_ROLLT = 3f;          // Motor an / Auto rollt
    static final float RPM_STEHT = 250f, KMH_STEHT = 1f;         // Motor aus und Stand (Hysterese dazwischen)
    static final long AUS_MS = 5_000, STEHT_MS = 180_000, STALE_MS = 60_000, RESUME_MS = 300_000;

    static final String ZUENDUNG_AUS = "Zuendung aus", MOTOR_AUS = "Motor aus", KEINE_DATEN = "keine CAN-Daten";

    /** elapsedRealtime-Zeitpunkte; 0 = nicht gesetzt. */
    long offSince, stopSince, lastData;
    boolean running;
    /** Nach end(): Zeitpunkt, an dem die Fahrt endete (Motor aus). */
    long endAt;

    void reset() { offSince = stopSince = lastData = endAt = 0; running = false; }

    /** Messung bei eingeschaltetem Kombi. @return true, wenn der Motor laeuft oder das Auto rollt. */
    boolean sample(long t, float kmh, float rpm) {
        offSince = 0;
        lastData = t;
        if (rpm >= RPM_LAUF || kmh >= KMH_ROLLT) { running = true; stopSince = 0; }
        else if (rpm < RPM_STEHT && kmh < KMH_STEHT) { if (stopSince == 0) stopSince = t; running = false; }
        return running;
    }

    /** Messung mit Kombi-Platzhaltern (Elektronik/Zuendung aus): zaehlt als Daten, Motor gilt als aus. */
    void kombiOff(long t) {
        lastData = t;
        if (offSince == 0) offSince = t;
        if (stopSince == 0) stopSince = t;
        running = false;
    }

    /** Endgrund, wenn die laufende Fahrt jetzt endet, sonst null. endAt = Motor-aus-Zeitpunkt. */
    String end(long now) {
        String why = null; long at = 0;
        if (offSince != 0 && now - offSince >= AUS_MS) { why = ZUENDUNG_AUS; at = offSince; }
        else if (lastData != 0 && now - lastData >= STALE_MS) { why = KEINE_DATEN; at = lastData; }
        else if (stopSince != 0 && now - stopSince >= STEHT_MS) { why = MOTOR_AUS; at = stopSince; }
        if (why == null) return null;
        endAt = stopSince != 0 && stopSince < at ? stopSince : at;
        return why;
    }

    // ------------------------------------------------------------------ Fortsetzen nach Prozessende
    static final int WARTEN = 0, FORTSETZEN = 1, ABSCHLIESSEN = 2;

    /**
     * Zeit (ms) seit der Sicherung. Gleicher Bootvorgang (elapsedRealtime laeuft weiter und passt zur Wanduhr) -> monotone
     * Uhr, sonst Wanduhr. -1 = unbestimmbar (Uhr zurueckgesprungen).
     */
    static long gap(long savedUptime, long savedWall, long nowUptime, long nowWall) {
        long dw = nowWall - savedWall;
        if (savedUptime > 0 && nowUptime >= savedUptime) {
            long de = nowUptime - savedUptime;
            if (Math.abs(de - dw) < 30_000) return de;
        }
        return dw >= 0 ? dw : -1;
    }

    /**
     * Entscheidung fuer eine gesicherte, offene Fahrt im neuen Prozess.
     * @param gap        Zeit seit der Sicherung (gap()), -1 unbestimmbar
     * @param stoppedFor Motor stand bei der Sicherung schon so lange (ms), -1 = lief
     * @param offFor     Kombi im neuen Prozess durchgehend aus seit (ms), -1 = nicht aus
     * @param running    neue Messung: Motor laeuft oder Auto rollt
     */
    static int decide(long gap, long stoppedFor, long offFor, boolean running) {
        if (gap < 0 || gap > RESUME_MS) return ABSCHLIESSEN;
        if (stoppedFor >= 0 && stoppedFor + gap >= STEHT_MS) return ABSCHLIESSEN;
        if (offFor >= AUS_MS) return ABSCHLIESSEN;
        return running ? FORTSETZEN : WARTEN;
    }

    /** Grund, mit dem eine nicht fortgesetzte Fahrt abgeschlossen wird. */
    static String closeReason(long gap, long stoppedFor, long offFor) {
        if (offFor >= AUS_MS) return ZUENDUNG_AUS + " (nach Unterbrechung)";
        if (stoppedFor >= 0) return MOTOR_AUS + " (nach Unterbrechung)";
        return "unterbrochen, nicht fortgesetzt";
    }
}
