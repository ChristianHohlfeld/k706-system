package local.k706.guard;

import java.util.concurrent.Executor;

/**
 * v2.11 (Gegencheck 07): einziger, serialisierter Schreibweg fuer Displayhelligkeit UND Helligkeitsmodus. Ohne Android-
 * Abhaengigkeit (Host-Test BrightnessTest); die Anbindung an Settings/Root/SharedPreferences macht Brightness.
 *
 * Regeln:
 *  - Alle Schreibvorgaenge laufen nacheinander auf einem Executor (Brightness: ein eigener Thread). Ein spaeter fertig
 *    werdendes Root-Schreiben kann deshalb einen danach eingeplanten Restore nicht mehr ueberschreiben.
 *  - Jede Anforderung traegt eine Generation; ueberholte Ziele werden vor (und waehrend der Rampe) verworfen.
 *  - Erfolg erst nach Ruecklesen (Wert UND Modus). putInt == false, Root-Fehler oder abweichendes Ruecklesen -> Fehlerzustand,
 *    Sicherung bleibt, erneuter Versuch fruehestens nach retryMs.
 *  - Sicherung (Helligkeit + Modus) wird vor der ersten Aenderung dauerhaft gespeichert (Store.save = commit) und erst nach
 *    geprueftem Ruecklesen beider Werte entfernt. Eine nach einem Neustart vorgefundene Sicherung bleibt die urspruengliche.
 *  - Ruecksetzen auf den gesicherten Modus (z. B. Automatik) auch ueber Root, nicht nur mit direktem Schreibrecht.
 */
final class DimControl {
    /** Android-Einstellungen bzw. Root-Shell (Brightness: Settings.System + Root.sh). */
    interface Sink {
        boolean canWrite();
        /** Settings.System lesen; def bei Fehler. */
        int getInt(String key, int def);
        /** Settings.System schreiben; false bei Fehler. */
        boolean putInt(String key, int v);
        /** Root-Shell; Ausgabe (stdout+stderr). Wirft bei Verbindungsfehler. */
        String root(String cmd) throws Exception;
    }

    /** Dauerhafte Sicherung (Brightness: SharedPreferences mit commit). -1 = keine. */
    interface Store {
        int saved();
        int savedMode();
        boolean save(int value, int mode);
        boolean clear();
    }

    static final String KEY_B = "screen_brightness", KEY_M = "screen_brightness_mode";
    private static final int NONE = Integer.MIN_VALUE, RESTORE = -2;

    private final Sink sink;
    private final Store store;
    private final Executor ex;
    /** Rampenschritt (nur direkter Weg) und Pause zwischen den Schritten; Tests setzen 0. */
    int rampStep = 40;
    long stepSleepMs = 50, retryMs = 10_000;
    /** Wird nach dem ersten geprueft angewendeten Dimmen aufgerufen (Garage "Nachtschicht"). Writer-Thread. */
    Runnable onDimVerified;

    /** Zuletzt geprueft angewendete Helligkeit (-1 unbekannt/zurueckgegeben). */
    volatile int applied = -1;
    volatile int target = -1;
    volatile String how = "", error = "";
    /** Anzahl ausgefuehrter Schreib-Auftraege (Diagnose/Test). */
    volatile int writes;

    private final java.util.concurrent.atomic.AtomicInteger gen = new java.util.concurrent.atomic.AtomicInteger();
    private int queued = NONE;
    private volatile long retryDimAt, retryRestoreAt;

    DimControl(Sink sink, Store store, Executor ex) { this.sink = sink; this.store = store; this.ex = ex; }

    private static long now() { return System.nanoTime() / 1_000_000L; }

    boolean backupPending() { return store.saved() >= 0; }

    /** Ziel 1..255 setzen (Aufrufer: Car-Thread). Speichert vorher die Sicherung. */
    synchronized void dimTo(int t) {
        t = Math.max(1, Math.min(255, t));
        target = t;
        if (queued == t) return;
        if (now() < retryDimAt) return;
        if (store.saved() < 0) {
            int cur = sink.getInt(KEY_B, -1), mode = sink.getInt(KEY_M, -1);
            if (cur < 0 || mode < 0) { error = "Helligkeit nicht lesbar, nicht gedimmt"; retryDimAt = now() + retryMs; return; }
            if (!store.save(cur, mode)) { error = "Sicherung nicht gespeichert, nicht gedimmt"; retryDimAt = now() + retryMs; return; }
        }
        queued = t;
        final int g = gen.incrementAndGet(), ft = t;
        ex.execute(() -> applyDim(ft, g));
    }

