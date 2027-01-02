package local.k706.guard;

/**
 * 2.22.9: Entscheid der Bildprobe (GlDashView.pruefeBild). Nach jedem Sichtbarwerden wird das Cockpitbild klein zurueckgelesen. Zweimal
 * hintereinander ganz schwarz: Surface einmal neu; danach wieder zweimal schwarz: Canvas. Ein einziges gutes Bild beendet die Probe.
 * Reine Rechnung (Test: BildProbeTest).
 */
final class BildProbe {
    static final int W = 64, H = 36;
    static final long ERST_MS = 400;
    static final int GUT = 0, NOCHMAL = 1, NEU = 2, AUFGEBEN = 3;
    private int schwarze; private boolean erneuert, laeuft;

    void neu() { schwarze = 0; erneuert = false; laeuft = true; }
    boolean laeuft() { return laeuft; }
    void ende() { laeuft = false; }

    int urteil(boolean schwarz) {
        if (!schwarz) { laeuft = false; return GUT; }
        if (++schwarze < 2) return NOCHMAL;
        schwarze = 0;
        if (erneuert) { laeuft = false; return AUFGEBEN; }
        erneuert = true;
        return NEU;
    }

    /** Kein einziger Bildpunkt heller als fast schwarz. Jedes Design hat im Cockpit helle Schrift und farbige Flaechen. */
    static boolean schwarz(int[] argb) {
        for (int p : argb) if (((p >> 16) & 255) > 12 || ((p >> 8) & 255) > 12 || (p & 255) > 12) return false;
        return true;
    }
}
