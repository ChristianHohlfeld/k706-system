package local.k706.guard;

/**
 * 2.21.1 Standortquelle: Der echte GPS-Empfaenger zaehlt zuerst, jede andere Quelle (Netz, Fused, Werks-Anbieter) nur als
 * Rueckfall fuer die Anzeige von Karte und 3D-Welt. Reine Rechnung ohne Android (Test: core/test/StandortTest.java).
 */
final class Standort {
    /** Solange der GPS-Empfaenger liefert (letzter Fix juenger als das), zaehlt keine andere Quelle. */
    static final long GPS_VORRANG_MS = 10_000;
    /** Abstand der Neuanmeldung ohne frischen Fix: mit Satelliten 15 s (wie bisher), ohne 30 s (bis 2.21.0: nie). */
    static final long KICK_MS = 15_000, KICK_OHNE_SAT_MS = 30_000;
    /** Ein zuletzt bekannter GPS-Standort zaehlt gegen andere Quellen wie zehn Minuten juenger. */
    static final long GPS_BONUS_MS = 600_000;

    private Standort() {}

    /** Fix einer anderen Quelle anzeigen? Nur ohne frischen GPS-Fix. lastGps = Empfangszeit des letzten GPS-Fixes, 0 = nie. */
    static boolean rueckfall(long now, long lastGps) { return lastGps == 0 || now - lastGps > GPS_VORRANG_MS; }

    /** Messzeit eines Fixes in ms (elapsedRealtime): ohne Angabe die Empfangszeit, nie in der Zukunft. */
    static long zeit(long nanos, long now) { return nanos > 0 ? Math.min(nanos / 1_000_000L, now) : now; }

    /** Auftrag neu anmelden? Ohne frischen Fix immer wieder, auch wenn (noch) keine Satelliten gemeldet sind. */
    static boolean neuAnmelden(boolean fixFrisch, int satsUsed, long now, long lastKick) {
        return !fixFrisch && now - lastKick >= (satsUsed >= 4 ? KICK_MS : KICK_OHNE_SAT_MS);
    }

    /**
     * Vor der Neuanmeldung abmelden? Mit Satelliten immer (wie bisher). Ohne nur jede vierte Neuanmeldung (alle 2 min):
     * dazwischen bleibt der Empfaenger bei der Suche ungestoert. nr = laufende Nummer der Neuanmeldung ab 1.
     */
    static boolean erstAbmelden(int satsUsed, int nr) { return satsUsed >= 4 || nr % 4 == 0; }

    /** Ist der zuletzt bekannte Standort a (Messzeit, GPS?) besser als b? GPS vor anderen Quellen, sonst der juengere. */
    static boolean besser(long atA, boolean gpsA, long atB, boolean gpsB) {
        return atA + (gpsA ? GPS_BONUS_MS : 0) > atB + (gpsB ? GPS_BONUS_MS : 0);
    }
}
