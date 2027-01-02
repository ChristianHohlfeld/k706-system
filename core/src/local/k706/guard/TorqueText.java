package local.k706.guard;

import java.util.Locale;

/**
 * 2.22.9: ruhige Zeile "Drehmoment" in den Einstellungen. Die Berechnung liefert bis zu zehn Werte je Sekunde; hier zaehlt das Mittel
 * ueber rund drei Sekunden, die Zeile wechselt hoechstens alle zwei Sekunden, in Stufen von 5 Nm. Aufzeichnung und Verbrauch
 * benutzen weiter die Einzelwerte. Reine Rechnung (Test: TorqueTextTest).
 */
final class TorqueText {
    static final long WECHSEL_MS = 2000;
    static final float TAU_MS = 3000;
    private float nm = Float.NaN, kw = Float.NaN;
    private long at, gezeigtAt;
    private String text = "";
    private boolean gueltig;

    synchronized String text(boolean valid, float n, float k, String why, long now) {
        if (valid && !Float.isNaN(n) && !Float.isNaN(k)) {
            if (Float.isNaN(nm) || now < at || now - at > 10_000) { nm = n; kw = k; }
            else { float a = 1 - (float) Math.exp(-(now - at) / TAU_MS); nm += (n - nm) * a; kw += (k - kw) * a; }
            at = now;
        } else { valid = false; nm = kw = Float.NaN; }
        if (text.isEmpty() || valid != gueltig || now < gezeigtAt || now - gezeigtAt >= WECHSEL_MS) {
            text = valid ? String.format(Locale.GERMANY, "%d Nm · %d kW", Math.round(nm / 5) * 5, Math.round(kw)) : "— (" + why + ")";
            gueltig = valid; gezeigtAt = now;
        }
        return text;
    }
}
