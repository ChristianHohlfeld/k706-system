package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.15 Preisabruf je Fahrt – reine Logik ohne Android und ohne eigene Netzwerkzugriffe (Host-Test FuelCalcTest). Den
 * eigentlichen HTTPS-Abruf fuehrt FuelPrice ueber Transport aus (die einzige Netzstelle des Sprit-Teils).
 *
 *  - Quelle: Tankerkoenig Live-API list.php (Momentaufnahme zum Abrufzeitpunkt, kein Rueckblick), ein Abruf mit 20 km,
 *    die Radien 5/10/20 km werden lokal ausgewertet (FuelCalc.stationMean).
 *  - API-Schluessel nur aus der privaten Datei files/tankerkoenig.key (geraetegeschuetzter Speicher, wie github.token);
 *    nie im Repo, nie im Log. Ohne Schluessel kein Abruf ("Tankerkönig-Schlüssel fehlt").
 *  - Gesendet wird nur die auf 0,01° gerundete Position (~1 km), nie die Route.
 *  - Nur Deutschland: Position ausserhalb des (bewusst nach innen gezogenen) Grenzpolygons = Land unbekannt -> keine Suche.
 */
final class FuelFetch {
    static final String KEY_FILE = "tankerkoenig.key";
    static final String HOST = "https://creativecommons.tankerkoenig.de/json/list.php";
    static final int RAD_KM = 20;
    static final String PROVIDER = "Tankerkönig (CC BY 4.0)";

    private FuelFetch() {}

    interface Transport {
        /** GET url -> Antworttext; HttpError bei Statuscode != 200, IOException bei Netzfehler. */
        String get(String url) throws IOException;
    }

    static final class HttpError extends IOException {
        final int code;
        HttpError(int code) { super("HTTP " + code); this.code = code; }
    }

    /** Schluessel aus files/tankerkoenig.key (UUID-Form), sonst null. */
    static String readKey(File filesDir) {
        if (filesDir == null) return null;
        File f = new File(filesDir, KEY_FILE);
        if (!f.isFile() || f.length() > 256) return null;
        try {
            String k = new String(FahrdatenStore.readAll(f), StandardCharsets.US_ASCII).trim();
            return validKey(k) ? k : null;
        } catch (IOException e) { return null; }
    }

    static boolean validKey(String k) { return k != null && k.matches("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}"); }

    /** Auf 0,01° gerundet (nur diese Werte verlassen das Geraet). */
    static double round(double v) { return Math.round(v * 100) / 100.0; }

    static String url(double lat, double lon, String key) {
        return String.format(Locale.ROOT, "%s?lat=%.2f&lng=%.2f&rad=%d&sort=dist&type=all&apikey=%s", HOST, round(lat), round(lon), RAD_KM, key);
    }

    static boolean validPos(double lat, double lon) {
        return !Double.isNaN(lat) && !Double.isNaN(lon) && Math.abs(lat) <= 90 && Math.abs(lon) <= 180 && !(lat == 0 && lon == 0);
    }

    // ------------------------------------------------------------------ Antwort
    /** Stationen aus der list.php-Antwort; null wenn "ok" nicht true ist oder die Antwort unlesbar ist. */
    static List<FuelCalc.Station> parse(String body) {
        if (body == null) return null;
        int st = body.indexOf("\"stations\"");
        if (st < 0) return null;
        String head = body.substring(0, st);
        if (!head.replace(" ", "").contains("\"ok\":true")) return null;
        int a = body.indexOf('[', st);
        if (a < 0) return null;
        List<FuelCalc.Station> out = new ArrayList<>();
        int i = a + 1, depth = 0, start = -1;
        boolean q = false, esc = false;
        for (; i < body.length(); i++) {
            char c = body.charAt(i);
            if (q) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') q = false; continue; }
            if (c == '"') { q = true; continue; }
            if (c == '{') { if (depth++ == 0) start = i; }
            else if (c == '}') {
                if (--depth == 0 && start >= 0) {
                    Map<String, String> m = FahrdatenStore.parseFlat(body.substring(start, i + 1));
                    if (m != null) {
                        double dist = FahrdatenStore.dbl(m, "dist", Double.NaN);
                        out.add(new FuelCalc.Station(m.get("id"), dist, FuelCalc.micro(m.get("e5")), FuelCalc.micro(m.get("e10")),
                                !"false".equals(m.get("isOpen"))));
                    }
                    start = -1;
                }
                if (depth < 0) break;
            } else if (c == ']' && depth == 0) break;
        }
        return out;
    }

    // ------------------------------------------------------------------ Ablauf eines Abrufs
    /**
     * Vorbedingungen pruefen und ggf. abrufen. Liefert immer einen fertigen Datensatz (eingefroren), ausser bei einem
     * Netzfehler (IOException, Wiederholung moeglich). Ohne Schluessel, ohne GPS-Aufzeichnung oder ausserhalb Deutschlands
     * wird nichts gesendet.
     */
    static FuelStore.Rec fetch(String id, String key, boolean gpsOn, double lat, double lon, long tripStartUtc, long nowUtc, Transport t) throws IOException {
        FuelStore.Rec r = base(id, tripStartUtc);
        r.anchorKind = "start-live"; r.anchorUtc = nowUtc;
        if (!gpsOn) return done(r, "GPS-Aufzeichnung aus");
        if (!validPos(lat, lon)) return done(r, "Keine Position am Fahrtbeginn");
        if (!inGermany(lat, lon)) return done(r, "Außerhalb Deutschlands oder Land unbekannt");
        if (key == null) return done(r, "Tankerkönig-Schlüssel fehlt");
        String body;
        try { body = t.get(url(lat, lon, key)); }
        catch (HttpError e) {
            if (e.code == 401 || e.code == 403) return done(r, "Tankerkönig-Schlüssel abgelehnt");
            if (e.code >= 500 || e.code == 429) throw e;          // voruebergehend: Wiederholung erlaubt
            return done(r, "Tankerkönig: HTTP " + e.code);
        }
        r.fetchedAt = nowUtc; r.anchorUtc = nowUtc; r.provider = PROVIDER;
        List<FuelCalc.Station> st = parse(body);
        if (st == null) return done(r, "Antwort unlesbar oder abgelehnt");
        FuelCalc.Mean m = FuelCalc.stationMean(st);
        if (m.ref <= 0) return done(r, m.reason);
        r.priceSource = "markt-start"; r.currency = "EUR";
        r.radiusM = m.radiusKm * 1000L; r.stationCount = m.n;
        r.e5Mean = m.e5; r.e10Mean = m.e10; r.effectivePrice = m.ref;
        r.quality = "Schätzung"; r.reason = "";
        r.state = "fertig";
        return r;
    }

