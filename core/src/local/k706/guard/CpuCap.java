package local.k706.guard;

import android.content.Context;
import android.provider.Settings;
import android.util.Log;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.regex.Pattern;

/**
 * 2.22.8: Standardmaessig AUS. Das Cockpit bekommt den vollen Takt; der Prozessstart nimmt nur noch einen liegengebliebenen Deckel
 * zurueck. Einschalten (nur zum Messen): "settings put global k706_cpucap 1".
 *
 * v2.15.1 Cockpit-Sparprofil (Chris: "leicht runtertakten, ohne Performance fuer YouTube und Co. zu sabotieren").
 *
 * Nur solange unser Cockpit vorn ist (DashActivity fortgesetzt UND mit Fensterfokus) und keine moeglicherweise
 * videofaehige Wiedergabe laeuft, wird der hoechste Takt des schnellsten CPU-Clusters leicht gesenkt: auf die hoechste
 * Taktstufe <= 80 % des Maximums, nie unter 60 % (sonst kein Deckel). Nur scaling_max_freq dieser einen Policy – kein
 * Governor-Wechsel, kein Mindesttakt, kleine Kerne und GPU unberuehrt; der Kernel nimmt weiter das Minimum aus unserem
 * Deckel und seinen Thermik-/Hersteller-Grenzen.
 *
 * Aufheben sofort (ohne Verzoegerung): andere App vorn (YouTube, Maps, Browser ...), Fokusverlust, Bildschirm aus,
 * Wiedergabe aus einer nicht als reines Audio bekannten App (auch Video im Bild-im-Bild ueber dem Cockpit),
 * Schalter nicht auf 1. Setzen erst nach 3 s ruhigem Vordergrund (kein Hin und Her).
 * Wiederherstellt wird der vorher gelesene Wert – aber nur, wenn noch unser Deckel steht (fremde Aenderungen bleiben).
 * Absicherung: Deckel + Originalwert stehen in files/cpucap.txt; jeder Prozessstart nimmt einen liegengebliebenen
 * Deckel zurueck, bevor neu entschieden wird. Jedes Schreiben wird zurueckgelesen; greift es nicht, bleibt das Profil
 * bis zum naechsten Prozessstart aus. Root ueber den lokalen adbd (Root.sh), nie im UI-Thread.
 */
final class CpuCap {
    static final String TAG = "K706CpuCap";
    static final float FRACTION = 0.80f, FLOOR = 0.60f;
    static final long SETTLE_MS = 3000;
    static final String OFF_KEY = "k706_cpucap";
    static final String FILE = "cpucap.txt";
    private static final Pattern POLICY = Pattern.compile("/sys/devices/system/cpu/cpufreq/policy[0-9]{1,3}");

    // ------------------------------------------------------------------ reine Logik (host-getestet)
    static final class Policy {
        final String path; final long max, cur; final long[] avail;
        Policy(String path, long max, long cur, long[] avail) { this.path = path; this.max = max; this.cur = cur; this.avail = avail; }
    }

    /** Eine Leseabfrage fuer alle Policies: "P <pfad> <cpuinfo_max_freq> <scaling_max_freq> <Stufen...>". */
    static String probeCmd() {
        return "for p in /sys/devices/system/cpu/cpufreq/policy*; do echo P $p $(cat $p/cpuinfo_max_freq) $(cat $p/scaling_max_freq)"
                + " $(cat $p/scaling_available_frequencies 2>/dev/null); done 2>/dev/null";
    }

    static List<Policy> parse(String out) {
        List<Policy> l = new ArrayList<>();
        if (out == null) return l;
        for (String line : out.split("\n")) {
            String[] t = line.trim().split("\\s+");
            if (t.length < 4 || !t[0].equals("P") || !POLICY.matcher(t[1]).matches()) continue;
            try {
                long max = Long.parseLong(t[2]), cur = Long.parseLong(t[3]);
                long[] av = new long[t.length - 4];
                for (int i = 4; i < t.length; i++) av[i - 4] = Long.parseLong(t[i]);
                Arrays.sort(av);
                if (max > 0 && cur > 0) l.add(new Policy(t[1], max, cur, av));
            } catch (NumberFormatException ignored) {}
        }
        return l;
    }

    /** Schnellster Cluster (groesstes cpuinfo_max_freq; bei Gleichstand der erste). */
    static Policy fastest(List<Policy> l) {
        Policy best = null;
        for (Policy p : l) if (best == null || p.max > best.max) best = p;
        return best;
    }

