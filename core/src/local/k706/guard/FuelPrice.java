package local.k706.guard;

import android.content.Context;
import android.os.SystemClock;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * v2.15 Ein E5/E10-Vergleichspreis je Fahrt (K706-Design §5 B "Ø am Start · Vergleich") – die einzige Netzstelle des
 * Sprit-Teils.
 *
 *  - Ausloeser: 1-Hz-Takt des Fahrtenbuchs (Fahrdaten.tick, nicht der CAN-Pfad). Sobald die laufende Fahrt einen gueltigen
 *    GPS-Fix aus den ersten 60 s nach Fahrtbeginn hat, genau EIN Abruf (bei Netzfehler hoechstens zwei Wiederholungen in den
 *    ersten 10 min). Erster Fix spaeter -> "Position später erfasst", keine Startpreisautomatik.
 *  - Gesendet wird nur die auf 0,01° gerundete Position. Nie die Route, nie je GPS-Punkt, nie aus der Ansicht/dem Leser.
 *  - Schluessel: <geraetegeschuetzte files>/tankerkoenig.key (wie github.token fuer SelfUpdate). Fehlt er: kein Abruf,
 *    der Zusatzdatensatz vermerkt "Tankerkönig-Schlüssel fehlt".
 *  - Ergebnis eingefroren in <id>.sprit.json (FuelStore, geschrieben auf dem Schreib-Thread des Fahrtenbuchs). Eine nach
 *    einem Update fortgesetzte Fahrt (gleiche ID) ruft nicht erneut ab, wenn der Datensatz existiert; ein "ausstehender"
 *    Datensatz zaehlt die Versuche mit, damit auch Abstuerze keine weiteren Abrufe ausloesen.
 *  - Kein Logging von Position, URL oder Schluessel.
 */
final class FuelPrice {
    static final String TAG = "K706Sprit";
    static final long FIX_WINDOW_MS = 60_000, RETRY_WINDOW_MS = 10 * 60_000L, RETRY_GAP_MS = 60_000;
    static final int MAX_ATTEMPTS = 3;
    private static final int IDLE = 0, CHECK = 1, WAIT_FIX = 2, FETCH = 3, BUSY = 4, RETRY = 5, DONE = 6;

    private static String trip;
    private static int phase = IDLE, attempts;
    private static long t0E, t0W, retryAt;
    private static boolean tripGps;
    private static double qLat = Double.NaN, qLon = Double.NaN;
    private static ExecutorService net;
    static volatile String status = "kein Abruf";

    private FuelPrice() {}

    /** 1 Hz aus Fahrdaten.tick: blockiert nie, wirft nie. */
    static synchronized void tick(Context c) {
        try { run(c); } catch (Throwable t) { Log.w(TAG, "tick " + t.getClass().getSimpleName()); }
    }

    private static void run(Context c) {
        Fahrdaten.Snap s = Fahrdaten.snap();
        File dir = Fahrdaten.dir();
        if (s.tripId == null || dir == null) { trip = null; phase = IDLE; return; }
        long now = SystemClock.elapsedRealtime();
        if (!s.tripId.equals(trip)) {
            trip = s.tripId; t0E = s.t0E; t0W = s.t0W; tripGps = s.tripGps; attempts = 0; qLat = qLon = Double.NaN;
            phase = CHECK;
            final String id = trip;
            exec().execute(() -> check(dir, id));
            return;
        }
        long rel = now - t0E;
        switch (phase) {
            case WAIT_FIX: {
                if (!tripGps) { finish(c, dir, "GPS-Aufzeichnung aus"); return; }
                long ft = Car.fixTime;
                double lat = Car.gpsLat, lon = Car.gpsLon;
                if (Car.fixFresh(2_000) && ft >= t0E - 2_000 && ft - t0E <= FIX_WINDOW_MS && FuelFetch.validPos(lat, lon)) {
                    qLat = FuelFetch.round(lat); qLon = FuelFetch.round(lon);         // ab hier nur noch gerundet
                    phase = FETCH;
                } else if (rel > FIX_WINDOW_MS) {
                    finish(c, dir, Car.fixFresh(5_000) ? "Position später erfasst" : "Kein GPS-Fix in den ersten 60 s");
                }
                break;
            }
            case RETRY:
                if (now >= retryAt) phase = FETCH;
                break;
            default:
                break;
        }
        if (phase == FETCH) start(c, dir);
    }

