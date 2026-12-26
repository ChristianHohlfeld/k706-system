package local.k706.guard;

/** Radix-2-FFT (in place, float, vorberechnete Twiddles + Hann-Fenster). Keine Allokation pro Aufruf. */
final class Fft {
    final int n;
    private final float[] cos, sin, win;
    private final int[] rev;
    final float[] re, im;

    Fft(int n) {
        if (Integer.bitCount(n) != 1) throw new IllegalArgumentException("n muss 2^k sein");
        this.n = n;
        cos = new float[n / 2]; sin = new float[n / 2]; win = new float[n]; rev = new int[n];
        re = new float[n]; im = new float[n];
        for (int i = 0; i < n / 2; i++) { cos[i] = (float) Math.cos(-2 * Math.PI * i / n); sin[i] = (float) Math.sin(-2 * Math.PI * i / n); }
        for (int i = 0; i < n; i++) win[i] = (float) (0.5 - 0.5 * Math.cos(2 * Math.PI * i / (n - 1)));
        int bits = Integer.numberOfTrailingZeros(n);
        for (int i = 0; i < n; i++) rev[i] = Integer.reverse(i) >>> (32 - bits);
    }

    /** Fenstert x (Laenge n) und berechnet |X|^2 in mag[0..n/2). */
    void power(short[] x, int off, float[] mag) {
        for (int i = 0; i < n; i++) { int j = rev[i]; re[j] = x[off + i] * win[i]; im[j] = 0; }
        transform();
        for (int i = 0; i < n / 2; i++) mag[i] = re[i] * re[i] + im[i] * im[i];
    }

    void transform() {
        for (int size = 2; size <= n; size <<= 1) {
            int half = size >> 1, step = n / size;
            for (int i = 0; i < n; i += size) {
                for (int j = 0, k = 0; j < half; j++, k += step) {
                    int a = i + j, b = a + half;
                    float tr = re[b] * cos[k] - im[b] * sin[k], ti = re[b] * sin[k] + im[b] * cos[k];
                    re[b] = re[a] - tr; im[b] = im[a] - ti;
                    re[a] += tr; im[a] += ti;
                }
            }
        }
    }

    /** Mikro-Benchmark ohne Mikrofon (synthetischer Ton): Median/p95 in Mikrosekunden. */
    static String bench(int n, int runs) {
        Fft f = new Fft(n);
        short[] x = new short[n];
        float[] m = new float[n / 2];
        for (int i = 0; i < n; i++) x[i] = (short) (8000 * Math.sin(2 * Math.PI * 3200 * i / 32000.0) + 300 * Math.sin(i * 0.37));
        for (int i = 0; i < 50; i++) f.power(x, 0, m);          // JIT aufwaermen
        long[] t = new long[runs];
        for (int i = 0; i < runs; i++) { long a = System.nanoTime(); f.power(x, 0, m); t[i] = System.nanoTime() - a; }
        java.util.Arrays.sort(t);
        int peak = 0;
        for (int i = 1; i < n / 2; i++) if (m[i] > m[peak]) peak = i;
        return String.format(java.util.Locale.ROOT, "{\"n\":%d,\"runs\":%d,\"medianUs\":%.1f,\"p95Us\":%.1f,\"maxUs\":%.1f,\"peakHz\":%.1f}",
                n, runs, t[runs / 2] / 1e3, t[(int) (runs * 0.95)] / 1e3, t[runs - 1] / 1e3, peak * 32000.0 / n);
    }
}
