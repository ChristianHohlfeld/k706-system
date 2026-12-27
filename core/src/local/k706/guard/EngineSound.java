package local.k706.guard;

import android.content.Context;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.provider.Settings;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import java.util.Locale;

/**
 * Add-on (v2.4, standardmaessig AUS): Echtzeit-Spektralanalyse des Motorgeraeuschs.
 * 32 kHz, FFT 4096 (7,8 Hz Aufloesung), alle 64 ms. Sucht den staerksten tonalen Peak 500 Hz–12 kHz
 * (>= 15 dB ueber dem lokalen Median) und prueft, ob er drehzahlsynchron ist (Ordnung = f / (U/min / 60)
 * bleibt bei wechselnder Drehzahl konstant) -> Hinweis auf Riemen/Lager/Lichtmaschine.
 *
 * Aktivieren (erst wenn der Mikrofon-Abgleich fertig ist):
 *   adb shell pm grant local.k706.guard android.permission.RECORD_AUDIO
 *   adb shell settings put global k706_fft 1          (aus: settings put global k706_fft 0)
 * Pausiert automatisch bei Telefonat/Sprachverbindung und bei Zuendung aus. Aendert keine Mikrofon-Gains.
 */
final class EngineSound {
    static final int RATE = 32000, N = 4096, HOP = 2048;
    static volatile String state = "aus";
    static volatile String result = "";
    static volatile float lastFftUs = -1, peakHz = -1, order = -1;
    static volatile boolean synced;
    private static Thread t;

    static boolean enabled(Context c) {
        return "1".equals(Settings.Global.getString(c.getContentResolver(), "k706_fft"));
    }

    static synchronized void start(final Context c) {
        if (t != null) return;
        final Context app = c.getApplicationContext();
        t = new Thread(() -> {
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
            while (true) {
                try {
                    if (!enabled(app)) { state = "aus"; result = ""; SystemClock.sleep(5000); continue; }
                    if (busy(app)) { state = "pausiert (Telefonat/Zündung)"; SystemClock.sleep(3000); continue; }
                    run(app);
                } catch (Throwable e) {
                    state = "Fehler: " + e.getClass().getSimpleName();
                    Log.w("K706Fft", e);
                    SystemClock.sleep(10_000);
                }
            }
        }, "fft");
        t.setDaemon(true);
        t.start();
    }

    private static boolean busy(Context c) {
        AudioManager am = c.getSystemService(AudioManager.class);
        return (am != null && am.getMode() != AudioManager.MODE_NORMAL) || "false".equals(GuardService.prop("sys.qf.is.acc.on"));
    }

