package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.math.BigDecimal;
import java.nio.charset.StandardCharsets;
import java.util.*;

/**
 * v2.15/v2.17 Preisquellen – reine Logik ohne Android und ohne eigene Netzwerkzugriffe (Host-Tests FuelCalcTest,
 * FuelPlanTest). Die HTTPS-Abrufe fuehrt FuelPrice aus (die einzige Netzstelle des Sprit-Teils); wann, entscheidet FuelPlan.
 *
 *  - Tankerkoenig list.php (Momentaufnahme, regional): lat/lng auf 0,01° gerundet, rad=20, type=all, persoenlicher
 *    Schluessel. Registrierung: https://onboarding.tankerkoenig.de/ – nie ein Demo- oder fremder Schluessel, der Schluessel
 *    liegt nur verschluesselt auf dem Geraet (FuelKey) und erscheint nie in Logs oder URLs im Log.
 *  - Tankorakel (https://tankorakel.de/daten/, CC BY 4.0, Rohdaten Tankerkoenig/MTS-K): /api/forecast (fuels.e5/e10.heute
 *    mit stand = Berliner Tag, vorlaeufiges DE-Mittel) und /api/history (reihe[] mit datum/e5/e10, DE-Tagesmittel). Ohne
 *    Position, ohne Schluessel. Prognosen aus serie[] werden nie verwendet.
 *  - Nur Deutschland fuer Tankerkoenig: Startzelle ausserhalb des (nach innen gezogenen) Grenzpolygons -> nur Bundeswert.
 */
final class FuelFetch {
    /** v2.16: Klartextdatei (nur noch Uebernahme in den verschluesselten Speicher, danach geloescht). */
    static final String KEY_FILE = "tankerkoenig.key";
    static final String HOST = "https://creativecommons.tankerkoenig.de/json/list.php";
    static final String FORECAST = "https://tankorakel.de/api/forecast", HISTORY = "https://tankorakel.de/api/history";
    static final String ONBOARDING = "https://onboarding.tankerkoenig.de/";
    static final int RAD_KM = 20;
    static final String PROVIDER = "Tankerkönig / MTS-K (CC BY 4.0)";
    static final String ORAKEL = "Tankorakel (tankorakel.de), Rohdaten Tankerkönig / MTS-K (CC BY 4.0)";
    static final String LICENSE = "https://creativecommons.org/licenses/by/4.0/deed.de";

    private FuelFetch() {}

    /** Schluessel aus der v2.16-Klartextdatei (UUID-Form), sonst null – nur fuer die einmalige Uebernahme. */
    static String readKey(File filesDir) {
        if (filesDir == null) return null;
        File f = new File(filesDir, KEY_FILE);
        if (!f.isFile() || f.length() > 256) return null;
        try { return findKey(new String(FahrdatenStore.readAll(f), StandardCharsets.US_ASCII)); } catch (IOException e) { return null; }
    }

    static boolean validKey(String k) { return k != null && k.matches("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}"); }

    /** Genau ein Schluessel in UUID-Form im Text (Importdatei, auch mit "apikey=" o. ae.), sonst null. */
    static String findKey(String text) {
        if (text == null || text.length() > 4096) return null;
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("(?<![0-9a-fA-F-])[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}(?![0-9a-fA-F-])").matcher(text);
        String k = null;
        while (m.find()) { String g = m.group().toLowerCase(Locale.ROOT); if (k != null && !k.equals(g)) return null; k = g; }
        return k;
    }

    /** Auf 0,01° gerundet (nur diese Werte verlassen das Geraet). */
    static double round(double v) { return Math.round(v * 100) / 100.0; }

    static String url(double lat, double lon, String key) { return url(HOST, lat, lon, key); }

    static String url(String base, double lat, double lon, String key) {
        return String.format(Locale.ROOT, "%s?lat=%.2f&lng=%.2f&rad=%d&type=all&apikey=%s", base, round(lat), round(lon), RAD_KM, key);
    }

    static boolean validPos(double lat, double lon) {
        return !Double.isNaN(lat) && !Double.isNaN(lon) && Math.abs(lat) <= 90 && Math.abs(lon) <= 180 && !(lat == 0 && lon == 0);
    }

