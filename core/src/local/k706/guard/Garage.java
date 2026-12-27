package local.k706.guard;

import android.content.Context;
import android.content.SharedPreferences;

/**
 * v2.8 "Meine Garage" – Meilensteine, die die Java-Huelle erkennt (der Renderer kennt nur seine eigenen Bedienschritte).
 * Gleiche Regel wie v2.7: nur Einrichten und Entdecken, je einmal, nie Fahrverhalten bewerten. Bits wie progress.h.
 * Geschrieben wird nur bei einem neuen Bit; die GlDashView reicht die Aenderung per Prefs-Listener an den Renderer.
 */
final class Garage {
    static final int MS_LOGBOOK = 16;   // erste Fahrt im privaten Fahrtenbuch abgeschlossen -> "Zielflagge"
    static final int MS_NIGHT = 32;     // Display folgte zum ersten Mal dem Kombi-Dimmer   -> "Nachtglut"

    static void unlock(Context c, int bit) {
        if (c == null) return;
        SharedPreferences p = Prefs.get(c);              // Lesen aus dem Speicherabbild; bei jedem Aufruf
        // v2.11: gemeinsame Sperre und bitweises ODER mit dem Rueckweg des Renderers (GlDashView.applyPrefs)
        GarageBits.merge(store(p), GarageBits.KEY, bit);
    }

    /** v2.11: SharedPreferences als GarageBits.Store (apply: das Speicherabbild ist sofort aktuell, unter der Sperre konsistent). */
    static GarageBits.Store store(final SharedPreferences p) {
        return new GarageBits.Store() {
            @Override public int get(String key) { try { return p.getInt(key, 0); } catch (ClassCastException e) { return 0; } }
            @Override public void put(String key, int value) { p.edit().putInt(key, value).apply(); }
        };
    }
}
