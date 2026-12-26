package local.k706.guard;

/** Hosttest (nur core/test, nicht im APK): SVG-Pfadleser der Cockpit-Icons, echte Boegen, alle Iconpfade. */
public final class SvgPathTest {
    private static int n;
    private static void test(boolean ok, String what) {
        ++n;
        if (!ok) throw new AssertionError("case " + n + ": " + what);
    }

    /** Sammelt Endpunkte und Kurvenmitten (t = 0.5) zur Pruefung. */
    static final class Rec implements SvgPath.Sink {
        final java.util.List<float[]> pts = new java.util.ArrayList<>(), mids = new java.util.ArrayList<>();
        int moves, lines, cubics, quads, closes;
        float cx, cy;
        public void moveTo(float x, float y) { moves++; pts.add(new float[]{x, y}); cx = x; cy = y; }
        public void lineTo(float x, float y) { lines++; pts.add(new float[]{x, y}); cx = x; cy = y; }
        public void quadTo(float x1, float y1, float x, float y) { quads++; pts.add(new float[]{x, y}); cx = x; cy = y; }
        public void cubicTo(float x1, float y1, float x2, float y2, float x, float y) {
            cubics++;
            mids.add(new float[]{.125f * cx + .375f * x1 + .375f * x2 + .125f * x, .125f * cy + .375f * y1 + .375f * y2 + .125f * y});
            pts.add(new float[]{x, y}); cx = x; cy = y;
        }
        public void close() { closes++; }
    }

    static Rec parse(String d) { Rec r = new Rec(); SvgPath.parse(d, r); return r; }

    static void onCircle(Rec r, float cx, float cy, float rad, float tol, String what) {
        for (float[] p : r.mids) test(Math.abs(Math.hypot(p[0] - cx, p[1] - cy) - rad) < tol, what + " mid " + p[0] + "," + p[1]);
    }

    public static void main(String[] a) {
        // Vollkreis aus zwei 180-Grad-Boegen (Globus), Radius 9.3 um (12, 12)
        Rec g = parse("M21.3 12 A9.3 9.3 0 1 1 2.7 12A9.3 9.3 0 1 1 21.3 12Z");
        test(g.cubics >= 4 && g.cubics <= 6 && g.closes == 1, "globe arcs -> 4..6 cubics (<= 90 Grad je Segment)");
        onCircle(g, 12, 12, 9.3f, 0.01f, "globe");
        float[] last = g.pts.get(g.pts.size() - 1);
        test(Math.abs(last[0] - 21.3f) < 1e-4 && Math.abs(last[1] - 12) < 1e-4, "globe closes at start");
        // Buegel des Schlosses: A4 4 0 0 1 16 7 von (8, 7) -> obere Haelfte um (12, 7)
        Rec l = parse("M8 10V7A4 4 0 0 1 16 7V10");
        onCircle(l, 12, 7, 4, 0.01f, "lock");
        for (float[] p : l.mids) test(p[1] <= 7.001f, "lock arc bulges upwards");
        // Kleiner Bogen mit sweep 0 (Tankstutzen): A1.9 1.9 0 0 0 21 17.5 von (17.2, 17.5) -> Mittelpunkt (19.1, 17.5), unten
        Rec t = parse("M17.2 17.5A1.9 1.9 0 0 0 21 17.5");
        onCircle(t, 19.1f, 17.5f, 1.9f, 0.01f, "tank");
        for (float[] p : t.mids) test(p[1] >= 17.5f, "tank arc below");
        // Zu kleiner Radius wird nach SVG-Regel vergroessert (Halbkreis)
        Rec s = parse("M0 0A1 1 0 0 1 10 0");
        onCircle(s, 5, 0, 5, 0.01f, "scaled radius");
        // Implizite Wiederholung, relative Befehle, H/V, S/T, Exponenten und kompakte Zahlen
        Rec r = parse("M2 16L7 11 12 14 20.5 5.5");
        test(r.moves == 1 && r.lines == 3, "implicit lineTo");
        Rec q = parse("m1 1l2 0h3v4H0V0z");
        float[] e = q.pts.get(q.pts.size() - 1);
        test(q.lines == 5 && e[0] == 0 && e[1] == 0, "relative + H/V");
        Rec m = parse("M1 1 3 4");
        test(m.moves == 1 && m.lines == 1, "implicit lineTo after moveTo");
        Rec c = parse("M0 0C1 1 2 1 3 0S5 -1 6 0Q7 1 8 0T10 0");
        test(c.cubics == 2 && c.quads == 2, "S/T");
        Rec d = parse("M.6 10.1-.5-1e1");
        test(d.pts.get(1)[0] == -.5f && d.pts.get(1)[1] == -10f, "compact numbers");
        boolean thrown = false;
        try { parse("X1 2"); } catch (IllegalArgumentException ex) { thrown = true; }
        test(thrown, "bad command rejected");
        // Alle Iconpfade: parsebar, im 24er-System (Strichzugabe), kein NaN
        int icons = 0;
        for (String src : CockpitIcons.SRC) {
            if (src == null) continue;
            Rec ic = parse(src);
            for (float[] p : ic.pts) test(!Float.isNaN(p[0]) && p[0] >= -1 && p[0] <= 25 && p[1] >= -1 && p[1] <= 25, "icon bounds " + src);
            for (float[] p : ic.mids) test(p[0] >= -1 && p[0] <= 25 && p[1] >= -1 && p[1] <= 25, "icon curve bounds " + src);
            icons++;
        }
        test(icons == 13, "13 icon paths");
        for (String src : new String[]{CockpitIcons.CLUB_MASK, CockpitIcons.AMETHYST_RIM_L, CockpitIcons.AMETHYST_RIM_R, CockpitIcons.AMETHYST_WAVE,
                CockpitIcons.AMETHYST_NEEDLE, CockpitIcons.CLUB_FRAME_L, CockpitIcons.CLUB_FRAME_R, CockpitIcons.VIDEO_PLAY}) {
            Rec ic = parse(src);
            test(ic.pts.size() >= 2, "shape " + src);
        }
        // Modus-Icon (Vollkreis aus 180-Grad-Boegen, Radius 9)
        onCircle(parse(CockpitIcons.SRC[CockpitIcons.MODE]), 12, 12, 9, 0.01f, "mode");
        onCircle(parse("M4 18.5 A10 10 0 1 1 20 18.5"), 12, 12.5f, 10, 0.02f, "rpm gauge");
        System.out.println("SvgPathTest OK — " + n + " checks");
    }
}