    // ------------------------------------------------------------------ Tankerkoenig-Antwort
    /** Stationen aus der list.php-Antwort; null wenn "ok" nicht true ist oder die Antwort kein gueltiges JSON ist. */
    static List<FuelCalc.Station> parse(String body) {
        Object o = Json.parse(body);
        if (!(o instanceof Map)) return null;
        Map<?, ?> m = (Map<?, ?>) o;
        if (!Boolean.TRUE.equals(m.get("ok")) || !(m.get("stations") instanceof List)) return null;
        List<FuelCalc.Station> out = new ArrayList<>();
        for (Object e : (List<?>) m.get("stations")) {
            if (!(e instanceof Map)) continue;
            Map<?, ?> s = (Map<?, ?>) e;
            Object id = s.get("id"), dist = s.get("dist");
            out.add(new FuelCalc.Station(id instanceof String ? (String) id : null, dist instanceof BigDecimal ? ((BigDecimal) dist).doubleValue() : Double.NaN,
                    micro(s.get("e5")), micro(s.get("e10")), Boolean.TRUE.equals(s.get("isOpen"))));
        }
        return out;
    }

    /** ok=false mit Hinweis auf den Schluessel (gesperrt/ungueltig) = bestaetigte Schluesselsperre. */
    static boolean keyRejected(String body) {
        Object o = Json.parse(body);
        if (!(o instanceof Map) || !Boolean.FALSE.equals(((Map<?, ?>) o).get("ok"))) return false;
        Object msg = ((Map<?, ?>) o).get("message");
        String t = msg instanceof String ? ((String) msg).toLowerCase(Locale.ROOT) : "";
        return t.contains("apikey") || t.contains("api-key") || t.contains("api key") || t.contains("schlüssel") || t.contains("gesperrt");
    }

    /** Zahl (JSON) -> µ-Einheiten, nur positiv und endlich; sonst -1 (false, null, 0, Text). */
    static long micro(Object v) {
        if (!(v instanceof BigDecimal)) return -1;
        BigDecimal b = (BigDecimal) v;
        if (b.signum() <= 0) return -1;
        try { long r = b.movePointRight(6).setScale(0, java.math.RoundingMode.HALF_UP).longValueExact(); return r > 0 ? r : -1; }
        catch (ArithmeticException e) { return -1; }
    }

    // ------------------------------------------------------------------ Tankorakel
    /** Tageswert "heute" je Sorte mit seinem Stand (Berliner Tag), -1/"" = fehlt. */
    static final class Daily { long e5 = -1, e10 = -1; String e5Day = "", e10Day = ""; }

    /** /api/forecast: nur fuels.e5/e10.heute mit stand (YYYY-MM-DD); null = kein gueltiges JSON. */
    static Daily forecast(String body) {
        Object o = Json.parse(body);
        if (!(o instanceof Map)) return null;
        Daily d = new Daily();
        Object f = ((Map<?, ?>) o).get("fuels");
        if (!(f instanceof Map)) return d;
        Object a = ((Map<?, ?>) f).get("e5"), b = ((Map<?, ?>) f).get("e10");
        if (a instanceof Map && day(((Map<?, ?>) a).get("stand")) != null) { d.e5 = micro(((Map<?, ?>) a).get("heute")); d.e5Day = d.e5 > 0 ? (String) ((Map<?, ?>) a).get("stand") : ""; }
        if (b instanceof Map && day(((Map<?, ?>) b).get("stand")) != null) { d.e10 = micro(((Map<?, ?>) b).get("heute")); d.e10Day = d.e10 > 0 ? (String) ((Map<?, ?>) b).get("stand") : ""; }
        if (d.e5 <= 0) d.e5 = -1;
        if (d.e10 <= 0) d.e10 = -1;
        return d;
    }

    /** /api/history: datum -> {e5, e10} (µEUR/L, -1 = fehlt); first/last = Spanne der Reihe. null = unlesbar. */
    static final class History { final Map<String, long[]> days = new HashMap<>(); String first = "", last = ""; }

