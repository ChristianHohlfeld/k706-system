package local.k706.guard;

import android.os.SystemClock;

/**
 * Echtzeit-Darstellung wie Entity-Interpolation in einem Netzwerkspiel (v2.5.1).
 *
 * Je Signal: aus den letzten echten Messungen wird die momentane Dynamik geschaetzt (Steigung per
 * gewichteter Regression, gedaempft und physikalisch begrenzt). Zwischen zwei Messungen laeuft der
 * Wert entlang dieser Schaetzung weiter (Extrapolation hoechstens eine Messperiode, danach Halten).
 * Kommt eine neue Messung, springt nichts: der Versatz zwischen sichtbarem Wert und neuem Modell
 * klingt exponentiell ab (tau <= 70 ms, bei schnellen Quellen kuerzer). Kein Ueberschwingen ueber den
 * Messbereich der letzten Proben hinaus; Luecke > 3 s -> ungueltig, Neustart ohne Uebergang.
 *
 * Schreiben: Car-Thread (sample). Lesen: UI-Thread (at). Zeitbasis elapsedRealtime (ms).
 */
final class Live {
    static final Track rpm = new Track(0, 9000, 6000f / 1000f, 0.85f);      // max. 6.000 U/min pro s
    static final Track speed = new Track(0, 300, 40f / 1000f, 0.85f);       // max. 40 km/h pro s (Vollbremsung)

    static final class Track {
        private final float lo, hi, maxSlope, damp;
        private final long[] ts = new long[6];
        private final float[] vs = new float[6];
        private int n;
        private long lastT = 0, offT;
        private float lastV, slope, offset, period = 1000f, tau = 70f;
        private float rangeLo, rangeHi;

        Track(float lo, float hi, float maxSlopePerMs, float damp) {
            this.lo = lo; this.hi = hi; this.maxSlope = maxSlopePerMs; this.damp = damp;
        }

        synchronized void sample(long t, float v) {
            long now = SystemClock.elapsedRealtime();
            boolean restart = lastT == 0 || t - lastT > 3_000 || t <= lastT;
            float vis = restart ? v : model(now) + decayed(now);
            if (restart) n = 0;
            else period = period * 0.8f + 0.2f * Math.min(2_000, t - lastT);
            // Ringpuffer der letzten Proben (aelteste zuerst)
            if (n == ts.length) { System.arraycopy(ts, 1, ts, 0, n - 1); System.arraycopy(vs, 1, vs, 0, n - 1); n--; }
            ts[n] = t; vs[n] = v; n++;
            lastT = t; lastV = v;
            slope = restart ? 0 : estimateSlope();
            // Plausibler Bereich: letzte Proben, erweitert um die Schaetzung fuer eine Periode
            rangeLo = v; rangeHi = v;
            for (int i = 0; i < n; i++) { rangeLo = Math.min(rangeLo, vs[i]); rangeHi = Math.max(rangeHi, vs[i]); }
            float reach = Math.abs(slope) * horizon();
            rangeLo -= reach; rangeHi += reach;
            tau = Math.max(25f, Math.min(70f, 0.35f * period));
            offset = restart ? 0 : vis - model(now);
            offT = now;
        }

        /** Gewichtete lineare Regression ueber Proben im Fenster ~3 Perioden (juengere staerker). */
        private float estimateSlope() {
            long win = (long) Math.max(400, Math.min(1_500, 3 * period));
            double sw = 0, st = 0, sv = 0, stt = 0, stv = 0;
            long t0 = ts[n - 1];
            int used = 0;
            for (int i = 0; i < n; i++) {
                long age = t0 - ts[i];
                if (age > win) continue;
                double w = 1.0 / (1.0 + age / (double) period);
                double x = -age;
                sw += w; st += w * x; sv += w * vs[i]; stt += w * x * x; stv += w * x * vs[i];
                used++;
            }
            if (used < 2) return 0;
            double den = sw * stt - st * st;
            if (Math.abs(den) < 1e-9) return 0;
            float s = (float) ((sw * stv - st * sv) / den) * damp;
            return Math.max(-maxSlope, Math.min(maxSlope, s));
        }

        private float horizon() { return Math.min(period, 500f); }

        private float model(long now) {
            float dt = Math.min(Math.max(0, now - lastT), horizon());
            return lastV + slope * dt;
        }

        private float decayed(long now) {
            if (offset == 0) return 0;
            return offset * (float) Math.exp(-(now - offT) / tau);
        }

        /** Sichtbarer Wert zum Zeitpunkt now; NaN = keine gueltige Messung (> 3 s). */
        synchronized float at(long now) {
            if (lastT == 0 || now - lastT > Car.SHOW_1HZ) return Float.NaN;
            float m = model(now);
            m = Math.max(rangeLo, Math.min(rangeHi, m));
            float v = m + decayed(now);
            return Math.max(lo, Math.min(hi, v));
        }

        /** true, solange sich der sichtbare Wert noch bewegt (sonst kein Neuzeichnen noetig). */
        synchronized boolean moving(long now) {
            if (lastT == 0 || now - lastT > Car.SHOW_1HZ) return false;
            boolean extrap = slope != 0 && now - lastT < horizon();
            boolean corr = Math.abs(decayed(now)) > 0.05f;
            return extrap || corr;
        }

        /**
         * v2.5.15: Betrag der sichtbaren Aenderungsrate (Einheiten je ms) zum Zeitpunkt now – Steigung waehrend der
         * Extrapolation plus abklingende Korrektur. Fuer den bewegungsabhaengigen Bildtakt (FramePacer).
         */
        synchronized float rate(long now) {
            if (lastT == 0 || now - lastT > Car.SHOW_1HZ) return 0;
            float r = now - lastT < horizon() ? Math.abs(slope) : 0;
            if (offset != 0) r += Math.abs(decayed(now)) / tau;
            return r;
        }

        synchronized float slopePerS() { return slope * 1000f; }
        synchronized float periodMs() { return period; }
    }
}
