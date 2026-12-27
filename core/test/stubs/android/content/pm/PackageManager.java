package android.content.pm;

/** Test-Stub (nur fuer core/test, nicht im APK): Installationszeit fuer NativeGate (v2.6.5). */
public class PackageManager {
    /** Vom Test gesetzt; 0 = unbekannt. */
    public static long lastUpdateTime;
    public PackageInfo getPackageInfo(String name, int flags) {
        PackageInfo i = new PackageInfo();
        i.lastUpdateTime = lastUpdateTime;
        return i;
    }
}
