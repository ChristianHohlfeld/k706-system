package local.k706.guard;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;

/**
 * v2.6 NDK-Kern: Laden von libk706.so, Absturz-Rueckfall (NativeGate) und die JNI-Schnittstelle.
 *
 * Zwei Betriebsarten (einmal je Prozessstart entschieden):
 *   NATIVE: CAN-Auswertung, Interpolation, Tempowarnung, Drehmoment und der GL-Renderer laufen in C++.
 *   JAVA:   der bisherige Java-Pfad (Car-Parser, Live, LimitWarn, Torque, Canvas-DashView) – unveraendert.
 * Die FFT (Motorgeraeusch) ist davon unabhaengig.
 *
 * Absturzschutz: ein nativer Signal-Handler schreibt bei einem Absturz in eigenem Code den Bereich
 * (render/data/fft) signalsicher in files/native/crash. Beim naechsten Start sperrt NativeGate diesen Bereich
 * fuer diesen versionCode bzw. 24 h; ein Absturz in render oder data schaltet komplett auf JAVA. Bleibt die
 * Lade-Markierung (files/native/loading) stehen, weil der Prozess beim Laden/nInit starb, wird alles gesperrt.
 *
 * v2.6.1 (Astra-Blocker 1, schwarzer Startbildschirm ohne Absturz):
 *   - Die Lade-Markierung bleibt stehen, bis die asynchrone GL-Initialisierung des Render-Threads (EGL-Kontext,
 *     Shader, Puffer, Atlas) bestaetigt ist (hoechstens INIT_WAIT_MS). Scheitert sie oder haengt sie, wird der
 *     Renderer fuer diesen versionCode bzw. 24 h gesperrt und der Canvas-Renderer benutzt.
 *   - Sobald der Startbildschirm mit gueltiger Surface sichtbar ist, schreibt RenderWatch files/native/glpending;
 *     geloescht wird sie erst, wenn das erste Bild nachweislich praesentiert wurde (eglSwapBuffers erfolgreich).
 *     Ein GL-/EGL-Fehler, ein Swap-Fehler oder kein Bild binnen RenderWatch.FIRST_FRAME_MS schaltet sofort im
 *     laufenden Prozess auf Canvas um (renderFallback) und sperrt den Renderer; stirbt der Prozess vorher, sperrt
 *     der naechste Start anhand von glpending.
 *   - Laesst sich der Signal-Handler nicht registrieren, bleibt der native Kern aus (ohne Absturzschutz kein
 *     nativer Betrieb).
 * v2.6.2 (Astra-Full-Review):
 *   - Markierungen sind versioniert: crash-Zeilen "<bereich> <signal> <ms> <versionCode>", loading und glpending
 *     "<versionCode> <ms>". Markierungen einer anderen (bzw. unversionierten, aelteren) Version sperren nichts und
 *     werden verworfen – eine neu installierte Version startet unbelastet.
 *   - Sperren werden atomar gespeichert (Temp-Datei + fsync + rename); die urspruenglichen Markierungen werden erst
 *     nach erfolgreicher Speicherung geloescht. Scheitert das Speichern, gelten die Sperren fuer diesen Prozess, und
 *     die Markierungen bleiben fuer den naechsten Start stehen. Laesst sich die Lade-Markierung nicht schreiben,
 *     bleibt der native Kern aus (ohne Markierung kein Absturzschutz beim Laden).
 * v2.6.5: Ein Selbst-Update (pm install -r) beendet den Prozess auf Android 10 zweimal kurz hintereinander
 *   (Paketwechsel, ~0,4 s spaeter nochmals nach dem Rechte-Commit). Der zweite SIGKILL trifft den neu gestarteten
 *   Prozess beim Laden – das ist kein Absturz. loading/glpending, die innerhalb von INSTALL_GRACE_MS nach der
 *   Installation (PackageInfo.lastUpdateTime) geschrieben wurden, sperren deshalb nichts. Echte Signal-Abstuerze
 *   (files/native/crash) sperren unveraendert.
 * Schalter: settings put global k706_renderer java|native (Standard native), k706_native off|on (Standard on).
 * Ein nativer Segfault legt Launcher, CAN-Leser, Firewall und SelfUpdate damit hoechstens einen Start lang lahm.
 */
