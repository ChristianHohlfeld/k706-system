package local.k706.guard;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.SystemClock;
import android.util.Log;
import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/**
 * Server-Seite des Systems: winziger HTTP-Endpunkt auf 127.0.0.1:8706 (v2.4: nur Loopback; mag liest
 * ueber "adb forward"; zusaetzlich per iptables abgesichert, siehe Root.firewall).
 *
 * v2.11 (Astra-Gegencheck 03): standardmaessig geschlossen. Jeder Endpunkt verlangt den Zugangsschluessel im Header
 * "X-K706-Key" (Datei files/fahrdaten.key, 32 hex, nur App/root lesbar; nie in der URL). Ohne gueltigen Schluessel:
 * 401 fuer bekannte, 404 fuer unbekannte Pfade – weder Status, Bilder noch Benchmarks. mag liest den Schluessel per
 * Root-ADB und fragt ueber "adb forward tcp:18706 tcp:8706" (ops/k706-state.sh, ops/k706-fahrdaten.sh).
 *   GET /state           -> JSON mit den Live-Werten (ohne Medien, Tempolimit-Trace und Rohbytes)
 *   GET /state?diag=1    -> zusaetzlich Medien, Trace, Rohframes (gezielte Diagnose)
 *   GET /dash.png        -> das Dashboard, auf dem Geraet offscreen gerendert (1280x720; v2.6 nativ, ?renderer=java = Canvas)
 *   GET /fft-bench       -> Lasttest, nur wenn zusaetzlich "settings put global k706_diag 1" gesetzt ist
 *   GET /fahrdaten…      -> privates Fahrtenbuch (siehe fahrdaten())
 */
final class Http {
    static final int PORT = 8706;
    private static Thread t;

    static final String KEY_HEADER = "x-k706-key";

    static synchronized void start(Context c) {
        if (t != null) return;
        final Context app = c.getApplicationContext();
        try { Fahrdaten.key(app); } catch (Throwable e) { Log.w("K706Http", "key", e); }   // Schluesseldatei vorab anlegen
        t = new Thread(() -> {
            while (true) {
                try (ServerSocket ss = new ServerSocket()) {
                    ss.setReuseAddress(true);
                    ss.bind(new InetSocketAddress(InetAddress.getLoopbackAddress(), PORT));   // v2.4: nur Loopback
                    while (true) {
                        Socket s = ss.accept();
                        if (!allowed(s.getInetAddress())) { s.close(); continue; }
                        try { serve(app, s); } catch (Exception e) { Log.w("K706Http", e); } finally { s.close(); }
                    }
                } catch (Exception e) {
                    Log.w("K706Http", e);
                    SystemClock.sleep(10_000);
                }
            }
        }, "http");
        t.setDaemon(true);
        t.start();
    }

    private static boolean allowed(InetAddress a) { return a.isLoopbackAddress(); }

