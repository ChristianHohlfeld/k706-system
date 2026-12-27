package android.os;

/** Test-Stub: post() fuehrt sofort aus (Befehle des Renderers), postDelayed() merkt sich nur die Aufgabe. */
public class Handler {
    public static final java.util.List<Runnable> delayed = new java.util.ArrayList<>();
    public Handler(Looper l) {}
    public boolean post(Runnable r) { r.run(); return true; }
    public boolean postDelayed(Runnable r, long ms) { synchronized (delayed) { delayed.add(r); } return true; }
}
