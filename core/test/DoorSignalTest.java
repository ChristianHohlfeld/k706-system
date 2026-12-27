package local.k706.guard;

/** Host-JVM: v2.9 Tuerstatus, Java-Spiegel von Astras DoorSignalTest.cpp (gleiche Faelle wie unit.cpp). */
public final class DoorSignalTest {
    private static int n;
    private static void t(boolean ok, String what) { ++n; if (!ok) throw new AssertionError(what); }

    public static void main(String[] a) {
        long[] stamp = {0, 1000, 1001};
        for (int m = 0; m < 64; m++) for (int lo = 0; lo <= 2; lo++) for (int hi = 0; hi <= 2; hi++) {
            DoorSignal s = DoorSignal.read(m, stamp[lo], stamp[hi], 11000);
            String w = "m=" + m + " lo=" + lo + " hi=" + hi;
            t(s.known == ((lo == 2 ? 31 : 0) | (hi == 2 ? 32 : 0)), "known " + w);
            t(s.open == (m & s.known), "open " + w);
            t(s.unresolved == (m & ((lo == 1 ? 31 : 0) | (hi == 1 ? 32 : 0))), "unresolved " + w);
            t(s.nextMs == (s.open != 0 ? 1 : 0), "next " + w);
            t((s.open & s.unresolved) == 0, "disjunkt " + w);
        }
        for (int m : new int[]{-2, -1, 64, 255}) {
            DoorSignal s = DoorSignal.read(m, 1000, 1000, 1001);
            t(s.known == 0 && s.open == 0 && !s.stale(), "ungueltig " + m);
        }
        DoorSignal staleHood = DoorSignal.read(35, 11000, 1000, 11001);
        t(staleHood.stale() && staleHood.open == 3 && staleHood.unresolved == 32 && staleHood.nextMs == 9999, "Haube veraltet");
        DoorSignal x = DoorSignal.read(1, 1000, 700, 1100), y = DoorSignal.read(3, 1200, 700, 1250);
        t(y.addedSince(x) == 2 && y.addedSince(new DoorSignal()) == 0 && x.addedSince(y) == 0 && y.addedSince(y) == 0, "addedSince");
        t(DoorSignal.read(63, 2000, 2000, 1000).known == 0, "Zukunft");
        t(DoorSignal.read(63, 1100, 900, 1200).nextMs == 9700, "naechster Ablauf");
        // v2.11 (Gegencheck 13): Haube 19 s alt, Seitentueren frisch -> Haube "unklar", nicht als gueltig/offen gemeldet
        DoorSignal h = DoorSignal.read(33, 20000, 1000, 20000);
        t(h.known == 31 && h.open == 1 && h.unresolved == 32, "Haube 19 s alt: known 31, open 1, unresolved 32");
        DoorSignal none = DoorSignal.read(-1, 1000, 1000, 2000);
        t(none.known == 0 && none.open == 0 && none.unresolved == 0, "keine Maske -> nichts bekannt");
        System.out.println("DoorSignalTest OK — " + n + " Pruefungen");
    }
}
