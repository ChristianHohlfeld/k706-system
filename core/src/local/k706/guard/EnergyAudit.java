package local.k706.guard;

import java.util.*;

/**
 * v2.16 Energie-Audit (Chris: "wie das Logbuch, nur fuer die Energieverbrauchsstruktur des gesamten Geraetes ...
 * herausfinden, wo der meiste Strom verloren geht, nach First Principles"). Reiner Kern ohne Android (host-getestet).
 *
 * Es gibt keinen Strommesser im Geraet. Gemessen werden die Groessen, aus denen sich die Leistung physikalisch
 * zusammensetzt – je Segment (Fahrt = Motor an bis Motor aus wie im Fahrtenbuch, Stand = Geraet an ohne Fahrt,
 * Standby = Zuendung/ACC aus bzw. Bildschirm aus):
 *   Zeit gesamt und wach (elapsedRealtime vs. uptimeMillis -> Tiefschlafanteil), Bildschirm an x Helligkeit,
 *   Audio aktiv x Lautstaerke, WLAN/verbunden/Hotspot, GPS, Motor an, Bordspannung (Start/Ende/min/max),
 *   CPU-Rechenzeit je Cluster und mittlerer Takt (/proc/stat, cpufreq time_in_state), CPU-Zeit je Prozess (ps),
 *   eigene CPU-Zeit, SoC-Temperatur (thermal zones), Aufwachvorgaenge und Weckquellen (wakeup_count, wakeup_sources).
 * Daraus eine Schaetzung in Wh je Komponente mit dokumentierten, kalibrierbaren Koeffizienten (Model) – ausdruecklich
 * Schaetzung; die Rohwerte stehen daneben. Keine Position, keine Fahrdaten ausser der Fahrten-ID.
 */
final class EnergyAudit {
    static final int FAHRT = 0, STAND = 1, STANDBY = 2;
    static final String[] KIND = {"fahrt", "stand", "standby"};
    /** Laengste Luecke zwischen zwei Proben, die noch als durchgehend gilt (sonst Prozessende/Neustart). */
    static final long MAX_GAP_MS = 15 * 60_000L;

    // ------------------------------------------------------------------ Probe (ohne Root, alle 15 s)
    static final class Sample {
        long e, u, w;                 // elapsedRealtime, uptimeMillis, Wanduhr
        boolean screen, music, wifi, wifiConn, hotspot, gps, engine;
        int bright = -1;              // 0..255, -1 unbekannt
        float vol = -1;               // Musiklautstaerke 0..1, -1 unbekannt
        float volt = Float.NaN;       // Bordspannung
        long appCpuMs;                // eigene CPU-Zeit (Process.getElapsedCpuTime)
    }

    // ------------------------------------------------------------------ Root-Momentaufnahme (alle 5 min + Grenzen)
    static final class Cluster { int[] cpus = new int[0]; long maxKhz; final TreeMap<Long, Long> tis = new TreeMap<>(); }
    static final class Snap {
        long e;
        final Map<Integer, long[]> cpu = new TreeMap<>();          // cpuN -> {busy, total} in Jiffies
        final List<Cluster> clusters = new ArrayList<>();
        final List<String[]> therm = new ArrayList<>();             // {typ, mGrad}
        long wakeups = -1, suspends = -1;
        final Map<String, Long> wake = new HashMap<>();             // Weckquelle -> total_time ms
        final Map<String, Long> proc = new HashMap<>();             // Prozessname -> CPU-Zeit ms (Summe gleichnamiger)
        String raw = "";
    }