    static FuelStore.Rec base(String id, long tripStartUtc) {
        FuelStore.Rec r = new FuelStore.Rec();
        r.id = id; r.tripStartUtc = tripStartUtc; r.algorithmVersion = FuelCalc.ALGO;
        return r;
    }

    static FuelStore.Rec done(FuelStore.Rec r, String reason) {
        r.state = "fertig"; r.reason = reason; r.priceSource = "keine";
        return r;
    }

    // ------------------------------------------------------------------ Deutschland (ohne Geocoding)
    /**
     * Grenzpolygon (Breite, Laenge; 2 Stellen), an Landgrenzen bewusst einige km nach innen gezogen: grenznahe Orte gelten
     * als "Land unbekannt" statt faelschlich als Deutschland (keine Umgebungssuche ueber die Grenze). An den Kuesten liegt
     * es auf dem Meer. Engstellen (Basel, Schaffhausen, Kreuzlingen, Salzburg, As, Sluknov, Vennbahn) liegen ausserhalb.
     */
    private static final double[] DE = {
            54.98, 8.30, 54.85, 8.70, 54.76, 9.40, 54.80, 9.60, 54.75, 10.10, 54.55, 11.30, 54.48, 12.10, 54.75, 13.40,
            54.40, 14.20, 53.95, 14.12, 53.30, 14.33, 52.85, 14.05, 52.58, 14.55, 52.34, 14.48, 52.07, 14.66, 51.73, 14.57,
            51.55, 14.65, 51.15, 14.92, 50.92, 14.75, 51.10, 14.60, 51.08, 14.25, 50.92, 14.20, 50.88, 14.00, 50.77, 13.72,
            50.68, 13.40, 50.47, 13.00, 50.42, 12.55, 50.38, 12.05, 50.10, 12.00, 49.98, 12.25, 49.80, 12.38, 49.60, 12.45,
            49.30, 12.78, 49.08, 13.12, 48.84, 13.60, 48.70, 13.72, 48.60, 13.45, 48.45, 13.38, 48.30, 12.98, 48.20, 12.78,
            48.05, 12.72, 47.88, 12.88, 47.75, 12.90, 47.60, 12.98, 47.58, 12.90, 47.70, 12.78, 47.70, 12.45, 47.65, 12.20,
            47.62, 11.95, 47.60, 11.70, 47.52, 11.40, 47.45, 11.25, 47.46, 11.00, 47.54, 10.88, 47.58, 10.68, 47.60, 10.50,
            47.60, 10.40, 47.45, 10.35, 47.38, 10.27, 47.42, 10.22, 47.50, 10.05, 47.57, 9.72, 47.62, 9.45, 47.68, 9.18,
            47.72, 9.00, 47.78, 8.83, 47.83, 8.62, 47.80, 8.45, 47.65, 8.20, 47.58, 7.95, 47.62, 7.70, 47.62, 7.60,
            47.80, 7.62, 48.05, 7.65, 48.35, 7.78, 48.57, 7.88, 48.85, 8.20, 49.00, 8.25, 49.08, 7.95, 49.12, 7.65,
            49.22, 7.35, 49.25, 7.05, 49.28, 6.85, 49.30, 6.72, 49.45, 6.55, 49.50, 6.45, 49.72, 6.56, 49.82, 6.48,
            49.95, 6.28, 50.12, 6.20, 50.30, 6.45, 50.45, 6.38, 50.55, 6.32, 50.68, 6.27, 50.78, 6.12, 50.88, 6.14,
            51.02, 6.05, 51.12, 6.15, 51.30, 6.28, 51.48, 6.30, 51.65, 6.22, 51.78, 6.12, 51.82, 6.28, 51.82, 6.65,
            51.98, 6.85, 52.20, 7.08, 52.42, 7.12, 52.62, 6.88, 52.72, 7.15, 52.88, 7.17, 53.10, 7.28, 53.20, 7.27,
            53.27, 7.20, 53.40, 7.05, 53.55, 6.90, 53.70, 6.60, 54.25, 7.75, 54.70, 8.15,
    };

    /** Liegt die Position sicher in Deutschland? (Strahlverfahren auf dem Polygon oben.) */
    static boolean inGermany(double lat, double lon) {
        if (!validPos(lat, lon) || lat < 47 || lat > 55.2 || lon < 5.5 || lon > 15.2) return false;
        boolean in = false;
        int n = DE.length / 2;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            double yi = DE[2 * i], xi = DE[2 * i + 1], yj = DE[2 * j], xj = DE[2 * j + 1];
            if ((yi > lat) != (yj > lat) && lon < (xj - xi) * (lat - yi) / (yj - yi) + xi) in = !in;
        }
        return in;
    }
}