    /** Deckel: hoechste Stufe <= 80 % des Maximums; gibt es keine, die naechste Stufe unter dem Maximum; nie unter 60 %. 0 = keiner. */
    static long capFor(Policy p) {
        if (p == null) return 0;
        long lo = (long) Math.ceil(p.max * FLOOR), hi = (long) Math.floor(p.max * FRACTION), best = 0, next = 0;
        for (long f : p.avail) {
            if (f >= p.max || f < lo) continue;
            if (f <= hi) best = Math.max(best, f);
            else next = next == 0 ? f : Math.min(next, f);
        }
        return best != 0 ? best : next;
    }

    /** Wiedergabe aus Apps, die nur Audio abspielen (FM/BT/Musik/Podcast). Alles Unbekannte gilt als videofaehig. */
    static boolean audioOnly(String pkg) {
        if (pkg == null || pkg.isEmpty()) return false;
        switch (pkg) {
            case "com.android.bluetooth": case "com.spotify.music": case "deezer.android.app": case "com.aspiro.tidal":
            case "com.amazon.mp3": case "com.apple.android.music": case "com.qobuz.music": case "com.audible.application":
            case "au.com.shiftyjelly.pocketcasts": case "com.bambuna.podcastaddict": case "fm.castbox.audiobook.radio.podcast":
            case "tunein.player": case "de.radio.android": case "com.soundcloud.android":
                return true;
            default: break;
        }
        // Werks-Radio/-BT-Musik (QF); ein Werks-Videoplayer bleibt ausgenommen
        String p = pkg.toLowerCase(java.util.Locale.ROOT);
        return p.startsWith("com.qf.") && p.matches(".*(radio|music|audio|bt|a2dp).*") && !p.matches(".*(video|movie|player|tv).*");
    }

    /** 2.22.8: ohne ausdrueckliches "1" bleibt das Profil aus. */
    static boolean disabled(String setting) { return !"1".equals(setting); }

    /** Darf gedeckelt werden? Ohne verbundenen Medien-Listener (Zustand unbekannt) nie. */
    static boolean want(boolean resumed, boolean focus, boolean mediaKnown, boolean playing, String playingPkg, boolean disabled) {
        return !disabled && resumed && focus && mediaKnown && (!playing || audioOnly(playingPkg));
    }

    static String applyCmd(String path, long cap) { return "echo " + cap + " > " + path + "/scaling_max_freq; cat " + path + "/scaling_max_freq"; }

    /** Nur zuruecksetzen, wenn noch unser Deckel steht (eine fremde Aenderung danach bleibt unberuehrt). */
    static String restoreCmd(String path, long cap, long orig) {
        String f = path + "/scaling_max_freq";
        return "[ \"$(cat " + f + ")\" = \"" + cap + "\" ] && echo " + orig + " > " + f + "; cat " + f;
    }

    // ------------------------------------------------------------------ Zustand (nur im Arbeits-Thread)
    interface Shell { String run(String cmd) throws IOException; }

    static final class Machine {
        final Shell sh; final File store;
        boolean applied, off; String path = ""; long cap, orig; String why = "noch nicht entschieden";
        long wantSince = -1, retryAt = 0;
        Machine(Shell sh, File store) { this.sh = sh; this.store = store; }

        /** Prozessstart: liegengebliebenen Deckel zuruecknehmen. false = Root nicht erreichbar, der Deckel kann noch stehen (erneut versuchen). */
        boolean recover() {
            if (store == null || !store.exists()) return true;
            try {
                String[] t = new String(Files.readAllBytes(store.toPath()), StandardCharsets.UTF_8).trim().split("\\s+");
                if (t.length == 3 && POLICY.matcher(t[0]).matches()) {
                    String r = sh.run(restoreCmd(t[0], Long.parseLong(t[1]), Long.parseLong(t[2])));
                    why = "nach Neustart zurueckgesetzt (" + r.trim() + ")";
                }
            } catch (IOException e) { why = "Ruecknahme nach Neustart: Root nicht erreichbar"; Log.w(TAG, "recover", e); return false; }
            catch (RuntimeException e) { Log.w(TAG, "recover", e); }
            store.delete();
            return true;
        }

        /** Ein Schritt; Rueckgabe: in wie vielen ms erneut pruefen (-1 = nicht noetig). */
        long step(boolean want, long now) {
            if (!want) {
                wantSince = -1;
                if (applied && !restore()) return 5000;          // Aufheben gescheitert: bald erneut
                return -1;
            }
            if (applied || off) return -1;
            if (wantSince < 0) wantSince = now;
            if (now - wantSince < SETTLE_MS) return SETTLE_MS - (now - wantSince);
            if (now < retryAt) return retryAt - now;
            if (!apply()) { retryAt = now + 60_000; return 60_000; }
            return -1;
        }