    /** Eine Root-Abfrage fuer alles (nur lesen). */
    static String snapCmd() {
        return "echo '#stat'; grep '^cpu[0-9]' /proc/stat;"
                + " for p in /sys/devices/system/cpu/cpufreq/policy*; do echo \"#pol $(cat $p/related_cpus) / $(cat $p/cpuinfo_max_freq)\"; cat $p/stats/time_in_state 2>/dev/null; done;"
                + " echo '#therm'; for z in /sys/class/thermal/thermal_zone*; do echo \"$(cat $z/type) $(cat $z/temp)\"; done 2>/dev/null;"
                + " echo \"#wake $(cat /sys/power/wakeup_count 2>/dev/null)\";"
                + " echo \"#susp $(cat /sys/power/suspend_stats/success 2>/dev/null || grep '^success' /sys/kernel/debug/suspend_stats 2>/dev/null | tr -dc 0-9)\";"
                + " echo '#ws'; cat /sys/kernel/debug/wakeup_sources 2>/dev/null | tail -n +2 | awk '{print $1, $7}';"
                + " echo '#ps'; ps -A -o TIME,NAME 2>/dev/null | tail -n +2";
    }

    static Snap parseSnap(String out, long e) {
        Snap s = new Snap(); s.e = e; s.raw = out == null ? "" : out;
        if (out == null) return s;
        String sec = "";
        Cluster cl = null;
        for (String line : out.split("\n")) {
            String l = line.trim();
            if (l.isEmpty()) continue;
            try {
                if (l.startsWith("#")) {
                    String[] t = l.split("\\s+");
                    sec = t[0];
                    if (sec.equals("#pol")) {
                        cl = new Cluster();
                        int slash = Arrays.asList(t).indexOf("/");
                        if (slash < 0 || slash + 1 >= t.length) { cl = null; continue; }
                        int[] c = new int[slash - 1];
                        for (int i = 1; i < slash; i++) c[i - 1] = Integer.parseInt(t[i]);
                        cl.cpus = c; cl.maxKhz = Long.parseLong(t[slash + 1]);
                        s.clusters.add(cl);
                    } else if (sec.equals("#wake") && t.length > 1) s.wakeups = Long.parseLong(t[1]);
                    else if (sec.equals("#susp") && t.length > 1) s.suspends = Long.parseLong(t[1]);
                    continue;
                }
                String[] t = l.split("\\s+");
                switch (sec) {
                    case "#stat":
                        if (t.length >= 5 && t[0].startsWith("cpu")) {
                            long tot = 0; for (int i = 1; i < t.length && i <= 8; i++) tot += Long.parseLong(t[i]);
                            long idle = Long.parseLong(t[4]) + (t.length > 5 ? Long.parseLong(t[5]) : 0);
                            s.cpu.put(Integer.parseInt(t[0].substring(3)), new long[]{tot - idle, tot});
                        }
                        break;
                    case "#pol": if (cl != null && t.length == 2) cl.tis.put(Long.parseLong(t[0]), Long.parseLong(t[1])); break;
                    case "#therm": if (t.length == 2) s.therm.add(new String[]{t[0], t[1]}); break;
                    case "#ws": if (t.length == 2) s.wake.merge(t[0], Long.parseLong(t[1]), Long::sum); break;
                    case "#ps": if (t.length >= 2) { long ms = psTime(t[0]); if (ms >= 0) s.proc.merge(name(l.substring(l.indexOf(t[1]))), ms, Long::sum); } break;
                    default: break;
                }
            } catch (RuntimeException ignored) {}                 // fremdes Format: Zeile verwerfen
        }
        return s;
    }

    /** toybox ps TIME: [[DD-]HH:]MM:SS -> ms; -1 = unlesbar. */
    static long psTime(String t) {
        try {
            long d = 0;
            int dash = t.indexOf('-');
            if (dash > 0) { d = Long.parseLong(t.substring(0, dash)); t = t.substring(dash + 1); }
            String[] p = t.split(":");
            long s = 0;
            for (String x : p) s = s * 60 + Long.parseLong(x);
            return (d * 86400 + s) * 1000;
        } catch (RuntimeException e) { return -1; }
    }

