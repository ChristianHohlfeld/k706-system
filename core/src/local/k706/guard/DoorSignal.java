package local.k706.guard;

/**
 * v2.9 Tuerstatus (Astra Rev. 2, DoorSignal.h): wertet das Rohbyte (Bits 0..3 Tueren, 0x10 Heckklappe, 0x20 Haube) mit
 * getrennten Fristen aus. Tueren/Klappe ueber den letzten 41/01- oder 0x24-Rahmen, die Haube nur ueber 0x24.
 * Aelter als 10 s -> "unklar" (Fragezeichen), nie als geschlossen. Rein (ohne Android), damit der Host-Test laeuft.
 */
final class DoorSignal {
    static final long MAX_AGE_MS = 10_000;
    int known, open, unresolved;
    long nextMs;            // 0 = kein Ablauf fuer ein offenes Teil einzuplanen

    boolean stale() { return unresolved != 0; }

    static DoorSignal read(int raw, long seenLow, long seenHood, long now) {
        DoorSignal s = new DoorSignal();
        if (raw < 0 || raw > 63 || now < 0) return s;
        s.inspect(raw, 31, seenLow, now);
        s.inspect(raw, 32, seenHood, now);
        return s;
    }

    private void inspect(int raw, int group, long when, long now) {
        if (when <= 0 || when > now) return;
        int bits = raw & group;
        long age = now - when;
        if (age >= MAX_AGE_MS) { unresolved |= bits; return; }
        known |= group;
        open |= bits;
        if (bits != 0 && (nextMs == 0 || nextMs > MAX_AGE_MS - age)) nextMs = MAX_AGE_MS - age;
    }

    /** Nur fuer kontinuierliche Live-Bilder derselben Sitzung: neu geoeffnete, zuvor als geschlossen bekannte Teile. */
    int addedSince(DoorSignal prior) { return open & prior.known & ~prior.open; }
}
