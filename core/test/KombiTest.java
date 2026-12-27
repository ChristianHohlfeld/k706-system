package local.k706.guard;

/** v2.8 Host-Test: Elektronik-aus-Platzhalter, Kombi-Dimmer-Kennlinie, Beifahrer-Zuordnung, Zahlformat Fahrtenbuch. */
public class KombiTest {
    static int fails;
    static void check(boolean ok, String what) { System.out.println((ok ? "  ok   " : "  FAIL ") + what); if (!ok) fails++; }

    public static void main(String[] a) {
        // C: Platzhalter (Foto 18:42, Rohdaten 41/02 "...fe0c...00")
        check(Kombi.placeholder((short) 0xFE0C), "0xFE0C (-50,0 °C) ist Platzhalter");
        check(!Kombi.placeholder((short) -205) && !Kombi.placeholder((short) 85) && !Kombi.placeholder((short) -400), "-20,5 / 8,5 / -40,0 °C sind Messwerte");
        // D: Dimmer
        check(Kombi.dimToBrightness(0) == -1 && Kombi.dimToBrightness(-1) == -1 && Kombi.dimToBrightness(300) == -1, "0/ungueltig -> keine Dimmung");
        int lo = Kombi.dimToBrightness(0x4c), mid = Kombi.dimToBrightness(0x75), hi = Kombi.dimToBrightness(0xfd);
        check(lo >= 24 && lo < 40, "0x4c (Grundstellung) -> " + lo + " (gedimmt, nicht schwarz)");
        check(mid > lo && mid < hi, "0x75 -> " + mid + " (zwischen)");
        check(hi == 255, "0xfd (voll) -> " + hi);
        int prev = -1; boolean mono = true;
        for (int r = 1; r <= 255; r++) { int v = Kombi.dimToBrightness(r); if (v < prev || v < 24 || v > 255) mono = false; prev = v; }
        check(mono, "Kennlinie monoton, 24..255");
        check(Kombi.dimWanted(true, 0x75, 1) && !Kombi.dimWanted(true, 0x75, -1), "v2.11: nur Licht bestaetigt an fuehrt, unbekannt nicht");
        check(!Kombi.dimWanted(true, 0x75, 0) && !Kombi.dimWanted(false, 0x75, 1) && !Kombi.dimWanted(true, 0, 1) && !Kombi.dimWanted(true, -1, 1),
              "Licht aus / Schalter aus / kein Wert -> Android-Helligkeit unberuehrt");
        check(Kombi.rampStep(-1, 200, 40) == 200 && Kombi.rampStep(100, 200, 40) == 140 && Kombi.rampStep(190, 200, 40) == 200 && Kombi.rampStep(200, 100, 40) == 160,
              "Rampe in Schritten");
        // B: Beifahrer
        int[] m = Kombi.passengerMap("gurt=2:80,sitz=3:0x40!");
        check(m[0] == (2 << 16 | 0x80) && m[1] == (3 << 16 | 0x100 | 0x40), "Zuordnung gelesen: " + Integer.toHexString(m[0]) + "/" + Integer.toHexString(m[1]));
        check(Kombi.passengerMap(null)[0] == 0 && Kombi.passengerMap("gurt=7:80")[0] == 0 && Kombi.passengerMap("gurt=2:zz")[0] == 0
              && Kombi.passengerMap("quatsch")[1] == 0, "ungueltige Zuordnung -> keine");
        check(Kombi.mapped(m[0], 0x80) == 1 && Kombi.mapped(m[0], 0x00) == 0 && Kombi.mapped(m[0], -1) == -1 && Kombi.mapped(0, 0xff) == -1, "Gurt-Bit");
        check(Kombi.mapped(m[1], 0x40) == 0 && Kombi.mapped(m[1], 0x00) == 1, "invertiertes Sitz-Bit");
        // v2.11 (Gegencheck 05): Warnung nur bei Gurt offen UND Sitz nachweislich besetzt; -1 (unbekannt) warnt nicht
        check(Kombi.passengerWarn(1, 1) && !Kombi.passengerWarn(1, -1) && !Kombi.passengerWarn(1, 0) && !Kombi.passengerWarn(0, 1)
              && !Kombi.passengerWarn(-1, -1), "Beifahrerwarnung nur pb == 1 && ps == 1");
        int extra = 0x0011a040;   // 41/01 Datenbytes 2..5 = 00 11 a0 40
        check(Kombi.byteOf(extra, 2) == 0x00 && Kombi.byteOf(extra, 3) == 0x11 && Kombi.byteOf(extra, 4) == 0xa0 && Kombi.byteOf(extra, 5) == 0x40
              && Kombi.byteOf(0x80000000, 2) == 0x80 && Kombi.byteOf(extra, 6) == -1, "Byte 2..5 aus body1Extra (auch negativ)");
        // A: Zahlformat
        check(Kombi.num(new StringBuilder(), 108.234f, 2).toString().equals("108.23") && Kombi.num(new StringBuilder(), -0.04f, 1).toString().equals("0.0")
              && Kombi.num(new StringBuilder(), -20.5f, 1).toString().equals("-20.5") && Kombi.num(new StringBuilder(), 3420f, 0).toString().equals("3420")
              && Kombi.num(new StringBuilder(), Float.NaN, 1).toString().isEmpty() && Kombi.num(new StringBuilder(), 0.05f, 2).toString().equals("0.05"),
              "Zahlformat (Punkt, ohne Locale, NaN leer)");
        System.out.println(fails == 0 ? "KombiTest OK" : fails + " Fehler");
        if (fails != 0) System.exit(1);
    }
}
