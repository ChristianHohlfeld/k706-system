package local.k706.guard;

/**
 * v2.6.1 (Astra-Blocker 1): Waechter gegen einen schwarzen Startbildschirm ohne Prozessabsturz.
 *
 * Der native Renderer meldet seinen Zustand (RS_READY / RS_FAILED mit Grund) und die Zahl der erfolgreich
 * praesentierten Bilder auf dem aktuellen Fenster. GlDashView ruft step() regelmaessig auf:
 *   - RS_FAILED (EGL-/GL-Fehler, Swap-Fehler, Surface-Abbau unbestaetigt) -> sofort FALLBACK,
 *   - sichtbar mit gueltiger Surface, aber kein praesentiertes Bild binnen FIRST_FRAME_MS -> FALLBACK,
 *   - erstes Bild praesentiert -> OK (glpending-Markierung entfernt).
 * Bei FALLBACK hat Native.renderFallback den Renderer bereits gesperrt und die Daten auf Java umgestellt; die
 * Huelle tauscht danach nur noch die Ansicht gegen den Canvas-Renderer.
 * Rein Java ohne Android-Abhaengigkeit, damit die Host-Tests genau diesen Code pruefen.
 */
final class RenderWatch {
    static final long FIRST_FRAME_MS = 4000;
    static final int WAIT = 0, OK = 1, FALLBACK = 2;

    private long armedAt = -1;
    private boolean fellBack;
    private final long[] st = new long[2];
    String why = "";

    /** Reiner Entscheid (ohne Nebenwirkungen). state/winFrames vom Renderer, now in ms. */
    int decide(long now, boolean visibleSurface, long state, long winFrames, String nativeWhy) {
        if (state == Native.RS_FAILED) { why = nativeWhy == null || nativeWhy.isEmpty() ? "GL-Fehler" : nativeWhy; return FALLBACK; }
        if (!visibleSurface) { armedAt = -1; return winFrames > 0 ? OK : WAIT; }
        if (winFrames > 0) { armedAt = -1; return OK; }
        if (armedAt < 0) armedAt = now;
        if (now - armedAt >= FIRST_FRAME_MS) { why = "kein Bild nach " + (now - armedAt) + " ms bei sichtbarer Surface"; return FALLBACK; }
        return WAIT;
    }

    /** true, solange auf das erste Bild der sichtbaren Surface gewartet wird (dann haeufig pruefen). */
    boolean waiting() { return armedAt >= 0; }

    /** Zustand abfragen, entscheiden und die Markierungen/Sperren pflegen. */
    int step(long now, boolean visibleSurface) {
        if (fellBack) return FALLBACK;
        if (!Native.active) return OK;                 // schon Canvas/Java
        String nw = Native.renderState(st);
        int r = decide(now, visibleSurface, st[0], st[1], nw);
        if (r == WAIT && visibleSurface) Native.renderPending();
        else if (r == OK && st[1] > 0) Native.renderConfirmed();
        else if (r == FALLBACK) { fellBack = true; Native.renderFallback(why); }
        return r;
    }
}
