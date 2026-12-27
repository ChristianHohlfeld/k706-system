package android.content;

/** Test-Stub (nur fuer core/test, nicht im APK): App-Ordner fuer OSM-Index und NativeGate. */
public class Context {
    private final java.io.File dir;
    public Context(java.io.File dir) { this.dir = dir; }
    public java.io.File getExternalFilesDir(String type) { return dir; }
    public java.io.File getFilesDir() { return dir; }
    public Context getApplicationContext() { return this; }
    public Context createDeviceProtectedStorageContext() { return this; }
    public ContentResolver getContentResolver() { return new ContentResolver(); }
    public String getPackageName() { return "local.k706.guard"; }
    public android.content.pm.PackageManager getPackageManager() { return new android.content.pm.PackageManager(); }
}
