package local.k706.guard;

import java.util.ArrayList;
import java.util.List;

/** v2.11 Host-Test (Gegencheck Befund 04): Test-Doppel am MCU-Interface zaehlt TX_SEND_CAN-Aufrufe. */
public class CanTxTest {
    static int fails;
    static void check(boolean ok, String what) { System.out.println((ok ? "  ok   " : "  FAIL ") + what); if (!ok) fails++; }

    /** Spielt Start, 120 s mit ACC an/aus/unbekannt-Wechseln, schnellen Takt und zwei Reconnects durch. */
    static void drive(CanTx tx) {
        tx.onConnect();
        int tick = 0;
        for (int s = 0; s < 120; s++) {
            boolean acc = !(s >= 40 && s < 60);            // ACC aus zwischen 40 und 60 s
            if (acc) tick++;
            tx.onSlowTick(tick, acc, s > 90);
            for (int f = 0; f < 10; f++) tx.onFastTick(acc);
            if (s == 60 || s == 100) tx.onConnect();      // Wiederverbinden nach ACC an / Dienstneustart
        }
    }

    public static void main(String[] a) {
        List<byte[]> out = new ArrayList<>();
        CanTx tx = new CanTx(out::add);
        tx.passive = true;
        drive(tx);
        check(out.isEmpty() && tx.sent == 0, "passiv: null TX_SEND_CAN bei Start, ACC-Wechsel, Reconnect (" + out.size() + ")");
        check(!tx.onFastTick(true), "passiv: schneller Takt fragt nicht (keine Antwortquote)");
        check(tx.mode().equals("passiv"), "Modus passiv");

        out.clear();
        CanTx q = new CanTx(out::add);
        drive(q);
        boolean allOk = !out.isEmpty();
        int f4102 = 0, f30 = 0, f4101 = 0, f4103 = 0;
        for (byte[] f : out) {
            allOk &= CanTx.isAllowedFrame(f) && f[1] == (byte) 0x90;
            if ((f[3] & 0xff) == 0x41 && f[4] == 2) f4102++;
            if ((f[3] & 0xff) == 0x41 && f[4] == 1) f4101++;
            if ((f[3] & 0xff) == 0x41 && f[4] == 3) f4103++;
            if ((f[3] & 0xff) == 0x30) f30++;
        }
        check(allOk, "Abfragemodus: " + out.size() + " Sendungen, alle exakt Allowlist-Leseanfragen 2E 90 02 typ sub cs");
        check(f4102 == 1000 && q.sent == out.size(), "41/02 nur bei ACC an (" + f4102 + " von 1200 schnellen Takten)");
        check(f30 >= 3, "Versionsanfrage bei Connect/Reconnect und solange unbekannt (" + f30 + ")");
        // 2.20: Handbremse binnen 1 s – 41/01 jede Sekunde mit ACC an (100 von 120 s), 41/03 weiter alle 3 s (33)
        check(f4101 == 100 && f4103 == 33, "41/01 jede Sekunde (" + f4101 + "), 41/03 alle 3 s (" + f4103 + "), nur bei ACC an");
        int[][] allow = {{0x30, 0x00}, {0x41, 0x01}, {0x41, 0x02}, {0x41, 0x03}, {0x21, 0x00}, {0x26, 0x00}};
        check(java.util.Arrays.deepEquals(CanTx.ALLOWED, allow), "Allowlist unveraendert (6 Leseanfragen, kein neuer Typ)");
        check(q.blocked == 0, "Plan erzeugt nichts Verbotenes");

        int before = out.size();
        check(!q.request(0x41, 0x05) && !q.request(0x2e, 0x00) && !q.request(0x14, 0x00) && !q.request(0xc6, 0x01), "fremde Typ/Sub-Kombinationen verworfen");
        check(out.size() == before && q.blocked == 4, "verworfene Wuensche gezaehlt (" + q.blocked + "), nichts gesendet");
        byte[] v = CanTx.readRequest(0x41, 0x02);
        check(v != null && v.length == 6 && (v[5] & 0xff) == ((0x90 + 2 + 0x41 + 2) & 0xff ^ 0xff), "Pruefsumme 41/02");
        byte[] bad = v.clone(); bad[1] = (byte) 0x91;
        byte[] bad2 = v.clone(); bad2[5] ^= 1;
        check(!CanTx.isAllowedFrame(bad) && !CanTx.isAllowedFrame(bad2) && !CanTx.isAllowedFrame(null) && CanTx.readRequest(0x41, 0x07) == null,
              "Rahmenpruefung: anderes Kommando, falsche Pruefsumme, unbekannte Gruppe abgelehnt");
        System.out.println(fails == 0 ? "CanTxTest OK" : fails + " Fehler");
        if (fails != 0) System.exit(1);
    }
}
