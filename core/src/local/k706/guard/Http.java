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
 * Server-Seite des Systems: winziger HTTP-Endpunkt auf Port 8706, nur Loopback + Tailscale
 * (zusaetzlich per iptables abgesichert, siehe Root.BASELINE).
 *   GET /state     -> JSON mit allen Live-Werten
 *   GET /dash.png  -> das Dashboard, auf dem Geraet offscreen gerendert (1280x720)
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
                    ss.bind(new InetSocketAddress(PORT));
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

    private static boolean allowed(InetAddress a) {
        if (a.isLoopbackAddress()) return true;
        byte[] b = a.getAddress();
        if (b.length == 16 && isMapped(b)) b = new byte[]{b[12], b[13], b[14], b[15]};
        if (b.length == 4) return (b[0] & 0xff) == 100 && (b[1] & 0xc0) == 64;          // 100.64.0.0/10
        return (b[0] & 0xff) == 0xfd && (b[1] & 0xff) == 0x7a && (b[2] & 0xff) == 0x11 && (b[3] & 0xff) == 0x5c; // fd7a:115c::/32
    }

    private static boolean isMapped(byte[] b) {
        for (int i = 0; i < 10; i++) if (b[i] != 0) return false;
        return (b[10] & 0xff) == 0xff && (b[11] & 0xff) == 0xff;
    }

    private static void serve(Context app, Socket s) throws IOException {
        s.setSoTimeout(5000);
        BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.US_ASCII));
        String line = r.readLine();
        if (line == null) return;
        String path = line.split(" ").length > 1 ? line.split(" ")[1] : "/";
        OutputStream o = s.getOutputStream();
        if (path.startsWith("/dash.png")) {
            Bitmap bm = Bitmap.createBitmap(1280, 720, Bitmap.Config.ARGB_8888);
            DashView.Painter p = new DashView.Painter(app);
            p.draw(new Canvas(bm), 1280, 720, false);
            ByteArrayOutputStream png = new ByteArrayOutputStream();
            bm.compress(Bitmap.CompressFormat.PNG, 100, png);
            bm.recycle();
            head(o, "image/png", png.size());
            png.writeTo(o);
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
        kv(b, "rootBaseline", GuardService.rootStatus);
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
        end(b); b.append(",\"mcu\":{");
        kv(b, "status", Car.status); kv(b, "voltV", Car.mcuVolt); kv(b, "reverse", Car.mcuReverse);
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
