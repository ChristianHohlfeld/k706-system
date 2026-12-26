package local.k706.guard;

/** v2.5.15: Hosttest fuer den bewegungsabhaengigen Bildtakt (bash core/test/run.sh). */
public final class FramePacerTest {
    private static int fails;

    private static void check(String name, boolean ok) {
        if (!ok) { fails++; System.out.println("FEHLER " + name); }
    }

    public static void main(String[] a) {
        float f = FramePacer.FRAME_MS;
        // schnelle Bewegung: >= 0,5 px je Bild -> voller Displaytakt
        check("schnell px", FramePacer.delay(0.5f / f, 0) == 0);
        check("sehr schnell", FramePacer.delay(10f, 0) == 0);
        check("Ziffern schnell", FramePacer.delay(0, 1f / f) == 0);
        // Beschleunigen 10 km/h/s bei ~7 px je km/h = 0,07 px/ms -> 1,2 px je Bild -> voller Takt
        check("Beschleunigung", FramePacer.delay(10f / 1000f * 7f, 0) == 0);
        // langsame Drift: 1 km/h/s -> 0,007 px/ms -> 0,12 px je Bild -> 4 Bilder (15 Bilder/s)
        long d = FramePacer.delay(1f / 1000f * 7f, 0);
        check("Drift 4 Bilder " + d, d == Math.round(4 * f - f / 2));
        // Grenze zwischen 2 und 3 Bildern
        long d2 = FramePacer.delay(0.5f / (2.5f * f), 0);
        check("2 Bilder " + d2, d2 == Math.round(2 * f - f / 2));
        long d3 = FramePacer.delay(0.5f / (3.2f * f), 0);
        check("3 Bilder " + d3, d3 == Math.round(3 * f - f / 2));
        // keine messbare Rate (0, NaN, negativ) -> laengster erlaubter Abstand, nie 0 und nie > 4 Bilder
        long z = FramePacer.delay(0, 0), n = FramePacer.delay(Float.NaN, Float.NaN), neg = FramePacer.delay(-1, -1);
        check("null", z == Math.round(4 * f - f / 2));
        check("NaN", n == z);
        check("negativ", neg == z);
        // monoton: mehr Bewegung -> nie laengerer Abstand; Abstand immer < 4 Displaytakte (>= 15 Bilder/s)
        long prev = Long.MAX_VALUE;
        for (int i = 0; i <= 2000; i++) {
            long x = FramePacer.delay(i * 0.00005f, 0);
            check("monoton " + i, x <= prev);
            check("Obergrenze " + i, x < 4 * f);
            prev = x;
        }
        // das schnellere Signal gewinnt
        check("max", FramePacer.delay(0.0001f, 1f) == 0);
        if (fails > 0) { System.out.println("FramePacerTest: " + fails + " Fehler"); System.exit(1); }
        System.out.println("FramePacerTest: alle Pruefungen bestanden");
    }
}
