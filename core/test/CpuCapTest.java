package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * v2.15.1 Cockpit-Sparprofil: Auswahl der Taktstufe, Ausnahmen (Video/fremde App/Schalter), Zustandsmaschine gegen ein
 * simuliertes sysfs (6 kleine + 2 grosse Kerne wie UMS512; Taktstufen angenommen), Wiederherstellen, Absicherung.
 */
public class CpuCapTest {
    static int checks, fails;
    static void ok(boolean c, String what) { checks++; if (c) System.out.println("  ok   " + what); else { fails++; System.out.println("  FAIL " + what); } }

    static final String P0 = "/sys/devices/system/cpu/cpufreq/policy0", P6 = "/sys/devices/system/cpu/cpufreq/policy6";

    /** Simuliertes sysfs: versteht genau die drei Befehlsformen aus CpuCap. */
    static final class FakeSys implements CpuCap.Shell {
        final Map<String, Long> max = new LinkedHashMap<>(), cur = new LinkedHashMap<>();
        final Map<String, String> avail = new HashMap<>();
        boolean sticky, down; int probes, writes; final List<String> cmds = new ArrayList<>();
        FakeSys() {
            add(P0, 1820000, "614400 768000 884000 1000000 1228800 1536000 1820000");
            add(P6, 2000000, "768000 1000000 1228800 1536000 1600000 1800000 2000000");
        }
        void add(String p, long m, String av) { max.put(p, m); cur.put(p, m); avail.put(p, av); }
        static final Pattern APPLY = Pattern.compile("echo (\\d+) > (\\S+)/scaling_max_freq; cat \\S+/scaling_max_freq");
        static final Pattern RESTORE = Pattern.compile("\\[ \"\\$\\(cat (\\S+)/scaling_max_freq\\)\" = \"(\\d+)\" \\] && echo (\\d+) > \\S+; cat \\S+");
        @Override public String run(String cmd) throws IOException {
            cmds.add(cmd);
            if (down) throw new IOException("adbd weg");
            if (cmd.equals(CpuCap.probeCmd())) {
                probes++;
                StringBuilder b = new StringBuilder();
                for (String p : max.keySet()) b.append("P ").append(p).append(' ').append(max.get(p)).append(' ').append(cur.get(p)).append(' ').append(avail.get(p)).append('\n');
                return b.toString();
            }
            Matcher m = APPLY.matcher(cmd);
            if (m.matches()) { writes++; if (!sticky) cur.put(m.group(2), Long.parseLong(m.group(1))); return cur.get(m.group(2)) + "\n"; }
            m = RESTORE.matcher(cmd);
            if (m.matches()) {
                String p = m.group(1);
                if (cur.get(p) == Long.parseLong(m.group(2))) { writes++; cur.put(p, Long.parseLong(m.group(3))); }
                return cur.get(p) + "\n";
            }
            throw new IOException("unerwarteter Befehl: " + cmd);
        }
    }

