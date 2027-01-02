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

    /**
     * 2.22.3 Sensorfusion fuer Karte und 3D-Fenster: GPS des Radios und des Handys zaehlen zugleich; die Ortung gewichtet jede Meldung
     * nach ihrer Genauigkeit. Nur eine deutlich schlechtere Quelle bleibt weg, solange die andere liefert (bis 2.22.2 galt immer nur eine).
     * Fahrtenbuch, Tempolimit, Tempo und Spritkosten nutzen weiter nur das GPS des Radios. Ein Thread.
     */
    static final class Wahl {
        static final long STUMM_MS = 2_500, RADIO_GILT_MS = 600_000;
        /** Ab dreifachem Fehler (und ueber 12 m) hilft eine Quelle der anderen nicht mehr; zurueck ab zweifachem. */
        static final double WEG_AB = 3, WIEDER_AB = 2, GUT_M = 12;
        private final long[] at = new long[2]; private final double[] takt = {1000, 1000}, acc = {99, 99};
        private final boolean[] weg = new boolean[2]; private double rLat, rLon; private long rAt;

        private static double abstand(double lat1, double lon1, double lat2, double lon2) {
            return Math.hypot((lon2 - lon1) * Math.cos(Math.toRadians((lat1 + lat2) / 2)), lat2 - lat1) * 111_195.0;
        }
        private boolean liefert(int q, long now) { return at[q] != 0 && now - at[q] <= Math.max(STUMM_MS, 1.8 * takt[q]); }
        private void merke(int q, long t, float a) {
            if (at[q] != 0 && t > at[q]) takt[q] += (Math.min(10_000, t - at[q]) - takt[q]) * .3;
            at[q] = t; acc[q] = a >= 0 ? a : 30;
        }
        private boolean zaehlt(int q, long now) {
            weg[q] = liefert(1 - q, now) && acc[q] > GUT_M && acc[q] > acc[1 - q] * (weg[q] ? WIEDER_AB : WEG_AB);
            return !weg[q];
        }
        /** Zaehlt diese Meldung des Radios? */
        boolean radio(long t, double lat, double lon, float a, long now) {
            merke(0, t, a); if (a >= 0 && a <= 50) { rLat = lat; rLon = lon; rAt = t; }
            return zaehlt(0, now);
        }
        /** Zaehlt diese Meldung des Handys? Passt ihr Ort nicht zum letzten des Radios, gehoert sie nicht zu diesem Auto. */
        boolean handy(long t, double lat, double lon, float a, long now) {
            if (rAt != 0 && Math.abs(t - rAt) < RADIO_GILT_MS
                    && abstand(rLat, rLon, lat, lon) > 200 + Math.abs(t - rAt) / 1000.0 * 70) return false;
            merke(1, t, a); return zaehlt(1, now);
        }
        /** Liefert das Handy gerade brauchbare Orte? */
        boolean handyGilt(long now) { return !weg[1] && liefert(1, now); }
    }
}
