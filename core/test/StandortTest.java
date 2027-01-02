package local.k706.guard;

/**
 * 2.21.1 Host-Test (Chris, 31.12.2026, in der Fahrt: "Warum sagt ihr mir kein GPS?"): Standortquelle. GPS-Empfaenger zuerst,
 * andere Quellen nur als Rueckfall, Neuanmeldung auch ohne gemeldete Satelliten, Messzeit nie in der Zukunft.
 */
public class StandortTest {
    static int fails;
    static void check(boolean ok, String what) { System.out.println((ok ? "  ok   " : "  FAIL ") + what); if (!ok) fails++; }

    public static void main(String[] a) {
        // Fehlerfall bis 2.21.0: Auftrag vor dem ersten Satellitenbild entfernt (Start, Update, Aufwachen) -> satsUsed bleibt 0
        // -> der Watchdog meldete nie neu an (Bedingung "satsUsed < 4 -> nichts tun") -> die ganze Fahrt kein Fix.
        check(Standort.neuAnmelden(false, 0, 100_000, 0), "ohne Fix und ohne gemeldete Satelliten wird neu angemeldet (bis 2.21.0: nie)");
        check(!Standort.neuAnmelden(false, 0, 100_000, 80_000) && Standort.neuAnmelden(false, 0, 110_000, 80_000), "ohne Satelliten alle 30 s");
        check(!Standort.neuAnmelden(false, 7, 100_000, 90_000) && Standort.neuAnmelden(false, 7, 105_000, 90_000), "mit Satelliten alle 15 s (wie bisher)");
        check(!Standort.neuAnmelden(true, 0, 100_000, 0) && !Standort.neuAnmelden(true, 9, 100_000, 0), "mit frischem Fix keine Neuanmeldung");
        check(Standort.erstAbmelden(4, 1) && Standort.erstAbmelden(9, 3), "mit Satelliten vorher abmelden (wie bisher)");
        check(!Standort.erstAbmelden(0, 1) && !Standort.erstAbmelden(3, 2) && !Standort.erstAbmelden(0, 3) && Standort.erstAbmelden(0, 4) && !Standort.erstAbmelden(0, 5) && Standort.erstAbmelden(0, 8),
              "ohne Satelliten bleibt der Auftrag bestehen (Suche laeuft weiter), nur jede vierte Neuanmeldung meldet vorher ab");
        // Rueckfall: andere Quelle nur ohne frischen GPS-Fix
        check(Standort.rueckfall(50_000, 0), "noch nie ein GPS-Fix: andere Quelle zaehlt");
        check(!Standort.rueckfall(50_000, 49_000) && !Standort.rueckfall(50_000, 40_000), "GPS-Fix bis 10 s alt: andere Quelle zaehlt nicht");
        check(Standort.rueckfall(50_001, 40_000), "GPS schweigt ueber 10 s: andere Quelle zaehlt");
        // Messzeit
        check(Standort.zeit(12_345_000_000L, 20_000) == 12_345, "Messzeit aus Nanosekunden");
        check(Standort.zeit(0, 20_000) == 20_000 && Standort.zeit(-5, 20_000) == 20_000, "ohne Messzeit gilt die Empfangszeit");
        check(Standort.zeit(99_000_000_000L, 20_000) == 20_000, "Messzeit in der Zukunft wird auf die Empfangszeit begrenzt (sonst verwirft die Einmal-Regel alle Fixe danach)");
        // Zuletzt bekannter Standort: GPS vor anderen Quellen, sonst der juengere
        check(Standort.besser(1_000, true, 500_000, false), "GPS-Standort schlaegt einen bis 10 min juengeren Netz-Standort");
        check(!Standort.besser(1_000, true, 700_000, false) && Standort.besser(700_000, false, 1_000, true), "ein ueber 10 min juengerer Standort einer anderen Quelle gewinnt");
        check(Standort.besser(2_000, true, 1_000, true) && !Standort.besser(1_000, false, 2_000, false) && !Standort.besser(1_000, true, 1_000, true), "gleiche Quelle: der juengere");
        // 2.22.3: Radio und Handy zugleich (erfundene Orte um 1 Grad / 1 Grad)
        { Standort.Wahl w = new Standort.Wahl(); boolean r = true, h = true;
          for (long t = 1_000_000; t < 1_030_000; t += 1000) { r &= w.radio(t, 1, 1, 5, t); h &= w.handy(t + 400, 1.0001, 1, 5, t + 450); }
          check(r && h, "Wahl: gleich gut – beide zaehlen (bis 2.22.2 nur das Radio)");
          check(w.handyGilt(1_030_000) && !w.handyGilt(1_043_000) && w.radio(1_043_000, 1, 1, 5, 1_043_000), "Wahl: Handy stumm – das Radio zaehlt weiter");
          check(w.handy(1_053_000, 1.0001, 1, 5, 1_053_000), "Wahl: Radio stumm – das Handy zaehlt"); }
        { Standort.Wahl w = new Standort.Wahl(); int weg = 0; java.util.Random z = new java.util.Random(4);
          for (long t = 1_000_000; t < 1_120_000; t += 1000) { if (!w.radio(t, 1, 1, 4 + z.nextInt(8), t)) weg++; if (!w.handy(t + 400, 1.0001, 1, 4 + z.nextInt(8), t + 450)) weg++; }
          check(weg == 0, "Wahl: uebliche Schwankungen der Genauigkeit lassen keine Quelle weg (" + weg + ")"); }
        { Standort.Wahl w = new Standort.Wahl(); boolean h = false, r = true; for (long t = 1_000_000; t < 1_010_000; t += 1000) { r = w.radio(t, 1, 1, 30, t); h = w.handy(t + 100, 1, 1, 5, t + 100); }
          check(h && !r, "Wahl: Radio 30 m ungenau, Handy 5 m – nur das Handy zaehlt");
          check(!w.radio(1_010_000, 1, 1, 13, 1_010_000) && w.radio(1_011_000, 1, 1, 9, 1_011_000), "Wahl: das Radio zaehlt wieder, sobald es deutlich genauer ist");
          check(w.radio(1_020_000, 1, 1, 30, 1_020_000), "Wahl: schweigt das Handy, zaehlt auch das ungenaue Radio"); }
        { Standort.Wahl w = new Standort.Wahl(); w.radio(1_000_000, 1, 1, 5, 1_000_000);
          check(!w.handy(1_010_000, 1.1, 1, 3, 1_010_000), "Wahl: 11 km entfernt ist nicht dieses Auto");
          check(w.handy(1_010_000, 1.005, 1, 3, 1_010_000), "Wahl: 560 m in 10 s ohne Radio sind moeglich");
          check(new Standort.Wahl().handy(5_000, 1, 1, 5, 5_000), "Wahl: ohne jeden Radio-Standort zaehlt das Handy"); }
        if (fails > 0) { System.out.println(fails + " Fehler"); System.exit(1); }
        System.out.println("OK StandortTest");
    }
}
