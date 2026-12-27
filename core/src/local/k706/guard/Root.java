package local.k706.guard;

import android.util.Log;
import java.io.*;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

/**
 * Root-Zugang ohne su-Binary: der Hersteller-adbd laeuft als root (ro.secure=0, ro.adb.secure=0).
 * Wir sprechen ihn lokal ueber 127.0.0.1:9876 an (ADB-Wire-Protokoll, ~80 Zeilen).
 * Damit setzt der Dienst die Firewall selbst durch; die uebrige Einrichtung einmal pro Version.
 */
final class Root {
    static final String TAG = "K706Root";
    static final int PORT = 9876;
    private static final int CNXN = 0x4e584e43, OPEN = 0x4e45504f, OKAY = 0x59414b4f,
            CLSE = 0x45534c43, WRTE = 0x45545257, AUTH = 0x48545541;

    /**
     * Firewall (alle 10 min geprueft, idempotent):
     *  - Root-ADB 9876: Loopback + nur die Admin-IP(s) (mag) ueber Tailscale. Die IP steht NICHT im Code,
     *    sondern wird von mag gesetzt: settings put global k706_adb_peer 100.x.y.z[,100.a.b.c].
     *    Fehlt sie, bleibt der bisherige Zugang (alle tun+), damit sich niemand aussperrt.
     *  - HTTP 8706: nur Loopback (mag kommt per "adb forward", das ist Loopback).
     *  - IPv6: beide Ports nur Loopback.
     */
    static String firewall(String admins) {
        StringBuilder allow4 = new StringBuilder();
        if (admins != null) for (String ip : admins.split(",")) {
            ip = ip.trim();
            if (ip.matches("100\\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\\.[0-9]{1,3}\\.[0-9]{1,3}"))
                allow4.append(" $T -w -A k706in -i tun+ -s ").append(ip).append(" -p tcp --dport ").append(PORT).append(" -j RETURN;");
        }
        String tun = allow4.length() > 0 ? allow4.toString() : " $T -w -A k706in -i tun+ -p tcp --dport " + PORT + " -j RETURN;";
        return "for T in iptables ip6tables; do " +
                " $T -w -N k706in 2>/dev/null; $T -w -F k706in; $T -w -A k706in -i lo -j RETURN;" +
                " [ $T = iptables ] && {" + tun + " };" +
                " $T -w -A k706in -j DROP;" +
                " for P in " + PORT + " " + Http.PORT + "; do" +
                "  $T -w -C INPUT -p tcp --dport $P -j k706in 2>/dev/null || $T -w -I INPUT 1 -p tcp --dport $P -j k706in;" +
                " done;" +
                "done;";
    }

    /**
     * Einmalige Einrichtung pro installierter Version (NICHT mehr zyklisch, Astra/Chris v2.4):
     * Paketpruefung fuer ADB-Installationen aus (Updates von mag sind mit festem Schluessel signiert
     * und werden auf mag geprueft), Hidden-API fuer die QF-Binder, GPS-Drosselung, Medien-Listener.
     * Wer Play Protect danach wieder einschaltet, wird vom Dienst nicht mehr ueberstimmt.
     */
    static final String PROVISION =
            "settings put global package_verifier_enable 0;" +
            "settings put global verifier_verify_adb_installs 0;" +
            "settings put global package_verifier_user_consent -1;" +
            "settings put global upload_apk_enable 0;" +
            "settings put global hidden_api_policy 1;" +
            "settings put global location_background_throttle_package_whitelist local.k706.guard;" +
            "cmd notification allow_listener local.k706.guard/local.k706.guard.MediaListener 2>/dev/null;" +
            // v2.8: Displayhelligkeit nach dem Kombi-Dimmer (Settings.System.SCREEN_BRIGHTNESS)
            "appops set local.k706.guard WRITE_SETTINGS allow 2>/dev/null;";

    static String sh(String cmd) throws IOException {
        try (Socket s = new Socket()) {
            s.connect(new InetSocketAddress("127.0.0.1", PORT), 3000);
            s.setSoTimeout(20_000);
            DataInputStream in = new DataInputStream(new BufferedInputStream(s.getInputStream()));
            OutputStream out = s.getOutputStream();
            send(out, CNXN, 0x01000001, 256 * 1024, "host::\0");
            int[] h = new int[6];
            byte[] d;
            do {
                d = read(in, h);
                if (h[0] == AUTH) throw new IOException("adbd verlangt Auth (ro.adb.secure=1?)");
            } while (h[0] != CNXN);
            send(out, OPEN, 1, 0, "shell:" + cmd + "\0");
            ByteArrayOutputStream res = new ByteArrayOutputStream();
            int remote = 0;
            while (true) {
                d = read(in, h);
                if (h[0] == OKAY) remote = h[1];
                else if (h[0] == WRTE) { res.write(d); send(out, OKAY, 1, h[1], ""); }
                else if (h[0] == CLSE) { send(out, CLSE, 1, remote, ""); break; }
            }
            return res.toString("UTF-8").trim();
        }
    }

    static String baseline(String admins, boolean provision) {
        try {
            String r = sh(firewall(admins) + (provision ? PROVISION : "") + "echo baseline-ok");
            Log.i(TAG, "baseline: " + r);
            return r.endsWith("baseline-ok") ? "ok" : r;
        } catch (IOException e) {
            Log.w(TAG, "baseline", e);
            return "Fehler: " + e.getMessage();
        }
    }

    private static void send(OutputStream o, int cmd, int a0, int a1, String payload) throws IOException {
        byte[] p = payload.getBytes(StandardCharsets.UTF_8);
        int sum = 0;
        for (byte b : p) sum += b & 0xff;
        ByteBuffer b = ByteBuffer.allocate(24 + p.length).order(ByteOrder.LITTLE_ENDIAN);
        b.putInt(cmd).putInt(a0).putInt(a1).putInt(p.length).putInt(sum).putInt(~cmd).put(p);
        o.write(b.array());
        o.flush();
    }

    private static byte[] read(DataInputStream in, int[] h) throws IOException {
        byte[] hb = new byte[24];
        in.readFully(hb);
        ByteBuffer b = ByteBuffer.wrap(hb).order(ByteOrder.LITTLE_ENDIAN);
        for (int i = 0; i < 6; i++) h[i] = b.getInt();
        if (h[3] < 0 || h[3] > 1 << 20) throw new IOException("ADB-Frame kaputt");
        byte[] d = new byte[h[3]];
        in.readFully(d);
        return d;
    }
}
