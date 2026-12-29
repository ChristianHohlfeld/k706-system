package local.k706.guard;

import java.util.*;

/** v2.16 Energie-Audit: Root-Ausgabe lesen, Segmente integrieren (wach/Tiefschlaf/Luecken), CPU/Prozesse/Weckquellen
 *  als Differenzen, Schaetzmodell, JSON, Fortsetzen nach Prozessende, Neustart-Luecke, Summen. */
public class EnergyAuditTest {
    static int checks, fails;
    static void ok(boolean c, String what) { checks++; if (c) System.out.println("  ok   " + what); else { fails++; System.out.println("  FAIL " + what); } }
    static boolean near(double a, double b, double eps) { return Math.abs(a - b) <= eps; }

    static String snapOut(long busyLittle, long busyBig, long tisLow, long tisHigh, long wake, long susp, long sysUi, long guard, long wsAlarm) {
        StringBuilder b = new StringBuilder("#stat\n");
        for (int c = 0; c < 8; c++) {
            long busy = c < 6 ? busyLittle : busyBig;                  // user nice system idle iowait irq softirq steal
            b.append("cpu").append(c).append(' ').append(busy).append(" 0 0 100000 50 0 0 0\n");
        }
        b.append("#pol 0 1 2 3 4 5 / 1820000\n614400 ").append(tisLow).append("\n1820000 ").append(tisHigh).append('\n');
        b.append("#pol 6 7 / 2000000\n768000 ").append(tisLow).append("\n2000000 ").append(tisHigh).append('\n');
        b.append("#therm\nsoc-thmzone 47500\ncpu-big-thmzone 52300\nchg-thmzone 61000\nbattery 30000\n");
        b.append("#wake ").append(wake).append('\n').append("#susp ").append(susp).append('\n');
        b.append("#ws\nalarmtimer ").append(wsAlarm).append("\nwlan_rx 120\n");
        b.append("#ps\n").append(fmt(sysUi)).append(" com.android.systemui\n").append(fmt(guard)).append(" local.k706.guard\n00:00:01 \"bad\"name\n");
        return b.toString();
    }
    static String fmt(long s) { return String.format(Locale.ROOT, "%02d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); }

    static EnergyAudit.Sample smp(long e, long u, boolean screen, int bright, boolean music, float vol, float volt) {
        EnergyAudit.Sample s = new EnergyAudit.Sample();
        s.e = e; s.u = u; s.w = 1_767_000_000_000L + e; s.screen = screen; s.bright = bright; s.music = music; s.vol = vol; s.volt = volt;
        s.wifi = true; s.wifiConn = screen; s.gps = screen; s.engine = screen;
        return s;
    }

    static boolean jsonOk(String j) {
        if (j.contains("NaN") || j.contains("Infinity") || j.contains(",}") || j.contains(",]") || j.contains("{,")) return false;
        int d = 0; boolean str = false;
        for (int i = 0; i < j.length(); i++) {
            char c = j.charAt(i);
            if (str) { if (c == '\\') i++; else if (c == '"') str = false; continue; }
            if (c == '"') str = true; else if (c == '{' || c == '[') d++; else if (c == '}' || c == ']') { if (--d < 0) return false; }
        }
        return d == 0 && !str;
    }

    public static void main(String[] a) {
        // ---- Root-Ausgabe
        ok(EnergyAudit.psTime("00:01:23") == 83_000 && EnergyAudit.psTime("12:34") == 754_000 && EnergyAudit.psTime("1-02:03:04") == (86_400 + 7_384) * 1000L
                && EnergyAudit.psTime("x") == -1, "ps TIME [[DD-]HH:]MM:SS");
        EnergyAudit.Snap s0 = EnergyAudit.parseSnap(snapOut(1000, 500, 100, 10, 40, 7, 60, 30, 2000), 0);
        ok(s0.cpu.size() == 8 && s0.cpu.get(6)[0] == 500 + 50 - 50 && s0.cpu.get(0)[1] == 1000 + 100000 + 50, "/proc/stat je Kern: belegt = gesamt - idle - iowait");
        ok(s0.clusters.size() == 2 && s0.clusters.get(1).cpus.length == 2 && s0.clusters.get(1).maxKhz == 2000000 && s0.clusters.get(0).tis.get(614400L) == 100, "Cluster mit Kernen, Maximaltakt, time_in_state");
        ok(near(EnergyAudit.socTemp(s0), 52.3, 1e-3), "SoC-Temperatur = heisseste CPU-/SoC-Zone (Lade-/Akkuzone ignoriert)");
        ok(s0.wakeups == 40 && s0.suspends == 7 && s0.wake.get("alarmtimer") == 2000, "wakeup_count, suspend_stats, wakeup_sources");
        ok(s0.proc.get("com.android.systemui") == 60_000 && s0.proc.containsKey("_bad_name"), "Prozess-CPU-Zeit, Namen bereinigt");
        ok(EnergyAudit.parseSnap("muell\n#pol kaputt\n#stat\ncpu0 a b c\n", 0).cpu.isEmpty(), "fremdes Format verworfen, kein Absturz");

        // ---- Segment: 10 min Stand, Bildschirm 50 %, Musik halbe Lautstaerke
        EnergyAudit.Segment g = new EnergyAudit.Segment();
        g.kind = EnergyAudit.STAND; g.id = "20261229-101500-stand";
        for (int i = 0; i <= 40; i++) {
            EnergyAudit.Sample s = smp(i * 15_000L, i * 15_000L, true, 128, true, 0.5f, 12.6f - i * 0.001f);
            s.appCpuMs = 1000 + i * 30;
            g.add(s);
        }
        g.snap(s0);
        g.snap(EnergyAudit.parseSnap(snapOut(1000 + 6000, 500 + 30000, 100 + 1000, 10 + 59000, 52, 9, 60 + 45, 30 + 12, 2600), 600_000));
        ok(g.durMs == 600_000 && g.awakeMs == 600_000 && g.screenMs == 600_000 && g.musicMs == 600_000, "10 min: Dauer, wach, Bildschirm, Audio");
        ok(near(g.brightMs / g.screenMs, 128 / 255.0, 1e-9), "Helligkeit zeitgewichtet");
        ok(g.appCpuMs == 1200, "eigene CPU-Zeit als Differenz");
        ok(near(g.voltStart, 12.6, 1e-4) && near(g.voltEnd, 12.56, 1e-4) && near(g.voltMin, 12.56, 1e-4) && near(g.voltMax, 12.6, 1e-4), "Spannung Start/Ende/min/max");
        List<double[]> cpu = g.cpu();
        ok(cpu.size() == 2 && cpu.get(0)[0] == 6 * 6000 * 10 && cpu.get(1)[0] == 2 * 30000 * 10 && cpu.get(1)[3] == 1 && cpu.get(0)[3] == 0, "CPU-Rechenzeit je Cluster (Jiffies -> ms), grosser Cluster erkannt");
        ok(near(cpu.get(1)[1], (768000.0 * 1000 + 2000000.0 * 59000) / 60000, 1), "mittlerer Takt aus time_in_state-Differenz");
        ok(g.wakeups() == 12 && g.suspends() == 2, "Aufwachvorgaenge/Suspends als Differenz");
        ok(g.topProc().keySet().iterator().next().equals("com.android.systemui") && g.topProc().get("com.android.systemui") == 45_000, "Prozesse nach CPU-Zeit im Segment sortiert");
        ok(g.topWake().get("alarmtimer") == 600 && !g.topWake().containsKey("wlan_rx"), "Weckquellen nur mit Zuwachs");
        EnergyAudit.Model m = new EnergyAudit.Model();
        double[] wh = g.wh(m);
        double h = 600_000 / 3.6e6;
        ok(near(wh[0], (m.displayBase + m.displayMax * 128 / 255.0) * h, 1e-9), "Display = (Basis + Max x Helligkeit) x Zeit");
        ok(near(wh[1], m.socAwake * h, 1e-9) && wh[7] == 0, "SoC wach, kein Tiefschlaf");
        double f = cpu.get(1)[1] / 2000000.0, fl = cpu.get(0)[1] / 1820000.0;
        ok(near(wh[2], (360_000 * m.little * fl * fl + 600_000 * m.big * f * f) / 3.6e6, 1e-9), "CPU = Rechenzeit x Kernleistung x (f/fmax)^2");
        ok(near(wh[3], (m.ampIdle + m.ampMax * 0.25) * h, 1e-9), "Audio = (Ruhe + Max x Lautstaerke^2) x Zeit");
        ok(near(wh[4], (m.wifi + m.wifiConn) * h, 1e-9) && near(wh[6], m.gps * h, 1e-9) && wh[5] == 0, "WLAN/verbunden/GPS, kein Hotspot");
        String js = g.json(m);
        ok(jsonOk(js) && js.contains("\"art\":\"stand\"") && js.contains("\"bildschirmS\":600") && js.contains("\"schaetzungWh\":{\"display\":"), "Segment-JSON gueltig, Felder vorhanden: " + js.substring(0, 80));
        ok(!js.contains("lat") && !js.contains("lon") && !js.contains("position"), "keine Position im Audit");
        ok(js.contains("\"spannungMvProH\":-240"), "Spannungsverlauf mV/h (12,60 -> 12,56 V in 10 min)");

        // ---- Tiefschlaf: 1 h, davon 2 s wach
        EnergyAudit.Segment sb = new EnergyAudit.Segment();
        sb.kind = EnergyAudit.STANDBY; sb.id = "20261229-110000-standby";
        sb.add(smp(0, 0, false, 30, false, 0.5f, Float.NaN));
        sb.add(smp(3_600_000, 2_000, false, 30, false, 0.5f, 12.4f));
        ok(sb.durMs == 3_600_000 && sb.awakeMs == 2_000 && sb.screenMs == 0, "Tiefschlaf: 1 h, 2 s wach, Bildschirm aus");
        double[] w2 = sb.wh(m);
        ok(near(w2[7], m.sleep * 3_598_000 / 3.6e6, 1e-9) && near(w2[1], m.socAwake * 2 / 3600.0, 1e-9), "Schlaf- und Wachanteil getrennt geschaetzt");
        ok(jsonOk(sb.json(m)) && sb.json(m).contains("\"wachAnteil\":0.0005556"), "Wachanteil im JSON");
        // Prozess tot (wach 20 min ohne Proben): nicht zaehlen
        EnergyAudit.Segment pd = new EnergyAudit.Segment();
        pd.add(smp(0, 0, true, 100, false, 0, Float.NaN));
        pd.add(smp(20 * 60_000L, 20 * 60_000L, true, 100, false, 0, Float.NaN));
        ok(pd.durMs == 0 && pd.screenMs == 0, "Luecke ohne Messwerte (Prozess weg, Geraet wach) wird nicht erfunden");

        // ---- Fortsetzen nach Prozessende
        String line = EnergyAudit.saveOpen(g);
        EnergyAudit.Segment r = EnergyAudit.loadOpen(line);
        ok(r != null && r.json(m).replace("\"appCpuS\":1.2", "").equals(g.json(m).replace("\"appCpuS\":1.2", "")), "offenes Segment gespeichert und identisch geladen (inkl. CPU/Prozesse)");
        ok(EnergyAudit.loadOpen(line.replace("20261229-101500-stand", "../../x")) == null && EnergyAudit.loadOpen("kaputt") == null && EnergyAudit.loadOpen(null) == null,
                "manipulierte/kaputte Sicherung abgelehnt");
        r.add(smp(615_000, 615_000, true, 255, false, 0, 12.5f));
        ok(r.durMs == 615_000 && r.screenMs == 600_000, "nach Laden weiter integriert (Zustand der Luecke unbekannt -> aus)");

        // ---- Neustart-Luecke
        EnergyAudit.Segment gp = EnergyAudit.Segment.gap(1000, 1000 + 7_200_000, "20261229-120000-standby");
        String gj = gp.json(m);
        ok(gp.reboot && gp.awakeMs == -1 && gp.wh(m)[7] == 0 && gj.contains("\"neustart\":true") && gj.contains("\"wachS\":-1") && jsonOk(gj), "Neustart/Strom weg: Dauer aus Wanduhr, wach unbekannt");

        // ---- Modell
        EnergyAudit.Model mm = EnergyAudit.Model.parse("displayMax=5, big=1.2,sleep=-1,gps=NaN,unbekannt=3,socAwake=99,wifi");
        ok(mm.displayMax == 5 && mm.big == 1.2 && mm.sleep == 0.06 && mm.gps == 0.12 && mm.socAwake == 0.7, "Kalibrierung: gueltige Werte uebernommen, ungueltige ignoriert");
        ok(mm.describe().contains("displayMax=5") && mm.describe().contains("big=1.2"), "Modell beschrieben");

        // ---- Summen
        EnergyAudit.Totals t = new EnergyAudit.Totals();
        t.add(g, m); t.add(sb, m); t.add(gp, m);
        String tj = t.json();
        ok(jsonOk(tj) && tj.contains("\"stand\":{\"segmente\":1") && tj.contains("\"standby\":{\"segmente\":2") && tj.contains("\"neustarts\":1"), "Summen je Art: " + tj.substring(0, 60));
        double share = 0;
        for (int i = 0; i < EnergyAudit.PARTS.length; i++) { double tot = 0; for (double x : t.wh[1]) tot += x; share += t.wh[1][i] / tot; }
        ok(near(share, 1, 1e-9), "Anteile je Art summieren sich zu 100 %");
        t.add(EnergyAudit.STAND, 1000, -1, false, new double[]{Double.NaN, 1}, Double.NaN, new HashMap<>(), new HashMap<>());
        ok(t.n[1] == 2 && near(t.wh[1][1], g.wh(m)[1] + 1, 1e-9) && t.mvN[1] == 1, "aus Zeile: NaN ignoriert, kurze Segmente ohne Spannungstrend");
        t.add(7, 1, 1, false, new double[0], 0, new HashMap<>(), new HashMap<>());
        ok(t.n[0] + t.n[1] + t.n[2] == 4, "unbekannte Art verworfen (weiter 4 Segmente)");

        System.out.println(fails == 0 ? "EnergyAuditTest OK — " + checks + " checks" : "EnergyAuditTest FEHLER: " + fails + " von " + checks);
        if (fails != 0) System.exit(1);
    }
}