    private static String name(String n) {
        n = n.trim();
        if (n.length() > 48) n = n.substring(0, 48);
        return n.replaceAll("[^A-Za-z0-9._:/@+-]", "_");
    }

    /** SoC-Temperatur: hoechste CPU-/SoC-Zone in °C (NaN = keine lesbar). */
    static float socTemp(Snap s) {
        float best = Float.NaN;
        for (String[] z : s.therm) {
            String ty = z[0].toLowerCase(Locale.ROOT);
            if (!(ty.contains("cpu") || ty.contains("soc") || ty.contains("gpu"))) continue;
            try {
                float c = Long.parseLong(z[1]) / (Math.abs(Long.parseLong(z[1])) > 1000 ? 1000f : 1f);
                if (c > -40 && c < 150 && (Float.isNaN(best) || c > best)) best = c;
            } catch (RuntimeException ignored) {}
        }
        return best;
    }

    // ------------------------------------------------------------------ Schaetzmodell (Watt, kalibrierbar)
    static final class Model {
        // Erstansatz aus Datenblattwerten typischer 10"-Head-Units (UMS512); per "settings put global k706_energie_modell k=v,..."
        double displayBase = 0.6, displayMax = 3.4;        // Panel + LED-Hintergrundlicht (linear in der Helligkeit)
        double socAwake = 0.7;                             // SoC/DRAM/PMIC wach ohne Rechenlast
        double sleep = 0.06;                               // Tiefschlaf (Radio-Seite; MCU/CAN-Box nicht enthalten)
        double little = 0.15, big = 0.65;                  // je voll ausgelastetem Kern bei Maximaltakt, ~ (f/fmax)^2
        double ampIdle = 0.4, ampMax = 6.0;                // Endstufe bei Wiedergabe: Ruhe + Lautstaerke^2
        double wifi = 0.15, wifiConn = 0.1, hotspot = 0.7, gps = 0.12;

        static Model parse(String spec) {
            Model m = new Model();
            if (spec == null) return m;
            for (String kv : spec.split(",")) {
                String[] p = kv.split("=");
                if (p.length != 2) continue;
                double v;
                try { v = Double.parseDouble(p[1].trim()); } catch (NumberFormatException e) { continue; }
                if (!(v >= 0 && v <= 50)) continue;
                switch (p[0].trim()) {
                    case "displayBase": m.displayBase = v; break; case "displayMax": m.displayMax = v; break;
                    case "socAwake": m.socAwake = v; break; case "sleep": m.sleep = v; break;
                    case "little": m.little = v; break; case "big": m.big = v; break;
                    case "ampIdle": m.ampIdle = v; break; case "ampMax": m.ampMax = v; break;
                    case "wifi": m.wifi = v; break; case "wifiConn": m.wifiConn = v; break;
                    case "hotspot": m.hotspot = v; break; case "gps": m.gps = v; break;
                    default: break;
                }
            }
            return m;
        }
        String describe() {
            return String.format(Locale.ROOT, "displayBase=%s,displayMax=%s,socAwake=%s,sleep=%s,little=%s,big=%s,ampIdle=%s,ampMax=%s,wifi=%s,wifiConn=%s,hotspot=%s,gps=%s",
                    g(displayBase), g(displayMax), g(socAwake), g(sleep), g(little), g(big), g(ampIdle), g(ampMax), g(wifi), g(wifiConn), g(hotspot), g(gps));
        }
    }
    static final String[] PARTS = {"display", "soc", "cpu", "audio", "wlan", "hotspot", "gps", "schlaf"};

