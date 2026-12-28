package local.k706.guard;

import java.util.Locale;

/**
 * v2.13: reine Wetterlogik ohne Android-Abhaengigkeit (Host-Test WeatherTest): Open-Meteo-Antwort lesen, Position runden,
 * Faelligkeit des naechsten Abrufs, Zeilen fuer den Renderer (setLines 4).
 *
 * Abfrage: https://api.open-meteo.com/v1/forecast?latitude=..&longitude=..&current=... (frei, ohne Schluessel, CC BY 4.0).
 * Datenschutz: die Position wird vor dem Senden auf ein 0,05°-Raster (~5 km) gerundet; gesendet werden nur diese zwei Zahlen.
 */
final class WeatherData {
    int code = -1;
    float temp = Float.NaN, rain, snow, cloud, wind, windDir;
    boolean day = true;

    /** Raster der gesendeten Position (Grad). */
    static final double GRID = 0.05;
    /** Neuer Abruf: Daten aelter als MAX_AGE, oder seit dem letzten Abruf mehr als MOVE_KM gefahren (fruehestens nach MIN_GAP). */
    static final long MAX_AGE_MS = 10 * 60_000L, MIN_GAP_MS = 2 * 60_000L, RETRY_MIN_MS = 60_000L, RETRY_MAX_MS = 10 * 60_000L;
    static final double MOVE_KM = 8;
    /** Aelter als STALE gilt das Wetter nicht mehr (kein Effekt mehr, Status "veraltet"). */
    static final long STALE_MS = 45 * 60_000L;

    static double round(double v) { return Math.round(v / GRID) * GRID; }

    static String url(double lat, double lon) {
        return String.format(Locale.ROOT, "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
                + "&current=temperature_2m,precipitation,rain,showers,snowfall,weather_code,cloud_cover,wind_speed_10m,wind_direction_10m,is_day"
                + "&wind_speed_unit=kmh&timezone=auto", round(lat), round(lon));
    }

    /** Abstand in km (equirektangulaer, genuegt fuer "mehr als 8 km gefahren"). */
    static double km(double lat1, double lon1, double lat2, double lon2) {
        if (Double.isNaN(lat1) || Double.isNaN(lat2)) return Double.POSITIVE_INFINITY;
        double x = Math.toRadians(lon2 - lon1) * Math.cos(Math.toRadians((lat1 + lat2) / 2)), y = Math.toRadians(lat2 - lat1);
        return Math.sqrt(x * x + y * y) * 6371.0;
    }

    /** Ist ein Abruf faellig? fetchedAt = 0: nie abgerufen. lastTry/retry: Rueckzug nach Fehlern. */
    static boolean due(long now, long fetchedAt, double lat, double lon, double fLat, double fLon, long lastTry, long retry) {
        if (lastTry != 0 && now - lastTry < retry) return false;
        if (fetchedAt == 0 || now - fetchedAt >= MAX_AGE_MS) return true;
        return now - fetchedAt >= MIN_GAP_MS && km(lat, lon, fLat, fLon) > MOVE_KM;
    }

    static long nextRetry(long retry) { return retry <= 0 ? RETRY_MIN_MS : Math.min(RETRY_MAX_MS, retry * 2); }

