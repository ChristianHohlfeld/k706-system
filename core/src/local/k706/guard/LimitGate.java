package local.k706.guard;

/**
 * v2.5.12 Tempolimit-Warnfilter nach Astras Referenzlogik (K706LimitCheck). Reines Java ohne Android-
 * Abhaengigkeit, damit er auf mag direkt getestet werden kann (core/test/LimitGateTest.java).
 *
 * Regeln: ein echter, frischer Messwert (nie die Animation), v = Math.round(kmh). Warnung nur bei v > L.
 * Bei v <= L, ungueltigem Tempo, unbrauchbarem Limit oder Kontextwechsel sofort komplett aus.
 * +1 braucht eine zweite echte Messung >= 300 ms nach Beginn der Ueberschreitung; ab +2 sofort.
 * Alle Zeiten in ms derselben monotonen Uhr (SystemClock.elapsedRealtime).
 */
final class LimitGate {
    static final int NONE = 0, CAN = 1, GPS = 2;
    static final int MISSING = Integer.MIN_VALUE;

    /** Unveraenderliche Ausgabe. Eine Instanz steuert Bogen, Zahl und Schild gemeinsam. */
    static final class Frame {
        static final Frame EMPTY = new Frame(MISSING, -1, false);
        final int speed, limit, excess;
        final boolean warning;

        Frame(int speed, int limit, boolean active) {
            this.speed = speed;
            this.limit = limit;
            this.warning = active && speed != MISSING && limit > 0 && speed > limit;
            this.excess = warning ? speed - limit : 0;
        }

        Frame withoutWarning() { return warning ? new Frame(speed, limit, false) : this; }
    }

    static final class Gate {
        private int source = NONE, limit = -1;
        private long generation = -1, first = -1, last = -1, expires = -1;
        private boolean active;

        private void reset() {
            first = last = expires = -1;
            active = false;
        }

        /** Ablauf der aktuellen Messung (fuer die Neubewertung ohne Callback); -1 = keine. */
        synchronized long expires() { return expires; }

        /**
         * kmh: aktuellster akzeptierter Messwert (nie Animation). sampleAt: Originalzeit der Messung,
         * Wiederholungen tragen dieselbe Zeit. ttl: Gueltigkeit der Quelle. L: intern bestaetigtes Limit,
         * usable: getrennte Kartenpruefung. generation wechselt bei Streckenbruch/Neustart.
         */
        synchronized Frame eval(long now, int src, float kmh, long sampleAt, long ttl,
                                int L, boolean usable, long generation) {
            boolean valid = (src == CAN || src == GPS) && !Float.isNaN(kmh) && !Float.isInfinite(kmh)
                    && kmh >= 0 && kmh <= 300 && sampleAt > 0 && sampleAt <= now
                    && ttl > 0 && now - sampleAt < ttl;
            int v = valid ? Math.round(kmh) : MISSING;
            if (src != source || L != limit || this.generation != generation
                    || now >= expires || sampleAt < last) {
                reset();
            }
            source = src;
            limit = L;
            this.generation = generation;
            if (!valid || !usable || L < 1 || L > 250 || v <= L) {
                reset();
                return new Frame(v, L, false);
            }
            if (sampleAt > last) {
                if (first < 0) first = now;
                if (v >= L + 2 || sampleAt - first >= 300) active = true;
                last = sampleAt;
                expires = sampleAt + ttl;
            }
            return new Frame(v, L, active);
        }
    }

    /**
     * Letzter Filter nach eindeutiger Strassenzuordnung: Stuetze juenger als 3 s UND weniger als 75 m
     * seit der letzten eindeutigen Stuetze, Index ok, Strecke zusammenhaengend, kein Widerspruch.
     */
    static final long TRUST_MS = 3_000;
    static final double TRUST_M = 75;

    static boolean usable(long now, long trustedAt, double meters,
                          boolean indexOk, boolean continuous, boolean conflict) {
        return indexOk && continuous && !conflict && trustedAt > 0 && now >= trustedAt
                && now - trustedAt < TRUST_MS && meters >= 0 && meters < TRUST_M;
    }

    /** CAN-Frist: 2,5 x typische Messperiode, begrenzt auf 500-1500 ms. */
    static long canTtl(float periodMs) {
        if (!(periodMs > 0)) return 1_500;
        return Math.max(500, Math.min(1_500, Math.round(2.5f * periodMs)));
    }

    static final long GPS_TTL = 1_500;

    private LimitGate() {}
}