final class Native {
    static final String TAG = "K706Native";
    static final int DOM_ALL = 0, DOM_RENDER = 1, DOM_DATA = 2, DOM_FFT = 3;
    static final long BAN_MS = 24 * 3600_000L;
    /** v2.6.5: Fenster nach der Installation, in dem ein Prozessende beim Laden/vor dem ersten Bild nicht sperrt. */
    static final long INSTALL_GRACE_MS = 15_000;
    /** Laengste Wartezeit auf die GL-Initialisierung im Render-Thread (normal < 100 ms). */
    static final int INIT_WAIT_MS = 2500;
    /** Zustand des nativen Renderers (renderer.h RenderState). */
    static final int RS_FAILED = -1, RS_PENDING = 0, RS_READY = 1;
    // Ergebnis-Bits von onMcu (car.h)
    static final int EV_MCU = 1, EV_CAN = 2, EV_G1 = 4, EV_G2 = 8, EV_G3 = 16, EV_DOORS = 32, EV_STEER = 64, EV_OTHER = 128, EV_GLITCH = 256;

    /** true: Fahrzeugdaten und Startbildschirm laufen nativ. */
    static volatile boolean active;
    /** true: FFT nativ. */
    static volatile boolean fft;
    static volatile boolean loaded;
    static volatile String why = "nicht gestartet";
    private static boolean decided;
    private static File dir;

    private Native() {}

