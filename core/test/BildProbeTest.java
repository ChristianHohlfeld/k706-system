package local.k706.guard;

/** 2.22.9: Bildprobe gegen ein schwarzes Cockpit. */
public class BildProbeTest {
    static int checks, fails;
    static void ok(boolean c, String what) { checks++; if (!c) fails++; System.out.println((c ? "  ok   " : "  FAIL ") + what); }
    public static void main(String[] a) {
        int[] px = new int[BildProbe.W * BildProbe.H]; java.util.Arrays.fill(px, 0xFF000000);
        ok(BildProbe.schwarz(px) && BildProbe.schwarz(new int[px.length]), "leeres Bild ist schwarz");
        px[700] = 0xFF202020; ok(!BildProbe.schwarz(px), "ein heller Punkt genuegt");
        BildProbe p = new BildProbe(); p.neu();
        ok(p.laeuft() && p.urteil(false) == BildProbe.GUT && !p.laeuft(), "gutes Bild: fertig");
        p.neu(); ok(p.urteil(true) == BildProbe.NOCHMAL && p.urteil(false) == BildProbe.GUT, "einmal schwarz, dann gut: nichts tun");
        p.neu(); p.urteil(true); ok(p.urteil(true) == BildProbe.NEU && p.laeuft(), "zweimal schwarz: Surface neu");
        ok(p.urteil(true) == BildProbe.NOCHMAL && p.urteil(true) == BildProbe.AUFGEBEN && !p.laeuft(), "danach wieder zweimal schwarz: Canvas");
        p.neu(); p.urteil(true); ok(p.urteil(true) == BildProbe.NEU, "naechste Rueckkehr beginnt von vorn");
        System.out.println(fails == 0 ? "BildProbeTest OK — " + checks + " checks" : "BildProbeTest FEHLER: " + fails);
        if (fails != 0) System.exit(1);
    }
}
