package local.k706.guard;

import android.content.SharedPreferences;

/** Update default without a migration write: an explicit user choice always wins. */
final class FahrtOption {
    static final String KEY = "fahrt3d_enabled";
    static boolean enabled(SharedPreferences prefs) { return prefs.getBoolean(KEY, true); }
    private FahrtOption() {}
}