    /** Einmal je Prozess (DashActivity/GuardService): Sperren auswerten, ggf. laden. Nie werfend. */
    static synchronized void init(Context c) {
        if (decided) return;
        decided = true;
        try {
            Context app = c.getApplicationContext();
            dir = new File(app.createDeviceProtectedStorageContext().getFilesDir(), "native");
            if (!dir.isDirectory() && !dir.mkdirs()) { why = "kein Verzeichnis"; return; }
            File marker = new File(dir, "crash"), loading = new File(dir, "loading"), pending = new File(dir, "glpending");
            String bans = read(new File(dir, "bans"));
            long now = System.currentTimeMillis();
            StringBuilder nb = new StringBuilder();
            // alte Sperren behalten, solange gueltig (gleicher versionCode, < 24 h)
            for (String l : bans.split("\n")) {
                String[] p = l.trim().split(" ");
                if (p.length == 3 && p[1].equals(String.valueOf(BuildInfo.CODE)) && now < parse(p[2])) nb.append(l.trim()).append('\n');
            }
            String code = String.valueOf(BuildInfo.CODE);
            String crash = read(marker);
            for (String l : crash.split("\n")) {
                String[] p = l.trim().split(" ");
                if (p.length < 1 || p[0].isEmpty()) continue;
                if (p.length < 4 || !p[3].equals(code)) {          // v2.6.2: Absturz einer anderen Version -> keine Sperre
                    Log.w(TAG, "Absturzmarkierung einer anderen Version verworfen: " + l.trim());
                    continue;
                }
                int d = p[0].equals("render") ? DOM_RENDER : p[0].equals("data") ? DOM_DATA : p[0].equals("fft") ? DOM_FFT : DOM_ALL;
                nb.append(d).append(' ').append(BuildInfo.CODE).append(' ').append(now + BAN_MS).append('\n');
                Log.w(TAG, "nativer Absturz im Bereich " + p[0] + " (Signal " + (p.length > 1 ? p[1] : "?") + ") -> Rueckfall");
            }
            long installedAt = installedAt(app);
            // v2.11 (Gegencheck 11): eine ungeklaerte Startunterbrechung im Installationsfenster wird je Installationsgeneration
            // (versionCode + lastUpdateTime) hoechstens EINMAL entschuldigt; die Entschuldigung wird vor dem erneuten Laden
            // dauerhaft vermerkt. Ein zweiter Abbruch derselben Generation sperrt wie ein echter Ladeabbruch (-> Canvas/Java).
            File excusedF = new File(dir, "excused");
            String generation = BuildInfo.CODE + " " + installedAt;
            boolean mayExcuse = installedAt > 0 && !generation.equals(read(excusedF).trim());
            boolean excusedNow = false;
            if (loading.exists()) {
                String l = read(loading);
                if (ownVersion(l) && installPhase(l, installedAt) && mayExcuse) {
                    excusedNow = true;
                    Log.w(TAG, "Lade-Markierung aus der Installationsphase (Prozessende durch pm install) -> keine Sperre");
                } else if (ownVersion(l)) {
                    nb.append(DOM_ALL).append(' ').append(BuildInfo.CODE).append(' ').append(now + BAN_MS).append('\n');
                    Log.w(TAG, "Prozess starb beim Laden/Start der nativen Bibliothek -> Rueckfall");
                } else Log.w(TAG, "Lade-Markierung einer anderen Version verworfen");
            }
            if (pending.exists()) {
                String g = read(pending);
                if (ownVersion(g) && installPhase(g, installedAt) && mayExcuse) {
                    excusedNow = true;
                    Log.w(TAG, "GL-Markierung aus der Installationsphase (Prozessende durch pm install) -> keine Sperre");
                } else if (ownVersion(g)) {
                    nb.append(DOM_RENDER).append(' ').append(BuildInfo.CODE).append(' ').append(now + BAN_MS).append('\n');
                    Log.w(TAG, "Prozess endete vor dem ersten GL-Bild bei sichtbarer Surface -> Canvas");
                } else Log.w(TAG, "GL-Markierung einer anderen Version verworfen");
            }
            if (excusedNow && !write(excusedF, generation)) {
                // Entschuldigung nicht vermerkbar: dann gilt sie nicht (sonst koennte sich ein echter Abbruch endlos wiederholen)
                nb.append(DOM_ALL).append(' ').append(BuildInfo.CODE).append(' ').append(now + BAN_MS).append('\n');
                Log.w(TAG, "Installations-Entschuldigung nicht speicherbar -> Sperre");
            }
            // v2.6.2: Sperren atomar speichern; Markierungen erst danach loeschen (sonst gingen sie bei einem
            // Schreibfehler verloren). Ohne Speicherung gelten die Sperren nur fuer diesen Prozess.
            if (write(new File(dir, "bans"), nb.toString())) {
                if (marker.exists() && !marker.delete()) Log.w(TAG, "Markierung nicht loeschbar");
                if (loading.exists() && !loading.delete()) Log.w(TAG, "Lade-Markierung nicht loeschbar");
                if (pending.exists() && !pending.delete()) Log.w(TAG, "GL-Markierung nicht loeschbar");
            } else {
                bansUnsaved = true;
                Log.w(TAG, "Sperren nicht speicherbar – Markierungen bleiben fuer den naechsten Start");
            }
            String b = nb.toString();
            boolean all = banned(b, DOM_ALL), off = "off".equals(global(app, "k706_native"));
            boolean wantRender = !"java".equals(global(app, "k706_renderer"));
            boolean nat = !all && !off && wantRender && !banned(b, DOM_RENDER) && !banned(b, DOM_DATA);
            boolean nf = !all && !off && !banned(b, DOM_FFT);
            if (!nat && !nf) {
                why = all ? "gesperrt nach Absturz (alle Bereiche)" : off ? "per Schalter aus" : !wantRender ? "Renderer per Schalter java" : "gesperrt nach Absturz";
                if (bansUnsaved) why += " (Sperre nicht gespeichert)";
                return;
            }
            if (bansUnsaved || !write(loading, stamp(now))) {
                // Ohne gespeicherte Sperren bzw. Lade-Markierung wuerde ein Absturz beim Laden bei jedem Start wiederkehren
                why = "Speicher fuer den Absturzschutz nicht beschreibbar – Java";
                Log.w(TAG, why);
                return;
            }
            System.loadLibrary("k706");
            loaded = true;
            if (!nInit(new File(dir, "crash").getAbsolutePath(), "/system/fonts", nat, BuildInfo.CODE)) {
                // ohne Signal-Handler kein Absturzschutz: nichts nativ betreiben (kein Sperreintrag, naechster Start prueft neu)
                active = false; fft = false;
                why = "Absturzschutz nicht installierbar (sigaction) – Java";
                if (!loading.delete()) Log.w(TAG, "Lade-Markierung bleibt");
                Log.w(TAG, why);
                return;
            }
            String glWhy = null;
            boolean keepLoading = false;
            if (nat) {
                // GL-Initialisierung laeuft asynchron im Render-Thread: erst nach Bestaetigung gilt der Start als
                // ueberstanden (die Lade-Markierung bleibt bis hierher stehen).
                int st = renderWait(INIT_WAIT_MS);
                if (st != RS_READY) {
                    String r = st == RS_PENDING ? "GL-Start nach " + INIT_WAIT_MS + " ms nicht fertig" : renderState(new long[2]);
                    glWhy = "GL-Start gescheitert: " + r;
                    // v2.6.2: Sperre nicht speicherbar -> Lade-Markierung bleibt (naechster Start sperrt ueber sie)
                    if (!addBan(DOM_RENDER, now)) keepLoading = true;
                    nat = false;
                    Log.w(TAG, glWhy + " -> Canvas, Renderer gesperrt");
                }
            }
            active = nat; fft = nf;
            why = nat ? "nativ" : glWhy != null ? "Canvas/Java (" + glWhy + ")" + (nf ? ", FFT nativ" : "") : "Java (Renderer/Daten gesperrt), FFT nativ";
            // Laden + Start + GL-Initialisierung ueberstanden: Markierung weg. Spaetere Abstuerze markiert der
            // Signal-Handler, ein ausbleibendes erstes Bild RenderWatch (glpending); so fuehrt ein normales
            // Prozessende kurz nach dem Start (Zuendung aus, Update) nie zu einer Fehlsperre.
            if (keepLoading) Log.w(TAG, "Sperre nicht gespeichert – Lade-Markierung bleibt fuer den naechsten Start");
            else if (!loading.delete()) Log.w(TAG, "Lade-Markierung bleibt");
            Log.i(TAG, "libk706 geladen: " + why);
        } catch (Throwable e) {          // UnsatisfiedLinkError, SecurityException ...
            active = false; fft = false;
            why = "nicht ladbar: " + e;
            Log.w(TAG, "native Bibliothek nicht verfuegbar, Java-Pfad", e);
            try { new File(dir, "loading").delete(); } catch (Throwable ignored) {}
        }
    }

