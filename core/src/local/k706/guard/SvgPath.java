package local.k706.guard;

/**
 * v2.5.13: kleiner SVG-Pfadleser fuer die festen Iconpfade der Cockpit-Designs (Astra, Anhang B).
 * Keine Android-Abhaengigkeit (Hosttest in core/test). Wird nur beim Profilaufbau benutzt, nie pro Bild.
 * Unterstuetzt M L H V C S Q T A Z (absolut und relativ) inklusive impliziter Wiederholung.
 * SVG-Boegen werden exakt in Mittelpunktform umgerechnet und als kubische Bezier-Segmente (<= 90 Grad) ausgegeben.
 */
final class SvgPath {
    interface Sink {
        void moveTo(float x, float y);
        void lineTo(float x, float y);
        void quadTo(float x1, float y1, float x, float y);
        void cubicTo(float x1, float y1, float x2, float y2, float x, float y);
        void close();
    }

    private final String s;
    private int i;

    private SvgPath(String s) { this.s = s; }

    static void parse(String d, Sink out) {
        new SvgPath(d).run(out);
    }

    private void run(Sink o) {
        float cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0;   // aktueller Punkt, Startpunkt, letzter Kontrollpunkt
        char cmd = 0, prev = 0;
        while (true) {
            skip();
            if (i >= s.length()) break;
            char ch = s.charAt(i);
            if (Character.isLetter(ch)) { cmd = ch; i++; }
            else if (cmd == 0) throw new IllegalArgumentException("path must start with a command");
            else if (cmd == 'M') cmd = 'L';
            else if (cmd == 'm') cmd = 'l';
            boolean rel = Character.isLowerCase(cmd);
            float ox = rel ? cx : 0, oy = rel ? cy : 0;
            switch (Character.toUpperCase(cmd)) {
                case 'M': cx = ox + num(); cy = oy + num(); sx = cx; sy = cy; o.moveTo(cx, cy); lcx = cx; lcy = cy; break;
                case 'L': cx = ox + num(); cy = oy + num(); o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
                case 'H': cx = ox + num(); o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
                case 'V': cy = oy + num(); o.lineTo(cx, cy); lcx = cx; lcy = cy; break;
                case 'C': {
                    float x1 = ox + num(), y1 = oy + num(), x2 = ox + num(), y2 = oy + num();
                    cx = ox + num(); cy = oy + num();
                    o.cubicTo(x1, y1, x2, y2, cx, cy); lcx = x2; lcy = y2; break;
                }
                case 'S': {
                    boolean c = "CcSs".indexOf(prev) >= 0;
                    float x1 = c ? 2 * cx - lcx : cx, y1 = c ? 2 * cy - lcy : cy;
                    float x2 = ox + num(), y2 = oy + num();
                    cx = ox + num(); cy = oy + num();
                    o.cubicTo(x1, y1, x2, y2, cx, cy); lcx = x2; lcy = y2; break;
                }
                case 'Q': {
                    float x1 = ox + num(), y1 = oy + num();
                    cx = ox + num(); cy = oy + num();
                    o.quadTo(x1, y1, cx, cy); lcx = x1; lcy = y1; break;
                }
                case 'T': {
                    boolean q = "QqTt".indexOf(prev) >= 0;
                    float x1 = q ? 2 * cx - lcx : cx, y1 = q ? 2 * cy - lcy : cy;
                    cx = ox + num(); cy = oy + num();
                    o.quadTo(x1, y1, cx, cy); lcx = x1; lcy = y1; break;
                }
                case 'A': {
                    float rx = num(), ry = num(), rot = num();
                    boolean large = flag(), sweep = flag();
                    float x = ox + num(), y = oy + num();
                    arc(o, cx, cy, rx, ry, rot, large, sweep, x, y);
                    cx = x; cy = y; lcx = cx; lcy = cy; break;
                }
                case 'Z': o.close(); cx = sx; cy = sy; lcx = cx; lcy = cy; break;
                default: throw new IllegalArgumentException("unsupported command " + cmd);
            }
            prev = cmd;
        }
    }

    private void skip() {
        while (i < s.length()) {
            char c = s.charAt(i);
            if (c == ' ' || c == ',' || c == '\n' || c == '\t' || c == '\r') i++; else break;
        }
    }

