package local.k706.guard;

/** 2.22.9: Drehmoment in den Einstellungen steht ruhig, folgt aber echten Aenderungen. */
public class TorqueTextTest {
    static int checks, fails;
    static void ok(boolean c, String what) { checks++; if (!c) fails++; System.out.println((c ? "  ok   " : "  FAIL ") + what); }
    static int nm(String s) { return Integer.parseInt(s.substring(0, s.indexOf(' '))); }

    public static void main(String[] a) {
        TorqueText t = new TorqueText(); java.util.Random r = new java.util.Random(5);
        long now = 1000; String alt = t.text(true, 80, 20, "", now); int wechsel = 0, max = 0; long letzter = now, kuerzest = Long.MAX_VALUE;
        for (int i = 0; i < 1200; i++) {                                    // 60 s, 20 Abfragen je Sekunde, Messwerte springen um +-40 Nm
            now += 50; String s = t.text(true, 80 + (r.nextFloat() - .5f) * 80, 20 + (r.nextFloat() - .5f) * 20, "", now);
            if (!s.equals(alt)) { wechsel++; kuerzest = Math.min(kuerzest, now - letzter); letzter = now; alt = s; }
            max = Math.max(max, Math.abs(nm(s) - 80));
        }
        ok(max <= 10, "springende Werte: Anzeige bleibt bei 80 Nm (hoechstens " + max + " daneben)");
        ok(kuerzest >= TorqueText.WECHSEL_MS, "Zeile wechselt nie oefter als alle 2 s (" + wechsel + " Wechsel in 60 s)");
        for (int i = 0; i < 240; i++) { now += 50; alt = t.text(true, 150, 45, "", now); }
        ok(nm(alt) >= 145 && nm(alt) <= 150 && alt.endsWith(" kW"), "echte Aenderung kommt an: " + alt);
        ok(t.text(false, Float.NaN, Float.NaN, "unter 10 km/h", now += 50).equals("— (unter 10 km/h)"), "ohne gueltigen Wert sofort Strich und Grund");
        ok(t.text(false, Float.NaN, Float.NaN, "Schalten/Kupplung", now += 50).equals("— (unter 10 km/h)"), "der Grund flackert nicht");
        ok(nm(t.text(true, 60, 10, "", now += 50)) == 60, "neuer Wert beginnt ohne den alten Mittelwert");
        System.out.println(fails == 0 ? "TorqueTextTest OK — " + checks + " checks" : "TorqueTextTest FEHLER: " + fails);
        if (fails != 0) System.exit(1);
    }
}