    private static boolean bansUnsaved;

    /** Inhalt von loading/glpending: "<versionCode> <ms>" (v2.6.2). */
    static String stamp(long ms) { return BuildInfo.CODE + " " + ms; }

    /** v2.6.5: Zeitpunkt der Installation dieses Pakets (ms, Wanduhr) oder -1. Nie werfend. */
    static long installedAt(Context c) {
        try { return c.getPackageManager().getPackageInfo(c.getPackageName(), 0).lastUpdateTime; }
        catch (Throwable t) { return -1; }
    }

    /**
     * v2.6.5: Markierung ("<versionCode> <ms>") innerhalb von INSTALL_GRACE_MS nach der Installation geschrieben?
     * Dann beendete pm install den Prozess (SIGKILL), kein Absturz. Ohne Installationszeit: nein.
     */
    static boolean installPhase(String content, long installedAt) {
        String[] p = content.trim().split(" ");
        if (installedAt <= 0 || p.length < 2) return false;
        long t = parse(p[1]);
        return t > 0 && t >= installedAt - 2_000 && t < installedAt + INSTALL_GRACE_MS;
    }

    /** Markierung dieser Version? Unversionierte (vor v2.6.2) oder fremde Markierungen sperren nichts. */
    static boolean ownVersion(String content) {
        String[] p = content.trim().split(" ");
        return p.length >= 2 && p[0].equals(String.valueOf(BuildInfo.CODE));
    }

    // ------------------------------------------------------------------ GL-Rueckfall (v2.6.1)
    private static boolean pendingWritten, confirmed;

    /** Startbildschirm sichtbar mit gueltiger Surface, erstes Bild steht aus: Markierung setzen (bis bestaetigt). */
    static synchronized void renderPending() {
        if (pendingWritten || confirmed || dir == null || !active) return;
        pendingWritten = write(new File(dir, "glpending"), stamp(System.currentTimeMillis()));
    }