    @SuppressWarnings("MissingPermission")
    private static void run(Context c) {
        int min = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        AudioRecord rec = new AudioRecord(MediaRecorder.AudioSource.MIC, RATE, AudioFormat.CHANNEL_IN_MONO,
                AudioFormat.ENCODING_PCM_16BIT, Math.max(min, N * 4));
        if (rec.getState() != AudioRecord.STATE_INITIALIZED) { rec.release(); state = "Mikrofon nicht verfügbar"; SystemClock.sleep(10_000); return; }
        Fft f = new Fft(N);
        short[] buf = new short[N];
        float[] p = new float[N / 2], tmp = new float[101];
        float[] nOut = new float[2];
        float[] hOrder = new float[16], hRpm = new float[16];
        int hn = 0;
        rec.startRecording();
        state = "läuft";
        try {
            int filled = 0;
            long checked = 0;
            while (true) {
                // v2.5.15: Schalter/Telefonat/Zuendung hoechstens einmal je Sekunde pruefen (vorher Settings- und
                // AudioManager-Abfrage bei jedem Lesevorgang, also mehrmals je FFT-Fenster)
                long now = SystemClock.elapsedRealtime();
                if (now - checked >= 1000) { if (!enabled(c) || busy(c)) break; checked = now; }
                int r = rec.read(buf, filled, N - filled);
                if (r <= 0) { state = "Mikrofon liefert nichts"; break; }
                filled += r;
                if (filled < N) continue;
                long a = System.nanoTime();
                int best = -1;
                float bestProm = 0;
                if (Native.fft) {
                    // v2.6: FFT + Peaksuche in libk706 (gleiche Fensterung/Prominenz wie unten)
                    best = Native.fftPeak(buf, RATE, nOut);
                    bestProm = nOut[0];
                } else {
                    f.power(buf, 0, p);
                    // staerkster tonaler Peak 500 Hz..12 kHz, Prominenz gegen lokalen Median (+-50 Bins)
                    int lo = 500 * N / RATE, hi = 12000 * N / RATE;
                    for (int i = lo; i < hi; i++) {
                        if (p[i] < p[i - 1] || p[i] < p[i + 1]) continue;
                        float prom = (float) (10 * Math.log10((p[i] + 1e-9f) / (median(p, i, tmp) + 1e-9f)));
                        if (prom > bestProm) { bestProm = prom; best = i; }
                    }
                }
                lastFftUs = (System.nanoTime() - a) / 1000f;
                float rpm = Car.g2() ? Car.rpm : -1;
                if (best > 0 && bestProm >= 15) {
                    peakHz = best * (float) RATE / N;
                    order = rpm > 400 ? peakHz / (rpm / 60f) : -1;
                    if (order > 0) { hOrder[hn % 16] = order; hRpm[hn % 16] = rpm; hn++; }
                    synced = isSynced(hOrder, hRpm, Math.min(hn, 16));
                    result = String.format(Locale.GERMANY, "Ton %.1f kHz%s%s", peakHz / 1000,
                            order > 0 ? String.format(Locale.GERMANY, " · %.1f. Ordnung", order) : "",
                            synced ? " · drehzahlsynchron" : "");
                } else { peakHz = -1; order = -1; result = "Motorgeräusch unauffällig"; }
                System.arraycopy(buf, HOP, buf, 0, N - HOP);   // 50 % Ueberlappung
                filled = N - HOP;
            }
        } finally {
            rec.stop();
            rec.release();
        }
    }

    /** Ordnung stabil (+-3 %) bei Drehzahlspanne >= 10 % -> drehzahlsynchron. */
    private static boolean isSynced(float[] o, float[] rpm, int n) {
        if (n < 8) return false;
        float omin = Float.MAX_VALUE, omax = 0, rmin = Float.MAX_VALUE, rmax = 0;
        for (int i = 0; i < n; i++) {
            omin = Math.min(omin, o[i]); omax = Math.max(omax, o[i]);
            rmin = Math.min(rmin, rpm[i]); rmax = Math.max(rmax, rpm[i]);
        }
        return (omax - omin) / omax < 0.03f && (rmax - rmin) / rmax >= 0.10f;
    }

    private static float median(float[] p, int c, float[] tmp) {
        int a = Math.max(1, c - 50), b = Math.min(p.length - 1, c + 50), n = b - a;
        System.arraycopy(p, a, tmp, 0, n);
        return select(tmp, n, n / 2);       // v2.5.15: Auswahl statt Vollsortierung (gleiches Ergebnis, ~3x weniger Arbeit)
    }

    /** k-kleinstes Element von a[0..n) (Hoare-Auswahl, veraendert a). Entspricht sort(a, 0, n)[k]. */
    static float select(float[] a, int n, int k) {
        int lo = 0, hi = n - 1;
        while (lo < hi) {
            float pv = a[(lo + hi) >>> 1];
            int i = lo, j = hi;
            while (i <= j) {
                while (a[i] < pv) i++;
                while (a[j] > pv) j--;
                if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
            }
            if (k <= j) hi = j; else if (k >= i) lo = i; else return a[k];
        }
        return a[k];
    }
}
