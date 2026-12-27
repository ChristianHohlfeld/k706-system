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
        SharedPreferences p = Prefs.get(c);              // Lesen aus dem Speicherabbild; bei jedem Aufruf, damit ein
        synchronized (Garage.class) {                    // gleichzeitiges Schreiben des Renderers das Bit nicht verliert
            int have = p.getInt("garage", 0);
            if ((have & bit) == 0) p.edit().putInt("garage", have | bit).apply();
        }
    }
}
