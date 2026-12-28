package local.k706.guard;

import java.math.BigDecimal;
import java.math.RoundingMode;
import java.util.Calendar;
import java.util.Locale;
import java.util.TimeZone;

/**
 * v2.15 Fahrtenbuch-Ansicht: deutsche Anzeigeformate (reine Java-Logik, Host-Test TripReaderTest/FuelCalcTest).
 * Dezimalkomma, Tausenderpunkt, "—" fuer fehlende Werte, Ortszeit der Geraetezeitzone. Keine Locale-Abhaengigkeit des
 * Geraets (Android liefert je nach Systemsprache andere Trennzeichen).
 */
final class TripFmt {
    static final String NONE = "—";
    /** U+2013 zwischen Uhrzeiten, U+2212 als Minuszeichen. */
    static final String DASH = " – ", MINUS = "−";

    private TripFmt() {}

    /** Zahl mit dec Nachkommastellen, kaufmaennisch gerundet, Tausenderpunkt. NaN -> "—". */
    static String num(double v, int dec) {
        if (Double.isNaN(v) || Double.isInfinite(v)) return NONE;
        BigDecimal b = new BigDecimal(Double.toString(v)).setScale(dec, RoundingMode.HALF_UP);
        return dec(b, dec);
    }

    /** BigDecimal mit festen Nachkommastellen (HALF_UP). */
    static String dec(BigDecimal v, int dec) {
        BigDecimal b = v.setScale(dec, RoundingMode.HALF_UP);
        boolean neg = b.signum() < 0;
        String s = b.abs().toPlainString();
        int dot = s.indexOf('.');
        String ip = dot < 0 ? s : s.substring(0, dot), fp = dot < 0 ? "" : s.substring(dot + 1);
        StringBuilder o = new StringBuilder();
        if (neg) o.append(MINUS);
        int lead = ip.length() % 3;
        for (int i = 0; i < ip.length(); i++) {
            if (i > 0 && (i - lead) % 3 == 0) o.append('.');
            o.append(ip.charAt(i));
        }
        if (dec > 0) o.append(',').append(fp);
        return o.toString();
    }

    static String unit(double v, int dec, String unit) {
        String n = num(v, dec);
        return n.equals(NONE) ? NONE : n + " " + unit;
    }

    /** Cent-Betrag als "3,84 €"; negativ = fehlt. */
    static String eur(long cents) {
        if (cents < 0) return NONE;
        return dec(BigDecimal.valueOf(cents, 2), 2) + " €";
    }

    /** µL als Liter mit dec Stellen. */
    static String liters(long ul, int dec) {
        if (ul < 0) return NONE;
        return dec(BigDecimal.valueOf(ul, 6), dec) + " L";
    }

    /** µEUR/L als "1,789 €/L". */
    static String perLiter(long micro) {
        if (micro <= 0) return NONE;
        return dec(BigDecimal.valueOf(micro, 6), 3) + " €/L";
    }

    /** Strecke in km: Kilometerstand ganzzahlig, sonst unter 100 km eine Nachkommastelle. */
    static String km(double km, boolean whole) {
        if (Double.isNaN(km) || km < 0) return NONE;
        return num(km, whole || km >= 100 ? 0 : 1) + " km";
    }

    /** Dauer: "45 s", "37 min", "1 h 05 min". */
    static String dur(long ms) {
        if (ms < 0) return NONE;
        long s = (ms + 500) / 1000;
        if (s < 60) return s + " s";
        long m = (ms + 30_000) / 60_000;
        if (m < 60) return m + " min";
        return (m / 60) + " h " + two(m % 60) + " min";
    }

    /** Relativzeit ab Fahrtbeginn: "+03:40", "+1:02:03". */
    static String rel(long ms) {
        if (ms < 0) ms = 0;
        long s = ms / 1000, h = s / 3600, m = (s / 60) % 60, x = s % 60;
        return "+" + (h > 0 ? h + ":" + two(m) : two(m)) + ":" + two(x);
    }

    /** Achsenbeschriftung ohne Vorzeichen: "00:00", "37:00", "1:02:03". */
    static String axis(long ms) { return rel(ms).substring(1); }