    /** Neuer Fahrtstand: vorhandener Zusatzdatensatz (fortgesetzte Fahrt) -> nicht erneut abrufen. */
    private static void check(File dir, String id) {
        FuelStore.Rec r = FuelStore.read(dir, id);
        boolean retry;
        long start;
        synchronized (FuelPrice.class) {
            if (!id.equals(trip) || phase != CHECK) return;
            if (r == null) { phase = WAIT_FIX; status = "wartet auf GPS-Fix"; return; }
            if (r.frozen()) { phase = DONE; status = r.reason.isEmpty() ? "Preis eingefroren" : r.reason; return; }
            attempts = r.attempts;
            phase = BUSY;
            start = t0W;
            retry = attempts < MAX_ATTEMPTS && SystemClock.elapsedRealtime() - t0E <= RETRY_WINDOW_MS;
        }
        // Ausstehender Abruf einer fortgesetzten Fahrt: Position aus dem eigenen Archiv (erste 60 s), nicht vom jetzigen Fix
        double[] p = retry ? TripReader.firstFix(dir, id, FIX_WINDOW_MS) : null;
        if (p != null) {
            synchronized (FuelPrice.class) {
                if (!id.equals(trip)) return;
                qLat = FuelFetch.round(p[0]); qLon = FuelFetch.round(p[1]);
                phase = RETRY; retryAt = 0;
            }
            return;
        }
        FuelStore.Rec f = FuelFetch.done(FuelFetch.base(id, start), retry ? "Position später erfasst" : "Abruf fehlgeschlagen");
        f.attempts = r.attempts;
        writeFinal(dir, f, id);
    }

    private static void start(Context c, File dir) {
        if (attempts >= MAX_ATTEMPTS) { finish(c, dir, "Abruf fehlgeschlagen"); return; }
        attempts++;
        phase = BUSY;
        status = "Preisabruf";
        final String id = trip;
        final int n = attempts;
        final double la = qLat, lo = qLon;
        final long start = t0W, at = t0E;
        final boolean gps = tripGps;
        final Context app = c.getApplicationContext();
        FuelStore.Rec pend = FuelFetch.base(id, start);
        pend.attempts = n; pend.reason = "Abruf ausstehend";
        writeRec(dir, pend);                                        // Versuch zaehlen, bevor gesendet wird
        exec().execute(() -> {
            FuelStore.Rec r;
            try {
                String key = FuelFetch.readKey(app.createDeviceProtectedStorageContext().getFilesDir());   // files/tankerkoenig.key
                r = FuelFetch.fetch(id, key, gps, la, lo, start, utcNow(), FuelPrice::get);
                r.attempts = n;
            } catch (IOException e) {
                Log.w(TAG, "Abruf " + n + ": " + (e instanceof FuelFetch.HttpError ? e.getMessage() : e.getClass().getSimpleName()));
                synchronized (FuelPrice.class) {
                    long rel = SystemClock.elapsedRealtime() - at;
                    if (id.equals(trip) && n < MAX_ATTEMPTS && rel < RETRY_WINDOW_MS) { phase = RETRY; retryAt = SystemClock.elapsedRealtime() + RETRY_GAP_MS * n; status = "Wiederholung"; return; }
                }
                r = FuelFetch.done(FuelFetch.base(id, start), "Abruf fehlgeschlagen (Netz)");
                r.attempts = n;
            }
            writeFinal(dir, r, id);
        });
    }

    private static void finish(Context c, File dir, String why) {
        phase = DONE;
        status = why;
        writeRec(dir, FuelFetch.done(FuelFetch.base(trip, t0W), why));
    }

    private static void writeFinal(File dir, FuelStore.Rec r, String id) {
        synchronized (FuelPrice.class) {
            if (id.equals(trip)) { phase = DONE; status = r.reason.isEmpty() ? "Preis eingefroren" : r.reason; }
        }
        writeRec(dir, r);
    }

    private static void writeRec(File dir, FuelStore.Rec r) {
        Runnable w = () -> {
            try { FuelStore.write(dir, r); } catch (IOException e) { Log.w(TAG, "Zusatzdatensatz: " + e.getMessage()); }
        };
        if (!Fahrdaten.postIo(w)) exec().execute(w);
    }

    /** UTC aus dem GPS, wenn ein frischer Fix vorliegt (Geraeteuhr kann falsch gehen), sonst Geraeteuhr. */
    private static long utcNow() {
        long ft = Car.fixTime, u = Car.gpsUtc;
        if (u > 0 && Car.fixFresh(5_000)) return u + (SystemClock.elapsedRealtime() - ft);
        return System.currentTimeMillis();
    }

    private static synchronized ExecutorService exec() {
        if (net == null) net = Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "k706-sprit"); t.setDaemon(true); return t; });
        return net;
    }

    /** HTTPS-GET mit kurzen Zeitgrenzen und Groessengrenze. Nur Statuscode wird protokolliert. */
    private static String get(String url) throws IOException {
        if (!url.startsWith("https://")) throw new IOException("nur https");
        HttpURLConnection h = (HttpURLConnection) new URL(url).openConnection();
        try {
            h.setConnectTimeout(8000); h.setReadTimeout(8000);
            h.setUseCaches(false);
            h.setRequestProperty("User-Agent", "k706-radio");
            h.setRequestProperty("Accept", "application/json");
            int rc = h.getResponseCode();
            if (rc != 200) throw new FuelFetch.HttpError(rc);
            try (InputStream in = h.getInputStream()) {
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                byte[] b = new byte[8192];
                int n;
                while ((n = in.read(b)) > 0) { o.write(b, 0, n); if (o.size() > 512 * 1024) throw new IOException("Antwort zu gross"); }
                return new String(o.toByteArray(), StandardCharsets.UTF_8);
            }
        } finally { h.disconnect(); }
    }

    static String describe() { return status; }
}
