package local.k706.guard;

import android.content.Context;
import android.content.SharedPreferences;

/** Gemeinsame Einstellungen im geraetegeschuetzten Speicher (auch vor dem Entsperren lesbar). */
final class Prefs {
    private static SharedPreferences sp;

    static synchronized SharedPreferences get(Context c) {
        if (sp == null) sp = c.getApplicationContext().createDeviceProtectedStorageContext()
                .getSharedPreferences("k706", Context.MODE_PRIVATE);
        return sp;
    }

    /** Merkt sich die letzten Absturzzeitpunkte (Wanduhr, ms) als "t1,t2,t3". */
    static void recordCrash(SharedPreferences p) {
        String s = p.getString("crashes", "");
        String n = (s.isEmpty() ? "" : s + ",") + System.currentTimeMillis();
        String[] a = n.split(",");
        StringBuilder b = new StringBuilder();
        for (int i = Math.max(0, a.length - 5); i < a.length; i++) b.append(b.length() == 0 ? "" : ",").append(a[i]);
        p.edit().putString("crashes", b.toString()).commit();
    }

    /** Anzahl Abstuerze in den letzten 10 Minuten. */
    static int recentCrashes(SharedPreferences p) {
        int n = 0;
        long now = System.currentTimeMillis();
        for (String s : p.getString("crashes", "").split(",")) {
            try { if (now - Long.parseLong(s) < 10 * 60_000) n++; } catch (NumberFormatException ignored) {}
        }
        return n;
    }
}
