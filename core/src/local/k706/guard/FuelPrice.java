package local.k706.guard;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.Objects;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * v2.17 Android-Anbindung der Preislogik (FuelPlan) – die einzige Netzstelle des Sprit-Teils.
 *
 *  - Ein eigener HandlerThread "k706-sprit" serialisiert alle Ereignisse: Fahrtstart/-ende und Fortsetzung (aus dem
 *    1-Hz-Takt des Fahrtenbuchs, nur bei Wechsel), GPS-Fix (nur waehrend der Startortsuche), Standardnetz
 *    (registerDefaultNetworkCallback, INTERNET + VALIDATED), Tageswechsel/Aufwachen, einmalige Termine, Antworten.
 *  - HTTP je Endpunkt auf eigenem Thread (FuelHttp: genau ein Versand, keine Weiterleitung, 10 s Gesamtlimit; ein Waechter
 *    beendet auch haengende Namensaufloesung). Kein Polling, kein Wecker, kein Wakelock.
 *  - Positionen werden hier sofort auf 0,01° gerundet; die Route verlaesst das Fahrtenbuch nie. Kein Logging von URL,
 *    Schluessel oder Position – nur Art, Fahrt-ID-Versuch und Statuscode.
 *  - Prozessstart, Update und Aufwachen nutzen dieselbe Wiederaufnahme (FuelPlan.start + tripStart derselben ID).
 */
final class FuelPrice {
    static final String TAG = "K706Sprit";
    static final long HTTP_LIMIT_MS = 10_000;

    private static Context app;
    private static HandlerThread thread;
    private static Handler h;
    private static FuelPlan plan;
    private static final ExecutorService[] net = new ExecutorService[3];
    private static ScheduledExecutorService watch;
    private static String lastTrip, lastDay = "";
    private static long lastTick, lastSlow;
    private static boolean lastEnabled;
    private static volatile boolean tripGps = true;
    /** Juengster guter Fix (Messzeit elapsedRealtime, auf 0,01° gerundet, Genauigkeit m). */
    private static volatile long fixE = Long.MIN_VALUE;
    private static volatile double fixLat = Double.NaN, fixLon = Double.NaN;
    private static volatile float fixAcc = -1;
    private static String boot;
    static volatile String status = "nicht gestartet";

    private FuelPrice() {}

    private static final Runnable WAKE = () -> run(() -> plan.timer());

    /** 1 Hz aus Fahrdaten.tick: blockiert nie, wirft nie, postet nur bei Wechsel. */
    static void tick(Context c) {
        try {
            if (plan == null && !init(c)) return;
            Fahrdaten.Snap s = Fahrdaten.snap();
            long now = SystemClock.elapsedRealtime();
            tripGps = s.tripGps;
            if (!Objects.equals(s.tripId, lastTrip)) {
                final String old = lastTrip, id = s.tripId;
                final long t0 = s.t0E;
                final FuelPlan.Fix pre = s.tripGps ? lastFix() : null;
                final long u0 = utcNow() - (now - t0);
                lastTrip = id;
                run(() -> {
                    if (old != null) plan.tripEnd(old);
                    if (id != null) plan.tripStart(id, t0, u0, pre);
                });
            }
            boolean woke = lastTick != 0 && now - lastTick > 30_000;
            lastTick = now;
            if (woke || now - lastSlow >= 60_000) {                      // Aufwachen, Tageswechsel, Freischaltung geaendert
                lastSlow = now;
                long u = utcNow();
                String d = FuelPlan.plausible(u) ? FuelPlan.day(u) : "";
                boolean en = FuelKey.confirmed(app) && FuelKey.present(app);
                if (woke || !d.equals(lastDay) || en != lastEnabled) { lastDay = d; lastEnabled = en; run(() -> plan.poke()); }
                TripText.keyLine = FuelKey.line(app);
            }
        } catch (Throwable t) { Log.w(TAG, "tick " + t.getClass().getSimpleName()); }
    }

    /** Aus dem GPS-Listener (Car): guten Fix merken; waehrend der Startortsuche an die Preislogik. */
    static void onFix(long ft, double lat, double lon, float acc) {
        if (!(acc >= 0 && acc <= FuelPlan.FIX_ACC_M) || !FuelFetch.validPos(lat, lon)) return;
        final double la = FuelFetch.round(lat), lo = FuelFetch.round(lon);     // ab hier nur gerundet
        fixLat = la; fixLon = lo; fixAcc = acc; fixE = ft;
        FuelPlan p = plan;
        if (p == null || !p.wantFix || !tripGps) return;
        final long dist = Fahrdaten.tripDistM();
        run(() -> plan.fix(ft, la, lo, acc, dist));
    }

    private static FuelPlan.Fix lastFix() {
        long e = fixE;
        return e == Long.MIN_VALUE ? null : new FuelPlan.Fix(e, fixLat, fixLon, fixAcc);
    }

    /** Neuer Schluessel importiert: Sperrvermerk gilt nur fuer den alten (Fingerabdruck), neu entscheiden. */
    static void keyChanged() {
        if (app != null) TripText.keyLine = FuelKey.line(app);
        run(() -> plan.poke());
    }

