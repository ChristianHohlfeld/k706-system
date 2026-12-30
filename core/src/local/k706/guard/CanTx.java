package local.k706.guard;

/**
 * v2.11 (Gegencheck Befund 04): einzige Sende-Stelle Richtung CAN-Box, rein und host-testbar (CanTxTest).
 *
 * "Nur lesend" heisst hier genau: Die App erzeugt keine Steuer-, Einstell-, Codier- oder Flash-Befehle. Sie sendet
 * ausschliesslich Leseanfragen des Box-Protokolls (2E 90 02 &lt;typ&gt; &lt;sub&gt; &lt;cs&gt;, "schick mir Gruppe X") an
 * die MCU, und nur fuer die fest verdrahtete Allowlist unten. Jeder andere Anfragewunsch wird verworfen und gezaehlt.
 * Typ/Sub sind Nachrichtentypen des Box-Protokolls, keine CAN-IDs des Golf; ob die Box aus einem Puffer antwortet oder
 * selbst am Fahrzeugbus fragt, ist aus dem Binder-Pfad nicht erkennbar.
 *
 * Passiver Modus (settings put global k706_can_passive 1): gar keine Sendung – auch nicht die Versionsanfrage beim
 * Verbinden, beim Wiederverbinden oder nach einem ACC-Wechsel. Die App wertet dann nur aus, was die Box von sich aus
 * schickt; Werte, die nur auf Anfrage kommen (z. B. 41/02 Tempo/Drehzahl), bleiben dann unbekannt ("–").
 * Standard ist der Abfragemodus, damit alle bisher angezeigten Fahrzeugwerte weiter funktionieren.
 */
final class CanTx {
    /** Allowlist: genau die Leseanfragen, die die App seit v2.5 stellt (Typ, Sub). */
    static final int[][] ALLOWED = {{0x30, 0x00}, {0x41, 0x01}, {0x41, 0x02}, {0x41, 0x03}, {0x21, 0x00}, {0x26, 0x00}};

    interface Sink { void send(byte[] frame); }

    private final Sink sink;
    volatile boolean passive;
    volatile long sent, blocked;

    CanTx(Sink sink) { this.sink = sink; }

    static boolean allowed(int type, int sub) {
        for (int[] a : ALLOWED) if (a[0] == type && a[1] == sub) return true;
        return false;
    }

    /** Leseanfrage 2E 90 02 typ sub cs (cs = Summe Byte 1..4 XOR FF); null, wenn nicht auf der Allowlist. */
    static byte[] readRequest(int type, int sub) {
        if (!allowed(type, sub)) return null;
        byte[] f = {0x2e, (byte) 0x90, 0x02, (byte) type, (byte) sub, 0};
        int s = 0;
        for (int i = 1; i < 5; i++) s += f[i] & 0xff;
        f[5] = (byte) (s ^ 0xff);
        return f;
    }

    /** Zweite, unabhaengige Pruefung unmittelbar vor dem Senden: exakt das Format einer erlaubten Leseanfrage. */
    static boolean isAllowedFrame(byte[] f) {
        if (f == null || f.length != 6 || f[0] != 0x2e || f[1] != (byte) 0x90 || f[2] != 0x02) return false;
        if (!allowed(f[3] & 0xff, f[4] & 0xff)) return false;
        int s = 0;
        for (int i = 1; i < 5; i++) s += f[i] & 0xff;
        return f[5] == (byte) (s ^ 0xff);
    }

    String mode() { return passive ? "passiv" : "abfrage"; }

    /** @return true, wenn eine Anfrage an die Senke ging. */
    boolean request(int type, int sub) {
        if (passive) return false;
        byte[] f = readRequest(type, sub);
        if (f == null || !isAllowedFrame(f)) { blocked++; return false; }
        sink.send(f);
        sent++;
        return true;
    }

    // ------------------------------------------------------------------ Abfrageplan (2.20: 41/01 jede Sekunde)
    /** Beim (Wieder-)Verbinden mit mcu_service: Version der CAN-Box. */
    void onConnect() { request(0x30, 0x00); }

    /**
     * 1-s-Takt: Karosserie 41/01 jede Sekunde (2.20: Handbremse sichtbar binnen 1 s, vorher alle 3 s – dieselbe erlaubte
     * Leseanfrage, kein neuer Typ), Warnungen 41/03 alle 3 s, Klima alle 10 s, Version alle 15 s solange unbekannt. Nicht bei ACC aus.
     */
    void onSlowTick(int tick, boolean accOn, boolean versionKnown) {
        if (!accOn) return;
        request(0x41, 0x01);
        if (tick % 3 == 0) request(0x41, 0x03);
        if (tick % 10 == 0) request(0x21, 0x00);
        if (!versionKnown && tick % 15 == 0) request(0x30, 0x00);
    }

    /** Schneller, adaptiver Takt: Fahrdaten 41/02 und Lenkung 26. @return true, wenn gefragt wurde (zaehlt fuer die Antwortquote). */
    boolean onFastTick(boolean accOn) {
        if (!accOn || passive) return false;
        boolean a = request(0x41, 0x02);
        request(0x26, 0x00);
        return a;
    }
}
