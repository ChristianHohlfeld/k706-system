package local.k706.guard;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/** 2.22.2 Host-Test: NMEA-Saetze des Handys (erfundene Orte), Pruefsumme, Genauigkeit, Messzeit, echter TCP-Strom. */
public class NmeaTest {
    static int fails;
    static void check(boolean ok, String what) { System.out.println((ok ? "  ok   " : "  FAIL ") + what); if (!ok) fails++; }
    static String mit(String s) { int x = 0; for (char c : s.toCharArray()) x ^= c; return String.format("$%s*%02X", s, x); }
    static String rmc(String zeit, String rest) { return mit("GPRMC," + zeit + ",A,0130.000,N,00215.000,E," + rest); }

    public static void main(String[] a) throws Exception {
        Nmea n = new Nmea();
        Nmea.Ort o = n.satz(rmc("120000.50", "27.0,123.4,020127,,,A"));
        check(o != null && Math.abs(o.lat - 1.5) < 1e-9 && Math.abs(o.lon - 2.25) < 1e-9, "RMC: Ort");
        check(o != null && Math.abs(o.kmh - 50.004) < .01 && Math.abs(o.kurs - 123.4) < .01 && o.acc == -1, "RMC: Tempo in km/h, Kurs, Genauigkeit unbekannt");
        check(o != null && o.utc == java.time.Instant.parse("2027-01-02T12:00:00.500Z").toEpochMilli(), "RMC: Zeit");
        check(Nmea.zeit("235959", "290228") == java.time.Instant.parse("2028-02-29T23:59:59Z").toEpochMilli() && Nmea.zeit("000000", "010327") == java.time.Instant.parse("2027-03-01T00:00:00Z").toEpochMilli(), "Zeit: Schalttag und Monatswechsel");
        o = n.satz(mit("GNRMC,120001,A,0130.000,S,00215.000,W,,,020127,,,A"));
        check(o != null && o.lat == -1.5 && o.lon == -2.25 && o.kmh == -1 && o.kurs == -1, "RMC: Sued und West, im Stand ohne Tempo und Kurs");
        check(n.satz(mit("GPGGA,120002,0130.000,N,00215.000,E,1,08,1.5,100.0,M,,M,,")) == null, "GGA allein ist kein Standort");
        o = n.satz(rmc("120002", "0,,020127,,,A")); check(o != null && o.acc == 6, "GGA: Genauigkeit aus HDOP");
        n.satz(mit("GPGST,120003,1,1,1,0,3,4,5")); n.satz(mit("GPGGA,120003,0130.000,N,00215.000,E,1,08,9.9,100.0,M,,M,,"));
        o = n.satz(rmc("120003", "0,,020127,,,A")); check(o != null && o.acc == 5, "GST: gemessene Genauigkeit gilt vor HDOP");
        n.satz(mit("GPGGA,120004,,,,,0,00,,,M,,M,,")); check(n.satz(rmc("120004", "0,,020127,,,A")) == null, "GGA ohne Fix: kein Standort");
        n = new Nmea();
        check(n.satz(mit("GPRMC,120000,V,0130.000,N,00215.000,E,0,0,020127,,,N")) == null, "RMC ohne gueltigen Fix");
        String gut = rmc("120000", "27.0,123.4,020127,,,A");
        check(n.satz(gut.replace("0130", "0131")) == null, "falsche Pruefsumme");
        for (String s : new String[]{null, "", "$", "*00", "$GPRMC*", "HTTP/1.1 200 OK", "$GPRMC,1*ZZ", mit("GPRMC"), mit("GPRMC,,A,,,,,,,,"), mit("GPRMC,1200xx,A,0130.000,N,00215.000,E,0,0,020127"), mit("GPRMC,120000,A,0199.000,N,00215.000,E,0,0,020127"), mit("GPRMC,120000,A,9930.000,N,00215.000,E,0,0,020127"), mit("GPRMC,120000,A,0000.000,N,00000.000,E,0,0,020127")})
            check(n.satz(s) == null, "unbrauchbar: " + s);
        // Messzeit: Zustellung schwankt, die Messzeit nicht
        Nmea.Uhr u = new Nmea.Uhr(); java.util.Random z = new java.util.Random(1); long utc = 1_700_000_000_000L, start = 50_000, groesst = 0;
        for (int i = 0; i < 300; i++) { long an = start + i * 1000L + 40 + (i % 7 == 0 ? 0 : z.nextInt(600)), at = u.messzeit(utc + i * 1000L, an); if (i >= 7) groesst = Math.max(groesst, Math.abs(at - (start + i * 1000L + 40))); }
        check(groesst == 0, "Messzeit: 0 bis 600 ms Verzug aendern sie nicht (" + groesst + " ms)");
        long at = u.messzeit(utc + 300_000 - 3_600_000, start + 300_000); check(at == start + 300_000, "Messzeit: Uhr des Handys um eine Stunde zurueck gestellt");
        at = u.messzeit(utc + 301_000 + 7_200_000, start + 301_000); check(at == start + 301_000, "Messzeit: Uhr des Handys vorgestellt");
        // echter Strom mit zerteilten Paketen, CRLF und fremden Saetzen
        try (ServerSocket ss = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1"))) {
            Thread t = new Thread(() -> { try (Socket s = ss.accept()) { byte[] b = ("halber Satz*00\r\n" + mit("GPGSV,1,1,00") + "\r\n" + gut + "\r\n" + rmc("120001", "27.0,124.0,020127,,,A") + "\r\n").getBytes(StandardCharsets.US_ASCII); for (int i = 0; i < b.length; i += 7) { s.getOutputStream().write(b, i, Math.min(7, b.length - i)); s.getOutputStream().flush(); } } catch (IOException e) { throw new RuntimeException(e); } }); t.start();
            try (Socket s = new Socket(ss.getInetAddress(), ss.getLocalPort())) { s.setSoTimeout(5000); InputStream in = s.getInputStream(); Nmea m = new Nmea(); Nmea.Ort p = m.naechster(in, 5000), q = m.naechster(in, 5000); check(p != null && q != null && q.utc - p.utc == 1000 && q.kurs == 124f && m.naechster(in, 5000) == null, "TCP-Strom: zwei Standorte, dann Ende"); } t.join(); }
        boolean ab = false; try { new Nmea().naechster(new InputStream() { @Override public int read() { return 'x'; } }, 50); } catch (IOException e) { ab = true; } check(ab, "endloser fremder Strom bricht ab");
        check(new Nmea().naechster(new ByteArrayInputStream(new byte[5000]), 1000) == null, "Nullbytes: kein Standort");
        if (fails > 0) { System.out.println(fails + " Fehler"); System.exit(1); }
        System.out.println("OK NmeaTest");
    }
}
