package local.k706.guard;

import java.util.*;

/**
 * v2.11 (Gegencheck 05/09): Ereigniszeilen des Fahrtenbuchs (E,ms,name,wert) – reine Java-Logik, auf dem Host getestet.
 *
 *  - Nur validierte Telegramme: CAN-Box-Rahmen mit falscher Pruefsumme oder zu kurzer Laenge werden nicht protokolliert
 *    (gezaehlt in invalid).
 *  - Vergleich ueber die VOLLE Nutzlast je Typ/Untergruppe (bis 2.10: 41/01 nur 8, 0x24 nur 2 Bytes).
 *  - Begrenzung auf MAX_PER_S Ereignisse je Sekunde. Ein verworfenes Ereignis schreibt den Vergleichsspeicher NICHT fort;
 *    es wird gezaehlt (dropped) und sein letzter Zustand gemerkt. Im naechsten Fenster folgt eine Lueckenmarke
 *    "E,ms,luecke,<anzahl>" und danach der jeweils letzte verworfene Zustand je Signal (nachgeliefert).
 */
final class FahrdatenEvents {
    static final int MAX_PER_S = 20, MAX_KEYS = 64;

    private final HashMap<Integer, byte[]> last = new HashMap<>();
    private final LinkedHashMap<Integer, String[]> pending = new LinkedHashMap<>();
    private final HashMap<Integer, byte[]> pendingRaw = new HashMap<>();
    private long window = Long.MIN_VALUE / 2;
    private int count, dropped;
    long droppedTotal, invalid, gaps;

    void reset() {
        last.clear(); pending.clear(); pendingRaw.clear();
        window = Long.MIN_VALUE / 2; count = 0; dropped = 0;
    }

    /** Ein MCU-Frame (b[0] = MCU-Kommando). Zeilen werden an out angehaengt, Zeit = now - t0. */
    void onFrame(long now, long t0, byte[] b, StringBuilder out) {
        if (b == null || b.length < 2) return;
        int cmd = b[0] & 0xff;
        if (cmd == 0x41) {
            if (b.length < 5 || b[1] != 0x2e) return;
            int type = b[2] & 0xff, len = b[3] & 0xff;
            if (b.length < 5 + len) { invalid++; return; }
            int s = 0;
            for (int i = 2; i < 4 + len; i++) s += b[i] & 0xff;
            if ((byte) (s ^ 0xff) != b[4 + len]) { invalid++; return; }
            int key; String name;
            if (type == 0x41) {
                if (len < 1) return;
                int sub = b[4] & 0xff;
                if (sub == 0x02) return;                         // Fahrdaten 10 Hz: stehen als S-Zeilen in der Datei
                key = 0x4100 | sub; name = String.format(Locale.ROOT, "41/%02x", sub);
            } else if (type == 0x26 || type == 0x16 || type == 0x30 || type == 0x20) {
                return;                                          // Lenkung, Alternativtempo, Version, Tasten: kein Bitprotokoll
            } else { key = type << 8; name = String.format(Locale.ROOT, "%02x", type); }
            byte[] payload = Arrays.copyOfRange(b, 4, 4 + len);
            candidate(now, t0, key, name, hex(payload), payload, out);
        } else if (cmd == 0x22 || cmd == 0x23 || cmd == 0x24 || cmd == 0x28) {
            byte[] payload = {b[1]};
            candidate(now, t0, 0x10000 | cmd, String.format(Locale.ROOT, "mcu%02x", cmd), Integer.toString(b[1] & 0xff), payload, out);
        }
    }

    /** 1 Hz: nach Ueberlast Lueckenmarke und letzte Zustaende nachliefern, auch wenn keine neuen Frames kommen. */
    void tick(long now, long t0, StringBuilder out) {
        if (now - window >= 1000 && (dropped > 0 || !pending.isEmpty())) newWindow(now, t0, out);
    }

    /** Fahrtende: Lueckenmarke und verworfene Zustaende sofort nachliefern. */
    void drain(long now, long t0, StringBuilder out) {
        if (dropped > 0 || !pending.isEmpty()) newWindow(now, t0, out);
    }

    private void candidate(long now, long t0, int key, String name, String value, byte[] payload, StringBuilder out) {
        byte[] prev = last.get(key);
        if (prev != null && Arrays.equals(prev, payload)) {
            // Zustand wieder wie zuletzt protokolliert: ein verworfener Zwischenstand muss nicht mehr nachgeliefert werden
            if (pending.remove(key) != null) pendingRaw.remove(key);
            return;
        }
        if (prev == null && last.size() >= MAX_KEYS) return;   // unbekannte Typen begrenzt
        if (now - window >= 1000) {
            newWindow(now, t0, out);
            if (Arrays.equals(last.get(key), payload)) return;   // gerade nachgeliefert
        }
        if (count < MAX_PER_S) {
            count++;
            line(out, now - t0, name, value);
            last.put(key, payload);
            if (pending.remove(key) != null) pendingRaw.remove(key);
        } else {
            dropped++; droppedTotal++;
            pending.remove(key);                                   // neueste Reihenfolge behalten
            pending.put(key, new String[]{name, value});
            pendingRaw.put(key, payload);
        }
    }

    private void newWindow(long now, long t0, StringBuilder out) {
        window = now; count = 0;
        if (dropped > 0) { line(out, now - t0, "luecke", Integer.toString(dropped)); gaps++; dropped = 0; }
        for (Map.Entry<Integer, String[]> e : pending.entrySet()) {
            line(out, now - t0, e.getValue()[0], e.getValue()[1]);
            last.put(e.getKey(), pendingRaw.get(e.getKey()));
        }
        pending.clear(); pendingRaw.clear();
    }

    private static void line(StringBuilder out, long ms, String name, String value) {
        out.append("E,").append(ms).append(',').append(name).append(',').append(value).append('\n');
    }

    static String hex(byte[] b) {
        StringBuilder s = new StringBuilder(b.length * 2);
        for (byte x : b) s.append(Character.forDigit((x >> 4) & 15, 16)).append(Character.forDigit(x & 15, 16));
        return s.toString();
    }
}