    /** Liest das Objekt "current" einer Open-Meteo-Antwort; null bei fehlendem/ungueltigem Inhalt. */
    static WeatherData parse(String json) {
        if (json == null) return null;
        int i = json.indexOf("\"current\":{");
        if (i < 0) i = json.indexOf("\"current\": {");
        if (i < 0) return null;
        int s = json.indexOf('{', i), e = json.indexOf('}', s);
        if (s < 0 || e < 0) return null;
        String o = json.substring(s + 1, e);
        WeatherData w = new WeatherData();
        float code = num(o, "weather_code");
        if (Float.isNaN(code)) return null;
        w.code = Math.round(code);
        w.temp = num(o, "temperature_2m");
        float rain = num(o, "rain"), showers = num(o, "showers"), prec = num(o, "precipitation"), sn = num(o, "snowfall");
        w.rain = Math.max(nz(rain) + nz(showers), 0);
        if (w.rain == 0 && !Float.isNaN(prec) && Float.isNaN(sn)) w.rain = Math.max(0, prec);
        w.snow = Math.max(0, nz(sn));
        w.cloud = clamp(nz(num(o, "cloud_cover")), 0, 100);
        w.wind = Math.max(0, nz(num(o, "wind_speed_10m")));
        w.windDir = nz(num(o, "wind_direction_10m"));
        float d = num(o, "is_day");
        w.day = Float.isNaN(d) || d >= 0.5f;
        return w;
    }

    private static float nz(float v) { return Float.isNaN(v) ? 0 : v; }
    private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }

    /** Zahl hinter "key": im flachen Objekt o (ohne Verschachtelung); NaN = fehlt/null. */
    static float num(String o, String key) {
        String k = "\"" + key + "\"";
        int i = 0;
        while ((i = o.indexOf(k, i)) >= 0) {
            int c = i + k.length();
            while (c < o.length() && o.charAt(c) == ' ') c++;
            if (c < o.length() && o.charAt(c) == ':') {
                c++;
                while (c < o.length() && o.charAt(c) == ' ') c++;
                int e = c;
                while (e < o.length() && "+-.0123456789eE".indexOf(o.charAt(e)) >= 0) e++;
                if (e == c) return Float.NaN;
                try { return Float.parseFloat(o.substring(c, e)); } catch (NumberFormatException ex) { return Float.NaN; }
            }
            i = c;
        }
        return Float.NaN;
    }

    static String label(int c) {
        switch (c) {
            case 0: return "Klar"; case 1: return "Überwiegend klar"; case 2: return "Teils bewölkt"; case 3: return "Bedeckt";
            case 45: return "Nebel"; case 48: return "Nebel mit Reif";
            case 51: case 53: case 55: return "Nieselregen"; case 56: case 57: return "Gefrierender Niesel";
            case 61: return "Leichter Regen"; case 63: return "Regen"; case 65: return "Starker Regen";
            case 66: case 67: return "Gefrierender Regen";
            case 71: return "Leichter Schneefall"; case 73: return "Schneefall"; case 75: return "Starker Schneefall";
            case 77: return "Graupel"; case 80: case 81: case 82: return "Regenschauer"; case 85: case 86: return "Schneeschauer";
            case 95: return "Gewitter"; case 96: case 99: return "Gewitter mit Hagel";
            default: return "Code " + c;
        }
    }

    /** Kurztext fuer die Einstellungsseite, z. B. "Regen · 3,4 °C · vor 4 min". */
    String summary(long ageMs) {
        StringBuilder b = new StringBuilder(label(code));
        if (!Float.isNaN(temp)) b.append(String.format(Locale.GERMANY, " · %.1f °C", temp));
        long min = Math.max(0, ageMs / 60_000L);
        if (min >= 15) b.append(" · vor ").append(min).append(" min");
        return b.toString();
    }

    /** Zeilen fuer setLines(4): code, Regen, Schnee, Wolken, Wind, Windrichtung, Tag, Temp, Alter (min), Status. */
    static String[] lines(WeatherData w, long ageMs, String status) {
        if (w == null) return new String[]{"", "", "", "", "", "", "", "", "", status};
        return new String[]{Integer.toString(w.code), f(w.rain), f(w.snow), f(w.cloud), f(w.wind), f(w.windDir), w.day ? "1" : "0",
                Float.isNaN(w.temp) ? "" : f(w.temp), Long.toString(Math.max(0, ageMs / 60_000L)), status};
    }

    private static String f(float v) { return String.format(Locale.ROOT, "%.2f", v); }
}