    public static void main(String[] a) throws Exception {
        // ---- Auswahl
        List<CpuCap.Policy> ps = CpuCap.parse(new FakeSys().run(CpuCap.probeCmd()) + "P /sys/devices/system/cpu/cpufreq/policy9;reboot 1 1\nMuell\nP " + P0 + " x y\n");
        ok(ps.size() == 2, "zwei Cluster gelesen, fremde Pfade und Muell verworfen (" + ps.size() + ")");
        CpuCap.Policy f = CpuCap.fastest(ps);
        ok(f != null && f.path.equals(P6), "schnellster Cluster = policy6 (grosse Kerne)");
        ok(CpuCap.capFor(f) == 1600000, "Deckel = hoechste Stufe <= 80 %: 1600 MHz von 2000 MHz");
        ok(CpuCap.capFor(new CpuCap.Policy(P6, 2000000, 2000000, new long[]{1800000, 2000000})) == 1800000, "nur grobe Stufen: naechste unter dem Maximum (1800 MHz)");
        ok(CpuCap.capFor(new CpuCap.Policy(P6, 2000000, 2000000, new long[]{1000000, 2000000})) == 0, "keine Stufe zwischen 60 und 100 % -> kein Deckel (nie mehr als leicht)");
        ok(CpuCap.capFor(new CpuCap.Policy(P6, 2000000, 2000000, new long[0])) == 0, "ohne Stufentabelle kein Deckel");
        ok(CpuCap.capFor(new CpuCap.Policy(P6, 2000000, 2000000, new long[]{2000000})) == 0, "nur Maximum -> kein Deckel");
        ok(CpuCap.capFor(null) == 0, "ohne cpufreq kein Deckel");
        // ---- Befehle: nur scaling_max_freq, kein Governor, kein Mindesttakt
        String all = CpuCap.probeCmd() + CpuCap.applyCmd(P6, 1600000) + CpuCap.restoreCmd(P6, 1600000, 2000000);
        ok(!all.contains("governor") && !all.contains("scaling_min_freq") && !all.contains("devfreq") && !all.contains("> /sys/devices/system/cpu/cpufreq/policy*"),
                "Befehle schreiben nur scaling_max_freq einer Policy (kein Governor, Mindesttakt, GPU)");
        // ---- Ausnahmen
        for (String p : new String[]{"com.google.android.youtube", "com.google.android.apps.youtube.music", "com.android.chrome", "org.videolan.vlc",
                "com.netflix.mediaclient", "com.qf.videoplayer", "com.qf.vehicle", "unbekannt.app", "", null})
            ok(!CpuCap.audioOnly(p), "Wiedergabe aus " + p + " gilt als videofaehig");
        for (String p : new String[]{"com.spotify.music", "com.android.bluetooth", "com.qf.radio", "com.qf.btmusic", "au.com.shiftyjelly.pocketcasts"})
            ok(CpuCap.audioOnly(p), "Wiedergabe aus " + p + " ist reines Audio");
        ok(CpuCap.disabled(null) && CpuCap.disabled("0") && CpuCap.disabled("") && !CpuCap.disabled("1"), "2.22.8: ohne Schalter kein Deckel");
        ok(CpuCap.want(true, true, true, false, "", false), "Cockpit vorn, Fokus, keine Wiedergabe -> deckeln");
        ok(CpuCap.want(true, true, true, true, "com.qf.radio", false), "Cockpit vorn mit FM-Radio -> deckeln");
        ok(!CpuCap.want(true, true, true, true, "com.google.android.youtube", false), "YouTube spielt (auch Bild-im-Bild) -> nicht deckeln");
        ok(!CpuCap.want(false, false, true, false, "", false), "andere App vorn -> nicht deckeln");
        ok(!CpuCap.want(true, false, true, false, "", false), "Cockpit ohne Fokus (Overlay/Leiste) -> nicht deckeln");
        ok(!CpuCap.want(true, true, true, false, "", true), "Notschalter -> nicht deckeln");
        ok(!CpuCap.want(true, true, false, false, "", false), "Medienstatus unbekannt (Listener nicht verbunden) -> nicht deckeln");

        File dir = Files.createTempDirectory("cpucap").toFile();
        File store = new File(dir, CpuCap.FILE);
        // ---- Zustandsmaschine: 3 s Vordergrund, dann Deckel; Verlassen -> sofort Original
        FakeSys s = new FakeSys();
        CpuCap.Machine m = new CpuCap.Machine(s, store);
        ok(m.step(true, 1000) == 3000 && s.writes == 0, "erst nach 3 s ruhigem Vordergrund");
        ok(m.step(true, 3999) == 1 && s.writes == 0, "kurz vorher noch nichts");
        ok(m.step(true, 4000) == -1 && m.applied && s.cur.get(P6) == 1600000, "nach 3 s: policy6 max 1600 MHz (" + m.why + ")");
        ok(s.cur.get(P0) == 1820000, "kleine Kerne unberuehrt");
        ok(store.exists() && new String(Files.readAllBytes(store.toPath()), StandardCharsets.UTF_8).trim().equals(P6 + " 1600000 2000000"), "Deckel und Original gesichert");
        ok(m.step(true, 9000) == -1 && s.probes == 1, "bleibt stehen, keine weiteren Abfragen");
        ok(m.step(false, 9100) == -1 && !m.applied && s.cur.get(P6) == 2000000 && !store.exists(), "andere App vorn: sofort wieder 2000 MHz, Sicherung geloescht");
        ok(m.step(true, 9200) == 3000 && s.cur.get(P6) == 2000000, "zurueck im Cockpit: wieder erst nach 3 s");
        ok(m.step(false, 10000) == -1 && s.cur.get(P6) == 2000000, "kurzer Besuch (< 3 s) setzt nie einen Deckel");
        // fremde Aenderung waehrend des Deckels bleibt
        m.step(true, 20000); m.step(true, 23000);
        s.cur.put(P6, 1228800L);                                                   // Thermik/Hersteller senkt weiter
        m.step(false, 24000);
        ok(s.cur.get(P6) == 1228800, "fremde Aenderung wird beim Aufheben nicht ueberschrieben");
        // Hersteller hat schon tiefer begrenzt -> nichts schreiben
        FakeSys low = new FakeSys(); low.cur.put(P6, 1536000L);
        CpuCap.Machine ml = new CpuCap.Machine(low, store);
        ml.step(true, 0); ml.step(true, 3000);
        ok(low.writes == 0 && !ml.applied && low.cur.get(P6) == 1536000, "bereits unter dem Deckel -> keine Aenderung (" + ml.why + ")");
        // Schreiben greift nicht (z. B. SELinux/Herstellerdienst) -> aus bis Neustart, nichts liegt herum
        FakeSys st = new FakeSys(); st.sticky = true;
        CpuCap.Machine ms = new CpuCap.Machine(st, store);
        ms.step(true, 0); ms.step(true, 3000);
        ok(ms.off && !ms.applied && st.cur.get(P6) == 2000000 && !store.exists(), "Ruecklesen weicht ab -> Profil aus, Original bleibt (" + ms.why + ")");
        ms.step(false, 4000); ms.step(true, 5000); ms.step(true, 9000);
        ok(st.probes == 1, "danach keine weiteren Versuche bis zum Neustart");
        // Root voruebergehend weg -> spaeter erneut
        FakeSys dn = new FakeSys(); dn.down = true;
        CpuCap.Machine md = new CpuCap.Machine(dn, store);
        md.step(true, 0);
        ok(md.step(true, 3000) == 60000 && !md.applied && !md.off, "Root nicht erreichbar -> neuer Versuch in 60 s");
        dn.down = false;
        ok(md.step(true, 30000) > 0 && !md.applied, "vor Ablauf kein Versuch");
        ok(md.step(true, 63000) == -1 && md.applied && dn.cur.get(P6) == 1600000, "nach 60 s gesetzt");
        // Aufheben scheitert -> bleibt markiert und wird wiederholt
        dn.down = true;
        ok(md.step(false, 64000) == 5000 && md.applied, "Aufheben gescheitert -> in 5 s erneut");
        dn.down = false;
        ok(md.step(false, 69000) == -1 && !md.applied && dn.cur.get(P6) == 2000000, "zweiter Versuch stellt 2000 MHz her");
        // Prozessende mit gesetztem Deckel -> naechster Start nimmt ihn zurueck
        FakeSys cr = new FakeSys();
        CpuCap.Machine c1 = new CpuCap.Machine(cr, store);
        c1.step(true, 0); c1.step(true, 3000);
        ok(cr.cur.get(P6) == 1600000 && store.exists(), "Deckel gesetzt, Prozess stirbt");
        new CpuCap.Machine(cr, store).recover();
        ok(cr.cur.get(P6) == 2000000 && !store.exists(), "Neustart: liegengebliebener Deckel zurueckgenommen");
        // 2.22.8: Root beim Start noch nicht da -> Sicherung bleibt, spaeter erneut
        FakeSys sp = new FakeSys(); CpuCap.Machine c3 = new CpuCap.Machine(sp, store); c3.step(true, 0); c3.step(true, 3000);
        sp.down = true; CpuCap.Machine c4 = new CpuCap.Machine(sp, store);
        ok(!c4.recover() && store.exists() && sp.cur.get(P6) == 1600000, "Neustart ohne Root: Deckel bleibt vorgemerkt");
        sp.down = false;
        ok(c4.recover() && !store.exists() && sp.cur.get(P6) == 2000000, "sobald Root da ist: voller Takt");
        FakeSys fr = new FakeSys();
        CpuCap.Machine c2 = new CpuCap.Machine(fr, store);
        c2.step(true, 0); c2.step(true, 3000);
        fr.cur.put(P6, 1800000L);
        new CpuCap.Machine(fr, store).recover();
        ok(fr.cur.get(P6) == 1800000 && !store.exists(), "Neustart: fremder Wert bleibt");
        Files.write(store.toPath(), "/sys/devices/system/cpu/cpufreq/policy6;reboot 1 2\n".getBytes(StandardCharsets.UTF_8));
        FakeSys inj = new FakeSys();
        new CpuCap.Machine(inj, store).recover();
        ok(inj.cmds.isEmpty() && !store.exists(), "manipulierte Sicherung -> kein Befehl");
        ok(CpuCap.mhz(1600000).equals("1600 MHz"), "Anzeige MHz");

        System.out.println(fails == 0 ? "CpuCapTest OK — " + checks + " checks" : "CpuCapTest FEHLER: " + fails + " von " + checks);
        if (fails != 0) System.exit(1);
    }
}
