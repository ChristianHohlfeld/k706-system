package local.k706.guard;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioManager;
import android.net.wifi.WifiManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.text.SimpleDateFormat;
import java.util.*;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * v2.16 Energie-Audit – Laufzeit (siehe EnergyAudit fuer Messgroessen und Modell, docs/v2.16-energie-audit.md).
 * Eigener Thread; Probe ohne Root alle 15 s solange wach, Root-Momentaufnahme (nur lesen) alle 5 min und an jeder
 * Segmentgrenze. Ablage: files/energie/segmente.jsonl (je abgeschlossenem Segment eine Zeile, ab 1 MB rotiert) und
 * offen.txt (laufendes Segment, jede Minute) – geraetegeschuetzter Speicher, nie im Repo. Lesen: GET /energie
 * (Uebersicht), /energie/segmente.jsonl (Rohzeilen), Diagnose-Seite. Keine Position, nichts an CAN.
 */
final class Energie {
    static final String TAG = "K706Energie";
    static final long SAMPLE_MS = 15_000, SNAP_MS = 5 * 60_000, SAVE_MS = 60_000, VOLT_WAIT_MS = 90_000;
    static final long MAX_FILE = 1_000_000;

    private static volatile Context app;
    private static File dir;
    private static Handler h;
    private static EnergyAudit.Segment cur, awaitVolt;
    private static long awaitUntil, lastSnapE, lastSaveE;
    private static EnergyAudit.Snap lastSnap;
    private static volatile boolean accOff;
    static volatile String openJson = "{}", lastLine = "", state = "startet";
    /** Letztes abgeschlossenes Segment je Art (Diagnose ohne Dateizugriff). */
    private static final String[] lastByKind = new String[3];