    // ------------------------------------------------------------------ Segment
    static final class Segment {
        int kind; String id = "", trip = ""; long startW, endW, startE, startU, lastE, lastU;
        long durMs, awakeMs; boolean reboot, open = true;
        long screenMs, musicMs, wifiMs, wifiConnMs, hotspotMs, gpsMs, engineMs, appCpuMs;
        double brightMs, vol2Ms;                                   // Σ Helligkeit/255·dt, Σ Lautstaerke²·dt
        float voltStart = Float.NaN, voltEnd = Float.NaN, voltMin = Float.NaN, voltMax = Float.NaN;
        /** Standby: letzte Spannung vor dem Segment (meist Lichtmaschine/Oberflaechenladung) und erste Ruhespannung nach dem Wecken. */
        float voltBefore = Float.NaN, voltAfter = Float.NaN;
        float tempMax = Float.NaN; double tempSum; int tempN;
        long appCpu0 = -1;
        Snap first, last;
        Sample prev;

        void add(Sample s) {
            if (prev == null) {
                startE = s.e; startU = s.u; startW = s.w; appCpu0 = s.appCpuMs;
            } else {
                long de = s.e - prev.e, du = s.u - prev.u;
                // durchgehend (kurze Luecke) oder Tiefschlaf (wach kaum weitergelaufen); sonst fehlen Messwerte -> nicht zaehlen
                if (de > 0 && du >= 0 && (de <= MAX_GAP_MS || du <= MAX_GAP_MS)) {
                    du = Math.max(0, Math.min(du, de));
                    durMs += de; awakeMs += du;
                    // Zustaende der vorigen Probe gelten fuer die wache Zeit bis jetzt (im Schlaf ist nichts an)
                    if (prev.screen) { screenMs += du; if (prev.bright >= 0) brightMs += du * (prev.bright / 255.0); }
                    if (prev.music) { musicMs += du; if (prev.vol >= 0) vol2Ms += du * (double) prev.vol * prev.vol; }
                    if (prev.wifi) wifiMs += du;
                    if (prev.wifiConn) wifiConnMs += du;
                    if (prev.hotspot) hotspotMs += du;
                    if (prev.gps) gpsMs += du;
                    if (prev.engine) engineMs += du;
                }
            }
            if (appCpu0 >= 0 && s.appCpuMs >= appCpu0) appCpuMs = s.appCpuMs - appCpu0;
            if (!Float.isNaN(s.volt)) {
                if (Float.isNaN(voltStart)) voltStart = s.volt;
                voltEnd = s.volt;
                voltMin = Float.isNaN(voltMin) ? s.volt : Math.min(voltMin, s.volt);
                voltMax = Float.isNaN(voltMax) ? s.volt : Math.max(voltMax, s.volt);
            }
            prev = s; lastE = s.e; lastU = s.u; endW = s.w;
        }

        void snap(Snap s) {
            if (s == null) return;
            if (first == null) first = s;
            last = s;
            float t = socTemp(s);
            if (!Float.isNaN(t)) { tempMax = Float.isNaN(tempMax) ? t : Math.max(tempMax, t); tempSum += t; tempN++; }
        }

        /** Standby uebersprungen (Neustart/Strom weg): Dauer nur aus der Wanduhr, Wachzeit unbekannt. */
        static Segment gap(long fromW, long toW, String id) {
            Segment g = new Segment();
            g.kind = STANDBY; g.id = id; g.reboot = true; g.open = false;
            g.startW = fromW; g.endW = toW; g.durMs = Math.max(0, toW - fromW); g.awakeMs = -1;
            return g;
        }

        // ---- Auswertung
        /** CPU je Cluster: {busyMs, avgKhz, maxKhz, isBig}. */
        List<double[]> cpu() {
            List<double[]> r = new ArrayList<>();
            if (first == null || last == null || first == last) return r;
            long bigMax = 0;
            for (Cluster c : last.clusters) bigMax = Math.max(bigMax, c.maxKhz);
            for (Cluster c : last.clusters) {
                Cluster c0 = null;
                for (Cluster x : first.clusters) if (Arrays.equals(x.cpus, c.cpus)) c0 = x;
                long busy = 0;
                for (int cpu : c.cpus) {
                    long[] a = first.cpu.get(cpu), b = last.cpu.get(cpu);
                    if (a != null && b != null && b[0] >= a[0]) busy += (b[0] - a[0]) * 10;   // Jiffies (USER_HZ 100) -> ms
                }
                double fs = 0, ts = 0;
                for (Map.Entry<Long, Long> en : c.tis.entrySet()) {
                    long d = en.getValue() - (c0 == null ? 0 : c0.tis.getOrDefault(en.getKey(), 0L));
                    if (d > 0) { fs += (double) en.getKey() * d; ts += d; }
                }
                boolean isBig = last.clusters.size() > 1 && c.maxKhz == bigMax;
                r.add(new double[]{busy, ts > 0 ? fs / ts : Double.NaN, c.maxKhz, isBig ? 1 : 0});
            }
            return r;
        }

