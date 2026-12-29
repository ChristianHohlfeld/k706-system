package local.k706.guard;

import android.app.*;
import android.app.job.*;
import android.content.*;
import android.content.pm.*;
import android.net.wifi.*;
import android.os.*;
import android.provider.Settings;
import android.util.Log;
import java.io.FileDescriptor;
import java.io.PrintWriter;
import java.net.*;
import java.util.*;

/**
 * K706-Systemdienst (einziger Prozess, teilt ihn mit dem Homescreen DashActivity): Reparatur/Waechter (WLAN, Tailscale, Launcher),
 * Fahrzeugdaten direkt vom MCU/CAN (Car), Root-Systemschicht ueber lokalen adbd (Root),
 * Server-Endpunkt fuer Tailscale (Http). Das Dashboard (DashActivity) liest dieselben Daten.
 */
public class GuardService extends Service {
    static final String TAG = "K706Guard";
    static final String PREFERRED = "realme";
    static final String TS = "com.tailscale.ipn";
    static final String HOME = "app.lawnchair", HOME_ACT = "app.lawnchair.LawnchairLauncher";
    static final long TICK = 10_000, SETTLE = 12_000, TS_RETRY = 30_000, CONNECT_RETRY = 20_000,
            ALARM = 5 * 60_000;

    private HandlerThread thread;
    private Handler h;
    private WifiManager wifi;
    private BroadcastReceiver rx;
    private volatile long quietUntil;
    private long lastTs, lastConnect, lastHome, lastWifiOn, lastAlarm;
    private int tsTries;
    private boolean tsUiShown;
    private static volatile String state = "";
    static volatile String rootStatus = "noch nicht";
    /** v2.11: Zustand der Admin-Freigabeliste fuer Root-ADB (k706_adb_peer), fuer /state. */
    static volatile String adminList = "";
    /** v2.14: Werks-Tuer-Popup (com.qf.vehicle) – siehe Root.FACTORY_DOOR_OFF. */
    static volatile String doorPopup = "noch nicht";
    /** Zeitpunkt (ms seit Boot), zu dem die Firewall nach dem Start erstmals stand. */
    static volatile long fwSecuredAt;
    static String fwAt() { return fwSecuredAt == 0 ? "noch nicht" : (fwSecuredAt / 1000) + " s nach Boot"; }
    private long lastRoot;

    static String status() { return state; }
    private final ArrayDeque<String> history = new ArrayDeque<>();

    static void start(Context c, String why) {
        Log.i(TAG, "start: " + why);
        try { c.startForegroundService(new Intent(c, GuardService.class)); }
        catch (RuntimeException e) { Log.e(TAG, "start", e); }
    }