    /**
     * v2.6.2: Cockpit verborgen bzw. Surface weg, bevor das erste Bild kam – es wird nicht mehr gewartet, also auch
     * keine glpending-Markierung (ein normales Prozessende im Hintergrund fuehrt nie zu einer Fehlsperre).
     */
    static synchronized void renderIdle() {
        if (!pendingWritten || confirmed || dir == null || !active) return;   // nach Rueckfall regelt renderFallback die Markierung
        File f = new File(dir, "glpending");
        if (!f.exists() || f.delete()) pendingWritten = false;
        else Log.w(TAG, "GL-Markierung bleibt");
    }

    /** Erstes Bild praesentiert: Markierung weg. */
    static synchronized void renderConfirmed() {
        if (confirmed || dir == null) return;
        confirmed = true;
        File f = new File(dir, "glpending");
        if (f.exists() && !f.delete()) Log.w(TAG, "GL-Markierung bleibt");
        Log.i(TAG, "erstes GL-Bild bestaetigt");
    }

    /**
     * Im laufenden Prozess auf Canvas/Java umschalten: Renderer fuer diesen versionCode bzw. 24 h sperren,
     * glpending entfernen (durch die Sperre ersetzt), Daten wieder ueber den Java-Pfad. true = jetzt umgeschaltet.
     */
    static synchronized boolean renderFallback(String reason) {
        if (!active) return false;
        active = false;
        if (dir != null) {
            // v2.6.2: glpending erst nach gespeicherter Sperre entfernen (sonst sperrt sie beim naechsten Start)
            if (addBan(DOM_RENDER, System.currentTimeMillis())) {
                File f = new File(dir, "glpending");
                if (f.exists() && !f.delete()) Log.w(TAG, "GL-Markierung bleibt");
            } else Log.w(TAG, "Sperre nicht speicherbar – GL-Markierung bleibt fuer den naechsten Start");
        }
        why = "Rueckfall Canvas: " + reason + (fft ? ", FFT nativ" : "");
        Log.w(TAG, "GL-Renderer gestoert (" + reason + ") -> Canvas-Rueckfall, Renderer gesperrt");
        try { setVisible(false); } catch (Throwable ignored) {}
        return true;
    }

    private static synchronized boolean addBan(int d, long now) {
        File f = new File(dir, "bans");
        return write(f, read(f) + d + " " + BuildInfo.CODE + " " + (now + BAN_MS) + "\n");
    }

    /** Diagnose: Sperren lesbar. */
    static String bans() { return dir == null ? "" : read(new File(dir, "bans")).trim().replace('\n', ';'); }

    private static boolean banned(String bans, int d) {
        for (String l : bans.split("\n")) { String[] p = l.trim().split(" "); if (p.length == 3 && p[0].equals(String.valueOf(d))) return true; }
        return false;
    }

    private static long parse(String s) { try { return Long.parseLong(s); } catch (NumberFormatException e) { return 0; } }

    static String global(Context c, String k) {
        try { String v = android.provider.Settings.Global.getString(c.getContentResolver(), k); return v == null ? "" : v.trim(); }
        catch (RuntimeException e) { return ""; }
    }