        static LinkedHashMap<String, Long> delta(Map<String, Long> a, Map<String, Long> b, int top) {
            List<Map.Entry<String, Long>> l = new ArrayList<>();
            for (Map.Entry<String, Long> en : b.entrySet()) {
                long d = en.getValue() - (a == null ? 0 : a.getOrDefault(en.getKey(), 0L));
                if (d > 0) l.add(new AbstractMap.SimpleEntry<>(en.getKey(), d));
            }
            l.sort((x, y) -> Long.compare(y.getValue(), x.getValue()));
            LinkedHashMap<String, Long> r = new LinkedHashMap<>();
            for (int i = 0; i < l.size() && i < top; i++) r.put(l.get(i).getKey(), l.get(i).getValue());
            return r;
        }
        LinkedHashMap<String, Long> topProc() { return first == null || last == null || first == last ? new LinkedHashMap<>() : delta(first.proc, last.proc, 10); }
        LinkedHashMap<String, Long> topWake() { return first == null || last == null || first == last ? new LinkedHashMap<>() : delta(first.wake, last.wake, 6); }
        long wakeups() { return first == null || last == null || first.wakeups < 0 || last.wakeups < first.wakeups ? -1 : last.wakeups - first.wakeups; }
        long suspends() { return first == null || last == null || first.suspends < 0 || last.suspends < first.suspends ? -1 : last.suspends - first.suspends; }

        /** Geschaetzte Energie je Komponente in Wh (Reihenfolge PARTS). */
        double[] wh(Model m) {
            double[] w = new double[PARTS.length];
            double h = 3.6e6;
            long awake = Math.max(0, awakeMs), sleepMs = awakeMs < 0 ? 0 : Math.max(0, durMs - awakeMs);
            w[0] = (m.displayBase * screenMs + m.displayMax * brightMs) / h;
            w[1] = m.socAwake * awake / h;
            double cpu = 0;
            for (double[] c : cpu()) {
                double f = Double.isNaN(c[1]) || c[2] <= 0 ? 1 : Math.min(1, c[1] / c[2]);
                cpu += c[0] * (c[3] == 1 ? m.big : m.little) * f * f;
            }
            w[2] = cpu / h;
            w[3] = (m.ampIdle * musicMs + m.ampMax * vol2Ms) / h;
            w[4] = (m.wifi * wifiMs + m.wifiConn * wifiConnMs) / h;
            w[5] = m.hotspot * hotspotMs / h;
            w[6] = m.gps * gpsMs / h;
            w[7] = m.sleep * sleepMs / h;
            return w;
        }

