package local.k706.guard;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.SystemClock;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * v2.13 Wettereffekte (Chris: "Echtzeit-Wettereffekte an Geopositionen ... Schneefall, Graupel, Regen ... am besten mit
 * Wettereffekte an/aus im Einstellungsmenue"). Holt das aktuelle Wetter an der GPS-Position bei Open-Meteo und schiebt es
 * an den nativen Renderer (setLines 4), der Regen, Schnee, Graupel/Hagel, Nebel, Wolken, Sonne, Sterne und Gewitter zeichnet.
 * Frost/Glaette kommt zusaetzlich ohne Netz aus der CAN-Aussentemperatur (nativ, weather.cpp).
 *
 *  - Schalter: Prefs "weather_fx" (Standard an; Einstellungen › Datenquellen › Wetter). Aus = kein Abruf, keine Effekte.
 *  - Abruf hoechstens alle 10 min bzw. nach > 8 km Fahrt (fruehestens 2 min), nach Fehlern 1 -> 2 -> ... 10 min Pause.
 *  - Gesendet werden nur die auf 0,05° (~5 km) gerundeten Koordinaten; die letzte gerundete Position bleibt in den App-Prefs,
 *    damit nach einem Neustart vor dem ersten GPS-Fix schon Wetter da ist. Kein Logging der Position.
 *  - Ein eigener Hintergrund-Thread, kurze Zeitgrenzen; der 1-Hz-Takt (Car.poll) blockiert nie. Nur lesend am CAN.
 */
final class Weather {
    static final String TAG = "K706Wx";
    static final String PREF = "weather_fx", POS = "weather_pos";
    static volatile WeatherData cur;
    static volatile long fetchedAt;                // elapsedRealtime des letzten erfolgreichen Abrufs
    static volatile String status = "startet";
    private static volatile boolean busy;
    private static long lastTry, retry, lastPush;
    private static double fLat = Double.NaN, fLon = Double.NaN;
    private static String[] pushed;
    private static ExecutorService exec;

    /** 1 Hz aus Car.poll. */
    static synchronized void tick(Context c) {
        if (c == null) return;
        try { run(c); } catch (Throwable t) { Log.w(TAG, "tick", t); status = "Fehler: " + t.getClass().getSimpleName(); }
    }

    static boolean enabled(SharedPreferences p) {
        try { return p.getBoolean(PREF, true); } catch (ClassCastException e) { return true; }
    }

    private static void run(Context c) {
        SharedPreferences p = Prefs.get(c);
        long now = SystemClock.elapsedRealtime();
        if (!enabled(p)) { status = "aus"; push(null, 0, now); return; }
        double lat = Car.gpsLat, lon = Car.gpsLon;
        if (Double.isNaN(lat) || Double.isNaN(lon)) {
            String s = p.getString(POS, "");
            int k = s.indexOf(',');
            if (k > 0) { try { lat = Double.parseDouble(s.substring(0, k)); lon = Double.parseDouble(s.substring(k + 1)); } catch (NumberFormatException ignored) {} }
        }
        WeatherData w = cur;
        if (Double.isNaN(lat) || Double.isNaN(lon)) {
            status = "wartet auf GPS";
        } else if (!busy && WeatherData.due(now, fetchedAt, lat, lon, fLat, fLon, lastTry, retry)) {
            busy = true; lastTry = now;
            final double qa = WeatherData.round(lat), qo = WeatherData.round(lon);
            final Context app = c.getApplicationContext();
            if (exec == null) exec = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "k706-wetter"); t.setDaemon(true); return t; });
            exec.execute(() -> fetch(app, qa, qo));
        }
        long age = fetchedAt == 0 ? 0 : now - fetchedAt;
        boolean stale = w == null || fetchedAt == 0 || age > WeatherData.STALE_MS;
        if (!stale) status = w.summary(age) + (busy ? " · aktualisiert" : "");
        else if (w != null && !busy && !status.startsWith("kein")) status = "veraltet";
        push(stale ? null : w, age, now);
    }

    private static void fetch(Context app, double lat, double lon) {
        HttpURLConnection h = null;
        try {
            h = (HttpURLConnection) new URL(WeatherData.url(lat, lon)).openConnection();
            h.setConnectTimeout(8000); h.setReadTimeout(8000);
            h.setRequestProperty("User-Agent", "k706-radio");
            h.setRequestProperty("Accept", "application/json");
            int rc = h.getResponseCode();
            if (rc != 200) throw new IllegalStateException("HTTP " + rc);
            byte[] body;
            try (InputStream in = h.getInputStream()) { body = read(in, 64 * 1024); }
            WeatherData w = WeatherData.parse(new String(body, "UTF-8"));
            if (w == null) throw new IllegalStateException("Antwort unlesbar");
            synchronized (Weather.class) {
                cur = w; fetchedAt = SystemClock.elapsedRealtime(); fLat = lat; fLon = lon; retry = 0;
                status = w.summary(0);
            }
            Prefs.get(app).edit().putString(POS, String.format(Locale.ROOT, "%.2f,%.2f", lat, lon)).apply();
        } catch (Throwable t) {
            synchronized (Weather.class) {
                retry = WeatherData.nextRetry(retry);
                status = "kein Abruf (" + (t.getMessage() == null ? t.getClass().getSimpleName() : t.getMessage()) + ")";
            }
            Log.w(TAG, "Abruf: " + t);
        } finally {
            if (h != null) h.disconnect();
            busy = false;
        }
    }

    private static byte[] read(InputStream in, int max) throws Exception {
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        byte[] b = new byte[4096];
        int n;
        while ((n = in.read(b)) > 0) { o.write(b, 0, n); if (o.size() > max) throw new IllegalStateException("Antwort zu gross"); }
        return o.toByteArray();
    }

    /** An den Renderer: bei Aenderung sofort, sonst alle 30 s (Alter). Nur mit nativem Cockpit (GlDashView angebunden). */
    private static void push(WeatherData w, long age, long now) {
        if (!Native.loaded || Native.sink == null) { pushed = null; return; }
        String[] l = WeatherData.lines(w, age, status);
        if (Arrays.equals(l, pushed) && now - lastPush < 30_000) return;
        try { Native.setLines(4, l); pushed = l; lastPush = now; } catch (Throwable t) { Log.w(TAG, "push", t); }
    }

    /** Fuer /state und Diagnose. */
    static String describe() {
        WeatherData w = cur;
        return status + (w != null ? " · Code " + w.code + String.format(Locale.ROOT, " · Regen %.1f mm/h · Schnee %.1f cm/h · Wolken %.0f %% · Wind %.0f km/h aus %.0f°",
                w.rain, w.snow, w.cloud, w.wind, w.windDir) : "") + " · Quelle Open-Meteo (Position auf 0,05° gerundet)";
    }
}
