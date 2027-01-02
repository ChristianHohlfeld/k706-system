package local.k706.guard;

import android.content.Context;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.util.*;

/**
 * v2.15 Fahrtenbuch-Ansicht: Befehle des nativen Renderers (GlDashView.command) -> eigener Lese-Thread -> Antworten ueber
 * Native.setLines (5 = Liste, 6 = Fahrt, 7 = Messwerte am Cursor). Protokoll und Texte: TripText; Lesen: TripReader.
 *
 *  - command() kehrt sofort zurueck; alle Datei-I/O auf genau einem Worker-Thread. Neueste Anfrage gewinnt: jede Art hat
 *    eine Generation, verspaetete Ergebnisse (andere Generation) werden verworfen, laufende Lesevorgaene brechen ab.
 *  - Kein Netz, kein Start/Ende einer Fahrt. Preise kommen nur aus dem eingefrorenen Zusatzdatensatz (FuelStore).
 *  - v2.16: Liter aus den Motordaten (FuelModel; alte Fahrten beim Lesen nachgerechnet, nur im Speicher), Tankabgleich ueber
 *    alle Zusammenfassungen (zwischengespeichert, neu bei geaendertem Ordner). Kein Verbrauchsprofil mehr.
 *  - v2.16: Loeschen einer Fahrt (Chris: "Eintraege aus dem Fahrtenbuch loeschen") – einziger Schreibzugriff, auf dem
 *    Schreib-Thread des Fahrtenbuchs (Fahrdaten.deleteTrip); laufende/fortsetzbare Fahrt nie.
 *  - Keine Koordinaten im Log.
 */
final class TripBridge {
    static final int CMD_TRIP_LIST = 9, CMD_TRIP_OPEN = 10, CMD_TRIP_WINDOW = 11, CMD_TRIP_CANCEL = 12, CMD_TRIP_DELETE = 13, CMD_TRIP_LIVE = 15;
    /** v2.19 Streckenkarte: Flags fuer Native.tripGeo (wie TG_* in tripmap.h). */
    static final int TG_LIVE = 1, TG_PAUSED = 2, TG_DAMAGED = 4, TG_GPSOFF = 8, TG_ENDPOINTS = 16;
    static final int KIND_LIST = 5, KIND_TRIP = 6, KIND_WINDOW = 7;
    static final String TAG = "K706Trip";
    static final long THUMB_MAX_BYTES = 2L << 20, THUMB_MAX_PLAIN = 4L << 20, LOADING_MS = 250, READY_WAIT_MS = 15_000;
    static final int THUMB_ROWS = 4, MODEL_ROWS = 8;