        String json(Model m) {
            StringBuilder b = new StringBuilder(1024);
            b.append('{');
            kv(b, "id", id); kv(b, "art", KIND[kind]); kv(b, "offen", open); kv(b, "start", startW); kv(b, "ende", endW);
            kv(b, "fahrt", trip); kv(b, "neustart", reboot);
            kv(b, "dauerS", durMs / 1000); kv(b, "wachS", awakeMs < 0 ? -1 : awakeMs / 1000);
            kv(b, "wachAnteil", awakeMs < 0 || durMs <= 0 ? Double.NaN : (double) awakeMs / durMs);
            kv(b, "bildschirmS", screenMs / 1000); kv(b, "helligkeitMittel", screenMs > 0 ? brightMs / screenMs : Double.NaN);
            kv(b, "audioS", musicMs / 1000); kv(b, "lautstaerkeRms", musicMs > 0 ? Math.sqrt(vol2Ms / musicMs) : Double.NaN);
            kv(b, "wlanS", wifiMs / 1000); kv(b, "wlanVerbundenS", wifiConnMs / 1000); kv(b, "hotspotS", hotspotMs / 1000);
            kv(b, "gpsS", gpsMs / 1000); kv(b, "motorS", engineMs / 1000); kv(b, "appCpuS", appCpuMs / 1000.0);
            kv(b, "spannungStart", voltStart); kv(b, "spannungEnde", voltEnd); kv(b, "spannungMin", voltMin); kv(b, "spannungMax", voltMax);
            kv(b, "spannungVorher", voltBefore); kv(b, "spannungNachher", voltAfter);
            kv(b, "spannungMvProH", durMs >= 600_000 && !Float.isNaN(voltStart) && !Float.isNaN(voltEnd) ? (voltEnd - voltStart) * 1000.0 / (durMs / 3.6e6) : Double.NaN);
            kv(b, "socTempMax", tempMax); kv(b, "socTempMittel", tempN > 0 ? tempSum / tempN : Double.NaN);
            kv(b, "aufwachen", wakeups()); kv(b, "suspends", suspends());
            b.append("\"cpu\":[");
            List<double[]> cs = cpu();
            for (int i = 0; i < cs.size(); i++) {
                double[] c = cs.get(i);
                if (i > 0) b.append(',');
                b.append('{'); kv(b, "rechenS", c[0] / 1000); kv(b, "taktMhzMittel", c[1] / 1000); kv(b, "taktMhzMax", c[2] / 1000); kv(b, "gross", c[3] == 1);
                trim(b); b.append('}');
            }
            b.append("],");
            map(b, "prozesseCpuS", topProc()); map(b, "weckquellenS", topWake());
            double[] w = wh(m); double tot = 0; for (double x : w) tot += x;
            b.append("\"schaetzungWh\":{");
            for (int i = 0; i < PARTS.length; i++) { if (i > 0) b.append(','); b.append('"').append(PARTS[i]).append("\":").append(num(w[i])); }
            b.append("},");
            kv(b, "schaetzungWhGesamt", tot);
            kv(b, "schaetzungWMittel", durMs > 0 ? tot / (durMs / 3.6e6) : Double.NaN);
            trim(b);
            return b.append('}').toString();
        }
    }

    // ------------------------------------------------------------------ Uebersicht ueber viele Segmente
    static final class Totals {
        final long[] durMs = new long[3], awakeMs = new long[3]; final int[] n = new int[3];
        final double[][] wh = new double[3][PARTS.length];
        final double[] mvPerH = new double[3]; final int[] mvN = new int[3];
        final Map<String, Long> proc = new HashMap<>(), wake = new HashMap<>();
        int reboots;

        void add(Segment s, Model m) {
            double mv = s.durMs >= 600_000 && !Float.isNaN(s.voltStart) && !Float.isNaN(s.voltEnd) ? (s.voltEnd - s.voltStart) * 1000.0 / (s.durMs / 3.6e6) : Double.NaN;
            add(s.kind, s.durMs, s.awakeMs, s.reboot, s.wh(m), mv, s.topProc(), s.topWake());
        }
        /** Auch aus gespeicherten Segmentzeilen (Energie liest sie mit org.json). Zeitwerte der Maps in ms. */
        void add(int k, long dur, long awake, boolean reboot, double[] w, double mv, Map<String, Long> procMs, Map<String, Long> wakeMs) {
            if (k < 0 || k > 2) return;
            n[k]++; durMs[k] += Math.max(0, dur); if (awake > 0) awakeMs[k] += awake;
            if (reboot) reboots++;
            for (int i = 0; i < w.length && i < PARTS.length; i++) if (!Double.isNaN(w[i])) wh[k][i] += w[i];
            if (!Double.isNaN(mv)) { mvPerH[k] += mv; mvN[k]++; }
            for (Map.Entry<String, Long> e : procMs.entrySet()) proc.merge(e.getKey(), e.getValue(), Long::sum);
            for (Map.Entry<String, Long> e : wakeMs.entrySet()) wake.merge(e.getKey(), e.getValue(), Long::sum);
        }