    @Override public void onCreate() {
        super.onCreate();
        wifi = (WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
        NotificationChannel ch = new NotificationChannel("guard", "K706 Guard", NotificationManager.IMPORTANCE_MIN);
        getSystemService(NotificationManager.class).createNotificationChannel(ch);
        startForeground(1, note("Startet"));
        CpuCap.init(this);                   // v2.15.1: liegengebliebenen Takt-Deckel nach Prozessende zuruecknehmen

        thread = new HandlerThread("guard");
        thread.start();
        h = new Handler(thread.getLooper());
        IntentFilter f = new IntentFilter();
        f.addAction("com.qf.action.ACC_ON");
        f.addAction("com.qf.action.ACC_OFF");
        f.addAction("com.qf.action.READY_GO_SLEEP");
        f.addAction(WifiManager.WIFI_STATE_CHANGED_ACTION);
        f.addAction(WifiManager.NETWORK_STATE_CHANGED_ACTION);
        f.addAction(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION);
        rx = new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent i) {
                String a = String.valueOf(i.getAction());
                if (a.startsWith("com.qf.")) {
                    log(a);
                    // Dem Hersteller-Code beim Schlafen/Aufwachen nicht dazwischenfunken.
                    quietUntil = SystemClock.elapsedRealtime() + SETTLE;
                    return;
                }
                kick(500);
            }
        };
        registerReceiver(rx, f, null, h);
        JobInfo job = new JobInfo.Builder(1, new ComponentName(this, GuardJob.class))
                .setPeriodic(15 * 60_000).setPersisted(true).build();
        try { getSystemService(JobScheduler.class).schedule(job); }
        catch (RuntimeException e) { Log.w(TAG, "job", e); }
        log("Dienst gestartet");
        Car.start(this);
        SelfUpdate.start(this);              // Selbst-Update direkt von GitHub Releases
        Http.start(this);
        Energie.start(this);                      // v2.16: Energie-Audit (Fahrt/Stand/Standby, nur lesen)
        EngineSound.start(this);                  // Add-on, tut nichts solange k706_fft != 1
        h.post(loop);
    }

    @Override public int onStartCommand(Intent i, int flags, int id) { return START_STICKY; }
    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onDestroy() {
        unregisterReceiver(rx);
        thread.quitSafely();
        super.onDestroy();
    }

    private final Runnable loop = new Runnable() {
        @Override public void run() { safeCheck(); h.postDelayed(this, TICK); }
    };
    private final Runnable once = this::safeCheck;

    private void kick(long ms) { h.removeCallbacks(once); h.postDelayed(once, ms); }

    private void safeCheck() {
        try { check(); } catch (Throwable t) { Log.e(TAG, "check", t); }
    }

    private void check() {
        long now = SystemClock.elapsedRealtime();
        if (lastAlarm == 0 || now - lastAlarm > ALARM / 2) { armAlarm(now); lastAlarm = now; }
        if (lastRoot == 0 || now - lastRoot > 10 * 60_000) {
            lastRoot = now;
            final android.content.SharedPreferences p = Prefs.get(this);
            final boolean provision = p.getInt("provisioned", 0) != BuildInfo.CODE;
            final String admins = Settings.Global.getString(getContentResolver(), "k706_adb_peer");
            adminList = Root.adminList(admins);
            new Thread(() -> {
                String r = Root.baseline(admins, provision);
                if ("ok".equals(r)) {
                    if (fwSecuredAt == 0) fwSecuredAt = SystemClock.elapsedRealtime();
                    if (provision) p.edit().putInt("provisioned", BuildInfo.CODE).apply();
                }
                if (!r.equals(rootStatus)) log("Systemschicht: " + r);
                rootStatus = r;
                String d = Root.factoryDoorOff();
                if (!d.equals(doorPopup)) log("Werks-Tuer-Popup: " + d);
                doorPopup = d;
            }, "root").start();
        }
        boolean accOff = "false".equals(prop("sys.qf.is.acc.on"));
        boolean airplane = Settings.Global.getInt(getContentResolver(), Settings.Global.AIRPLANE_MODE_ON, 0) == 1;
        if (accOff || airplane) { show(accOff ? "Pause: Zuendung aus" : "Pause: Flugmodus"); return; }
        if (now < quietUntil) return;
        String home = safeHome(now), w = checkWifi(now), ts = checkTailscale(now);
        show("WLAN: " + w + " | Tailscale: " + ts + " | Home: " + home);
    }

    private String safeHome(long now) {
        try { return checkHome(now); } catch (RuntimeException e) { Log.w(TAG, "home", e); return "?"; }
    }

    // ---- WLAN ----------------------------------------------------------------
    private String checkWifi(long now) {
        int st = wifi.getWifiState();
        if (st != WifiManager.WIFI_STATE_ENABLED) {
            int ap = apState();
            if (ap == 12 || ap == 13) return "eigener Hotspot aktiv";
            if (st == WifiManager.WIFI_STATE_DISABLED && now - lastWifiOn > 15_000) {
                lastWifiOn = now;
                log("WLAN war aus, schalte ein: " + wifi.setWifiEnabled(true));
            }
            return "wird eingeschaltet";
        }
        WifiInfo info = wifi.getConnectionInfo();
        SupplicantState s = info == null ? SupplicantState.DISCONNECTED : info.getSupplicantState();
        if (s == SupplicantState.COMPLETED) return "verbunden";
        switch (s) {
            case AUTHENTICATING: case ASSOCIATING: case ASSOCIATED:
            case FOUR_WAY_HANDSHAKE: case GROUP_HANDSHAKE: return "verbindet";
            default:
        }
        WifiConfiguration best = pick();
        if (best != null && now - lastConnect > CONNECT_RETRY) {
            lastConnect = now;
            boolean ok = wifi.enableNetwork(best.networkId, true);
            wifi.reconnect();
            log("Verbinde mit " + best.SSID + ": " + ok);
            return "verbindet";
        }
        if (now - lastConnect > CONNECT_RETRY / 2) wifi.startScan();
        return "sucht Hotspot";
    }

    /** Gespeichertes, gerade sichtbares Netz; Realme zuerst, sonst das staerkste. */
    private WifiConfiguration pick() {
        List<WifiConfiguration> saved = wifi.getConfiguredNetworks();
        List<ScanResult> seen = wifi.getScanResults();
        if (saved == null || seen == null) return null;
        long nowUs = SystemClock.elapsedRealtime() * 1000;
        WifiConfiguration best = null;
        int bestScore = Integer.MIN_VALUE;
        for (WifiConfiguration c : saved) {
            if (c.SSID == null || c.allowedKeyManagement.get(WifiConfiguration.KeyMgmt.NONE)) continue;
            String ssid = c.SSID.replaceAll("^\"|\"$", "");
            for (ScanResult r : seen) {
                if (!ssid.equals(r.SSID) || nowUs - r.timestamp > 30_000_000L) continue;
                int score = r.level + (ssid.toLowerCase(Locale.ROOT).startsWith(PREFERRED) ? 1000 : 0);
                if (score > bestScore) { bestScore = score; best = c; }
            }
        }
        return best;
    }

    private int apState() {
        try { return (Integer) WifiManager.class.getMethod("getWifiApState").invoke(wifi); }
        catch (Exception e) { return 11; }
    }

    // ---- Tailscale -------------------------------------------------------------
    private String checkTailscale(long now) {
        if (tunnelUp()) {
            if (tsTries > 0) log("Tailscale-Tunnel steht");
            tsTries = 0;
            return "an";
        }
        if (lastTs != 0 && now - lastTs < TS_RETRY) return "startet";
        lastTs = now;
        tsTries++;
        log("Tailscale-Tunnel fehlt, starte (Versuch " + tsTries + ")");
        sendBroadcast(new Intent("com.tailscale.ipn.CONNECT_VPN")
                .setClassName(TS, TS + ".IPNReceiver")
                .addFlags(Intent.FLAG_INCLUDE_STOPPED_PACKAGES | Intent.FLAG_RECEIVER_FOREGROUND));
        // Letztes Mittel, einmal pro Dienststart: App oeffnen (z. B. Anmeldung abgelaufen).
        if (tsTries >= 6 && !tsUiShown) {
            tsUiShown = true;
            log("Oeffne Tailscale-App");
            launch(new Intent(Intent.ACTION_MAIN).setClassName(TS, TS + ".MainActivity"));
        }
        return "startet";
    }

    private static boolean tunnelUp() {
        try {
            for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                if (!n.getName().startsWith("tun") || !n.isUp()) continue;
                for (InetAddress a : Collections.list(n.getInetAddresses())) {
                    byte[] b = a.getAddress();
                    if (b.length == 4 && (b[0] & 0xff) == 100 && (b[1] & 0xc0) == 64) return true;
                }
            }
        } catch (SocketException e) { Log.w(TAG, "tun", e); }
        return false;
    }

    // ---- Launcher (v2.4) ----------------------------------------------------------
    /**
     * Gewuenschter Startbildschirm: K706 selbst. Lawnchair bleibt installiert und ist nur noch
     * Rueckfall, wenn (a) die K706-UI in 10 min >= 3x abgestuerzt ist oder (b) bewusst gewaehlt:
     *   adb shell settings put global k706_home lawnchair   (zurueck: settings delete global k706_home)
     * Der Waechter erzwingt also nicht mehr Lawnchair, sondern den bewusst gewaehlten Launcher.
     */
    static final String SELF_HOME = "local.k706.guard/.DashActivity";
    private long lastHomeFix;

    String wantedHome() {
        String opt = Settings.Global.getString(getContentResolver(), "k706_home");
        if ("lawnchair".equals(opt) || Prefs.recentCrashes(Prefs.get(this)) >= 3 || !homeUsable(getPackageName()))
            return homeUsable(HOME) ? HOME : getPackageName();
        return getPackageName();
    }

    private String checkHome(long now) {
        String want = wantedHome();
        String cur = prop("persist.sys.qf.launcher");
        ResolveInfo ri = getPackageManager().resolveActivity(
                new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME), PackageManager.MATCH_DEFAULT_ONLY);
        String resolved = ri == null || ri.activityInfo == null ? "" : ri.activityInfo.packageName;
        if (want.equals(cur) && want.equals(resolved)) return want.equals(HOME) ? "Lawnchair (Rueckfall)" : "K706";
        if (lastHomeFix != 0 && now - lastHomeFix < 30_000) return "wird gesetzt";
        lastHomeFix = now;
        final String comp = want.equals(HOME) ? HOME + "/" + HOME_ACT : SELF_HOME;
        log("Startbildschirm: gewuenscht " + want + ", QF " + cur + ", Android " + resolved + " -> setze " + comp);
        // Herstellerweg (Property + car.config, haelt ueber Neustarts) UND Android-Standard-Home.
        if (!want.equals(cur)) sendBroadcast(new Intent("com.qf.action.SET_LAUNCHER").putExtra("packageName", want));
        if (!want.equals(resolved)) new Thread(() -> {
            try { log("set-home-activity: " + Root.sh("cmd package set-home-activity " + comp)); }
            catch (Exception e) { log("set-home-activity fehlgeschlagen: " + e.getMessage()); }
        }, "home").start();
        if (want.equals(HOME)) h.postDelayed(() -> launch(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME)
                .setClassName(HOME, HOME_ACT)), 2000);
        return "wird gesetzt";
    }

    private boolean homeUsable(String pkg) {
        if (pkg == null || pkg.isEmpty()) return false;
        Intent i = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME).setPackage(pkg);
        return !getPackageManager().queryIntentActivities(i, 0).isEmpty();
    }

    // ---- Hilfen ------------------------------------------------------------------
    private void launch(Intent i) {
        try { startActivity(i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)); }
        catch (RuntimeException e) { Log.e(TAG, "launch", e); }
    }

    private void armAlarm(long now) {
        PendingIntent p = PendingIntent.getBroadcast(this, 0,
                new Intent(this, StartReceiver.class).setAction("alarm"), PendingIntent.FLAG_UPDATE_CURRENT);
        // Nicht weckend: haelt das Geraet im Schlafmodus nicht wach.
        getSystemService(AlarmManager.class).set(AlarmManager.ELAPSED_REALTIME, now + ALARM, p);
    }

    /** v2.5.15: Methode einmal aufloesen (vorher Class.forName + getMethod bei jedem Aufruf, ~10-mal je Sekunde). */
    private static volatile java.lang.reflect.Method propGet;

    static String prop(String k) {
        try {
            java.lang.reflect.Method m = propGet;
            if (m == null) propGet = m = Class.forName("android.os.SystemProperties").getMethod("get", String.class);
            return (String) m.invoke(null, k);
        } catch (Exception e) { return ""; }
    }

    private Notification note(String t) {
        return new Notification.Builder(this, "guard").setSmallIcon(android.R.drawable.ic_lock_idle_lock)
                .setContentTitle("K706").setContentText(t).setOngoing(true).build();
    }

    private void show(String s) {
        if (s.equals(state)) return;
        state = s;
        log(s);
        getSystemService(NotificationManager.class).notify(1, note(s));
    }

    private void log(String s) {
        Log.i(TAG, s);
        synchronized (history) {
            history.add(new java.text.SimpleDateFormat("MM-dd HH:mm:ss", Locale.ROOT).format(new Date()) + " " + s);
            if (history.size() > 200) history.remove();
        }
    }

    @Override protected void dump(FileDescriptor fd, PrintWriter w, String[] args) {
        w.println("Status: " + state);
        w.println("Systemschicht: " + rootStatus);
        w.println("Werks-Tuer-Popup: " + doorPopup);
        w.println("Fahrzeug: " + Car.summary());
        w.println("Medien: " + MediaListener.app + " | " + MediaListener.title + " | " + MediaListener.artist);
        w.println("Bevorzugtes/sichtbares gespeichertes Netz: " + (pick() == null ? "-" : pick().SSID));
        synchronized (history) { for (String s : history) w.println(s); }
    }
}
