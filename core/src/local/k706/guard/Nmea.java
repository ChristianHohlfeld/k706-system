package local.k706.guard;

/**
 * 2.22.2 NMEA-0183-Saetze eines GPS-Empfaengers (hier: Handy im WLAN) in Standorte umrechnen. Nur Saetze mit gueltiger
 * Pruefsumme; RMC liefert Ort, Tempo und Kurs, GGA und GST davor die Genauigkeit. Reine Rechnung (Test: core/test/NmeaTest.java).
 */
final class Nmea {
    static final class Ort {
        long utc; double lat, lon; float kmh = -1, kurs = -1, acc = -1;   // utc in ms; -1 = nicht gemeldet
    }
    /** Laengster Satz nach Norm 82 Zeichen; manche Sender sind etwas laenger. */
    static final int MAX = 160;
    /** Genauigkeit aus HDOP: uebliche Streuung eines freien Empfaengers je HDOP-Stufe in m. */
    static final float M_JE_HDOP = 4;

    private float acc = -1; private String accZeit = ""; private boolean ohneFix;

    /** Ein Satz ohne Zeilenende. Liefert den Standort, wenn der Satz einen vollstaendigen abschliesst, sonst null. */
    Ort satz(String s) {
        if (!gueltig(s)) return null;
        String[] f = s.substring(1, s.length() - 3).split(",", -1);
        if (f[0].length() != 5) return null;
        try {
            switch (f[0].substring(2)) {
                case "GGA":
                    if (f.length < 9) return null;
                    ohneFix = f[6].isEmpty() || "0".equals(f[6]);
                    if (!(accZeit.equals(f[1]) && acc >= 0)) { acc = f[8].isEmpty() ? -1 : Math.max(3, Float.parseFloat(f[8]) * M_JE_HDOP); accZeit = f[1]; }
                    return null;
                case "GST":
                    if (f.length < 8 || f[6].isEmpty() || f[7].isEmpty()) return null;
                    acc = Math.max(1, (float) Math.hypot(Float.parseFloat(f[6]), Float.parseFloat(f[7]))); accZeit = f[1];
                    return null;
                case "RMC": break;
                default: return null;
            }
            if (f.length < 10 || !"A".equals(f[2]) || ohneFix) return null;
            Ort o = new Ort();
            o.lat = grad(f[3], f[4], "N", "S"); o.lon = grad(f[5], f[6], "E", "W");
            if (Double.isNaN(o.lat) || Double.isNaN(o.lon) || Math.abs(o.lat) > 90 || Math.abs(o.lon) > 180 || (o.lat == 0 && o.lon == 0)) return null;
            o.utc = zeit(f[1], f[9]); if (o.utc < 0) return null;
            if (!f[7].isEmpty()) o.kmh = Float.parseFloat(f[7]) * 1.852f;
            if (!f[8].isEmpty()) o.kurs = Float.parseFloat(f[8]);
            if (!(o.kmh >= 0 && o.kmh < 500)) o.kmh = -1;
            if (!(o.kurs >= 0 && o.kurs <= 360)) o.kurs = -1;
            o.acc = acc; return o;
        } catch (NumberFormatException e) { return null; }
    }

    /** Naechster Standort aus dem Strom; null am Ende. Kommt geduldMs lang keiner (fremder Dienst), bricht es ab. */
    Ort naechster(java.io.InputStream in, long geduldMs) throws java.io.IOException {
        final long ab = System.nanoTime(); StringBuilder b = new StringBuilder(); boolean zuLang = false;
        for (int c; (c = in.read()) >= 0; ) {
            if (c != '\n' && c != '\r') { if (b.length() < MAX) b.append((char) c); else zuLang = true; }
            else { Ort o = zuLang ? null : satz(b.toString()); b.setLength(0); zuLang = false; if (o != null) return o; }
            if ((System.nanoTime() - ab) / 1_000_000L > geduldMs) throw new java.io.IOException("keine Standorte");
        }
        return null;
    }

    /** $…*XX mit passender Pruefsumme, nur druckbare Zeichen. */
    static boolean gueltig(String s) {
        int n = s == null ? 0 : s.length();
        if (n < 10 || n > MAX || s.charAt(0) != '$' || s.charAt(n - 3) != '*') return false;
        int x = 0; for (int i = 1; i < n - 3; i++) { char c = s.charAt(i); if (c < 32 || c > 126) return false; x ^= c; }
        int a = Character.digit(s.charAt(n - 2), 16), b = Character.digit(s.charAt(n - 1), 16);
        return a >= 0 && b >= 0 && x == a * 16 + b;
    }

    /** ddmm.mmmm oder dddmm.mmmm mit Himmelsrichtung -> Grad; NaN bei unmoeglicher Angabe. */
    private static double grad(String w, String r, String plus, String minus) {
        if (w.isEmpty() || !(r.equals(plus) || r.equals(minus))) return Double.NaN;
        double x = Double.parseDouble(w), g = Math.floor(x / 100), m = x - g * 100;
        if (!(x >= 0) || m >= 60) return Double.NaN;
        return (g + m / 60) * (r.equals(plus) ? 1 : -1);
    }

    /** hhmmss(.sss) und ttmmjj -> ms seit 1970 (UTC); -1 bei unmoeglicher Angabe. */
    static long zeit(String hms, String tmj) {
        if (hms.length() < 6 || tmj.length() != 6) return -1;
        int h = Integer.parseInt(hms.substring(0, 2)), mi = Integer.parseInt(hms.substring(2, 4)); double s = Double.parseDouble(hms.substring(4));
        int t = Integer.parseInt(tmj.substring(0, 2)), mo = Integer.parseInt(tmj.substring(2, 4)), j = 2000 + Integer.parseInt(tmj.substring(4));
        if (h > 23 || mi > 59 || !(s >= 0 && s < 61) || t < 1 || t > 31 || mo < 1 || mo > 12) return -1;
        int y = mo <= 2 ? j - 1 : j, m2 = mo <= 2 ? mo + 9 : mo - 3; long tage = 365L * y + y / 4 - y / 100 + y / 400 + (153L * m2 + 2) / 5 + t - 1 - 719468;
        return ((tage * 24 + h) * 60 + mi) * 60_000L + Math.round(s * 1000);
    }

    /**
     * Messzeit auf der Uhr des Radios: kleinster Abstand zwischen Empfang und Satellitenzeit der letzten ein bis zwei Minuten.
     * So zaehlt eine verspaetet zugestellte Meldung nicht als neuer Ort. Die Uhren brauchen dafuer nicht gleich zu gehen.
     */
    static final class Uhr {
        static final long FENSTER_MS = 60_000, HOECHSTENS_MS = 5_000;
        private long jetzt = Long.MAX_VALUE, davor = Long.MAX_VALUE, ab;
        long messzeit(long utc, long empfang) {
            long d = empfang - utc;
            if (empfang - ab > FENSTER_MS || empfang < ab) { davor = empfang - ab > 2 * FENSTER_MS || empfang < ab ? Long.MAX_VALUE : jetzt; jetzt = Long.MAX_VALUE; ab = empfang; }
            jetzt = Math.min(jetzt, d);
            long at = utc + Math.min(jetzt, davor);
            if (empfang - at > HOECHSTENS_MS) { jetzt = d; davor = Long.MAX_VALUE; ab = empfang; at = empfang; }   // Uhr des Handys gestellt
            return at;
        }
    }
}