    private static final Object lk = new Object();
    private static volatile Context app;
    private static Thread worker;
    private static Job nList, nOpen, nWin, nDel, nLive;
    private static int gList, gOpen, gWin, gDel;
    /** v2.19: zuletzt an den Renderer gemeldeter Kartenindex (Pfad + meta.txt-Stand). */
    private static String mapKey;
    /** v2.16: Hinweis nach dem Loeschen fuer die naechste Liste (einmalig). */
    private static String notice;
    /** v2.16: Tankabgleich (Schluessel = Anzahl/letzte Aenderung der Zusammenfassungen) und Modellwerte alter Fahrten. */
    private static FuelModel.Cal cal; private static String calKey = "";
    private static final LinkedHashMap<String, TripText.Model> models = new LinkedHashMap<String, TripText.Model>(64, 0.75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, TripText.Model> e) { return size() > 512; }
    };
    /** Cache (unter lk): zuletzt gelesene Fahrt und Miniaturen (LRU 24). */
    private static TripReader.Detail cur;
    private static final LinkedHashMap<String, String> thumbs = new LinkedHashMap<String, String>(32, 0.75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, String> e) { return size() > 24; }
    };

    private TripBridge() {}

    private static final class Job {
        final int cmd, arg, gen; final String s;
        Job(int cmd, int arg, String s, int gen) { this.cmd = cmd; this.arg = arg; this.s = s == null ? "" : s; this.gen = gen; }
    }

    /** UI-Thread (GlDashView.command): nur einreihen. */
    static void command(Context ctx, int cmd, int arg, String s) {
        if (ctx != null && app == null) app = ctx.getApplicationContext();
        synchronized (lk) {
            switch (cmd) {
                case CMD_TRIP_LIST:
                    nList = new Job(cmd, arg, s, ++gList);
                    ++gOpen; ++gWin; nOpen = null; nWin = null;              // Detail verlassen
                    break;
                case CMD_TRIP_OPEN:
                    nOpen = new Job(cmd, arg, s, ++gOpen);
                    ++gList; nList = null;                                  // Miniaturen der Liste abbrechen
                    break;
                case CMD_TRIP_WINDOW:
                    nWin = new Job(cmd, arg, s, ++gWin);
                    break;
                case CMD_TRIP_CANCEL:
                    cancelLocked();
                    return;
                case CMD_TRIP_LIVE:                                          // v2.19: Zwischenstand der laufenden Fahrt (<= 1 Hz)
                    if (!FahrdatenStore.validId(s == null ? null : s.trim())) return;
                    nLive = new Job(cmd, arg, s.trim(), gOpen);
                    break;
                case CMD_TRIP_DELETE:
                    if (!FahrdatenStore.validId(s == null ? null : s.trim())) return;
                    nDel = new Job(cmd, arg, s.trim(), ++gDel);
                    ++gOpen; ++gWin; nOpen = null; nWin = null;              // die Fahrt ist danach weg
                    break;
                default:
                    return;
            }
            if (worker == null) {
                worker = new Thread(TripBridge::loop, "k706-fahrtenbuch");
                worker.setDaemon(true);
                worker.setPriority(Thread.NORM_PRIORITY - 1);
                worker.start();
            }
            lk.notifyAll();
        }
    }

    /** Laeuft gerade eine Aufnahme? (Punkt "Läuft" am Fahrtenbuch.) Ohne I/O. */
    static boolean recording() {
        return Fahrdaten.laeuft();      // 2.22.8: kein Warten im UI-Thread (jede Sekunde in den Einstellungen)
    }

    /** Seite verlassen/verborgen: grosse Auftraege abbrechen, spaete Ergebnisse verwerfen. */
    static void cancelAll() {
        synchronized (lk) { cancelLocked(); }
    }

    private static void cancelLocked() {
        ++gList; ++gOpen; ++gWin;
        nList = nOpen = nWin = nLive = null;
        cur = null;                                                         // Speicher freigeben
    }

    // ------------------------------------------------------------------ Worker
    private static void loop() {
        while (true) {
            Job j;
            synchronized (lk) {
                while ((j = take()) == null) { try { lk.wait(); } catch (InterruptedException e) { return; } }
            }
            try {
                if (j.cmd == CMD_TRIP_LIST) list(j);
                else if (j.cmd == CMD_TRIP_DELETE) delete(j);
                else if (j.cmd == CMD_TRIP_OPEN) open(j);
                else if (j.cmd == CMD_TRIP_LIVE) liveUpdate(j);
                else window(j);
            } catch (Throwable t) {
                Log.w(TAG, "Auftrag " + j.cmd + ": " + t.getClass().getSimpleName());
                if (j.cmd == CMD_TRIP_OPEN) publish(KIND_TRIP, Collections.singletonList("D\t" + j.arg + "\t" + safeId(j.s) + "\terror"), j);
                else if (j.cmd == CMD_TRIP_LIST) publish(KIND_LIST, Collections.singletonList(TripText.listHead(j.arg, 0, "error", "Fahrtenbuch konnte nicht gelesen werden")), j);
            }
        }
    }

    private static Job take() {
        Job j;
        if (nDel != null) { j = nDel; nDel = null; return j; }           // vor der Liste, die der Renderer gleich danach anfordert
        if (nOpen != null) { j = nOpen; nOpen = null; return j; }
        if (nLive != null) { j = nLive; nLive = null; return j; }
        if (nWin != null) { j = nWin; nWin = null; return j; }
        if (nList != null) { j = nList; nList = null; return j; }
        return null;
    }

    private static boolean current(Job j) {
        synchronized (lk) {
            switch (j.cmd) {
                case CMD_TRIP_LIST: return j.gen == gList;
                case CMD_TRIP_OPEN: case CMD_TRIP_LIVE: return j.gen == gOpen;
                case CMD_TRIP_DELETE: return true;                              // nie verwerfen
                default: return j.gen == gWin;
            }
        }
    }

    private static void publish(int kind, List<String> lines, Job j) {
        if (!current(j)) return;
        if (!Native.loaded) return;
        try { Native.setLines(kind, lines.toArray(new String[0])); }
        catch (Throwable t) { Log.w(TAG, "setLines " + kind + ": " + t.getClass().getSimpleName()); }
    }

    private static String safeId(String id) { return FahrdatenStore.validId(id) ? id : ""; }

    static TripReader.Live live() {
        Fahrdaten.Snap s = Fahrdaten.snap();
        TripReader.Live l = new TripReader.Live();
        l.runId = s.tripId; l.pendingId = s.pendingId; l.confirmedId = s.confirmedId; l.confirmedLen = s.confirmedLen; l.recordOn = s.recordOn;
        if (s.tripId != null) { l.runStartWall = s.t0W; l.runRelMs = Math.max(0, SystemClock.elapsedRealtime() - s.t0E); }
        return l;
    }

    /** Wartet (abbrechbar), bis der Fahrtenbuch-Dienst seinen Ordner hat; null = nicht bereit/abgebrochen. */
    private static File dir(Job j, Runnable loading) {
        long t0 = SystemClock.uptimeMillis();
        boolean sent = false;
        File d;
        while ((d = Fahrdaten.dir()) == null) {
            if (!current(j)) return null;
            if (!sent) { loading.run(); sent = true; }
            if (SystemClock.uptimeMillis() - t0 > READY_WAIT_MS) return null;
            try { Thread.sleep(300); } catch (InterruptedException e) { return null; }
        }
        return d;
    }

    /** v2.16 Tankabgleich ueber alle Zusammenfassungen; neu berechnet, wenn sich Anzahl oder Aenderungszeit aendern. */
    static FuelModel.Cal cal(File d) {
        File[] fs = d.listFiles();
        int n = 0; long mod = 0;
        if (fs != null) for (File f : fs) {
            String nm = f.getName();
            if (!nm.endsWith(FahrdatenStore.JSON) || nm.endsWith(FuelStore.SUFFIX)) continue;
            n++; mod = Math.max(mod, f.lastModified());
        }
        String key = n + ":" + mod;
        synchronized (lk) { if (cal != null && key.equals(calKey)) return cal; }
        FuelModel.Cal c = FuelModel.calibrate(d, Fahrdaten.MAX_TRIPS + 16);
        synchronized (lk) { cal = c; calKey = key; }
        return c;
    }

    // ------------------------------------------------------------------ Liste
    private static void list(Job j) {
        int offset = Math.max(0, j.arg);
        File d = dir(j, () -> publish(KIND_LIST, Collections.singletonList(TripText.listHead(offset, 0, "loading", "Fahrten werden geladen")), j));
        if (d == null) {
            if (current(j)) publish(KIND_LIST, Collections.singletonList(TripText.listHead(offset, 0, "error", "Fahrtenbuch nicht bereit · Erneut versuchen")), j);
            return;
        }
        TripReader.Live live = live();
        TripReader.Page p = TripReader.list(d, live, offset, TripText.LIST_PAGE);
        if (p.error) { publish(KIND_LIST, Collections.singletonList(TripText.listHead(offset, 0, "error", "Fahrtenbuch konnte nicht gelesen werden")), j); return; }
        FuelModel.Cal fc = cal(d);
        List<TripReader.Item> items = p.items;
        String[] thumb = new String[items.size()];
        TripText.Model[] mdl = new TripText.Model[items.size()];
        String note;
        synchronized (lk) {
            for (int i = 0; i < items.size(); i++) { thumb[i] = thumbs.get(key(items.get(i))); mdl[i] = models.get(key(items.get(i))); }
            note = notice; notice = null;
        }
        publish(KIND_LIST, listLines(d, p, live, fc, thumb, mdl, note), j);
        // Miniaturen der ersten sichtbaren Zeilen (grosse Archive ueberspringen, nie unvollstaendig als ganze Spur)
        boolean changed = false;
        for (int i = 0; i < Math.min(THUMB_ROWS, items.size()); i++) {
            if (!current(j)) return;
            TripReader.Item it = items.get(i);
            if (thumb[i] != null || !it.csvExists || it.csvBytes > THUMB_MAX_BYTES) continue;
            TripReader.Opt o = new TripReader.Opt();
            o.routeOnly = true; o.maxPlain = THUMB_MAX_PLAIN;
            String enc = "";
            try {
                TripReader.Detail td = TripReader.read(d, it.id, live, () -> !current(j), o);
                if (td == null) { if (!current(j)) return; }
                else if (!td.truncatedByLimit) enc = TripReader.thumb(TripReader.route(td, TripReader.THUMB_PTS, TripText.THUMB_TOL));
            } catch (IOException e) { enc = ""; }
            thumb[i] = enc;
            synchronized (lk) { thumbs.put(key(it), enc); }
            if (!enc.isEmpty()) changed = true;
        }
        // v2.16: Liter alter Fahrten (vor 2.16 ohne Modellwert in der Zusammenfassung) aus dem Archiv nachrechnen, nur im Speicher
        for (int i = 0; i < Math.min(MODEL_ROWS, items.size()); i++) {
            if (!current(j)) return;
            TripReader.Item it = items.get(i);
            boolean known;
            synchronized (lk) { known = models.containsKey(key(it)); }
            if (known || FuelModel.summaryUL(it.sum) >= 0 || !it.csvExists || it.csvBytes > THUMB_MAX_BYTES || it.run) continue;
            TripReader.Opt o = new TripReader.Opt();
            o.maxPlain = THUMB_MAX_PLAIN;
            TripText.Model m = null;
            try {
                TripReader.Detail td = TripReader.read(d, it.id, live, () -> !current(j), o);
                if (td == null) { if (!current(j)) return; }
                else m = TripText.Model.of(td);
            } catch (IOException e) { m = null; }
            mdl[i] = m;
            synchronized (lk) { models.put(key(it), m); }
            if (m != null) changed = true;
        }
        if (changed) publish(KIND_LIST, listLines(d, p, live, fc, thumb, mdl, null), j);
    }

    private static String key(TripReader.Item it) { return it.id + ":" + it.csvBytes + ":" + (it.sum == null ? "" : it.sum.get("gps")); }

    private static List<String> listLines(File d, TripReader.Page p, TripReader.Live live, FuelModel.Cal fc, String[] thumb, TripText.Model[] mdl, String note) {
        List<String> o = new ArrayList<>(p.items.size() + 1);
        String state, hint = null;
        if (p.total == 0) { state = live.recordOn ? "empty" : "off"; hint = live.recordOn ? "Noch keine Fahrten · Die Aufzeichnung beginnt mit dem Motorstart" : "Noch keine Fahrten · Aufzeichnung aus"; }
        else { state = live.recordOn ? "ok" : "off"; if (!live.recordOn) hint = "Aufzeichnung aus · gespeicherte Fahrten bleiben sichtbar"; }
        if (note != null) hint = note;
        o.add(TripText.listHead(p.offset, p.total, state, hint));
        for (int i = 0; i < p.items.size(); i++) {
            TripReader.Item it = p.items.get(i);
            TripText.View v = TripText.view(it, live, null);
            String[] st = TripText.status(v, null);
            FuelCalc.Result fr = TripText.fuel(it.sum, v, FuelStore.read(d, it.id), fc, mdl[i]);
            o.add(TripText.listRow(v, st, fr, thumb[i]));
        }
        return o;
    }

    // ------------------------------------------------------------------ Fahrt
    private static void open(Job j) {
        final int req = j.arg;
        final String id = j.s.trim();
        if (!FahrdatenStore.validId(id)) { publish(KIND_TRIP, Collections.singletonList("D\t" + req + "\t\tgone"), j); return; }
        List<String> loading = Collections.singletonList("D\t" + req + "\t" + id + "\tloading");
        File d = dir(j, () -> publish(KIND_TRIP, loading, j));
        if (d == null) { publish(KIND_TRIP, Collections.singletonList("D\t" + req + "\t" + id + "\terror"), j); return; }
        TripReader.Live live = live();
        final long t0 = SystemClock.uptimeMillis();
        final boolean[] sent = {false};
        TripReader.Detail det;
        try {
            det = detail(d, id, live, () -> {
                if (!current(j)) return true;
                if (!sent[0] && SystemClock.uptimeMillis() - t0 > LOADING_MS) { sent[0] = true; publish(KIND_TRIP, loading, j); }
                return false;
            });
        } catch (IOException e) {
            boolean gone = !new File(d, id + FahrdatenStore.CSV).exists();
            publish(KIND_TRIP, Collections.singletonList("D\t" + req + "\t" + id + "\t" + (gone ? "gone" : "error")), j);
            return;
        }
        if (!current(j)) return;
        if (det == null) { publish(KIND_TRIP, Collections.singletonList("D\t" + req + "\t" + id + "\tgone"), j); return; }
        TripText.View v = TripText.view(det.item, live, det);
        FuelModel.Cal fc = cal(d);
        FuelStore.Rec rec = FuelStore.read(d, id);
        TripText.Model m = TripText.Model.of(det);
        if (m != null && !det.item.run && FuelModel.summaryUL(det.item.sum) < 0) synchronized (lk) { models.put(key(det.item), m); }
        FuelCalc.Result fr = TripText.fuel(det.item.sum, v, rec, fc, m);
        publish(KIND_TRIP, TripText.detail(req, det, v, fr, rec, fc), j);
        mapIndex();
        geo(req, det, v, j);
    }

    // ------------------------------------------------------------------ v2.19 Streckenkarte
    /** Positionen der geoeffneten Fahrt an den nativen Kartenaufbau (nur lokal; laufende Fahrt fuehrt der Renderer mit dem Ring zusammen). */
    private static void geo(int req, TripReader.Detail det, TripText.View v, Job j) {
        if (!current(j) || !Native.loaded) return;
        TripReader.Geo g = TripReader.geo(det, det.item == null ? null : det.item.sum, v.durMs);
        int flags = 0;
        if (det.item != null && det.item.run) flags |= TG_LIVE;
        if (det.item != null && det.item.pause) flags |= TG_PAUSED;
        if (det.tailBad) flags |= TG_DAMAGED;
        if (det.gpsOff || !v.gps) flags |= TG_GPSOFF;
        if (g.endpoints) flags |= TG_ENDPOINTS;
        int n = g.n;
        try {
            Native.tripGeo(req, v.id, flags, v.durMs, Double.isNaN(v.km) ? -1 : v.km, Arrays.copyOf(g.ms, n), Arrays.copyOf(g.lat, n),
                    Arrays.copyOf(g.lon, n), Arrays.copyOf(g.kmh, n), Arrays.copyOf(g.course, n), Arrays.copyOf(g.flags, n));
        } catch (Throwable t) { Log.w(TAG, "tripGeo: " + t.getClass().getSimpleName()); }
    }

    /** Zwischenstand der laufenden Fahrt aus dem Speicher von Fahrdaten (keine Archiv-I/O), nur fuer die geoeffnete Fahrt. */
    private static void liveUpdate(Job j) {
        String state = Fahrdaten.liveState(j.s);
        File d = Fahrdaten.dir();
        if (d == null || !current(j)) return;
        if (state == null) {
            // Fahrt beendet oder pausiert: einmal die gesicherte Fahrt neu oeffnen (Gesamtansicht, Groesse bleibt) – erst wenn
            // ihre Zusammenfassung geschrieben ist bzw. sie als fortsetzbar gilt; bis dahin fragt der Renderer weiter (<= 1 Hz)
            Fahrdaten.Snap sn = Fahrdaten.snap();
            if (j.s.equals(sn.tripId)) return;
            if (j.s.equals(sn.pendingId) || new File(d, j.s + FahrdatenStore.JSON).isFile()) open(new Job(CMD_TRIP_OPEN, j.arg, j.s, j.gen));
            return;
        }
        Map<String, String> sum = FahrdatenStore.parseFlat(state);
        if (sum == null || !j.s.equals(sum.get("id"))) return;
        TripReader.Item it = new TripReader.Item();
        it.id = j.s; it.sum = sum; it.run = true; it.fromOpen = true; it.csvExists = true;
        TripReader.Detail det;
        FuelModel.Cal fc;
        synchronized (lk) { det = cur != null && j.s.equals(cur.id) ? cur : null; fc = cal; }
        TripText.View v = TripText.view(it, live(), det);
        FuelStore.Rec rec = FuelStore.read(d, j.s);
        FuelCalc.Result fr = TripText.fuel(sum, v, rec, fc, null);
        publish(KIND_TRIP, TripText.live(j.arg, v, fr, rec, fc), j);
        mapIndex();
    }

    /** Vorhandenen Offline-Index (wie SpeedLimit: <extern>/osm, meta.txt mit OpenStreetMap-Quelle) dem Kartendienst melden. */
    private static long mapCheckAt;

    /**
     * 2.21.1: Index ohne geoeffnetes Fahrtenbuch melden. Bis 2.21.0 erfuhr der Kartendienst den Index erst beim Oeffnen einer
     * Fahrt; nach jedem Neustart der App zeigte die Minimap auf HOME deshalb "Keine Kartendaten". Car ruft das im
     * Sekundentakt; geprueft wird wie bisher hoechstens alle 60 s.
     */
    static void mapIndex(Context ctx) {
        if (ctx != null && app == null) app = ctx.getApplicationContext();
        mapIndex();
    }

    private static void mapIndex() {
        Context c = app;
        if (c == null || !Native.loaded) return;
        long now = SystemClock.elapsedRealtime();
        synchronized (lk) { if (mapKey != null && now - mapCheckAt < 60_000) return; mapCheckAt = now; }   // wie SpeedLimit: 60 s
        File base = c.getExternalFilesDir(null);
        File root = base == null ? null : new File(base, "osm"), m = root == null ? null : new File(root, "meta.txt");
        String path = "", stand = ""; long stamp = 0;
        if (m != null && m.isFile() && new File(root, "tiles").isDirectory() && m.length() < 64 * 1024) {
            try {
                String meta = new String(FahrdatenStore.readAll(m), java.nio.charset.StandardCharsets.UTF_8);
                if (meta.contains("OpenStreetMap")) {
                    path = root.getAbsolutePath(); stamp = m.lastModified();
                    for (String line : meta.split("\n")) if (line.startsWith("datenstand=")) stand = line.substring(11).trim();
                }
            } catch (IOException e) { path = ""; }
        }
        String key = path + "|" + stamp + "|" + stand;
        synchronized (lk) { if (key.equals(mapKey)) return; mapKey = key; }
        try { Native.mapIndex(path, stamp, stand); } catch (Throwable t) { Log.w(TAG, "mapIndex: " + t.getClass().getSimpleName()); }
    }

    // ------------------------------------------------------------------ v2.16 Loeschen
    private static void delete(Job j) {
        String id = j.s;
        String r = Fahrdaten.deleteTrip(id, 5_000);
        synchronized (lk) {
            if (cur != null && id.equals(cur.id)) cur = null;
            thumbs.keySet().removeIf(k -> k.startsWith(id + ":"));
            models.keySet().removeIf(k -> k.startsWith(id + ":"));
            cal = null; calKey = "";
            notice = TripText.deleteNotice(r);
        }
        Log.i(TAG, "Fahrt loeschen: " + r);
    }

    /** Gelesene Fahrt aus dem Cache, solange das Archiv unveraendert ist (Zusammenfassung immer frisch). */
    private static TripReader.Detail detail(File d, String id, TripReader.Live live, TripReader.Cancel c) throws IOException {
        File csv = new File(d, id + FahrdatenStore.CSV);
        TripReader.Detail k;
        synchronized (lk) { k = cur; }
        if (k != null && k.id.equals(id) && csv.length() == k.csvBytes && csv.lastModified() == k.csvModified && !k.pending) {
            TripReader.Item it = TripReader.item(d, id, live);
            if (it != null && it.csvExists) { k.item = it; return k; }
        }
        TripReader.Detail r = TripReader.read(d, id, live, c, new TripReader.Opt());
        if (r != null) synchronized (lk) { cur = r; }
        return r;
    }

    // ------------------------------------------------------------------ Cursor
    private static void window(Job j) {
        String[] p = j.s.split("\t");
        String id = p[0].trim();
        int req;
        try { req = p.length > 1 ? Integer.parseInt(p[1].trim()) : 0; } catch (NumberFormatException e) { req = 0; }
        if (!FahrdatenStore.validId(id)) return;
        File d = Fahrdaten.dir();
        if (d == null) return;
        TripReader.Live live = live();
        TripReader.Detail det;
        try { det = detail(d, id, live, () -> !current(j)); } catch (IOException e) { return; }
        if (det == null || !current(j)) return;
        TripText.View v = TripText.view(det.item, live, det);
        publish(KIND_WINDOW, TripText.window(req, det, v, Math.max(0, j.arg)), j);
    }
}