    private boolean flag() {
        skip();
        if (i >= s.length()) throw new IllegalArgumentException("flag expected");
        char c = s.charAt(i++);
        if (c != '0' && c != '1') throw new IllegalArgumentException("bad flag " + c);
        return c == '1';
    }

    private float num() {
        skip();
        int st = i;
        if (i < s.length() && (s.charAt(i) == '-' || s.charAt(i) == '+')) i++;
        boolean dot = false, digits = false;
        while (i < s.length()) {
            char c = s.charAt(i);
            if (c >= '0' && c <= '9') { digits = true; i++; }
            else if (c == '.' && !dot) { dot = true; i++; }
            else break;
        }
        if (i < s.length() && (s.charAt(i) == 'e' || s.charAt(i) == 'E')) {
            i++;
            if (i < s.length() && (s.charAt(i) == '-' || s.charAt(i) == '+')) i++;
            while (i < s.length() && Character.isDigit(s.charAt(i))) i++;
        }
        if (!digits) throw new IllegalArgumentException("number expected at " + st + " in " + s);
        return Float.parseFloat(s.substring(st, i));
    }

    /** SVG 1.1 Anhang F.6.5/F.6.6: Endpunkt- in Mittelpunktparameter, dann kubische Segmente. */
    static void arc(Sink o, float x1, float y1, float rx, float ry, float rotDeg, boolean large, boolean sweep, float x2, float y2) {
        if (x1 == x2 && y1 == y2) return;
        if (rx == 0 || ry == 0) { o.lineTo(x2, y2); return; }
        double phi = Math.toRadians(rotDeg), cos = Math.cos(phi), sin = Math.sin(phi);
        double ax = Math.abs(rx), ay = Math.abs(ry);
        double dx = (x1 - x2) / 2.0, dy = (y1 - y2) / 2.0;
        double xp = cos * dx + sin * dy, yp = -sin * dx + cos * dy;
        double lam = xp * xp / (ax * ax) + yp * yp / (ay * ay);
        if (lam > 1) { double r = Math.sqrt(lam); ax *= r; ay *= r; }
        double num = ax * ax * ay * ay - ax * ax * yp * yp - ay * ay * xp * xp;
        double den = ax * ax * yp * yp + ay * ay * xp * xp;
        double co = den == 0 ? 0 : Math.sqrt(Math.max(0, num / den));
        if (large == sweep) co = -co;
        double cxp = co * ax * yp / ay, cyp = -co * ay * xp / ax;
        double ccx = cos * cxp - sin * cyp + (x1 + x2) / 2.0, ccy = sin * cxp + cos * cyp + (y1 + y2) / 2.0;
        double t1 = angle(1, 0, (xp - cxp) / ax, (yp - cyp) / ay);
        double dt = angle((xp - cxp) / ax, (yp - cyp) / ay, (-xp - cxp) / ax, (-yp - cyp) / ay);
        if (!sweep && dt > 0) dt -= 2 * Math.PI; else if (sweep && dt < 0) dt += 2 * Math.PI;
        int n = (int) Math.ceil(Math.abs(dt) / (Math.PI / 2) - 1e-9);
        if (n < 1) n = 1;
        double step = dt / n, k = 4.0 / 3.0 * Math.tan(step / 4);
        double a = t1;
        for (int j = 0; j < n; j++) {
            double b = a + step;
            double ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b);
            // Einheitskreis -> Ellipse -> Drehung -> Mittelpunkt
            double p1x = ca - k * sa, p1y = sa + k * ca, p2x = cb + k * sb, p2y = sb - k * cb;
            float[] q = new float[6];
            map(q, 0, p1x, p1y, ax, ay, cos, sin, ccx, ccy);
            map(q, 2, p2x, p2y, ax, ay, cos, sin, ccx, ccy);
            if (j == n - 1) { q[4] = x2; q[5] = y2; } else map(q, 4, cb, sb, ax, ay, cos, sin, ccx, ccy);
            o.cubicTo(q[0], q[1], q[2], q[3], q[4], q[5]);
            a = b;
        }
    }

    private static void map(float[] q, int o, double ux, double uy, double ax, double ay, double cos, double sin, double cx, double cy) {
        double x = ux * ax, y = uy * ay;
        q[o] = (float) (cos * x - sin * y + cx);
        q[o + 1] = (float) (sin * x + cos * y + cy);
    }

    private static double angle(double ux, double uy, double vx, double vy) {
        double d = Math.atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        return d;
    }
}
