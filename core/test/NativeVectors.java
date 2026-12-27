package local.k706.guard;

import java.util.Random;

/**
 * v2.6: Referenzvektoren aus den Java-Klassen (FramePacer, LimitGate) fuer den nativen Paritaetstest
 * (core/native/test/unit.cpp). Ausgabe zeilenweise auf stdout, deterministisch (fester Seed).
 */
public class NativeVectors {
    public static void main(String[] a) {
        StringBuilder o = new StringBuilder();
        float[] px = {Float.NaN, -1f, 0f, 1e-5f, 0.001f, 0.004f, 0.0075f, 0.01f, 0.0149f, 0.015f, 0.02f, 0.029f, 0.03f, 0.05f, 0.1f, 1f, 100f};
        for (float p : px) for (float s : px) o.append("P ").append(Float.floatToIntBits(p)).append(' ').append(Float.floatToIntBits(s)).append(' ').append(FramePacer.delay(p, s)).append('\n');
        Random r = new Random(42);
        for (int k = 0; k < 200; k++) {
            LimitGate.Gate g = new LimitGate.Gate();
            long now = 1000 + r.nextInt(100000);
            long sampleAt = now - 50;
            int L = new int[]{30, 50, 80, 100, 130}[r.nextInt(5)];
            long gen = 1;
            int src = 1 + r.nextInt(2);
            o.append("G\n");
            for (int i = 0; i < 60; i++) {
                now += 20 + r.nextInt(150);
                if (r.nextInt(4) != 0) sampleAt = now - r.nextInt(60);           // manchmal Wiederholung
                if (r.nextInt(40) == 0) gen++;
                if (r.nextInt(50) == 0) src = 3 - src;
                if (r.nextInt(60) == 0) L = L + 10;
                float kmh = r.nextInt(30) == 0 ? Float.NaN : L - 3 + r.nextFloat() * 8;
                long ttl = r.nextInt(25) == 0 ? 100 : 500 + r.nextInt(1000);
                boolean usable = r.nextInt(30) != 0;
                LimitGate.Frame f = g.eval(now, src, kmh, sampleAt, ttl, L, usable, gen);
                o.append("E ").append(now).append(' ').append(src).append(' ').append(Float.floatToIntBits(kmh)).append(' ').append(sampleAt).append(' ')
                 .append(ttl).append(' ').append(L).append(' ').append(usable ? 1 : 0).append(' ').append(gen).append(' ')
                 .append(f.speed).append(' ').append(f.limit).append(' ').append(f.excess).append(' ').append(f.warning ? 1 : 0).append(' ').append(g.expires()).append('\n');
            }
        }
        for (int k = 0; k < 50; k++) { float p = k == 0 ? Float.NaN : r.nextFloat() * 900 - 100; o.append("T ").append(Float.floatToIntBits(p)).append(' ').append(LimitGate.canTtl(p)).append('\n'); }
        System.out.print(o);
    }
}
