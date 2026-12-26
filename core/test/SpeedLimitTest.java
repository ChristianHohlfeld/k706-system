package local.k706.guard;

import android.content.Context;
import android.location.Location;
import android.os.SystemClock;
import java.io.*;
import java.nio.file.Files;

/**
 * Replay der Kartenzuordnung (SpeedLimit) auf einer synthetischen Strecke mit simulierter Uhr – keine Fahrt,
 * kein Geraet. Ost-West-Strasse bei 48,01 N: A (60) 11,003-11,010 E, direkt anschliessend B (120) bis 11,017 E,
 * Abzweig C (100) am gemeinsamen Knoten nach Nordost, nicht verbundene Parallelstrasse D (30) 15 m noerdlich von A.
 */
public final class SpeedLimitTest {
    static final double LAT = 48.01, M_PER_DEG_LON = 111_320 * Math.cos(Math.toRadians(LAT));
    private static int checks;
    private static void check(boolean ok, String name) {
        if (!ok) throw new AssertionError(name);
        checks++;
    }

    static void way(DataOutputStream o, int id, int fwd, int bwd, double[][] pts) throws IOException {
        o.writeInt(id); o.writeByte(fwd); o.writeByte(bwd); o.writeByte(0); o.writeShort(pts.length);
        for (double[] p : pts) { o.writeInt((int) Math.round(p[0] * 1e6)); o.writeInt((int) Math.round(p[1] * 1e6)); }
    }

    static Context index() throws IOException {
        File base = Files.createTempDirectory("k706osm").toFile();
        File tiles = new File(base, "osm/tiles"); tiles.mkdirs();
        try (Writer w = new FileWriter(new File(base, "osm/meta.txt"))) { w.write("quelle=OpenStreetMap\ndatenstand=test\n"); }
        int iy = (int) Math.floor(LAT / SpeedLimit.TILE), ix = (int) Math.floor(11.010 / SpeedLimit.TILE);
        double dLat15 = 15 / 110_540.0;
        try (DataOutputStream o = new DataOutputStream(new FileOutputStream(new File(tiles, iy + "_" + ix + ".bin")))) {
            o.writeInt(0x4B374F31); o.writeInt(4);
            way(o, 1, 60, 60, new double[][]{{LAT, 11.003}, {LAT, 11.010}});
            way(o, 2, 120, 120, new double[][]{{LAT, 11.010}, {LAT, 11.017}});
            way(o, 3, 100, 100, new double[][]{{LAT, 11.010}, {LAT + 0.003, 11.014}});
            way(o, 4, 30, 30, new double[][]{{LAT + dLat15, 11.003}, {LAT + dLat15, 11.009}});
        }
        return new Context(base);
    }

    static Context ctx;
    static long t = 100_000;
    static float kmh = 120;
    static long lastSpT; static float lastSpV = -1;

    /** 1 s Fahrt: CAN-Tempo mit 10 Hz (Strecke), danach ein GPS-Fix an Position lon. */
    static void drive(double lon, double latOff, float bearing, boolean fix) {
        for (int i = 0; i < 10; i++) {
            t += 100; SystemClock.now = t;
            SpeedLimit.onSpeed(lastSpT, lastSpV, t, kmh);
            lastSpT = t; lastSpV = kmh;
        }
        if (!fix) return;
        Location l = new Location("gps");
        l.lat = LAT + latOff; l.lon = lon; l.speed = kmh / 3.6f; l.bearing = bearing;
        SpeedLimit.onFix(ctx, l, t);
    }

    static boolean usable() { return SpeedLimit.snap(SystemClock.now).usable; }

