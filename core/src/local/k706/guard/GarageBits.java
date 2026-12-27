package local.k706.guard;

/**
 * v2.11 (Gegencheck 10): Garage-Freischaltungen ("garage", "garage_seen") nur zusammenfuehren, nie ersetzen.
 * Java (Garage.unlock: Logbuch, Nachtschicht) und der Renderer (CMD_PREFS mit seinem kompletten Bitstand) schreiben
 * beide; ein aelterer kompletter Bitstand des Renderers ueberschrieb bisher neuere Java-Bits. Jetzt: bitweises ODER
 * unter einer gemeinsamen Sperre. Explizites Zuruecksetzen ist ein eigener Weg ({@link #reset}). Ohne Android testbar.
 */
final class GarageBits {
    static final String KEY = "garage", SEEN_KEY = "garage_seen";
    static final Object LOCK = new Object();
    private GarageBits() {}

    /** Ablage (SharedPreferences auf dem Geraet, Speicher im Test). */
    interface Store { int get(String key); void put(String key, int value); }

    static boolean merged(String key) { return KEY.equals(key) || SEEN_KEY.equals(key); }

    /** have | bits schreiben, nur wenn neue Bits dazukommen. @return neuer Stand. */
    static int merge(Store s, String key, int bits) {
        synchronized (LOCK) {
            int have = s.get(key), n = have | bits;
            if (n != have) s.put(key, n);
            return n;
        }
    }

    /** Ausdrueckliches Zuruecksetzen (kein Weg ueber CMD_PREFS). */
    static void reset(Store s, String key) { synchronized (LOCK) { s.put(key, 0); } }
}
