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

    /** = Http.PORT (hier als Literal, damit Root ohne Http host-testbar ist; core/test/run.sh prueft die Gleichheit). */
    static final int HTTP_PORT = 8706;

    /**
     * Firewall (alle 10 min geprueft, idempotent):
     *  - Root-ADB 9876: Loopback + nur die Admin-IP(s) (mag) ueber Tailscale. Die IP steht NICHT im Code,
     *    sondern wird von mag gesetzt: settings put global k706_adb_peer 100.x.y.z[,100.a.b.c].
     *    Fehlt sie, bleibt der bisherige Zugang (alle tun+), damit sich niemand aussperrt (siehe adminList()).
     *  - HTTP 8706: nur Loopback (mag kommt per "adb forward", das ist Loopback).
     *  - IPv6: beide Ports nur Loopback.
     *
     * v2.11 (Astra-Gegencheck 03): Die Kette k706in wird ATOMAR ersetzt ("iptables-restore --noflush" ersetzt nur diese
     * Kette in einem Commit; der Admin-Rueckweg ist also nie kurz weg und die Kette nie kurz offen). Fehlt restore oder
     * scheitert es, faellt der Dienst auf den bisherigen Weg (leeren + neu fuellen) zurueck. Danach wird jede Regel, die
     * Reihenfolge (DROP zuletzt), die Regelanzahl und jeder INPUT-Sprung geprueft. Jeder Fehler landet in $E; "ok" gibt es
     * nur ohne Teilfehler (vorher konnte ein abschliessendes "echo baseline-ok" Fehler verdecken).
     */
    static String firewall(String admins) {
        java.util.List<String> ips = new java.util.ArrayList<>();
        if (admins != null) for (String ip : admins.split(",")) {
            ip = ip.trim();
            if (ip.matches("100\\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\\.[0-9]{1,3}\\.[0-9]{1,3}")) ips.add(ip);
        }
        StringBuilder sh = new StringBuilder("E=;");
        for (String t : new String[]{"iptables", "ip6tables"}) {
            java.util.List<String> rules = new java.util.ArrayList<>();
            rules.add("-i lo -j RETURN");
            if (t.equals("iptables")) {
                if (ips.isEmpty()) rules.add("-i tun+ -p tcp --dport " + PORT + " -j RETURN");
                else for (String ip : ips) rules.add("-s " + ip + "/32 -i tun+ -p tcp --dport " + PORT + " -j RETURN");
            }
            rules.add("-j DROP");
            StringBuilder restore = new StringBuilder("*filter\\n:k706in - [0:0]\\n");
            StringBuilder classic = new StringBuilder(t + " -w -N k706in 2>/dev/null; " + t + " -w -F k706in");
            for (String r : rules) { restore.append("-A k706in ").append(r).append("\\n"); classic.append(" && ").append(t).append(" -w -A k706in ").append(r); }
            restore.append("COMMIT\\n");
            String in = "printf '%b' '" + restore + "' | ";
            // Soll-Zustand: jede Regel vorhanden, genau so viele Regeln, DROP zuletzt (auch gegen doppelt angehaengte Regeln)
            StringBuilder chk = new StringBuilder();
            for (String r : rules) chk.append(t).append(" -w -C k706in ").append(r).append(" 2>/dev/null && ");
            chk.append("[ \"$(").append(t).append(" -w -S k706in 2>/dev/null | tail -n 1)\" = '-A k706in -j DROP' ] && [ \"$(")
               .append(t).append(" -w -S k706in 2>/dev/null | grep -c '^-A k706in')\" = ").append(rules.size()).append(" ]");
            sh.append(" { ").append(in).append(t).append("-restore -w --noflush || ").append(in).append(t).append("-restore --noflush; } >/dev/null 2>&1;");
            sh.append(" { ").append(chk).append("; } || { ").append(classic).append("; } || E=\"$E ").append(t).append(":kette\";");
            for (int p : new int[]{PORT, HTTP_PORT})
                sh.append(" ").append(t).append(" -w -C INPUT -p tcp --dport ").append(p).append(" -j k706in 2>/dev/null || ")
                  .append(t).append(" -w -I INPUT 1 -p tcp --dport ").append(p).append(" -j k706in || E=\"$E ").append(t).append(":input").append(p).append("\";");
            sh.append(" { ").append(chk).append("; } || E=\"$E ").append(t).append(":pruefung\";");
        }
        return sh.toString();
    }

    /** v2.11 fuer /state: ist eine gueltige Admin-Freigabeliste gesetzt? Ohne sie gilt der Rueckfall "alle tun+". */
    static String adminList(String admins) {
        int n = 0;
        if (admins != null) for (String ip : admins.split(","))
            if (ip.trim().matches("100\\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\\.[0-9]{1,3}\\.[0-9]{1,3}")) n++;
        return n > 0 ? "gesetzt (" + n + ")" : "fehlt: Rueckfall alle Tailscale-Quellen (settings put global k706_adb_peer <mag-IP>)";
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

    /**
     * v2.14 (Chris): Das grosse Werks-Tuer-Popup (com.qf.vehicle, view.floatview.WindowDoor) aus – unser kleines
     * Tuersymbol (DoorGlyph) reicht. Der Werksdienst zeigt es nur, wenn Settings.System "KeyDoorNotShow" != 1
     * (VehicleSender.showDoorWindow; derselbe Schalter wie "Tuer nicht anzeigen" im Werks-Menue). Reine Android-
     * Einstellung, KEIN CAN-Write. Bei jeder Baseline (10 min) idempotent geprueft, weil "Fahrzeugkonfig.
     * zuruecksetzen" im Werks-Menue ihn wieder auf 0 setzt. Ausgabe: der Wert danach ("1" = Popup aus).
     */
    static final String DOOR_KEY = "KeyDoorNotShow";
    static final String FACTORY_DOOR_OFF =
            "[ \"$(settings get system " + DOOR_KEY + ")\" = 1 ] || settings put system " + DOOR_KEY + " 1; settings get system " + DOOR_KEY;

    static String factoryDoorOff() {
        try {
            String r = sh(FACTORY_DOOR_OFF + " 2>&1");
            return "1".equals(r) ? "aus (KeyDoorNotShow=1)" : "unklar: " + r;
        } catch (IOException e) {
            return "Fehler: " + e.getMessage();
        }
    }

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
            // v2.11: "ok" nur ohne Teilfehler der Firewall ($E, siehe firewall); Einrichtungsfehler bleiben wie bisher unkritisch
            String r = sh(firewall(admins) + (provision ? PROVISION : "") + " [ -z \"$E\" ] && echo baseline-ok || echo \"baseline-fehler:$E\"");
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