    /** Zeitspanne in Sekunden mit einer Nachkommastelle ("0,8 s"). */
    static String secs(long ms) { return num(ms / 1000.0, 1) + " s"; }

    static String two(long v) { return v < 10 ? "0" + v : Long.toString(v); }

    // ------------------------------------------------------------------ Uhrzeit (Ortszeit)
    private static Calendar cal(long wall) {
        Calendar c = Calendar.getInstance(TimeZone.getDefault(), Locale.ROOT);
        c.setTimeInMillis(wall);
        return c;
    }

    static String date(long wall) {
        if (wall <= 0) return NONE;
        Calendar c = cal(wall);
        return two(c.get(Calendar.DAY_OF_MONTH)) + "." + two(c.get(Calendar.MONTH) + 1) + "." + c.get(Calendar.YEAR);
    }

    static String clock(long wall) {
        if (wall <= 0) return NONE;
        Calendar c = cal(wall);
        return two(c.get(Calendar.HOUR_OF_DAY)) + ":" + two(c.get(Calendar.MINUTE));
    }

    static String clockS(long wall) {
        if (wall <= 0) return NONE;
        Calendar c = cal(wall);
        return clock(wall) + ":" + two(c.get(Calendar.SECOND));
    }

    /** Kurzname der Zeitzone zum Zeitpunkt (z. B. "MEZ", "MESZ"). */
    static String zone(long wall) {
        TimeZone z = TimeZone.getDefault();
        return z.getDisplayName(z.inDaylightTime(new java.util.Date(wall)), TimeZone.SHORT, Locale.GERMANY);
    }

    /** Kalendertage zwischen zwei Zeitpunkten in Ortszeit (0 = gleicher Tag). */
    static int days(long a, long b) {
        if (a <= 0 || b <= 0 || b < a) return 0;
        Calendar x = cal(a), y = cal(b);
        int d = 0;
        x.set(Calendar.HOUR_OF_DAY, 12); x.set(Calendar.MINUTE, 0); x.set(Calendar.SECOND, 0); x.set(Calendar.MILLISECOND, 0);
        y.set(Calendar.HOUR_OF_DAY, 12); y.set(Calendar.MINUTE, 0); y.set(Calendar.SECOND, 0); y.set(Calendar.MILLISECOND, 0);
        while (x.before(y) && d < 400) { x.add(Calendar.DAY_OF_MONTH, 1); d++; }
        return d;
    }

    /** "16:12 – 16:49", ueber Mitternacht "23:50 – 00:20 +1"; end <= 0 -> "16:12 – jetzt" bei laufend. */
    static String span(long start, long end, boolean running) {
        if (start <= 0) return NONE;
        if (running) return clock(start) + DASH + "jetzt";
        if (end <= 0 || end < start) return clock(start) + DASH + NONE;
        int d = days(start, end);
        return clock(start) + DASH + clock(end) + (d > 0 ? " +" + d : "");
    }

    /** Koordinate mit fuenf Nachkommastellen und Himmelsrichtung (nur Anzeige auf dem Geraet, nie im Log). */
    static String pos(double lat, double lon) {
        return num(Math.abs(lat), 5) + "° " + (lat < 0 ? "S" : "N") + ", " + num(Math.abs(lon), 5) + "° " + (lon < 0 ? "W" : "O");
    }

    /** Feldinhalt fuer das Tab-Protokoll: keine Tabs/Zeilenumbrueche. */
    static String f(String s) {
        if (s == null) return "";
        if (s.indexOf('\t') < 0 && s.indexOf('\n') < 0 && s.indexOf('\r') < 0) return s;
        return s.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ');
    }

    /** Anzeigeform der ASCII-Umschreibungen aus dem Rekorder (Zuendung -> Zündung …), nur bekannte Woerter. */
    static String text(String s) {
        if (s == null) return "";
        return s.replace("Zuendung", "Zündung").replace("Luecke", "Lücke").replace("Pruefsumme", "Prüfsumme")
                .replace("laeuft", "läuft").replace("fuer", "für");
    }

    static String bytes(long b) {
        if (b < 0) return NONE;
        if (b < 1024) return b + " B";
        if (b < 1024 * 1024) return num(b / 1024.0, b < 10 * 1024 ? 1 : 0) + " KB";
        return num(b / 1048576.0, 1) + " MB";
    }
}
