package local.k706.guard;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.RouteInfo;
import android.os.SystemClock;
import android.util.Log;
import java.io.BufferedInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;

/**
 * 2.22.2 GPS des Handys als zweite Quelle fuer Karte und 3D-Fenster. Haengt das Radio im WLAN-Hotspot des Handys, ist das Handy der
 * Zugangspunkt; gibt dort eine App das GPS als NMEA-Saetze ueber TCP aus, liest das Radio sie. Nur lesend und nur zum Zugangspunkt des
 * eigenen WLANs (private Adresse): kein offener Port am Radio, kein Byte geht hinaus, kein Ort steht in Log oder Datei.
 * Ohne solche App bleibt es bei vier kurzen Verbindungsversuchen je Minute.
 */
final class HandyGps {
    private static final String TAG = "K706";
    /** GPS2IP, NMEA-0183 ueber TCP (IANA), BlueNMEA, Share GPS. */
    static final int[] PORTS = {11123, 10110, 4352, 50000};
    private static final int VERBINDEN_MS = 800, ERSTER_MS = 6_000, STUMM_MS = 10_000;
    private static final long PAUSE_MIN_MS = 5_000, PAUSE_MAX_MS = 60_000, MELDUNG_MS = 80;

    interface Ziel { void ort(Nmea.Ort o, long messzeit); }

    private static Thread faden;
    private static volatile boolean an;
    private static volatile Socket offen;

    private HandyGps() {}

    /** Im Sekundentakt: laeuft nur bei eingeschalteter Zuendung. Blockiert nie. */
    static void takt(Context app, boolean zuendung, Ziel z) {
        if (an != zuendung) { an = zuendung; if (!an) schliesse(offen); }
        if (!an || (faden != null && faden.isAlive())) return;
        faden = new Thread(() -> lauf(app, z), "handy-gps"); faden.setDaemon(true); faden.setPriority(Thread.NORM_PRIORITY - 1); faden.start();
    }

    private static void lauf(Context app, Ziel z) {
        long pause = PAUSE_MIN_MS; String vorher = "";
        while (an) {
            boolean lief = false; String netz = "";
            try {
                ConnectivityManager cm = app.getSystemService(ConnectivityManager.class);
                for (Network n : cm.getAllNetworks()) {
                    NetworkCapabilities c = cm.getNetworkCapabilities(n);
                    if (c == null || !c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) || c.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) continue;
                    InetAddress g = zugang(cm.getLinkProperties(n)); if (g == null) continue;
                    netz = n.toString();
                    for (int p : PORTS) if (an && lies(n, g, p, z)) { lief = true; break; }
                }
            } catch (RuntimeException e) { Log.w(TAG, "handy-gps " + e.getClass().getSimpleName()); }
            pause = lief || !netz.equals(vorher) ? PAUSE_MIN_MS : Math.min(PAUSE_MAX_MS, pause * 2); vorher = netz;
            for (long bis = SystemClock.elapsedRealtime() + pause; an && SystemClock.elapsedRealtime() < bis; ) SystemClock.sleep(500);
        }
    }

    /** Zugangspunkt des WLANs, nur private Adressen. */
    private static InetAddress zugang(LinkProperties lp) {
        if (lp == null) return null;
        for (RouteInfo r : lp.getRoutes()) {
            InetAddress g = r.isDefaultRoute() ? r.getGateway() : null;
            if (g instanceof Inet4Address && !g.isAnyLocalAddress() && (g.isSiteLocalAddress() || g.isLinkLocalAddress())) return g;
        }
        return null;
    }

    /** Verbinden und lesen, solange Saetze kommen. true, wenn mindestens ein Standort kam. */
    private static boolean lies(Network n, InetAddress g, int port, Ziel z) {
        boolean lief = false; Socket s = null;
        try {
            s = n.getSocketFactory().createSocket(); offen = s;
            s.connect(new InetSocketAddress(g, port), VERBINDEN_MS); s.setSoTimeout(ERSTER_MS); s.setTcpNoDelay(true);
            InputStream in = new BufferedInputStream(s.getInputStream(), 1024);
            Nmea nmea = new Nmea(); Nmea.Uhr uhr = new Nmea.Uhr(); long zuletzt = 0;
            for (Nmea.Ort o; an && (o = nmea.naechster(in, lief ? STUMM_MS : ERSTER_MS)) != null; ) {
                long jetzt = SystemClock.elapsedRealtime();
                if (!lief) { lief = true; s.setSoTimeout(STUMM_MS); Log.i(TAG, "GPS vom Handy verbunden, Port " + port); }
                if (jetzt - zuletzt < MELDUNG_MS) continue;
                zuletzt = jetzt; z.ort(o, Math.min(jetzt, uhr.messzeit(o.utc, jetzt)));
            }
        } catch (IOException e) { /* niemand da, oder das WLAN ist weg: spaeter erneut */
        } finally { schliesse(s); offen = null; }
        if (lief) Log.i(TAG, "GPS vom Handy getrennt");
        return lief;
    }

    private static void schliesse(Socket s) { if (s != null) try { s.close(); } catch (IOException ignored) {} }
}