    // ------------------------------------------------------------------ Aufbau
    private static synchronized boolean init(Context c) {
        if (plan != null) return true;
        File dir = Fahrdaten.dir();
        if (dir == null) return false;
        app = c.getApplicationContext();
        Context de = app.createDeviceProtectedStorageContext();
        thread = new HandlerThread("k706-sprit");
        thread.start();
        h = new Handler(thread.getLooper());
        boot = readBoot();
        FuelPlan.Clock clock = new FuelPlan.Clock() {
            @Override public long elapsed() { return SystemClock.elapsedRealtime(); }
            @Override public long utc() { long u = utcNow(); return FuelPlan.plausible(u) ? u : -1; }
            @Override public String boot() { return boot; }
        };
        FuelPlan.Keys keys = new FuelPlan.Keys() {
            @Override public boolean present() { return FuelKey.present(app); }
            @Override public boolean confirmed() { return FuelKey.confirmed(app); }
            @Override public String key() { return FuelKey.read(app); }
        };
        plan = new FuelPlan(dir, new File(de.getFilesDir(), FuelPlan.STATE_FILE), clock, keys, FuelPrice::send,
                FuelFetch.HOST, FuelFetch.FORECAST, FuelFetch.HISTORY);
        final long procWall = System.currentTimeMillis() - (SystemClock.elapsedRealtime() - android.os.Process.getStartElapsedRealtime());
        run(() -> { FuelKey.migrateLegacy(app); plan.start(procWall); });
        try {
            ConnectivityManager cm = (ConnectivityManager) app.getSystemService(Context.CONNECTIVITY_SERVICE);
            cm.registerDefaultNetworkCallback(new ConnectivityManager.NetworkCallback() {
                @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities nc) {
                    final boolean ok = nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED);
                    run(() -> plan.net(ok));
                }
                @Override public void onLost(Network n) { run(() -> plan.net(false)); }
            }, h);
        } catch (RuntimeException e) { Log.w(TAG, "Netzbeobachtung: " + e.getClass().getSimpleName()); }
        TripText.keyLine = FuelKey.line(app);
        lastEnabled = FuelKey.confirmed(app) && FuelKey.present(app);
        return true;
    }

    /** Ereignis auf dem Preis-Thread ausfuehren, danach den einzigen Termin neu setzen. */
    private static void run(Runnable r) {
        Handler x = h;
        if (x == null) return;
        x.post(() -> {
            try { r.run(); } catch (Throwable t) { Log.w(TAG, "Preislogik " + t.getClass().getSimpleName()); }
            x.removeCallbacks(WAKE);
            long w = plan.wake;
            if (w != Long.MAX_VALUE) x.postDelayed(WAKE, Math.max(0, w - SystemClock.elapsedRealtime()) + 20);
            status = plan.describe();
        });
    }

    /** Transport: je Endpunkt ein Thread (nie parallel fuer denselben Endpunkt), Waechter fuer das Gesamtlimit. */
    private static void send(FuelPlan.Req q) {
        ExecutorService ex;
        synchronized (net) {
            if (net[q.kind] == null) net[q.kind] = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "k706-sprit-" + FuelPlan.KIND[q.kind]); t.setDaemon(true); return t; });
            if (watch == null) watch = Executors.newSingleThreadScheduledExecutor(r -> { Thread t = new Thread(r, "k706-sprit-zeit"); t.setDaemon(true); return t; });
            ex = net[q.kind];
        }
        ex.execute(() -> {
            FuelHttp call = new FuelHttp(q.url, HTTP_LIMIT_MS, false);
            AtomicBoolean done = new AtomicBoolean();
            ScheduledFuture<?> w = watch.schedule(() -> {
                if (!done.compareAndSet(false, true)) return;
                call.cancel();
                Log.i(TAG, q + " -> Zeitlimit");
                run(() -> plan.response(q, new FuelPlan.Resp(-1, null, -1)));
            }, HTTP_LIMIT_MS + 500, TimeUnit.MILLISECONDS);
            FuelPlan.Resp r = call.run();
            w.cancel(false);
            if (!done.compareAndSet(false, true)) return;
            Log.i(TAG, q + " -> " + (r.code < 0 ? "keine Antwort" : "HTTP " + r.code));
            run(() -> plan.response(q, r));
        });
    }

    /** UTC aus dem GPS, wenn ein frischer Fix vorliegt (Geraeteuhr kann falsch gehen), sonst Geraeteuhr. */
    static long utcNow() {
        long ft = Car.fixTime, u = Car.gpsUtc;
        if (u > 0 && Car.fixFresh(5_000)) return u + (SystemClock.elapsedRealtime() - ft);
        return System.currentTimeMillis();
    }

    private static String readBoot() {
        try {
            String b = new String(FahrdatenStore.readAll(new File("/proc/sys/kernel/random/boot_id")), StandardCharsets.US_ASCII).trim();
            if (!b.isEmpty()) return b;
        } catch (Exception ignored) {}
        return "w" + ((System.currentTimeMillis() - SystemClock.elapsedRealtime()) / 60_000);   // Rueckfall: Startminute
    }

    /** Diagnose (keine Position, kein Schluessel). */
    static String describe() {
        return "Sprit: " + status + (app == null ? "" : " · Schlüssel: " + FuelKey.line(app));
    }
}
