package local.k706.guard;

/**
 * v2.8: reine Fahrzeuglogik ohne Android-Abhaengigkeit (Host-Test KombiTest): Platzhalter bei ausgeschalteter Elektronik,
 * Kennlinie Kombi-Dimmer -> Displayhelligkeit, Beifahrer-Zuordnung, Zahlformat des Fahrtenbuchs.
 */
final class Kombi {
    private Kombi() {}

    // ------------------------------------------------------------------ Elektronik aus
    /**
     * Platzhalter der CAN-Box bei ausgeschaltetem Kombi (Mitschnitt: 41/02 Temperatur-Rohwert 0xFE0C = -50,0 °C, Tank 0).
     * Der Aussentemperatursensor endet bei -40 °C; -50,0 ist kein Messwert. Gleiche Regel nativ: kombiPlaceholder (car.h).
     */
    static boolean placeholder(short rawTemp) { return rawTemp == -500; }

    // ------------------------------------------------------------------ Kombi-Dimmer (CAN 0x14)
    /** Rohwertbereich laut Mitschnitt 27.12. (Minimum 0x4a, Maximum 0xfd) und Zielbereich der Android-Helligkeit. */
    static final int RAW_MIN = 0x40, RAW_MAX = 0xFD, OUT_MIN = 24, OUT_MAX = 255;

    /** Rohwert 0x14 -> Android-Helligkeit 24..255; -1 = keine Dimmung (0 oder ungueltig). Leicht gekruemmt (wahrnehmungsnah). */
    static int dimToBrightness(int raw) {
        if (raw <= 0 || raw > 255) return -1;
        float u = Math.max(0f, Math.min(1f, (raw - RAW_MIN) / (float) (RAW_MAX - RAW_MIN)));
        return Math.round(OUT_MIN + (OUT_MAX - OUT_MIN) * (float) Math.pow(u, 1.4));
    }

    /**
     * Fuehrt der Dimmer? Schalter an, gueltiger Rohwert > 0 und Licht POSITIV bestaetigt an (lights == 1).
     * v2.11 (Gegencheck 07): unbekanntes Licht (-1) regelt nicht mehr – bis 2.10 reichte lights != 0.
     */
    static boolean dimWanted(boolean enabled, int raw, int lights) { return enabled && raw > 0 && lights == 1; }

    /**
     * Gueltigkeit eines spontan gesendeten Box-Werts (0x14 Dimmer, 0x24 Licht). Beide fragt die App nicht ab; die Box schickt
     * sie beim Start der CAN-Verbindung und bei Aenderung (Mitschnitt 27.12.: 0x4c -> 0x75 -> 0xfd nur beim Drehen).
     * Gueltig, wenn juenger als ttlMs ODER in der laufenden CAN-Verbindung empfangen (rx >= linkSince) und die Verbindung
     * lebt (letzter CAN-Frame juenger als liveMs). Zuendung aus/Box weg (Luecke) beendet die Gueltigkeit.
     * v2.13 (Chris: "Hat kein Dimmer, obwohl ich den Dimmer gestern auslesen konnte"): bis 2.12 hing das an der 41/02-Sitzung.
     * Die Box schickt 0x14/0x24 aber beim Aufwachen VOR dem ersten 41/02-Paket; der erste 41/02-Frame zaehlte dann die
     * Sitzung hoch und der gerade empfangene Dimmerwert galt nach 10 s als "alte Sitzung" -> "kein Dimmerwert" fuer die
     * ganze Fahrt, solange niemand am Raedchen drehte. Jetzt zaehlt die CAN-Verbindung selbst (linkSince, Car.noteCan).
     */
    static boolean heldValid(long now, long rx, long linkSince, long lastCan, long ttlMs, long liveMs) {
        if (rx == 0) return false;
        if (now - rx < ttlMs) return true;
        return linkSince != 0 && rx >= linkSince && lastCan != 0 && now - lastCan < liveMs;
    }

    /** v2.13: CAN-Verbindung neu, wenn bisher keine bestand oder der letzte Frame laenger als gapMs zurueckliegt. */
    static long linkStart(long linkSince, long prevLastCan, long t, long gapMs) {
        return linkSince == 0 || prevLastCan == 0 || t - prevLastCan > gapMs ? t : linkSince;
    }

