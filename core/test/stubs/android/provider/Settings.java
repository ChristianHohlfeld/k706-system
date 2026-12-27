package android.provider;

/** Test-Stub: Settings.Global aus einer Map (NativeGate-Schalter). */
public final class Settings {
    public static final class Global {
        public static final java.util.Map<String, String> values = new java.util.HashMap<>();
        public static String getString(android.content.ContentResolver r, String k) { return values.get(k); }
    }
}