    private static void serve(Context app, Socket s) throws IOException {
        s.setSoTimeout(5000);
        BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.US_ASCII));
        String line = r.readLine();
        if (line == null) return;
        String path = line.split(" ").length > 1 ? line.split(" ")[1] : "/";
        String key = null;
        for (int i = 0; i < 40; i++) {                       // Kopfzeilen bis zur Leerzeile (begrenzt)
            String hl = r.readLine();
            if (hl == null || hl.isEmpty()) break;
            int c = hl.indexOf(':');
            if (c > 0 && hl.substring(0, c).trim().toLowerCase(Locale.ROOT).equals(KEY_HEADER)) key = hl.substring(c + 1).trim();
        }
        OutputStream o = s.getOutputStream();
        String route = route(path);
        if (route == null) { status(o, 404, "{\"error\":\"unbekannt\"}"); o.flush(); return; }
        if (!Fahrdaten.keyOk(app, key)) { status(o, 401, "{\"error\":\"Schluessel fehlt oder falsch\"}"); o.flush(); return; }
        if (route.equals("fahrdaten")) { fahrdaten(app, path, o); o.flush(); return; }
        if (route.equals("energie")) {                                    // v2.16 Energie-Audit (Schluessel wie /state)
            boolean raw = path.startsWith("/energie/segmente.jsonl");
            send(o, raw ? "application/x-ndjson; charset=utf-8" : "application/json; charset=utf-8",
                    (raw ? Energie.raw() : Energie.json()).getBytes(StandardCharsets.UTF_8));
            o.flush();
            return;
        }
        // 3D-Fahrt (2.21): same key and firewall as the energy export above.
        if (route.equals("fahrt3d")) {
            send(o, "application/x-ndjson; charset=utf-8", Fahrt3d.raw().getBytes(StandardCharsets.UTF_8));
            o.flush(); return;
        }
        if (route.equals("state")) {
            byte[] j = json(path.contains("diag=1")).getBytes(StandardCharsets.UTF_8);
            head(o, "application/json; charset=utf-8", j.length);
            o.write(j);
            o.flush();
            return;
        }
        if (route.equals("fft-bench") && !"1".equals(android.provider.Settings.Global.getString(app.getContentResolver(), "k706_diag"))) {
            status(o, 403, "{\"error\":\"Diagnose aus (settings put global k706_diag 1)\"}"); o.flush(); return;
        }
        if (path.startsWith("/dash.png") && Native.active && !path.contains("renderer=java")) {
            // v2.6: Vorschau mit dem nativen Renderer (eigener Offscreen-Painter im Render-Thread, Vordergrund unberuehrt)
            int theme = path.contains("theme=day") ? 1 : path.contains("theme=night") ? 2 : 0;
            int mode = DashView.Painter.HOME;
            if (path.contains("mode=apps")) { mode = DashView.Painter.APPS; GlDashView.sendApps(new DashView.Painter(app)); }
            else if (path.contains("mode=settings")) { mode = DashView.Painter.SETTINGS; Native.setLines(1, DashView.Painter.settingsLines()); }
            else if (path.contains("mode=designs")) mode = DashView.Painter.DESIGNS;
            else if (path.contains("mode=theme")) mode = DashView.Painter.THEME;
            else if (path.contains("mode=garage")) mode = DashView.Painter.GARAGE;
            else if (path.contains("mode=diag")) {
                mode = DashView.Painter.DIAG;
                Native.setLines(0, DashView.Painter.diagLines(Prefs.get(app), "v" + BuildInfo.VERSION, DashView.Painter.updateStatus(app)).toArray(new String[0]));
            }
            java.util.regex.Matcher lm = java.util.regex.Pattern.compile("limit=(\\d{2,3})").matcher(path);
            int limit = lm.find() ? Integer.parseInt(lm.group(1)) : -1;
            byte[] rgba = Native.offscreen(1280, 720, theme, mode, limit);
            if (rgba == null) { byte[] j = "{\"error\":\"offscreen\"}".getBytes(StandardCharsets.UTF_8); head(o, "application/json; charset=utf-8", j.length); o.write(j); o.flush(); return; }
            Bitmap bm = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
            bm.copyPixelsFromBuffer(java.nio.ByteBuffer.wrap(rgba));
            ByteArrayOutputStream png = new ByteArrayOutputStream();
            bm.compress(Bitmap.CompressFormat.PNG, 100, png);
            bm.recycle();
            head(o, "image/png", png.size());
            png.writeTo(o);
        } else if (path.startsWith("/dash.png")) {
            Bitmap bm = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
            DashView.Painter p = new DashView.Painter(app);
            // Vorschau ohne Eingriff in den Vordergrund: /dash.png?mode=apps|settings|diag&theme=day|night
            if (path.contains("theme=day")) p.forced = DashView.Painter.derive(DashView.Painter.DAY, Prefs.get(app).getInt("accent", 0), Prefs.get(app).getInt("surface", 0), Prefs.get(app).getInt("accent_custom", DashView.Painter.DEFAULT_CUSTOM));
            else if (path.contains("theme=night")) p.forced = DashView.Painter.derive(DashView.Painter.NIGHT, Prefs.get(app).getInt("accent", 0), Prefs.get(app).getInt("surface", 0), Prefs.get(app).getInt("accent_custom", DashView.Painter.DEFAULT_CUSTOM));
            if (path.contains("mode=apps")) { p.mode = DashView.Painter.APPS; p.loadAppsNow(); }
            else if (path.contains("mode=settings")) p.mode = DashView.Painter.SETTINGS;
            else if (path.contains("mode=theme")) p.mode = DashView.Painter.THEME;
            java.util.regex.Matcher lm = java.util.regex.Pattern.compile("limit=(\\d{2,3})").matcher(path);
            if (lm.find()) p.previewLimit = Integer.parseInt(lm.group(1));
            else if (path.contains("mode=diag")) p.mode = DashView.Painter.DIAG;
            p.draw(new Canvas(bm), 1280, 720, false, 0);
            ByteArrayOutputStream png = new ByteArrayOutputStream();
            bm.compress(Bitmap.CompressFormat.PNG, 100, png);
            bm.recycle();
            head(o, "image/png", png.size());
            png.writeTo(o);
        } else if (route.equals("fft-bench")) {
            byte[] j = Fft.bench(EngineSound.N, 500).getBytes(StandardCharsets.UTF_8);
            head(o, "application/json; charset=utf-8", j.length);
            o.write(j);
        }
        o.flush();
    }

    /** v2.11: bekannte Pfade -> Route; alles andere (auch "/") ist unbekannt -> 404. */
    static String route(String path) {
        String p = path.contains("?") ? path.substring(0, path.indexOf('?')) : path;
        if (p.equals("/fahrt3d/messung.jsonl")) return "fahrt3d"; // 3D-Fahrt (2.21)
        if (p.equals("/state")) return "state";
        if (p.equals("/dash.png")) return "dash";
        if (p.equals("/fft-bench")) return "fft-bench";
        if (p.equals("/fahrdaten") || p.startsWith("/fahrdaten/")) return "fahrdaten";
        if (p.equals("/energie") || p.equals("/energie/segmente.jsonl")) return "energie";     // v2.16
        return null;
    }

    /**
     * v2.8 Privates Fahrtenbuch (siehe Fahrdaten). Nur mit Schluessel (v2.11: Header X-K706-Key, nicht mehr ?key=):
     *   GET /fahrdaten                    Index (Fahrten mit Zusammenfassung, laufende Fahrt)
     *   GET /fahrdaten/schema             Spaltenbeschreibung
     *   GET /fahrdaten/<id>.csv.gz        Rohdaten einer Fahrt (gzip; die laufende Fahrt bis zum letzten Schreiben)
     *   GET /fahrdaten/<id>.json          Zusammenfassung
     * Der Server lauscht nur auf Loopback; von aussen sperrt iptables (Root.firewall). mag kommt per adb forward.
     */
    static void fahrdaten(Context app, String path, OutputStream o) throws IOException {
        String p = path.contains("?") ? path.substring(0, path.indexOf('?')) : path;     // Schluessel bereits in serve() geprueft
        if (p.equals("/fahrdaten") || p.equals("/fahrdaten/")) { send(o, "application/json; charset=utf-8", Fahrdaten.indexJson().getBytes(StandardCharsets.UTF_8)); return; }
        if (p.equals("/fahrdaten/schema")) { send(o, "text/plain; charset=utf-8", Fahrdaten.schema().getBytes(StandardCharsets.UTF_8)); return; }
        String name = p.substring("/fahrdaten/".length());
        boolean gz = name.endsWith(".csv.gz"), js = name.endsWith(".json");
        String id = gz ? name.substring(0, name.length() - 7) : js ? name.substring(0, name.length() - 5) : null;
        File d = Fahrdaten.dir();
        if (d == null || !Fahrdaten.validId(id)) { status(o, 404, "{\"error\":\"unbekannt\"}"); return; }
        if (gz) Fahrdaten.sync();
        File f = new File(d, name);
        if (!f.isFile()) { status(o, 404, "{\"error\":\"unbekannt\"}"); return; }
        long len = f.length();                       // Schnappschuss: eine laufende Fahrt waechst weiter
        o.write(("HTTP/1.0 200 OK\r\nContent-Type: " + (gz ? "application/gzip" : "application/json; charset=utf-8") + "\r\nContent-Length: " + len
                + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] b = new byte[16 * 1024]; long left = len; int n;
            while (left > 0 && (n = in.read(b, 0, (int) Math.min(b.length, left))) > 0) { o.write(b, 0, n); left -= n; }
        }
    }

    private static void send(OutputStream o, String type, byte[] body) throws IOException { head(o, type, body.length); o.write(body); }

    private static void status(OutputStream o, int code, String json) throws IOException {
        byte[] j = json.getBytes(StandardCharsets.UTF_8);
        o.write(("HTTP/1.0 " + code + (code == 401 ? " Unauthorized" : code == 403 ? " Forbidden" : " Not Found") + "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " + j.length
                + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        o.write(j);
    }

    private static void head(OutputStream o, String type, int len) throws IOException {
        o.write(("HTTP/1.0 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: " + len
                + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
    }

    static String json() { return json(false); }

    /** @param diag true = zusaetzlich Medien, Tempolimit-Trace und Rohframes (nur mit ?diag=1). */
    static String json(boolean diag) {
        long now = SystemClock.elapsedRealtime();
        StringBuilder b = new StringBuilder("{");
        kv(b, "time", System.currentTimeMillis());
        kv(b, "guard", GuardService.status());
        kv(b, "version", BuildInfo.VERSION); kv(b, "versionCode", BuildInfo.CODE);
        kv(b, "cpuCap", CpuCap.describe());                               // v2.15.1 Cockpit-Sparprofil
        kv(b, "energie", Energie.diag().get(0));                          // v2.16 Energie-Audit (Details: /energie)
        kv(b, "rootBaseline", GuardService.rootStatus); kv(b, "adbAdmin", GuardService.adminList);
        kv(b, "factoryDoorPopup", GuardService.doorPopup);
        kv(b, "firewallSecuredAtBootMs", GuardService.fwSecuredAt);
        kv(b, "home", GuardService.prop("persist.sys.qf.launcher"));
        b.append("\"ui\":{");
        kv(b, "drawP95Ms", DashView.drawP95Ms); kv(b, "drawMaxMs", DashView.drawMaxMs); kv(b, "frames", DashView.framesDrawn);
        kv(b, "workP50Ms", DashView.workP50); kv(b, "workP95Ms", DashView.workP95); kv(b, "workP99Ms", DashView.workP99);
        kv(b, "frameGapP50Ms", DashView.gapP50); kv(b, "frameGapP95Ms", DashView.gapP95);
        kv(b, "missedPct", DashView.missedPct); kv(b, "framesTimed", DashView.framesTimed); kv(b, "framesMissed", DashView.framesMissed);
        kv(b, "fps", DashView.fps);
        kv(b, "renderer", Native.active ? "native" : "canvas"); kv(b, "nativeWhy", Native.why); kv(b, "nativeBans", Native.bans()); kv(b, "fftNative", Native.fft);
        if (Native.active) {
            float[] n = Native.stats();
            kv(b, "nWorkP50Ms", n[0]); kv(b, "nWorkP95Ms", n[1]); kv(b, "nWorkP99Ms", n[2]); kv(b, "nWorkMaxMs", n[3]);
            kv(b, "nGapP50Ms", n[4]); kv(b, "nGapP95Ms", n[5]); kv(b, "nMissedPct", n[6]); kv(b, "nFps", n[7]);
            kv(b, "nFrames", (long) n[8]); kv(b, "nMissed", (long) n[9]); kv(b, "nTimed", (long) n[10]); kv(b, "msaa", (long) n[11]); kv(b, "nSkippedSame", (long) n[12]);
            kv(b, "displayHz", n[13]); kv(b, "frameDivisor", (long) n[14]); kv(b, "displayDelayMs", n[15]); kv(b, "halfRateSwitches", (long) n[16]);
            kv(b, "gl", Native.glInfo);
            kv(b, "flow", Native.flowState());
            kv(b, "drive", Native.driveState());                                       // 2.20 Gang/Bremse/Handbremse/Rueckwaerts
        }
        kv(b, "lastToast", UpdateToast.last); kv(b, "lastToastWall", UpdateToast.lastShownWall);
        end(b); b.append(",\"fresh\":{");
        kv(b, "speedSource", Car.speedSource());
        kv(b, "group2AgeMs", Car.age(Car.lastGroup2)); kv(b, "group2Valid", Car.g2());
        kv(b, "group1AgeMs", Car.age(Car.lastGroup1)); kv(b, "group1Valid", Car.g1());
        kv(b, "group3AgeMs", Car.age(Car.lastGroup3)); kv(b, "group3Valid", Car.g3());
        kv(b, "doorsAgeMs", Car.age(Car.lastDoors)); kv(b, "doorsValidRaw", Car.doorsFresh());   // v2.11: Rohwert der gemeinsamen Maske
        kv(b, "doorKnownMask", Car.doorKnownMask()); kv(b, "doorOpenMask", Car.doorOpenMask()); kv(b, "doorUnresolvedMask", Car.doorUnresolvedMask());
        kv(b, "doorSideAgeMs", Car.doorSideAgeMs()); kv(b, "doorHoodAgeMs", Car.doorHoodAgeMs());
        end(b); b.append(",");
        b.append("\"can\":{");
        kv(b, "live", Car.canLive()); kv(b, "ageMs", Car.lastCan == 0 ? -1 : now - Car.lastCan);
        kv(b, "frames", Car.canFrames); kv(b, "box", Car.canVersion);
        kv(b, "txMode", Car.txMode); kv(b, "txSent", Car.txSent); kv(b, "txBlocked", Car.txBlocked);   // v2.11: nur Leseanfragen (CanTx)
        kv(b, "speedKmh", Car.speed); kv(b, "rpm", Car.rpm); kv(b, "voltV", Car.volt);
        kv(b, "outTempC", Car.outTemp); kv(b, "odoKm", Car.odo); kv(b, "fuelL", Car.fuel);
        kv(b, "steerDeg", Car.steerDeg); kv(b, "doorsBitsRaw", Car.doors);
        kv(b, "handbrake", Car.handbrake); kv(b, "washerLow", Car.washer); kv(b, "belt", Car.belt);
        kv(b, "oilWarn", Car.oilWarn); kv(b, "battWarn", Car.battWarn);
        kv(b, "body1ExtraHex", Integer.toHexString(Car.body1Extra)); kv(b, "swcKey", Car.swcKey);
        kv(b, "acSeen", Car.acSeen); kv(b, "radarSeen", Car.radarSeen);
        // v2.8: Elektronik aus (Platzhalter), Dimmer, Licht, Beifahrer
        kv(b, "kombiOff", Car.kombiOff); kv(b, "dimmer", Car.dimmerNow()); kv(b, "lights", Car.lightsNow()); kv(b, "body24", Car.body24);
        kv(b, "passengerBelt", Car.passengerBelt()); kv(b, "passengerSeat", Car.passengerSeat());
        kv(b, "passengerMap", Integer.toHexString(Car.pbeltCode) + "/" + Integer.toHexString(Car.pseatCode));
        if (diag) {
            b.append("\"framesSeen\":{");
            for (java.util.Map.Entry<String, String> e : Car.seen().entrySet()) kv(b, e.getKey(), e.getValue());
            end(b); b.append(',');
        }
        end(b); b.append(",\"brightness\":{");
        kv(b, "state", Brightness.describe()); kv(b, "target", Brightness.target); kv(b, "applied", Brightness.applied);
        kv(b, "weather", Weather.describe());                                                            // v2.13
        kv(b, "pendingRestore", Brightness.pendingRestore()); kv(b, "dimmerUsed", Brightness.dimmerValid()); kv(b, "lightsUsed", Brightness.lightsValid());
        end(b); b.append(",\"fahrdaten\":{");
        kv(b, "state", Fahrdaten.describe());
        end(b); b.append(",\"torque\":{");
        kv(b, "valid", Torque.valid()); kv(b, "nm", Torque.nm); kv(b, "kw", Torque.kw); kv(b, "sigmaNm", Torque.sigmaNm);
        kv(b, "accel", Torque.accel); kv(b, "ratio", Torque.ratio); kv(b, "massKg", Torque.massNow); kv(b, "rho", Torque.rho);
        kv(b, "grade", Torque.grade); kv(b, "gradeFromGps", Torque.gradeFromGps); kv(b, "why", Torque.why);
        end(b); b.append(",\"limit\":{");
        kv(b, "shown", SpeedLimit.shown()); kv(b, "zone", SpeedLimit.zone); kv(b, "status", SpeedLimit.status); kv(b, "held", SpeedLimit.held);
        kv(b, "index", SpeedLimit.indexOk); kv(b, "datenstand", SpeedLimit.datenstand); kv(b, "matches", SpeedLimit.matches);
        kv(b, "ambiguous", SpeedLimit.ambiguous); if (diag) kv(b, "trace", SpeedLimit.traceText); kv(b, "projectedM", SpeedLimit.projectedM);
        kv(b, "warnFreigabe", SpeedLimit.why); kv(b, "warn", LimitWarn.describe(android.os.SystemClock.elapsedRealtime()));
        end(b); b.append(",\"rates\":{");
        kv(b, "glitchRejected", Car.glitchRejected); kv(b, "pollMs", Car.fastMs); kv(b, "pollReq", Car.fastReq); kv(b, "pollResp", Car.fastResp);
        rate(b, "rpm4102", Car.rpmLog); rate(b, "steer26", Car.steerLog); rate(b, "gnss", Car.fixLog);
        end(b); b.append(",\"fft\":{");
        kv(b, "state", EngineSound.state); kv(b, "result", EngineSound.result); kv(b, "lastFftUs", EngineSound.lastFftUs);
        kv(b, "peakHz", EngineSound.peakHz); kv(b, "order", EngineSound.order); kv(b, "rpmSynced", EngineSound.synced);
        end(b); b.append(",\"mcu\":{");
        kv(b, "status", Car.status); kv(b, "voltV", Car.mcuVolt); kv(b, "reverse", Car.mcuReverse); kv(b, "backcarFunc", GuardService.prop("persist.sys.backcar_func"));
        kv(b, "handbrake", Car.mcuHandbrake); kv(b, "light", Car.mcuLight); kv(b, "acc", Car.mcuAcc);
        end(b); b.append(",\"gps\":{");
        kv(b, "fix", Car.gpsLive()); kv(b, "speedKmh", Car.gpsSpeed); kv(b, "accM", Car.gpsAcc);
        kv(b, "bearing", Car.gpsBearing); kv(b, "altM", Car.gpsAlt);
        kv(b, "satsUsed", Car.satsUsed); kv(b, "satsSeen", Car.satsSeen);
        end(b);
        if (diag) {
            b.append(",\"media\":{");
            kv(b, "app", MediaListener.app); kv(b, "title", MediaListener.title);
            kv(b, "artist", MediaListener.artist); kv(b, "playing", MediaListener.playing);
            end(b);
        }
        b.append("}");
        return b.toString();
    }

    private static void rate(StringBuilder b, String k, Car.Samples s) {
        float[] st = s.stats(60_000);
        b.append('"').append(k).append("\":");
        if (st == null) b.append("null,");
        else b.append(String.format(Locale.ROOT, "{\"hz\":%.2f,\"p50Ms\":%.0f,\"p95Ms\":%.0f},", st[2], st[0], st[1]));
    }

    private static void end(StringBuilder b) {
        if (b.charAt(b.length() - 1) == ',') b.setLength(b.length() - 1);
        b.append('}');
    }

    private static void kv(StringBuilder b, String k, Object v) {
        b.append('"').append(k).append("\":");
        if (v instanceof String) {
            b.append('"').append(((String) v).replace("\\", "\\\\").replace("\"", "\\\"").replace("\n", " ")).append('"');
        } else if (v instanceof Float && (((Float) v).isNaN() || ((Float) v).isInfinite())) {
            b.append("null");
        } else if (v instanceof Double && (((Double) v).isNaN())) {
            b.append("null");
        } else if (v instanceof Float) {
            b.append(String.format(Locale.ROOT, "%.2f", (Float) v));
        } else b.append(v);
        b.append(',');
    }
}