    /** Gesicherte Helligkeit und Modus wiederherstellen (falls eine Sicherung besteht). */
    synchronized void restore() {
        target = -1;
        if (store.saved() < 0) {
            if (queued != NONE && queued != RESTORE) { queued = NONE; gen.incrementAndGet(); }  // laufende Rampe abbrechen
            return;
        }
        if (queued == RESTORE) return;
        if (now() < retryRestoreAt) return;
        queued = RESTORE;
        final int g = gen.incrementAndGet();
        ex.execute(() -> applyRestore(g));
    }

    private synchronized boolean current(int g) { return g == gen.get(); }

    private synchronized void failed(int g, boolean restore, String why) {
        error = why;
        if (g != gen.get()) return;
        queued = NONE;
        if (restore) retryRestoreAt = now() + retryMs; else retryDimAt = now() + retryMs;
    }

    private void applyDim(int t, int g) {
        if (!current(g)) return;
        writes++;
        boolean ok = false;
        if (sink.canWrite()) {
            ok = true;
            if (sink.getInt(KEY_M, -1) != 0) ok = sink.putInt(KEY_M, 0) && sink.getInt(KEY_M, -1) == 0;
            int cur = applied >= 0 ? applied : sink.getInt(KEY_B, -1);
            while (ok) {
                if (!current(g)) return;                                  // ueberholt: neueres Ziel/Restore folgt
                int next = Kombi.rampStep(cur, t, rampStep);
                ok = sink.putInt(KEY_B, next) && sink.getInt(KEY_B, -1) == next;
                if (!ok) break;
                cur = next; applied = next;
                if (cur == t) break;
                sleep();
            }
            if (ok) how = "Einstellung";
        }
        if (!ok) {
            if (!current(g)) return;
            try {
                String out = sink.root("settings put system " + KEY_M + " 0; settings put system " + KEY_B + " " + t
                        + "; settings get system " + KEY_B + "; settings get system " + KEY_M);
                ok = Kombi.readbackMatches(out, t, 0);
                if (ok) how = "Root";
            } catch (Exception e) { ok = false; }
        }
        if (!ok) {
            applied = sink.getInt(KEY_B, -1);
            failed(g, false, "Dimmen nicht bestaetigt (Ruecklesen " + applied + " statt " + t + ")");
            return;
        }
        applied = t;
        error = "";
        Runnable cb = onDimVerified;
        if (cb != null) try { cb.run(); } catch (RuntimeException ignored) {}
    }

    private void applyRestore(int g) {
        if (!current(g)) return;
        int v = store.saved(), m = store.savedMode();
        if (v < 0) return;
        v = Math.max(1, Math.min(255, v));
        if (m < 0) m = 0;
        writes++;
        boolean ok = false;
        if (sink.canWrite()) {
            ok = sink.putInt(KEY_B, v) && sink.putInt(KEY_M, m) && sink.getInt(KEY_B, -1) == v && sink.getInt(KEY_M, -1) == m;
            if (ok) how = "Einstellung";
        }
        if (!ok) {
            try {
                String out = sink.root("settings put system " + KEY_B + " " + v + "; settings put system " + KEY_M + " " + m
                        + "; settings get system " + KEY_B + "; settings get system " + KEY_M);
                ok = Kombi.readbackMatches(out, v, m);
                if (ok) how = "Root";
            } catch (Exception e) { ok = false; }
        }
        if (!ok) { failed(g, true, "Wiederherstellung nicht bestaetigt, Sicherung bleibt"); return; }
        synchronized (this) {
            // Nur entfernen, wenn kein neueres Dimmen eingeplant ist (das braucht die urspruengliche Sicherung).
            if (g != gen.get()) return;
            if (!store.clear()) { error = "Sicherung nicht entfernt"; return; }
            queued = NONE;
            applied = -1;
            error = "";
        }
    }

    private void sleep() {
        if (stepSleepMs <= 0) return;
        try { Thread.sleep(stepSleepMs); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
    }
}