        String json() {
            StringBuilder b = new StringBuilder(1024).append('{');
            for (int k = 0; k < 3; k++) {
                b.append('"').append(KIND[k]).append("\":{");
                double tot = 0; for (double x : wh[k]) tot += x;
                kv(b, "segmente", n[k]); kv(b, "dauerH", durMs[k] / 3.6e6);
                kv(b, "wachAnteil", durMs[k] > 0 ? (double) awakeMs[k] / durMs[k] : Double.NaN);
                kv(b, "schaetzungWh", tot); kv(b, "schaetzungWMittel", durMs[k] > 0 ? tot / (durMs[k] / 3.6e6) : Double.NaN);
                kv(b, "spannungMvProH", mvN[k] > 0 ? mvPerH[k] / mvN[k] : Double.NaN);
                b.append("\"anteile\":{");
                for (int i = 0; i < PARTS.length; i++) { if (i > 0) b.append(','); b.append('"').append(PARTS[i]).append("\":").append(num(tot > 0 ? wh[k][i] / tot : 0)); }
                b.append("}},");
            }
            kv(b, "neustarts", reboots);
            map(b, "prozesseCpuS", Segment.delta(null, proc, 12)); map(b, "weckquellenS", Segment.delta(null, wake, 8));
            trim(b);
            return b.append('}').toString();
        }
    }

    // ------------------------------------------------------------------ Persistenz des offenen Segments (eine Zeile)
    static String saveOpen(Segment s) {
        Sample p = s.prev;
        if (p == null) return "";
        return String.join("\t", "k706-energie-offen 1", String.valueOf(s.kind), s.id, s.trip, String.valueOf(s.startW), String.valueOf(s.startE),
                String.valueOf(s.startU), String.valueOf(s.durMs), String.valueOf(s.awakeMs), String.valueOf(s.screenMs), String.valueOf(s.musicMs),
                String.valueOf(s.wifiMs), String.valueOf(s.wifiConnMs), String.valueOf(s.hotspotMs), String.valueOf(s.gpsMs), String.valueOf(s.engineMs),
                String.valueOf(s.appCpuMs), String.valueOf(s.brightMs), String.valueOf(s.vol2Ms), String.valueOf(s.voltStart), String.valueOf(s.voltEnd),
                String.valueOf(s.voltMin), String.valueOf(s.voltMax), String.valueOf(s.voltBefore), String.valueOf(s.tempMax), String.valueOf(s.tempSum), String.valueOf(s.tempN),
                String.valueOf(p.e), String.valueOf(p.u), String.valueOf(p.w),
                s.first == null ? "" : s.first.raw.replace('\n', '\u001f').replace('\t', ' '), String.valueOf(s.first == null ? 0 : s.first.e),
                s.last == null ? "" : s.last.raw.replace('\n', '\u001f').replace('\t', ' '), String.valueOf(s.last == null ? 0 : s.last.e));
    }

