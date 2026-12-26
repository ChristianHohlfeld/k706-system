package android.content;

/** Test-Stub (nur fuer core/test, nicht im APK): liefert den App-Ordner fuer den OSM-Index. */
public class Context {
    private final java.io.File dir;
    public Context(java.io.File dir) { this.dir = dir; }
    public java.io.File getExternalFilesDir(String type) { return dir; }
}
