package local.k706.guard;

import java.io.File;
import java.nio.file.Files;

/** 2.22: letzter bekannter Standort ueber Neustarts (Format, Schreibregel, Datei). Erfundene Koordinaten ohne Ortsbezug. */
public class StandortMerkerTest {
    static int fails = 0;
    static void check(boolean ok, String name) { if (!ok) { fails++; System.out.println("  FAIL " + name); } else System.out.println("  ok   " + name); }

    public static void main(String[] a) throws Exception {
        double la = 10.5, lo = 20.25;
        StandortMerker.Ort o = new StandortMerker.Ort(la, lo, 271.5f);
        String s = StandortMerker.text(o);
        StandortMerker.Ort r = StandortMerker.lesen(s);
        check(r != null && Math.abs(r.lat - la) < 1e-6 && Math.abs(r.lon - lo) < 1e-6 && Math.abs(r.kurs - 271.5f) < 0.06f, "Format hin und zurueck");
        check(StandortMerker.lesen("1;10.5;20.25;-1.0").kurs < 0, "ohne Kurs bleibt der Kurs unbekannt");
        check(StandortMerker.lesen(null) == null && StandortMerker.lesen("") == null && StandortMerker.lesen("2;1;1;1") == null
                && StandortMerker.lesen("1;abc;1;1") == null && StandortMerker.lesen("1;95;1;1") == null && StandortMerker.lesen("1;0;0;0") == null
                && StandortMerker.lesen("1;NaN;1;1") == null && StandortMerker.lesen("1;1;1") == null, "fremder oder unmoeglicher Inhalt wird verworfen");
        // Schreibregel
        check(StandortMerker.schreiben(null, la, lo, 50, 0), "erster Standort wird sofort gemerkt");
        check(!StandortMerker.schreiben(o, la + 0.0001, lo, 50, 60_000), "Fahrt: unter 30 m kein Schreiben");
        check(!StandortMerker.schreiben(o, la + 0.001, lo, 50, 19_000), "Fahrt: nicht oefter als alle 20 s");
        check(StandortMerker.schreiben(o, la + 0.001, lo, 50, 20_000), "Fahrt: ab 30 m und 20 s");
        check(!StandortMerker.schreiben(o, la + 0.00005, lo, 0, 60_000), "Stand: GPS-Zittern unter 8 m schreibt nicht");
        check(StandortMerker.schreiben(o, la + 0.0001, lo, 1, 5_000), "Stand: Parkposition ab 8 m nach 5 s");
        check(!StandortMerker.schreiben(o, Double.NaN, lo, 0, 60_000) && !StandortMerker.schreiben(o, 0, 0, 0, 60_000), "ungueltiger Standort wird nie gemerkt");
        check(Math.abs(StandortMerker.abstand(la, lo, la + 0.001, lo) - 111.2) < 0.3, "Abstand Nord-Sued");
        // Datei: ein Standort, ueberschrieben, keine Reste
        File dir = Files.createTempDirectory("k706-ort").toFile();
        try {
            check(StandortMerker.laden(dir) == null, "ohne Datei kein Standort");
            check(StandortMerker.speichern(dir, o) && StandortMerker.speichern(dir, new StandortMerker.Ort(la + 1, lo, -1)), "speichern");
            StandortMerker.Ort l = StandortMerker.laden(dir);
            check(l != null && Math.abs(l.lat - (la + 1)) < 1e-6 && l.kurs < 0, "der juengste Standort ersetzt den alten");
            String[] files = dir.list();
            check(files != null && files.length == 1 && files[0].equals(StandortMerker.DATEI) && new File(dir, files[0]).length() < 64, "genau eine kleine Datei, kein Verlauf");
            Files.write(new File(dir, StandortMerker.DATEI).toPath(), new byte[500]);
            check(StandortMerker.laden(dir) == null, "zu grosse Datei wird verworfen");
        } finally { File[] fs = dir.listFiles(); if (fs != null) for (File f : fs) f.delete(); dir.delete(); }
        if (fails > 0) { System.out.println(fails + " Fehler"); System.exit(1); }
        System.out.println("StandortMerkerTest OK");
    }
}
