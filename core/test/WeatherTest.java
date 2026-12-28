package local.k706.guard;

/** v2.13: Open-Meteo-Antwort lesen, Position runden, Abruf-Faelligkeit, Zeilen fuer den Renderer. Ohne Netz, ohne Android. */
public class WeatherTest {
    static int fails, checks;
    static void check(boolean ok, String what) { checks++; if (!ok) { fails++; System.out.println("  FAIL " + what); } else System.out.println("  ok   " + what); }

    public static void main(String[] a) {
        // Antwortform laut Open-Meteo-Doku (Zahlen erfunden, keine echte Position)
        String json = "{\"latitude\":50.0,\"longitude\":10.0,\"current_units\":{\"time\":\"iso8601\",\"temperature_2m\":\"°C\",\"weather_code\":\"wmo code\"},"
                + "\"current\":{\"time\":\"2026-12-28T15:00\",\"interval\":900,\"temperature_2m\":-1.4,\"precipitation\":0.8,\"rain\":0.00,"
                + "\"showers\":0.0,\"snowfall\":0.56,\"weather_code\":73,\"cloud_cover\":100,\"wind_speed_10m\":17.3,\"wind_direction_10m\":245,\"is_day\":1}}";
        WeatherData w = WeatherData.parse(json);
        check(w != null && w.code == 73, "Code 73 gelesen (nicht aus current_units)");
        check(w != null && Math.abs(w.temp + 1.4f) < 1e-4 && Math.abs(w.snow - 0.56f) < 1e-4 && w.rain == 0, "Temperatur, Schnee, Regen");
        check(w != null && w.cloud == 100 && Math.abs(w.wind - 17.3f) < 1e-4 && w.windDir == 245 && w.day, "Wolken, Wind, Tag");
        check(WeatherData.parse("{\"error\":true,\"reason\":\"x\"}") == null && WeatherData.parse(null) == null, "Fehlerantwort -> null");
        check(WeatherData.parse("{\"current\":{\"temperature_2m\":3}}") == null, "ohne weather_code -> null");
        WeatherData r = WeatherData.parse("{\"current\": {\"weather_code\": 81, \"rain\": 1.5, \"showers\": 2.0, \"is_day\": 0, \"temperature_2m\": null}}");
        check(r != null && r.code == 81 && Math.abs(r.rain - 3.5f) < 1e-4 && !r.day && Float.isNaN(r.temp), "Schauer: Regen + Schauer, Nacht, null-Temperatur");
        // Datenschutz: gesendet wird nur das 0,05°-Raster
        String u = WeatherData.url(50.1234, 10.9876);
        check(u.contains("latitude=50.10") && u.contains("longitude=11.00") && !u.contains("50.123"), "Position auf 0,05° gerundet: " + u.substring(0, 80));
        check(u.startsWith("https://api.open-meteo.com/"), "nur HTTPS zu Open-Meteo");
        // Faelligkeit
        long m = 60_000L;
        check(WeatherData.due(1000, 0, 50, 10, Double.NaN, Double.NaN, 0, 0), "nie abgerufen -> faellig");
        check(!WeatherData.due(5 * m, 1 * m, 50, 10, 50, 10, 1 * m, 0), "vor 4 min, gleiche Position -> nicht faellig");
        check(WeatherData.due(12 * m, 1 * m, 50, 10, 50, 10, 1 * m, 0), "aelter als 10 min -> faellig");
        check(WeatherData.due(4 * m, 1 * m, 50.2, 10, 50, 10, 1 * m, 0), "22 km gefahren, 3 min alt -> faellig");
        check(!WeatherData.due(2 * m, 1 * m, 50.2, 10, 50, 10, 1 * m, 0), "22 km gefahren, aber erst 1 min alt -> nicht faellig");
        check(!WeatherData.due(90_000, 0, 50, 10, Double.NaN, Double.NaN, 60_000, 60_000), "nach Fehler 1 min Pause");
        check(WeatherData.nextRetry(0) == m && WeatherData.nextRetry(m) == 2 * m && WeatherData.nextRetry(8 * m) == 10 * m, "Rueckzug 1, 2, ... 10 min");
        // Zeilen fuer den Renderer
        String[] l = WeatherData.lines(w, 3 * m, "Schneefall");
        check(l.length == 10 && l[0].equals("73") && l[2].equals("0.56") && l[6].equals("1") && l[8].equals("3") && l[9].equals("Schneefall"), "Zeilen setLines 4");
        check(WeatherData.lines(null, 0, "aus")[0].isEmpty() && WeatherData.lines(null, 0, "aus")[9].equals("aus"), "ohne Wetter: leerer Code, Status");
        check(w.summary(2 * m).equals("Schneefall · -1,4 °C") && w.summary(20 * m).endsWith("vor 20 min"), "Kurztext: " + w.summary(2 * m));
        System.out.println(fails == 0 ? "WeatherTest OK — " + checks + " checks" : fails + " Fehler");
        if (fails != 0) System.exit(1);
    }
}
