package local.k706.guard;

import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;

/**
 * Flat VW badge redrawn for a 48 px K706 status bar icon.
 * Use one instance per renderer. The Canvas must already be in 1280 x 720 coordinates.
 * Example: private final VwEmblem emblem = new VwEmblem();
 *          emblem.draw(canvas, night, 1f);
 */
public final class VwEmblem {
    private final Path badge = createPath();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

    public VwEmblem() {
        paint.setStyle(Paint.Style.FILL);
    }

    private static Path createPath() {
        Path p = new Path();
        p.setFillType(Path.FillType.WINDING);
        p.addCircle(50f, 50f, 50f, Path.Direction.CW);
        p.addCircle(50f, 50f, 45.25f, Path.Direction.CCW);
        // V, with a flat base one device pixel above the centre.
        p.moveTo(27.6f, 8.8f);
        p.lineTo(34.62f, 5.72f);
        p.lineTo(49.56f, 39.37f);
        p.quadTo(50f, 40.37f, 50.44f, 39.37f);
        p.lineTo(65.38f, 5.72f);
        p.lineTo(72.4f, 8.8f);
        p.lineTo(55.35f, 47.19f);
        p.quadTo(55.025f, 47.916667f, 54.23f, 47.916667f);
        p.lineTo(45.77f, 47.916667f);
        p.quadTo(44.975f, 47.916667f, 44.65f, 47.19f);
        p.close();
        // W, lower tips clear of the inner ring.
        p.moveTo(6.74f, 32.1f);
        p.lineTo(11.2f, 23.55f);
        p.lineTo(35.2f, 72.02f);
        p.quadTo(35.68f, 73f, 36.12f, 72f);
        p.lineTo(44.65f, 52.81f);
        p.quadTo(44.975f, 52.083333f, 45.77f, 52.083333f);
        p.lineTo(54.23f, 52.083333f);
        p.quadTo(55.025f, 52.083333f, 55.35f, 52.81f);
        p.lineTo(63.88f, 72f);
        p.quadTo(64.32f, 73f, 64.8f, 72.02f);
        p.lineTo(88.8f, 23.55f);
        p.lineTo(93.26f, 32.1f);
        p.lineTo(65.77f, 87.7f);
        p.cubicTo(65.14f, 88.98f, 63.52f, 88.98f, 62.94f, 87.68f);
        p.lineTo(50.44f, 60.08f);
        p.quadTo(50f, 59.08f, 49.56f, 60.08f);
        p.lineTo(37.06f, 87.68f);
        p.cubicTo(36.48f, 88.98f, 34.86f, 88.98f, 34.23f, 87.7f);
        p.close();
        return p;
    }

    /**
     * K706-Integration (v2.5.12): dasselbe Emblem an beliebiger Stelle, z. B. die Vorschau im Theme-Editor.
     * size = Kantenlaenge in px (Viewbox 100), alpha in [0,1], rgb ohne Alphakanal.
     */
    public void draw(Canvas canvas, float cx, float cy, float size, int rgb, float alpha) {
        if (!(alpha > 0f)) return;
        paint.setColor(0xFF000000 | rgb);
        paint.setAlpha(Math.round(255 * Math.min(1f, alpha)));
        int count = canvas.save();
        try {
            canvas.translate(cx - size / 2f, cy - size / 2f);
            canvas.scale(size / 100f, size / 100f);
            canvas.drawPath(badge, paint);
        } finally {
            canvas.restoreToCount(count);
        }
    }

    /** visibility is in [0,1]. Zero hides the entire badge during an overlay. */
    public void draw(Canvas canvas, boolean night, float visibility) {
        if (!(visibility > 0f)) return;
        paint.setColor(night ? 0xFFF6F8F9 : 0xFF142025);
        paint.setAlpha(Math.round((night ? 204 : 179) * Math.min(1f, visibility)));
        int count = canvas.save();
        try {
            canvas.translate(616f, 18f);
            canvas.scale(0.48f, 0.48f);
            canvas.drawPath(badge, paint);
        } finally {
            canvas.restoreToCount(count);
        }
    }
}