    /** v2.11: Ausgabe von "settings get system X; settings get system Y" (letzte zwei Zahlen) = {x, y}? Sonst false. */
    static boolean readbackMatches(String out, int x, int y) {
        if (out == null) return false;
        java.util.ArrayList<Integer> n = new java.util.ArrayList<>();
        for (String l : out.split("\n")) {
            l = l.trim();
            if (l.isEmpty()) continue;
            try { n.add(Integer.parseInt(l)); } catch (NumberFormatException e) { n.clear(); }   // Fehlermeldung -> neu zaehlen
        }
        return n.size() >= 2 && n.get(n.size() - 2) == x && n.get(n.size() - 1) == y;
    }

    /** Naechster Rampenschritt von cur Richtung tgt (hoechstens step); cur < 0 = sofort. */
    static int rampStep(int cur, int tgt, int step) {
        if (cur < 0 || Math.abs(tgt - cur) <= step) return tgt;
        return cur + (tgt > cur ? step : -step);
    }

    // ------------------------------------------------------------------ Beifahrer
    /**
     * settings global k706_beifahrer, z. B. "gurt=2:80,sitz=2:40!" (41/01-Datenbyte 2..5, Maske hex, "!" = invertiert).
     * Bit aktiv = Gurt NICHT angelegt bzw. Sitz besetzt. @return {gurtCode, sitzCode}; Code = Byte << 16 | inv 0x100 | Maske.
     */
    static int[] passengerMap(String spec) {
        int[] r = {0, 0};
        if (spec == null) return r;
        for (String part : spec.split(",")) {
            String[] kv = part.trim().split("=");
            if (kv.length != 2) continue;
            String k = kv[0].trim();
            int slot = k.equalsIgnoreCase("gurt") ? 0 : k.equalsIgnoreCase("sitz") ? 1 : -1;
            String v = kv[1].trim();
            boolean inv = v.endsWith("!");
            if (inv) v = v.substring(0, v.length() - 1);
            String[] bm = v.split(":");
            if (slot < 0 || bm.length != 2) continue;
            try {
                String ms = bm[1].trim();
                if (ms.startsWith("0x") || ms.startsWith("0X")) ms = ms.substring(2);
                int by = Integer.parseInt(bm[0].trim()), mask = Integer.parseInt(ms, 16);
                if (by >= 2 && by <= 5 && mask > 0 && mask <= 0xff) r[slot] = by << 16 | (inv ? 0x100 : 0) | mask;
            } catch (NumberFormatException ignored) {}
        }
        return r;
    }

    /** 1 = Bit aktiv, 0 = nicht, -1 = unbekannt (keine Zuordnung oder kein frisches Byte). Gleich nativ: mappedBit. */
    static int mapped(int code, int byteVal) {
        if (code == 0 || byteVal < 0) return -1;
        boolean on = (byteVal & (code & 0xff)) != 0;
        return ((code & 0x100) != 0) != on ? 1 : 0;
    }

    /**
     * v2.11 (Befund 05): Beifahrer-Gurtwarnung nur, wenn Gurt nachweislich offen (1) UND Sitz nachweislich besetzt (1).
     * Unbekannte Belegung (-1, kein Signal zugeordnet/frisch) loest keine Warnung aus. Gleich nativ: passengerWarn (car.h).
     */
    static boolean passengerWarn(int belt, int seat) { return belt == 1 && seat == 1; }

    /** Byte idx (2..5) aus den 41/01-Datenbytes 2..5 (body1Extra), -1 bei ungueltigem Index. */
    static int byteOf(int body1Extra, int idx) {
        if (idx < 2 || idx > 5) return -1;
        return (body1Extra >>> (8 * (5 - idx))) & 0xff;
    }

    // ------------------------------------------------------------------ Fahrtenbuch
    /** Dezimalzahl ohne Locale/String.format (laeuft 10x je s); NaN/unendlich = leeres Feld. */
    static StringBuilder num(StringBuilder b, float v, int dec) {
        if (Float.isNaN(v) || Float.isInfinite(v)) return b;
        if (dec <= 0) return b.append(Math.round(v));
        long m = dec == 1 ? 10 : dec == 2 ? 100 : 1000;
        long x = Math.round(Math.abs((double) v) * m);
        if (v < 0 && x != 0) b.append('-');
        b.append(x / m).append('.');
        String fr = Long.toString(x % m);
        for (int i = fr.length(); i < Math.min(dec, 3); i++) b.append('0');
        return b.append(fr);
    }
}