    static String read(File f) {
        if (!f.isFile()) return "";
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] b = new byte[(int) Math.min(16384, f.length())];
            int n = in.read(b);
            return n <= 0 ? "" : new String(b, 0, n, StandardCharsets.UTF_8);
        } catch (Exception e) { return ""; }
    }

    /**
     * Atomar schreiben (v2.6.2): Temp-Datei im selben Ordner, fsync, dann rename. true nur bei Erfolg; bei einem
     * Fehler bleibt der alte Inhalt unveraendert.
     */
    static boolean write(File f, String s) {
        File tmp = new File(f.getParentFile(), f.getName() + ".tmp");
        try {
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(s.getBytes(StandardCharsets.UTF_8)); o.getFD().sync(); }
            if (!tmp.renameTo(f)) throw new java.io.IOException("rename " + tmp + " -> " + f);
            return true;
        } catch (Exception e) {
            Log.w(TAG, "schreiben " + f, e);
            if (tmp.exists() && !tmp.delete()) Log.w(TAG, "Temp-Datei bleibt: " + tmp);
            return false;
        }
    }

    // ------------------------------------------------------------------ Befehle aus dem Render-Thread
    /** Vom nativen Render-Thread; ausgefuehrt im UI-Thread durch GlDashView. */
    interface Sink { void command(int cmd, int arg, String s); }
    static volatile Sink sink;
    private static final Handler UI = new Handler(Looper.getMainLooper());

    @SuppressWarnings("unused")   // JNI
    static void onCommand(final int cmd, final int arg, final String s) {
        UI.post(() -> {
            Sink k = sink;
            if (k != null) try { k.command(cmd, arg, s); } catch (RuntimeException e) { Log.w(TAG, "Befehl " + cmd, e); }
        });
    }

    static final int CMD_PREFS = 1, CMD_TILE = 2, CMD_LAUNCH = 3, CMD_LOAD_APPS = 4, CMD_PICK_SET = 5, CMD_ANDROID_SETTINGS = 6, CMD_PAGE = 7,
            CMD_DESIGN = 8,   // v2.9 Meine Designs: arg = Aktion * 1000 + Index (MyDesigns.SAVE ...)
            CMD_TRIP_LIST = 9, CMD_TRIP_OPEN = 10, CMD_TRIP_WINDOW = 11, CMD_TRIP_CANCEL = 12, CMD_TRIP_DELETE = 13,
            CMD_SPRIT_KEY = 14,   // v2.17 Tankerkoenig-Schluessel von USB importieren (Dateiauswahl)   // v2.15 Fahrtenbuch (TripBridge)
            CMD_TRIP_LIVE = 15;   // v2.19 Streckenkarte: Zwischenstand der laufenden Fahrt (arg = Anfrage, s = Fahrt-ID), hoechstens 1 Hz

    /** Bildstatistik des nativen Renderers: {workP50, workP95, workP99, workMax, gapP50, gapP95, missedPct, fps, frames, missed, timed, msaa,
     *  skipped, hz, teiler, verzugMs, halbe} – skipped (v2.15): bitgleiche Bilder ohne GPU-Arbeit und Swap. 2.22.5 Bildtakt: gemessene
     *  Displayrate, 1 = Bild je Displaytakt / 2 = je zweitem, gemessene Zeit bis zum Display (-1 = nicht messbar), Wechsel auf halben Takt. */
    static float[] stats() {
        float[] f = new float[17];
        if (!active) { java.util.Arrays.fill(f, -1); return f; }
        glInfo = frameStats(f);
        return f;
    }
    static volatile String glInfo = "";

    static long now() { return SystemClock.elapsedRealtime(); }

    // ------------------------------------------------------------------ JNI
    static native boolean nInit(String crashMarker, String fontDir, boolean render, int versionCode);
    static native int renderWait(int timeoutMs);
    /** out = {RenderState, Bilder auf dem aktuellen Fenster[, Stillstand ms (v2.6.2, ab Laenge 3)]}; Rueckgabe: Grund bei Stoerung. */
    static native String renderState(long[] out);
    static native void crashTest(int domain);
    // Daten
    static native int onMcu(byte[] frame);
    static native void onGps(long fixT, float kmh, float acc, float bearing, float bearingAcc, float latAcc, long latAt, float speedAcc);
    /** 2.21 Minimap: juengster Fix nur im RAM des nativen Kerns (kein Log, keine Datei, keine Uebermittlung). */
    static native void homeFix(long fixT, double lat, double lon, float kmh, float course, float acc, boolean handy, float kursAcc, float tempoAcc);
    /** 2.22.4: Rohwerte fuer die Drehung um die Hochachse (Drehsensor.java): dreh = Gyroskop in rad/s, sonst Schwerkraft in m/s². */
    static native void onDreh(boolean dreh, long tMs, float x, float y, float z);
    /** 2.22.3: Gelerntes der Ortung (Wirkung des Lenkrads, Abgleich des Tachos) – eine kurze Zeile ohne Ort. */
    static native void ortungLaden(String s);
    static native String ortungGelernt();
    static native void carState(float[] f, long[] l, int[] i, byte[] canVersion);
    static native int limitSelect(long now, long[] l, float[] f);
    static native void limitEvaluate(long now, int src, float v, long at, long ttl, int limit, int sign, boolean usable, boolean held,
                                     boolean zone, long generation, long usableUntil, String why, int session);
    static native String limitState(long now, int[] i, long[] l);
    static native String limitDescribe(long now);
    static native void torqueParams(float[] p);
    static native void torqueGps(long t, double alt, float vAcc);
    static native String torqueOut(float[] f, long[] l);
    static native int fftPeak(short[] buf, int rate, float[] out);
    /** 2.20 Bremse und Gang: Rohtexte der Einstellungen (ungueltig = aus bzw. Vorgabe; Auswertung nativ, drive.cpp). */
    static native void driveConfig(String pedal, String rueck, String mitten, String kalibriert);
    /** 2.20: mcu_service-Verbindung (gen je Neuverbindung) und ACC – Gueltigkeit von MCU 0x28 (Rueckwaertsgang). */
    static native void driveLink(int gen, boolean up, boolean acc);
    /** 2.20: Gang/Bremse/Handbremse/Rueckwaerts mit Quellen fuer /state. */
    static native String driveState();
    static native String driveGlyph();
    static native boolean driveModel(String privatePath, boolean load);
    // Renderer
    /** Synchron: true nach bestaetigter Uebernahme/Freigabe im Render-Thread, false = Render-Thread haengt. */
    static native boolean setSurface(android.view.Surface s);
    static native void setVisible(boolean v);
    static native void touch(int action, float x, float y);
    /** 2.21 Minimap: zwei Kontakte (4 = zweiter Finger, 5 = Bewegung, 6 = ein Finger hebt ab, 7 = Abbruch). */
    static native void touch2(int action, float x0, float y0, float x1, float y1);
    static native void setPrefs(String spec);
    static native void setStatus(boolean sysNight, boolean wifi, boolean vpn, boolean paused, int sysTop);
    static native void setVersion(String v);
    static native void setToast(String text, long startUptime);
    static native void setTargets(String[] pkgs, String[] labels);
    static native void setLines(int kind, String[] lines);
    /** v2.19 Streckenkarte (nur lokal, keine Positionen im Log): Archivpositionen der geoeffneten Fahrt, 1-Hz-Messung der laufenden
     *  Fahrt, vorhandener Offline-Index. Flags siehe TripBridge.TG_*, GI_* je Zeile (1 = Unterbrechung davor, 2 = Fortsetzung). */
    static native void tripGeo(int req, String id, int flags, long durMs, double totalKm, int[] ms, double[] lat, double[] lon, float[] kmh,
                               float[] course, byte[] flags2);
    static native void tripFix(String id, int relMs, double lat, double lon, float kmh, float course, float acc, long fixAgeMs, boolean gpsOn);
    static native void mapIndex(String root, long stamp, String datenstand);
    /** v2.15: kalibrierte Neigungsprobe (TiltSensor) – Fahrzeugachsen in m/s², source 1 Beschleunigung, 2 Schwerkraft, 0 Rueckfall. */
    static native void onTilt(long tNanos, float sR, float sF, float sU, int source);
    static native void setApps(String[] labels, String[] keys, String[] pkgs, int[] icons, boolean[] has, int size);
    static native void setFont(int id, byte[] ttf);
    /** v2.9: Bildmaterial (0 = Maxim-Strecke, w*h ARGB); der Renderer kopiert sofort. */
    static native void setImage(int id, int[] argb, int w, int h);
    static native boolean back();
    static native void goHome();
    static native int mode();
    static native void openPage(int mode, int slot);
    static native byte[] offscreen(int w, int h, int theme, int mode, int limit);
    static native String frameStats(float[] out);
    // v2.7 Flow
    /** PowerManager.THERMAL_STATUS_* (0 = keine Angabe); der Renderer drosselt dekorative Bewegung ab MODERATE. */
    static native void setThermal(int status);
    /** Flow-Stufe (eingestellt/wirksam), Thermik, Bildzeit-Absenkungen, Abzeichen – fuer /state und Diagnose. */
    static native String flowState();
    // 3D-Fahrt (2.21)
    static native void fahrtInit(String cache, Object bridge);
    static native void fahrtEnabled(boolean enabled);
    static native boolean fahrtNetAllowed();
    static native void fahrtDevice(float temp, float battery, int current, int voltage, int freq, int maxFreq, int thermal);
    static native String fahrtFinish();
    static native String fahrtSummary();
}
