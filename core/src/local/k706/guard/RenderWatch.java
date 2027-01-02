package local.k706.guard;

/**
 * v2.6.1 (Astra-Blocker 1): Waechter gegen einen schwarzen Startbildschirm ohne Prozessabsturz.
 * v2.6.2 (Astra-Blocker B): zusaetzlich Waechter gegen ein eingefrorenes Cockpit nach dem ersten Bild.
 *
 * Der native Renderer meldet seinen Zustand (RS_READY / RS_FAILED mit Grund), die Zahl der erfolgreich
 * praesentierten Bilder auf dem aktuellen Fenster und das Alter der aeltesten ausstehenden Aktualisierung bzw. des
 * laufenden Bildes (stallMs, waechst auch, wenn der Render-Thread im Treiber haengt). GlDashView ruft step()
 * regelmaessig auf:
 *   - RS_FAILED (EGL-/GL-Fehler, Swap-Fehler, FBO-Fehler, Surface-Abbau unbestaetigt) -> sofort FALLBACK,
 *   - sichtbar mit gueltiger Surface, aber kein praesentiertes Bild binnen FIRST_FRAME_MS -> FALLBACK,
 *   - erstes Bild praesentiert -> OK (glpending-Markierung entfernt),
 *   - danach: sichtbar, eine Aktualisierung (Messwert, Eingabe, Statuswechsel) bzw. das laufende Bild steht seit
 *     STALL_MS aus und der Bildzaehler ist seit der letzten Pruefung nicht weitergelaufen -> FALLBACK (sonst bliebe
 *     z. B. eine veraltete Geschwindigkeit stehen).
 * Verborgen bzw. ohne Surface wird nichts beurteilt und der Waechter zurueckgesetzt (keine Fehlsperre beim
 * Wiederanzeigen, v2.6.2).
 * Bei FALLBACK hat Native.renderFallback den Renderer bereits gesperrt und die Daten auf Java umgestellt; die
 * Huelle tauscht danach nur noch die Ansicht gegen den Canvas-Renderer.
 * Rein Java ohne Android-Abhaengigkeit, damit die Host-Tests genau diesen Code pruefen.
 */
final class RenderWatch {
    static final long FIRST_FRAME_MS = 4000;
    /** Laengster Stillstand bei sichtbarem Cockpit und ausstehender Aktualisierung (v2.6.2). */
    static final long STALL_MS = 4000;
    /** Ab diesem Stillstand haeufiger pruefen (GlDashView: alle 100 ms statt jede Sekunde). */
    static final long SUSPECT_MS = 1000;
    static final int WAIT = 0, OK = 1, FALLBACK = 2;

    private long armedAt = -1;
    private long seenFrames = -1;
    private boolean fellBack, suspect;
    private final long[] st = new long[3];
    String why = "";

    /** Reiner Entscheid (ohne Nebenwirkungen ausser dem eigenen Zustand). state/winFrames/stallMs vom Renderer, now in ms. */
    int decide(long now, boolean visibleSurface, long state, long winFrames, long stallMs, String nativeWhy) {
        if (state == Native.RS_FAILED) { why = nativeWhy == null || nativeWhy.isEmpty() ? "GL-Fehler" : nativeWhy; return FALLBACK; }
        if (!visibleSurface) { clear(); return winFrames > 0 ? OK : WAIT; }
        if (winFrames > 0) {
            armedAt = -1;
            // Fortschritt praesentierter Bilder: Zaehler seit der letzten Pruefung unveraendert? (Gegenprobe zum
            // nativen Stillstandsalter – ein laufender Zaehler verhindert jede Fehlsperre)
            boolean moved = winFrames != seenFrames;
            seenFrames = winFrames;
            suspect = stallMs >= SUSPECT_MS;
            if (!moved && stallMs >= STALL_MS) {
                why = "Cockpit steht: Aktualisierung seit " + stallMs + " ms ausstehend, kein neues Bild (Zaehler " + winFrames + ")";
                return FALLBACK;
            }
            return OK;
        }
        seenFrames = -1; suspect = false;
        if (armedAt < 0) armedAt = now;
        if (now - armedAt >= FIRST_FRAME_MS) { why = "kein Bild nach " + (now - armedAt) + " ms bei sichtbarer Surface"; return FALLBACK; }
        return WAIT;
    }

    /** 2.22.9: Hat das aktuelle Fenster schon ein Bild? (frisch gefragt, ohne den Waechter weiterzuschalten) */
    boolean bildDa() {
        if (!Native.active) return false;
        long[] s = new long[3];
        Native.renderState(s);
        return s[1] > 0;
    }

    private void clear() { armedAt = -1; seenFrames = -1; suspect = false; }

    /** true, solange auf das erste Bild gewartet wird oder ein Stillstand droht (dann haeufig pruefen). */
    boolean waiting() { return !fellBack && (armedAt >= 0 || suspect); }

    /**
     * Cockpit verborgen bzw. Surface weg (GlDashView.onHidden/surfaceDestroyed, v2.6.2): Fristen zuruecksetzen und
     * eine glpending-Markierung vor dem ersten Bild zuruecknehmen – beim Wiederanzeigen beginnt die Frist neu.
     */
    void reset() {
        clear();
        if (!fellBack) Native.renderIdle();
    }

    /** Zustand abfragen, entscheiden und die Markierungen/Sperren pflegen. */
    int step(long now, boolean visibleSurface) {
        if (fellBack) return FALLBACK;
        if (!Native.active) return OK;                 // schon Canvas/Java
        st[2] = 0;
        String nw = Native.renderState(st);
        int r = decide(now, visibleSurface, st[0], st[1], st[2], nw);
        if (r == WAIT && visibleSurface) Native.renderPending();
        else if (r == OK && st[1] > 0) Native.renderConfirmed();
        else if (r == FALLBACK) { fellBack = true; Native.renderFallback(why); }
        if (!visibleSurface && r != FALLBACK) Native.renderIdle();
        return r;
    }
}