    /** null = unlesbar. Das Segment endet mit der gespeicherten letzten Probe (prev ohne Zustaende -> keine Nachrechnung). */
    static Segment loadOpen(String line) {
        if (line == null) return null;
        String[] t = line.split("\t", -1);
        if (t.length != 34 || !t[0].equals("k706-energie-offen 1")) return null;
        try {
            Segment s = new Segment();
            int i = 1;
            s.kind = Integer.parseInt(t[i++]); if (s.kind < 0 || s.kind > 2) return null;
            s.id = t[i++]; s.trip = t[i++];
            s.startW = Long.parseLong(t[i++]); s.startE = Long.parseLong(t[i++]); s.startU = Long.parseLong(t[i++]);
            s.durMs = Long.parseLong(t[i++]); s.awakeMs = Long.parseLong(t[i++]); s.screenMs = Long.parseLong(t[i++]); s.musicMs = Long.parseLong(t[i++]);
            s.wifiMs = Long.parseLong(t[i++]); s.wifiConnMs = Long.parseLong(t[i++]); s.hotspotMs = Long.parseLong(t[i++]); s.gpsMs = Long.parseLong(t[i++]);
            s.engineMs = Long.parseLong(t[i++]); s.appCpuMs = Long.parseLong(t[i++]);
            s.brightMs = Double.parseDouble(t[i++]); s.vol2Ms = Double.parseDouble(t[i++]);
            s.voltStart = Float.parseFloat(t[i++]); s.voltEnd = Float.parseFloat(t[i++]); s.voltMin = Float.parseFloat(t[i++]); s.voltMax = Float.parseFloat(t[i++]);
            s.voltBefore = Float.parseFloat(t[i++]);
            s.tempMax = Float.parseFloat(t[i++]); s.tempSum = Double.parseDouble(t[i++]); s.tempN = Integer.parseInt(t[i++]);
            Sample p = new Sample(); p.e = Long.parseLong(t[i++]); p.u = Long.parseLong(t[i++]); p.w = Long.parseLong(t[i++]);
            s.prev = p; s.lastE = p.e; s.lastU = p.u; s.endW = p.w;
            String f = t[i++]; long fe = Long.parseLong(t[i++]); String l = t[i++]; long le = Long.parseLong(t[i++]);
            if (!f.isEmpty()) s.first = parseSnap(f.replace('\u001f', '\n'), fe);
            if (!l.isEmpty()) s.last = parseSnap(l.replace('\u001f', '\n'), le);
            if (!s.id.matches("[0-9]{8}-[0-9]{6}-[a-z]+")) return null;
            return s;
        } catch (RuntimeException e) { return null; }
    }

    // ------------------------------------------------------------------ JSON-Helfer
    static String num(double v) {
        if (Double.isNaN(v) || Double.isInfinite(v)) return "null";
        if (v == Math.rint(v) && Math.abs(v) < 1e15) return String.valueOf((long) v);
        return String.format(Locale.ROOT, "%.4g", v);
    }
    private static String g(double v) { return num(v); }
    static void kv(StringBuilder b, String k, Object v) {
        b.append('"').append(k).append("\":");
        if (v instanceof String) b.append('"').append(esc((String) v)).append('"');
        else if (v instanceof Double) b.append(num((Double) v));
        else if (v instanceof Float) b.append(num((Float) v));
        else b.append(v);
        b.append(',');
    }
    static void map(StringBuilder b, String k, Map<String, Long> m) {
        b.append('"').append(k).append("\":{");
        boolean first = true;
        for (Map.Entry<String, Long> e : m.entrySet()) {
            if (!first) b.append(',');
            first = false;
            b.append('"').append(esc(e.getKey())).append("\":").append(num(e.getValue() / 1000.0));
        }
        b.append("},");
    }
    static void trim(StringBuilder b) { if (b.length() > 0 && b.charAt(b.length() - 1) == ',') b.setLength(b.length() - 1); }
    static String esc(String s) {
        StringBuilder b = new StringBuilder(s.length());
        for (char c : s.toCharArray()) {
            if (c == '"' || c == '\\') b.append('\\').append(c);
            else if (c < 0x20) b.append(String.format(Locale.ROOT, "\\u%04x", (int) c));
            else b.append(c);
        }
        return b.toString();
    }
}