    public static void main(String[] args) throws Exception {
        ctx = index();
        SystemClock.now = t;
        double step = kmh / 3.6 / M_PER_DEG_LON;          // Grad Laenge je Sekunde
        double lon = 11.0035;
        // --- Start auf A: erst nach zwei eindeutigen Fixes bestaetigt und freigegeben
        drive(lon, 0, 90, true);
        check(SpeedLimit.shown() == -1, "ein Fix bestaetigt nicht");
        lon += step; drive(lon, 0, 90, true);
        check(SpeedLimit.shown() == 60 && usable(), "60 nach zwei Fixes");
        // --- weiter Richtung Grenze; Wechsel auf 120 erst nach gemessenem Ueberqueren
        double switchedAt = Double.NaN;
        while (lon < 11.0165) {
            lon += step; drive(lon, 0, 90, true);
            double past = (lon - 11.010) * M_PER_DEG_LON;
            if (System.getenv("K706_TRACE") != null) System.out.printf("%+.1f m: %s / %s%n", past, SpeedLimit.status, SpeedLimit.why);
            check(SpeedLimit.shown() != 100 && SpeedLimit.shown() != 30, "kein Abzweig/keine Parallelstrasse");
            if (SpeedLimit.shown() == 120 && Double.isNaN(switchedAt)) {
                switchedAt = past;
                check(usable(), "bestaetigter Wechsel sofort nutzbar");
            }
        }
        System.out.printf("Wechsel 60 -> 120 bei %+.1f m nach der Grenze (1-Hz-Fixes, 120 km/h)%n", switchedAt);
        // zwei aufeinanderfolgende eindeutige Fixes (Astra) -> hoechstens zwei Fixabstaende (2 x 33,3 m) nach der Grenze
        check(switchedAt >= 0 && switchedAt <= 2 * 33.4, "Lockerung erst nach Ueberqueren, spaetestens nach zwei Fixes");
        check(usable(), "auf B frei");
        // --- kurze Luecke (ein Fix fehlt) ohne Konflikt: Freigabe bleibt < 3 s und < 75 m
        kmh = 60; step = kmh / 3.6 / M_PER_DEG_LON; lon = 11.012;
        drive(lon, 0, 90, true); drive(lon += step, 0, 90, true);
        check(usable(), "60 km/h auf B frei");
        drive(lon += step, 0, 90, false);
        check(usable(), "ein fehlender Fix: weiter frei");
        drive(lon += step, 0, 90, false); drive(lon += step, 0, 90, false);
        check(!usable() && SpeedLimit.shown() == 120, "3 s ohne Stuetze: Warnung ruht, Schild bleibt");
        drive(lon += step, 0, 90, true);
        check(usable(), "eindeutige Stuetze ohne Konflikt: sofort wieder frei");
        // --- Streckenablauf: 160 km/h mit 10-Hz-CAN, keine Fixes -> nach 75 m (vor Ablauf der 3 s) aus
        kmh = 160;
        drive(lon, 0, 90, true);
        check(usable(), "frei vor Streckentest");
        drive(lon, 0, 90, false);
        check(usable(), "44 m nach 1 s: frei");
        drive(lon, 0, 90, false);
        check(!usable(), "89 m nach 2 s: ueber 75 m -> aus, obwohl < 3 s");
        // --- harter Verlust (Position abseits jeder Strasse), dann zurueck: zwei frische Fixes noetig
        kmh = 60; lon = 11.013;
        drive(lon, 30 / 110_540.0, 90, true);          // Fix 30 m neben der Strasse: kein Kandidat
        check(!usable() && SpeedLimit.shown() == 120, "keine Strasse: Warnung aus, Schild bleibt");
        drive(lon += step, 0, 90, true);
        check(!usable(), "erste Stuetze nach Verlust genuegt nicht");
        drive(lon += step, 0, 90, true);
        check(usable(), "zweite aufeinanderfolgende Stuetze gibt frei");
        // --- 180 s ohne GPS-Callback und ohne Tempo (Stillstand, Daten aus): Schild bleibt, Warnung nicht frei
        SystemClock.now = t + 180_000;
        check(!usable() && SpeedLimit.shown() == 120, "180 s ohne Callback: nicht frei, Schild gehalten");
        check(SpeedLimit.held, "als gehalten markiert");
        t += 180_000; lastSpT = 0;
        // --- 2 km nur mit CAN-Tempo, ohne Bestaetigung: Schild laeuft ab
        kmh = 120;
        for (int i = 0; i < 61 && SpeedLimit.shown() > 0; i++) drive(lon, 0, 90, false);
        check(SpeedLimit.shown() == -1, "2 km ohne Stuetze: Schild ab (auch ohne GPS-Callback)");
        // --- Gegenrichtung (B -> A, 120 -> 60): Verschaerfung wird uebernommen
        lon = 11.0150; kmh = 100; step = kmh / 3.6 / M_PER_DEG_LON;
        drive(lon, 0, 270, true); drive(lon -= step, 0, 270, true);
        check(SpeedLimit.shown() == 120, "Gegenrichtung 120");
        double tight = Double.NaN;
        while (lon > 11.0045) {
            lon -= step; drive(lon, 0, 270, true);
            if (SpeedLimit.shown() == 60 && Double.isNaN(tight)) tight = (11.010 - lon) * M_PER_DEG_LON;
        }
        System.out.printf("Gegenrichtung 120 -> 60 bei %+.1f m nach der Grenze%n", tight);
        check(!Double.isNaN(tight) && tight <= 2 * 27.8, "Verschaerfung spaetestens nach zwei Fixes");
        System.out.println("SpeedLimitTest OK, " + checks + " Prüfungen.");
    }
}