    static synchronized void start(Context c) {
        if (h != null) return;
        app = c.getApplicationContext();
        dir = new File(app.createDeviceProtectedStorageContext().getFilesDir(), "energie");
        HandlerThread t = new HandlerThread("energie");
        t.start();
        h = new Handler(t.getLooper());
        IntentFilter f = new IntentFilter();
        f.addAction(Intent.ACTION_SCREEN_ON); f.addAction(Intent.ACTION_SCREEN_OFF);
        f.addAction("com.qf.action.ACC_ON"); f.addAction("com.qf.action.ACC_OFF"); f.addAction("com.qf.action.READY_GO_SLEEP");
        app.registerReceiver(new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent i) {
                String a = String.valueOf(i.getAction());
                if (a.endsWith("ACC_OFF") || a.endsWith("READY_GO_SLEEP")) accOff = true;
                else if (a.endsWith("ACC_ON")) accOff = false;
                tick();                                           // Grenze sofort (vor dem Schlafen bzw. nach dem Wecken)
            }
        }, f, null, h);
        h.post(Energie::boot);
    }

    private static void tick() { h.removeCallbacks(loop); loop.run(); }
    private static final Runnable loop = () -> {
        try { step(); } catch (RuntimeException e) { state = "Fehler: " + e; Log.w(TAG, "step", e); }
        h.postDelayed(Energie.loop, SAMPLE_MS);
    };

    // ------------------------------------------------------------------ Start: offenes Segment fortsetzen oder schliessen
    private static void boot() {
        if (!dir.isDirectory() && !dir.mkdirs()) { state = "Ordner nicht anlegbar"; }
        File f = new File(dir, "offen.txt");
        EnergyAudit.Segment s = null;
        try { if (f.exists()) s = EnergyAudit.loadOpen(new String(java.nio.file.Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).trim()); }
        catch (IOException e) { Log.w(TAG, "offen", e); }
        long nowE = SystemClock.elapsedRealtime(), nowW = System.currentTimeMillis();
        if (s != null) {
            // gleicher Start nur, wenn elapsedRealtime nicht zurueckgesprungen ist und seit der letzten Probe so weit gelaufen
            // ist wie die Wanduhr (+-2 min); sonst Neustart (Strom weg oder Reboot)
            boolean sameBoot = s.lastE <= nowE && Math.abs((nowW - s.endW) - (nowE - s.lastE)) < 120_000;
            if (!sameBoot) {
                s.open = false; s.reboot = true; write(s);
                if (nowW > s.endW) write(EnergyAudit.Segment.gap(s.endW, nowW, id(s.endW, EnergyAudit.STANDBY)));
            } else cur = s;                                       // gleicher Start: Prozess neu, Segment laeuft weiter
        }
        for (String x : lines()) remember(x);
        state = "laeuft";
        loop.run();
    }

    // ------------------------------------------------------------------ eine Probe
    private static void step() {
        Context c = app;
        EnergyAudit.Sample s = sample(c);
        if (s.engine) accOff = false;                             // Motor laeuft -> Zuendung sicher an (falls ACC_ON fehlte)
        String trip = Fahrdaten.currentTrip();
        int kind = trip != null ? EnergyAudit.FAHRT : (!s.screen || accOff) ? EnergyAudit.STANDBY : EnergyAudit.STAND;
        boolean boundary = cur == null || cur.kind != kind || (kind == EnergyAudit.FAHRT && !trip.equals(cur.trip));
        if (boundary) {
            EnergyAudit.Snap sn = snap(s.e);
            if (cur != null) {
                cur.add(s); cur.snap(sn); cur.open = false;
                if (awaitVolt != null) { write(awaitVolt); awaitVolt = null; }   // nie ein wartendes Segment verlieren
                if (cur.kind == EnergyAudit.STANDBY) { awaitVolt = cur; awaitUntil = s.e + VOLT_WAIT_MS; } else write(cur);
            }
            EnergyAudit.Segment n = new EnergyAudit.Segment();
            n.kind = kind; n.trip = trip == null ? "" : trip; n.id = id(s.w, kind);
            if (cur != null) n.voltBefore = cur.voltEnd;
            n.add(s); n.snap(sn);
            cur = n;
        } else {
            cur.add(s);
            if (s.e - lastSnapE >= SNAP_MS) cur.snap(snap(s.e));
        }
        // Standby: erste Ruhespannung nach dem Wecken nachtragen (CAN/MCU melden sich erst nach dem Aufwachen)
        if (awaitVolt != null && (!Float.isNaN(s.volt) || s.e >= awaitUntil)) {
            awaitVolt.voltAfter = s.volt; write(awaitVolt); awaitVolt = null;
        }
        openJson = cur.json(model());
        if (s.e - lastSaveE >= SAVE_MS || boundary) save();
    }

    private static EnergyAudit.Sample sample(Context c) {
        EnergyAudit.Sample s = new EnergyAudit.Sample();
        s.e = SystemClock.elapsedRealtime(); s.u = SystemClock.uptimeMillis(); s.w = System.currentTimeMillis();
        try { s.screen = c.getSystemService(PowerManager.class).isInteractive(); } catch (RuntimeException e) { s.screen = true; }
        try { s.bright = Settings.System.getInt(c.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, -1); } catch (RuntimeException ignored) {}
        try {
            AudioManager am = c.getSystemService(AudioManager.class);
            s.music = am.isMusicActive();
            int mx = am.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
            s.vol = mx > 0 ? am.getStreamVolume(AudioManager.STREAM_MUSIC) / (float) mx : -1;
        } catch (RuntimeException ignored) {}
        try {
            WifiManager wm = (WifiManager) c.getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            s.wifi = wm.isWifiEnabled();
            android.net.wifi.WifiInfo wi = s.wifi ? wm.getConnectionInfo() : null;
            s.wifiConn = wi != null && wi.getNetworkId() != -1;
        } catch (RuntimeException ignored) {}
        s.hotspot = GuardService.status().contains("eigener Hotspot");
        s.gps = Car.fixFresh(5000);
        s.engine = Car.g2show() && Car.rpm > 300;
        float v = Car.displayVolt();
        s.volt = v > 0 ? v : Float.NaN;
        s.appCpuMs = android.os.Process.getElapsedCpuTime();
        return s;
    }

    private static EnergyAudit.Snap snap(long e) {
        lastSnapE = e;
        try { lastSnap = EnergyAudit.parseSnap(Root.sh(EnergyAudit.snapCmd()), e); }
        catch (IOException ex) { Log.w(TAG, "snap", ex); lastSnap = null; }
        return lastSnap;
    }

    // ------------------------------------------------------------------ Ablage
    private static String id(long w, int kind) {
        return new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(new Date(w)) + "-" + EnergyAudit.KIND[kind];
    }

    static EnergyAudit.Model model() {
        Context c = app;
        String spec = null;
        try { spec = c == null ? null : Settings.Global.getString(c.getContentResolver(), "k706_energie_modell"); } catch (RuntimeException ignored) {}
        return EnergyAudit.Model.parse(spec);
    }

    private static void write(EnergyAudit.Segment s) {
        String line = s.json(model());
        lastLine = line;
        remember(line);
        File f = new File(dir, "segmente.jsonl");
        try {
            if (f.length() > MAX_FILE) { File old = new File(dir, "segmente.1.jsonl"); old.delete(); if (!f.renameTo(old)) Log.w(TAG, "rotieren"); }
            try (FileOutputStream o = new FileOutputStream(f, true)) { o.write((line + "\n").getBytes(StandardCharsets.UTF_8)); }
        } catch (IOException e) { state = "Schreibfehler: " + e.getMessage(); Log.w(TAG, "write", e); }
    }

    private static void save() {
        lastSaveE = SystemClock.elapsedRealtime();
        File f = new File(dir, "offen.txt"), t = new File(dir, "offen.tmp");
        try (FileOutputStream o = new FileOutputStream(t)) { o.write(EnergyAudit.saveOpen(cur).getBytes(StandardCharsets.UTF_8)); }
        catch (IOException e) { Log.w(TAG, "save", e); return; }
        if (!t.renameTo(f)) Log.w(TAG, "save rename");
    }

    // ------------------------------------------------------------------ Lesen (HTTP-Thread)
    private static List<String> lines() {
        List<String> l = new ArrayList<>();
        File d = dir;
        if (d == null) return l;
        for (String n : new String[]{"segmente.1.jsonl", "segmente.jsonl"}) {
            File f = new File(d, n);
            if (!f.exists()) continue;
            try (BufferedReader r = new BufferedReader(new InputStreamReader(new FileInputStream(f), StandardCharsets.UTF_8))) {
                for (String x; (x = r.readLine()) != null; ) if (x.startsWith("{") && x.endsWith("}")) l.add(x);
            } catch (IOException e) { Log.w(TAG, "lesen", e); }
        }
        return l;
    }

    private static Map<String, Long> msMap(JSONObject o) {
        Map<String, Long> m = new HashMap<>();
        if (o == null) return m;
        for (Iterator<String> it = o.keys(); it.hasNext(); ) { String k = it.next(); m.put(k, Math.round(o.optDouble(k, 0) * 1000)); }
        return m;
    }

    /** GET /energie: Modell, laufendes Segment, Summen (7 Tage / alles), die letzten 40 Segmente. */
    static String json() {
        List<String> l = lines();
        long since = System.currentTimeMillis() - 7 * 86_400_000L;
        EnergyAudit.Totals week = new EnergyAudit.Totals(), all = new EnergyAudit.Totals();
        for (String x : l) {
            try {
                JSONObject o = new JSONObject(x);
                int k = Arrays.asList(EnergyAudit.KIND).indexOf(o.optString("art"));
                JSONObject w = o.optJSONObject("schaetzungWh");
                double[] wh = new double[EnergyAudit.PARTS.length];
                for (int i = 0; i < wh.length; i++) wh[i] = w == null ? 0 : w.optDouble(EnergyAudit.PARTS[i], 0);
                long dur = o.optLong("dauerS") * 1000, awake = o.optLong("wachS", -1) * 1000;
                double mv = o.optDouble("spannungMvProH", Double.NaN);
                Map<String, Long> pr = msMap(o.optJSONObject("prozesseCpuS")), wk = msMap(o.optJSONObject("weckquellenS"));
                all.add(k, dur, awake, o.optBoolean("neustart"), wh, mv, pr, wk);
                if (o.optLong("ende") >= since) week.add(k, dur, awake, o.optBoolean("neustart"), wh, mv, pr, wk);
            } catch (Exception e) { /* defekte Zeile auslassen */ }
        }
        StringBuilder b = new StringBuilder(64 * 1024).append('{');
        EnergyAudit.kv(b, "version", BuildInfo.VERSION);
        EnergyAudit.kv(b, "zustand", state);
        EnergyAudit.kv(b, "modell", model().describe());
        EnergyAudit.kv(b, "hinweis", "schaetzungWh = Rohmessungen x Modellkoeffizienten (W); kalibrieren: settings put global k706_energie_modell k=v,...");
        b.append("\"jetzt\":").append(openJson).append(',');
        b.append("\"letzte7Tage\":").append(week.json()).append(',');
        b.append("\"gesamt\":").append(all.json()).append(',');
        b.append("\"segmente\":[");
        for (int i = Math.max(0, l.size() - 40), n = 0; i < l.size(); i++, n++) { if (n > 0) b.append(','); b.append(l.get(i)); }
        return b.append("]}").toString();
    }

    /** GET /energie/segmente.jsonl: alle Rohzeilen (aelteste zuerst). */
    static String raw() {
        StringBuilder b = new StringBuilder();
        for (String x : lines()) b.append(x).append('\n');
        return b.toString();
    }

    private static void remember(String line) {
        for (int k = 0; k < 3; k++) if (line.contains("\"art\":\"" + EnergyAudit.KIND[k] + "\"")) synchronized (lastByKind) { lastByKind[k] = line; }
    }

    /** Diagnose-Seite (jede Sekunde): laufendes Segment und letztes Segment je Art, je eine Zeile – nur aus dem Speicher. */
    static List<String> diag() {
        List<String> r = new ArrayList<>();
        r.add("Energie-Audit (" + state + "): jetzt " + brief(openJson));
        String[] l;
        synchronized (lastByKind) { l = lastByKind.clone(); }
        for (int k = 0; k < 3; k++) if (l[k] != null) r.add("Energie letzte " + EnergyAudit.KIND[k] + ": " + brief(l[k]));
        return r;
    }

    private static String brief(String js) {
        try {
            JSONObject o = new JSONObject(js);
            StringBuilder b = new StringBuilder();
            b.append(o.optString("art")).append(' ').append(dur(o.optLong("dauerS")));
            double wa = o.optDouble("wachAnteil", Double.NaN);
            if (!Double.isNaN(wa)) b.append(String.format(Locale.GERMANY, " · wach %.0f %%", wa * 100));
            if (o.optBoolean("neustart")) b.append(" · Neustart/Strom weg");
            double w = o.optDouble("schaetzungWMittel", Double.NaN);
            if (!Double.isNaN(w)) b.append(String.format(Locale.GERMANY, " · ≈%.1f W", w));
            JSONObject wh = o.optJSONObject("schaetzungWh");
            if (wh != null) {
                String top = null; double tv = 0;
                for (Iterator<String> it = wh.keys(); it.hasNext(); ) { String k = it.next(); if (wh.optDouble(k, 0) > tv) { tv = wh.optDouble(k, 0); top = k; } }
                double tot = o.optDouble("schaetzungWhGesamt", 0);
                if (top != null && tot > 0) b.append(String.format(Locale.GERMANY, " · größter Anteil %s %.0f %%", top, tv / tot * 100));
            }
            double t = o.optDouble("socTempMax", Double.NaN);
            if (!Double.isNaN(t)) b.append(String.format(Locale.GERMANY, " · SoC max %.0f °C", t));
            double va = o.optDouble("spannungNachher", Double.NaN), vb = o.optDouble("spannungVorher", Double.NaN);
            if (!Double.isNaN(vb) || !Double.isNaN(va)) b.append(String.format(Locale.GERMANY, " · Spannung %s → %s V", v(vb), v(va)));
            long wk = o.optLong("aufwachen", -1);
            if (wk >= 0) b.append(" · ").append(wk).append(" Aufwachvorgänge");
            return b.toString();
        } catch (Exception e) { return "–"; }
    }
    private static String v(double x) { return Double.isNaN(x) ? "?" : String.format(Locale.GERMANY, "%.1f", x); }
    private static String dur(long s) { return s >= 3600 ? String.format(Locale.GERMANY, "%d h %02d min", s / 3600, s / 60 % 60) : String.format(Locale.GERMANY, "%d min", s / 60); }
}
