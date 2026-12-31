package local.k706.guard;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/**
 * 2.22 Letzter bekannter Standort ueber Neustarts hinweg: Karte und 3D-Fenster zeigen ab dem Start den Ort, an dem das
 * Auto zuletzt stand, statt eines leeren Fensters. Genau EIN Standort (Breite, Laenge, letzter Fahrkurs) in einer privaten
 * Datei im nicht gesicherten App-Speicher; sie wird ueberschrieben, nie angehaengt, nie exportiert, nie protokolliert und
 * geht an keinen Dienst. Fahrtenbuch, Tempolimit und Spritkosten nutzen sie nicht.
 * Rechnung und Format sind ohne Android pruefbar (core/test/StandortMerkerTest.java).
 */
final class StandortMerker {
    static final String DATEI = "standort-letzter.txt";
    /** Schreiben: in der Fahrt hoechstens alle 20 s und erst ab 30 m Weg; im Stand (unter 3 km/h) schon ab 8 m, hoechstens alle 5 s. */
    static final long FAHRT_MS = 20_000, STAND_MS = 5_000;
    static final double FAHRT_M = 30, STAND_M = 8;

    static final class Ort {
        final double lat, lon; final float kurs;   // kurs < 0 = unbekannt
        Ort(double lat, double lon, float kurs) { this.lat = lat; this.lon = lon; this.kurs = kurs; }
    }

    private StandortMerker() {}

    static boolean gueltig(double lat, double lon) {
        return !Double.isNaN(lat) && !Double.isNaN(lon) && Math.abs(lat) <= 90 && Math.abs(lon) <= 180 && !(lat == 0 && lon == 0);
    }

    /** Abstand in m (kleine Entfernungen, ebene Naeherung). */
    static double abstand(double lat1, double lon1, double lat2, double lon2) {
        double dy = (lat2 - lat1) * 111_195.0, dx = (lon2 - lon1) * 111_195.0 * Math.cos(Math.toRadians((lat1 + lat2) / 2));
        return Math.hypot(dx, dy);
    }

    /** Jetzt schreiben? letzter = zuletzt geschriebener Ort (null = noch keiner), seit = ms seit dem letzten Schreiben. */
    static boolean schreiben(Ort letzter, double lat, double lon, float kmh, long seit) {
        if (!gueltig(lat, lon)) return false;
        if (letzter == null) return true;
        double d = abstand(letzter.lat, letzter.lon, lat, lon);
        boolean stand = kmh >= 0 && kmh < 3;
        return stand ? d >= STAND_M && seit >= STAND_MS : d >= FAHRT_M && seit >= FAHRT_MS;
    }

    static String text(Ort o) { return String.format(Locale.ROOT, "1;%.6f;%.6f;%.1f", o.lat, o.lon, o.kurs); }

    /** null bei fremdem, beschaedigtem oder unmoeglichem Inhalt. */
    static Ort lesen(String s) {
        if (s == null) return null;
        String[] p = s.trim().split(";");
        if (p.length != 4 || !"1".equals(p[0])) return null;
        try {
            double lat = Double.parseDouble(p[1]), lon = Double.parseDouble(p[2]); float kurs = Float.parseFloat(p[3]);
            if (!gueltig(lat, lon)) return null;
            return new Ort(lat, lon, kurs >= 0 && kurs <= 360 ? kurs : -1);
        } catch (NumberFormatException e) { return null; }
    }

    // ---- Datei (privat, atomar ersetzt)
    static Ort laden(File ordner) {
        File f = new File(ordner, DATEI);
        if (!f.isFile() || f.length() > 128) return null;
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] b = new byte[128]; int n = in.read(b);
            return n <= 0 ? null : lesen(new String(b, 0, n, StandardCharsets.US_ASCII));
        } catch (Exception e) { return null; }
    }

    static boolean speichern(File ordner, Ort o) {
        File tmp = new File(ordner, DATEI + ".tmp"), f = new File(ordner, DATEI);
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(text(o).getBytes(StandardCharsets.US_ASCII)); out.getFD().sync();
        } catch (Exception e) { tmp.delete(); return false; }
        return tmp.renameTo(f);
    }
}
