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
 *   GET /state     -> JSON mit allen Live-Werten
 *   GET /dash.png  -> das Dashboard, auf dem Geraet offscreen gerendert (1280x720; v2.6 nativ, ?renderer=java = Canvas)
 */
final class Http {
    static final int PORT = 8706;
    private static Thread t;

    static synchronized void start(Context c) {
        if (t != null) return;
        final Context app = c.getApplicationContext();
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
        OutputStream o = s.getOutputStream();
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
        } else if (path.startsWith("/fft-bench")) {
            byte[] j = Fft.bench(EngineSound.N, 500).getBytes(StandardCharsets.UTF_8);
            head(o, "application/json; charset=utf-8", j.length);
            o.write(j);
        } else {
            byte[] j = json().getBytes(StandardCharsets.UTF_8);
            head(o, "application/json; charset=utf-8", j.length);
            o.write(j);
        }
        o.flush();
    }

    private static void head(OutputStream o, String type, int len) throws IOException {
        o.write(("HTTP/1.0 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: " + len
                + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
    }

    static String json() {
        long now = SystemClock.elapsedRealtime();
        StringBuilder b = new StringBuilder("{");
        kv(b, "time", System.currentTimeMillis());
        kv(b, "guard", GuardService.status());
        kv(b, "version", BuildInfo.VERSION); kv(b, "versionCode", BuildInfo.CODE);
        kv(b, "rootBaseline", GuardService.rootStatus);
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
            kv(b, "nFrames", (long) n[8]); kv(b, "nMissed", (long) n[9]); kv(b, "nTimed", (long) n[10]); kv(b, "msaa", (long) n[11]);
            kv(b, "gl", Native.glInfo);
            kv(b, "flow", Native.flowState());
        }
        kv(b, "lastToast", UpdateToast.last); kv(b, "lastToastWall", UpdateToast.lastShownWall);
        end(b); b.append(",\"fresh\":{");
        kv(b, "speedSource", Car.speedSource());
        kv(b, "group2AgeMs", Car.age(Car.lastGroup2)); kv(b, "group2Valid", Car.g2());
        kv(b, "group1AgeMs", Car.age(Car.lastGroup1)); kv(b, "group1Valid", Car.g1());
        kv(b, "group3AgeMs", Car.age(Car.lastGroup3)); kv(b, "group3Valid", Car.g3());
        kv(b, "doorsAgeMs", Car.age(Car.lastDoors)); kv(b, "doorsValid", Car.doorsFresh());
        end(b); b.append(",");
        b.append("\"can\":{");
        kv(b, "live", Car.canLive()); kv(b, "ageMs", Car.lastCan == 0 ? -1 : now - Car.lastCan);
        kv(b, "frames", Car.canFrames); kv(b, "box", Car.canVersion);
        kv(b, "speedKmh", Car.speed); kv(b, "rpm", Car.rpm); kv(b, "voltV", Car.volt);
        kv(b, "outTempC", Car.outTemp); kv(b, "odoKm", Car.odo); kv(b, "fuelL", Car.fuel);
        kv(b, "steerDeg", Car.steerDeg); kv(b, "doorsBits", Car.doors);
        kv(b, "handbrake", Car.handbrake); kv(b, "washerLow", Car.washer); kv(b, "belt", Car.belt);
        kv(b, "oilWarn", Car.oilWarn); kv(b, "battWarn", Car.battWarn);
        kv(b, "body1ExtraHex", Integer.toHexString(Car.body1Extra)); kv(b, "swcKey", Car.swcKey);
        kv(b, "acSeen", Car.acSeen); kv(b, "radarSeen", Car.radarSeen);
        b.append("\"framesSeen\":{");
        for (java.util.Map.Entry<String, String> e : Car.seen().entrySet()) kv(b, e.getKey(), e.getValue());
        end(b);
        end(b); b.append(",\"torque\":{");
        kv(b, "valid", Torque.valid()); kv(b, "nm", Torque.nm); kv(b, "kw", Torque.kw); kv(b, "sigmaNm", Torque.sigmaNm);
        kv(b, "accel", Torque.accel); kv(b, "ratio", Torque.ratio); kv(b, "massKg", Torque.massNow); kv(b, "rho", Torque.rho);
        kv(b, "grade", Torque.grade); kv(b, "gradeFromGps", Torque.gradeFromGps); kv(b, "why", Torque.why);
        end(b); b.append(",\"limit\":{");
        kv(b, "shown", SpeedLimit.shown()); kv(b, "zone", SpeedLimit.zone); kv(b, "status", SpeedLimit.status); kv(b, "held", SpeedLimit.held);
        kv(b, "index", SpeedLimit.indexOk); kv(b, "datenstand", SpeedLimit.datenstand); kv(b, "matches", SpeedLimit.matches);
        kv(b, "ambiguous", SpeedLimit.ambiguous); kv(b, "trace", SpeedLimit.traceText); kv(b, "projectedM", SpeedLimit.projectedM);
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
        end(b); b.append(",\"media\":{");
        kv(b, "app", MediaListener.app); kv(b, "title", MediaListener.title);
        kv(b, "artist", MediaListener.artist); kv(b, "playing", MediaListener.playing);
        end(b); b.append("}");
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
