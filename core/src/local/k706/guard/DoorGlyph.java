package local.k706.guard;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;

/**
 * v2.9 Tuerstatus (Astra Rev. 2, DoorGlyph.h) fuer den Java-Ausweichpfad: 64 x 64-Symbol in der Kopfzeile bei (368, 10),
 * Draufsicht mit Tueren in der Wagenmitte. Nur Endlage (keine Bewegung), keine Detailansicht, keine Trefferflaeche.
 * Farben aus der Palette: text (Karosserie, text2 wenn nur unklar), bg (Scheiben, Fragezeichen), hint (offene Teile).
 */
final class DoorGlyph {
    private final Path car = new Path(), hoodSeam = new Path(), hatchSeam = new Path(), rearGlass = new Path();
    private final Path[] glass = new Path[6], mark = new Path[2], blade = new Path[6];
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);

    DoorGlyph() {
        for (int i = 0; i < 6; i++) { glass[i] = new Path(); blade[i] = new Path(); }
        mark[0] = new Path(); mark[1] = new Path();
        car.moveTo(32, 3); car.quadTo(42, 3, 44, 8); car.quadTo(46, 12, 46, 20); car.lineTo(46, 52); car.quadTo(46, 61, 39, 61);
        car.lineTo(25, 61); car.quadTo(18, 61, 18, 52); car.lineTo(18, 20); car.quadTo(18, 12, 20, 8); car.quadTo(22, 3, 32, 3); car.close();
        glass[0].moveTo(20.5f, 19); glass[0].quadTo(32, 15, 43.5f, 19); glass[0].lineTo(40, 27); glass[0].quadTo(32, 25, 24, 27); glass[0].close();
        glass[1].moveTo(24, 49); glass[1].quadTo(32, 50.5f, 40, 49); glass[1].lineTo(42, 55); glass[1].quadTo(32, 57, 22, 55); glass[1].close();
        poly(glass[2], 20, 24, 23.5f, 29, 23.5f, 36, 20, 36);
        poly(glass[3], 44, 24, 40.5f, 29, 40.5f, 36, 44, 36);
        poly(glass[4], 20, 38, 23.5f, 38, 23.5f, 46, 20, 50);
        poly(glass[5], 44, 38, 40.5f, 38, 40.5f, 46, 44, 50);
        Path m = mark[0];
        m.moveTo(27.5f, 35); m.quadTo(27.5f, 31, 32, 31); m.quadTo(36.5f, 31, 36.5f, 34.5f); m.quadTo(36.5f, 36.5f, 34, 38);
        m.quadTo(33.25f, 38.5f, 33.25f, 40); m.lineTo(30.5f, 40); m.quadTo(30.5f, 37.5f, 32, 36.5f); m.quadTo(33.5f, 35.5f, 33.5f, 34.5f);
        m.quadTo(33.5f, 33.5f, 32, 33.5f); m.quadTo(30.5f, 33.5f, 30.5f, 35); m.close();
        poly(mark[1], 30.5f, 41.5f, 33.5f, 41.5f, 33.5f, 44.5f, 30.5f, 44.5f);
        Path b = blade[0];
        b.moveTo(19, 25); b.lineTo(19, 30); b.lineTo(5.5f, 38); b.quadTo(4, 39, 3.5f, 37); b.lineTo(3, 33); b.quadTo(3, 31, 5, 30); b.close();
        b = blade[1];
        b.moveTo(45, 25); b.lineTo(45, 30); b.lineTo(58.5f, 38); b.quadTo(60, 39, 60.5f, 37); b.lineTo(61, 33); b.quadTo(61, 31, 59, 30); b.close();
        b = blade[2];
        b.moveTo(19, 38); b.lineTo(19, 43); b.lineTo(9, 51); b.quadTo(7, 52, 6, 50); b.lineTo(4, 46); b.quadTo(4, 45, 6, 44); b.close();
        b = blade[3];
        b.moveTo(45, 38); b.lineTo(45, 43); b.lineTo(55, 51); b.quadTo(57, 52, 58, 50); b.lineTo(60, 46); b.quadTo(60, 45, 58, 44); b.close();
        b = blade[4];
        b.moveTo(18, 48); b.lineTo(46, 48); b.lineTo(46, 52); b.quadTo(46, 61, 39, 61); b.lineTo(25, 61); b.quadTo(18, 61, 18, 52); b.close();
        b = blade[5];
        b.moveTo(32, 3); b.quadTo(42, 3, 44, 8); b.quadTo(45, 11, 45.75f, 16); b.lineTo(40, 14.5f); b.quadTo(32, 13, 24, 14.5f);
        b.lineTo(18.25f, 16); b.quadTo(19, 11, 20, 8); b.quadTo(22, 3, 32, 3); b.close();
        hoodSeam.moveTo(18, 14); hoodSeam.quadTo(32, 10, 46, 14); hoodSeam.lineTo(46, 18); hoodSeam.quadTo(32, 13, 18, 18); hoodSeam.close();
        poly(hatchSeam, 18, 46, 46, 46, 46, 49, 18, 49);
        rearGlass.moveTo(22, 51); rearGlass.lineTo(42, 51); rearGlass.lineTo(40, 56); rearGlass.quadTo(32, 57, 24, 56); rearGlass.close();
    }

    private static void poly(Path p, float... xy) {
        p.moveTo(xy[0], xy[1]);
        for (int i = 2; i < xy.length; i += 2) p.lineTo(xy[i], xy[i + 1]);
        p.close();
    }

    /** open = gueltige Bits, stale = zuvor offen und inzwischen unklar. Nichts offen und nichts unklar -> kein Symbol. */
    void draw(Canvas c, int text, int text2, int bg, int hint, int open, boolean stale) {
        open &= 63;
        if (open == 0 && !stale) return;
        c.save(); c.translate(368, 10);
        fill(c, car, open != 0 ? text : text2);
        for (Path g : glass) fill(c, g, bg);
        if (stale) for (Path q : mark) fill(c, q, bg);
        for (int i = 0; i < 4; i++) if ((open & (1 << i)) != 0) fill(c, blade[i], hint);
        if ((open & 16) != 0) { fill(c, hatchSeam, bg); fill(c, blade[4], hint); fill(c, rearGlass, bg); }
        if ((open & 32) != 0) { fill(c, hoodSeam, bg); fill(c, blade[5], hint); }
        c.restore();
    }

    private void fill(Canvas c, Path path, int color) { p.setColor(color); c.drawPath(path, p); }
}