        /** false = Root voruebergehend nicht erreichbar (spaeter erneut). */
        private boolean apply() {
            try {
                Policy p = fastest(parse(sh.run(probeCmd())));
                long c = capFor(p);
                if (p == null || c == 0) { off = true; why = p == null ? "kein cpufreq lesbar – aus bis Neustart" : "keine passende Taktstufe (60..80 %) – aus bis Neustart"; return true; }
                if (p.cur <= c) { why = "bereits " + mhz(p.cur) + " (Hersteller/Thermik) – nichts zu tun"; return true; }
                path = p.path; cap = c; orig = p.cur;
                if (store != null) try (FileOutputStream o = new FileOutputStream(store)) { o.write((path + " " + cap + " " + orig + "\n").getBytes(StandardCharsets.UTF_8)); }
                String r = sh.run(applyCmd(path, cap)).trim();
                if (!r.equals(String.valueOf(cap))) {
                    off = true; why = "nicht wirksam (gelesen " + r + ") – aus bis Neustart";
                    sh.run(restoreCmd(path, cap, orig));
                    if (store != null) store.delete();
                    return true;
                }
                applied = true;
                why = "aktiv: " + name(path) + " max " + mhz(orig) + " -> " + mhz(cap);
                return true;
            } catch (IOException | RuntimeException e) {
                why = "Root nicht erreichbar – neuer Versuch in 60 s"; Log.w(TAG, "apply", e);
                return false;
            }
        }

        private boolean restore() {
            try {
                String r = sh.run(restoreCmd(path, cap, orig)).trim();
                why = "aufgehoben: " + name(path) + " max " + r + " kHz";
            } catch (IOException | RuntimeException e) { why = "Aufheben fehlgeschlagen – erneuter Versuch"; Log.w(TAG, "restore", e); return false; }
            applied = false;
            if (store != null) store.delete();
            return true;
        }
    }

    static String mhz(long khz) { return (khz / 1000) + " MHz"; }
    private static String name(String path) { return path.substring(path.lastIndexOf('/') + 1); }

    // ------------------------------------------------------------------ Laufzeit (Android)
    private static volatile boolean resumed, focus, playing, mediaKnown;
    private static volatile String playingPkg = "";
    private static volatile Context app;
    private static ScheduledExecutorService ex;
    private static Machine m;
    private static boolean bereit;   // nur Arbeits-Thread

    /** Prozessstart (DashActivity/GuardService): Arbeits-Thread, liegengebliebenen Deckel zuruecknehmen. */
    static synchronized void init(Context c) {
        if (ex != null) return;
        app = c.getApplicationContext();
        ex = Executors.newSingleThreadScheduledExecutor(r -> { Thread t = new Thread(r, "k706-cpucap"); t.setDaemon(true); return t; });
        m = new Machine(Root::sh, new File(app.getFilesDir(), FILE));
        ex.execute(CpuCap::aufraeumen);
    }

    /** 2.22.8: bis der liegengebliebene Deckel wirklich weg ist; vorher entscheidet evaluate() nichts. */
    private static void aufraeumen() {
        if (m.recover()) { bereit = true; evaluate(); }
        else ex.schedule(CpuCap::aufraeumen, 10, TimeUnit.SECONDS);
    }

    static void resumed(Context c, boolean v) { init(c); resumed = v; if (!v) focus = false; kick(); }
    static void focus(boolean v) { focus = v; kick(); }
    /** MediaListener: Wiedergabe begonnen/beendet/gewechselt (aktive Sitzung). */
    static void media(boolean isPlaying, String pkg) {
        if (mediaKnown && isPlaying == playing && String.valueOf(pkg).equals(playingPkg)) return;
        playing = isPlaying; playingPkg = String.valueOf(pkg); mediaKnown = true; kick();
    }
    /** MediaListener getrennt: Wiedergabe unbekannt -> Deckel aufheben. */
    static void mediaLost() { mediaKnown = false; kick(); }

    private static synchronized void kick() {
        if (ex == null) return;
        ex.execute(CpuCap::evaluate);
    }

    private static void evaluate() {
        if (!bereit) return;
        boolean disabled = true;
        try { disabled = disabled(Settings.Global.getString(app.getContentResolver(), OFF_KEY)); } catch (RuntimeException ignored) {}
        boolean w = want(resumed, focus, mediaKnown, playing, playingPkg, disabled);
        if (!mediaKnown && !m.applied && !disabled) m.why = "wartet auf Medienstatus (Benachrichtigungszugriff)";
        if (disabled && !m.applied) m.why = "aus, voller Takt";
        long again = m.step(w, android.os.SystemClock.elapsedRealtime());
        if (again >= 0) ex.schedule(CpuCap::evaluate, again + 20, TimeUnit.MILLISECONDS);
    }

    /** /state und Diagnose. */
    static String describe() {
        Machine x = m;
        return x == null ? "nicht gestartet" : x.why;
    }
}
