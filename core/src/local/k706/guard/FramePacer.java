package local.k706.guard;

/**
 * v2.5.15 (Chris: "flüssige Animationen, aber keine Überhitzung"): Bildtakt nach sichtbarer Bewegung.
 *
 * Vorher lief das Cockpit waehrend der Fahrt praktisch dauerhaft mit vollem Displaytakt, weil die
 * Live-Interpolation fast immer eine (oft winzige) Steigung hat. Jetzt bestimmt die tatsaechliche
 * Bewegung auf dem Bildschirm den Takt: Bewegt sich nichts um mindestens einen halben Pixel bzw. eine
 * Ziffernstufe je Bild, wird erst nach 2 bis 4 Displaytakten neu gezeichnet (60 -> 30/20/15 Bilder/s).
 * Schnelle Bewegung (Beschleunigen, Bremsen, Zeiger) bleibt am vollen Displaytakt – die Schrittweite je
 * Bild ist dadurch immer <= 0,5 px, also optisch gleich weich. Rein rechnerisch, ohne Android (Hosttest).
 */
final class FramePacer {
    /** Displaytakt des K706 (60 Hz). */
    static final float FRAME_MS = 1000f / 60f;
    /** Groesste sichtbare Schrittweite je Bild, die als "weich" gilt. */
    static final float STEP_PX = 0.5f;
    /** Hoechstens jedes 4. Displaybild auslassen (>= 15 Bilder/s solange sich etwas bewegt). */
    static final int MAX_FRAMES = 4;

    private FramePacer() {}

    /**
     * @param pxPerMs    schnellste kontinuierliche Bewegung auf dem Bildschirm (logische Pixel je ms)
     * @param stepsPerMs schnellster diskreter Wechsel (z. B. Ziffernstufen je ms)
     * @return 0 = naechstes Bild am Displaytakt, sonst Verzoegerung in ms (knapp vor dem n-ten Displaytakt)
     */
    static long delay(float pxPerMs, float stepsPerMs) {
        float q = Math.max(pxPerMs > 0 ? pxPerMs / STEP_PX : 0f, stepsPerMs > 0 ? stepsPerMs : 0f);   // NaN -> 0
        int frames;
        if (q <= 0f) frames = MAX_FRAMES;
        else {
            float f = 1f / (q * FRAME_MS);
            if (f < 2f) return 0;
            frames = f >= MAX_FRAMES ? MAX_FRAMES : (int) f;
        }
        return Math.round(frames * FRAME_MS - FRAME_MS / 2f);
    }
}
