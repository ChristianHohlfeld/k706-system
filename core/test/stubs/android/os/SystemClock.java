package android.os;

/** Test-Stub: steuerbare monotone Uhr. */
public final class SystemClock {
    public static long now = 1;
    public static long elapsedRealtime() { return now; }
    public static long uptimeMillis() { return now; }
}