    static History history(String body) {
        Object o = Json.parse(body);
        if (!(o instanceof Map) || !(((Map<?, ?>) o).get("reihe") instanceof List)) return null;
        History h = new History();
        for (Object e : (List<?>) ((Map<?, ?>) o).get("reihe")) {
            if (!(e instanceof Map)) continue;
            String d = day(((Map<?, ?>) e).get("datum"));
            if (d == null) continue;
            long e5 = micro(((Map<?, ?>) e).get("e5")), e10 = micro(((Map<?, ?>) e).get("e10"));
            if (h.first.isEmpty() || d.compareTo(h.first) < 0) h.first = d;
            if (d.compareTo(h.last) > 0) h.last = d;
            if (e5 > 0 || e10 > 0) h.days.put(d, new long[]{e5, e10});
        }
        return h;
    }

    private static String day(Object v) { return v instanceof String && ((String) v).matches("\\d{4}-\\d{2}-\\d{2}") ? (String) v : null; }

    // ------------------------------------------------------------------ kleiner JSON-Leser (Zahlen als BigDecimal)
    /** Vollstaendiges JSON -> Map/List/String/BigDecimal/Boolean/null; Json.BAD bei Syntaxfehler, Ueberlaenge oder Resttext. */
    static final class Json {
        static final Object BAD = new Object();
        private final String s; private int i;
        private Json(String s) { this.s = s; }

        static Object parse(String s) {
            if (s == null || s.length() > 2 * 1024 * 1024) return BAD;
            Json j = new Json(s);
            try {
                Object v = j.value(0);
                j.ws();
                return j.i == s.length() ? v : BAD;
            } catch (RuntimeException e) { return BAD; }
        }

        private void ws() { while (i < s.length() && " \t\r\n".indexOf(s.charAt(i)) >= 0) i++; }

        private Object value(int depth) {
            if (depth > 32) throw new IllegalStateException("tief");
            ws();
            char c = s.charAt(i);
            if (c == '{') {
                i++; Map<String, Object> m = new LinkedHashMap<>(); ws();
                if (s.charAt(i) == '}') { i++; return m; }
                while (true) {
                    ws(); String k = str(); ws();
                    if (s.charAt(i++) != ':') throw new IllegalStateException(":");
                    m.put(k, value(depth + 1)); ws();
                    char d = s.charAt(i++);
                    if (d == '}') return m;
                    if (d != ',') throw new IllegalStateException(",");
                }
            }
            if (c == '[') {
                i++; List<Object> l = new ArrayList<>(); ws();
                if (s.charAt(i) == ']') { i++; return l; }
                while (true) {
                    l.add(value(depth + 1)); ws();
                    char d = s.charAt(i++);
                    if (d == ']') return l;
                    if (d != ',') throw new IllegalStateException(",");
                }
            }
            if (c == '"') return str();
            if (s.startsWith("true", i)) { i += 4; return Boolean.TRUE; }
            if (s.startsWith("false", i)) { i += 5; return Boolean.FALSE; }
            if (s.startsWith("null", i)) { i += 4; return null; }
            int j = i;
            while (i < s.length() && "+-0123456789.eE".indexOf(s.charAt(i)) >= 0) i++;
            if (j == i) throw new IllegalStateException("Wert");
            return new BigDecimal(s.substring(j, i));
        }

        private String str() {
            if (s.charAt(i) != '"') throw new IllegalStateException("\"");
            i++;
            StringBuilder b = new StringBuilder();
            while (true) {
                char c = s.charAt(i++);
                if (c == '"') return b.toString();
                if (c != '\\') { b.append(c); continue; }
                char e = s.charAt(i++);
                switch (e) {
                    case 'n': b.append('\n'); break;
                    case 't': b.append('\t'); break;
                    case 'r': b.append('\r'); break;
                    case 'b': b.append('\b'); break;
                    case 'f': b.append('\f'); break;
                    case 'u': b.append((char) Integer.parseInt(s.substring(i, i + 4), 16)); i += 4; break;
                    default: b.append(e);
                }
            }
        }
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
