package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Map;

/**
 * v2.15 Sprit-Zusatzdatensatz je Fahrt (K706-Design §5 C): privat, schema-versioniert, <id>.sprit.json neben den
 * Fahrtdateien. Das vorhandene CSV-/JSON-Archiv bleibt unveraendert. Atomar geschrieben (tmp + rename, fsync), nur vom
 * Schreib-Thread des Fahrtenbuchs (Fahrdaten.postIo, dieselbe Reihenfolge wie die Aufbewahrung). Wird mit der Fahrt
 * geloescht (FahrdatenStore.retention: gleiche ID). Nicht ueber Http oder Diagnose erreichbar (Http akzeptiert nur
 * <id>.csv.gz/<id>.json mit gueltiger ID). Keine Koordinaten im Datensatz.
 *
 * Einfrieren: ein Datensatz im Zustand "fertig" wird nie ueberschrieben (write -> false); nachgelieferte Daten fuellen nur
 * offene Felder einmalig (complete) und vermerken den Zeitpunkt der Ergaenzung.
 */
final class FuelStore {
    static final String SUFFIX = ".sprit.json";
    static final int SCHEMA = 1;

    private FuelStore() {}

    static final class Rec {
        int schema = SCHEMA;
        String id;
        /** "ausstehend" (Abruf laeuft/Wiederholung erlaubt) | "fertig" (eingefroren) */
        String state = "ausstehend";
        int attempts;
        String quantitySource = "", coverage = "", distanceSource = "", profileId = "";
        long litersUL = -1;
        String priceSource = "keine", currency = "EUR", anchorKind = "", stationId = "";
        long anchorUtc, tripStartUtc, radiusM = -1;
        int stationCount;
        long e5Mean = -1, e10Mean = -1, effectivePrice = -1, amountCents = -1, referenceCents = -1;
        String receiptIds = "", quality = "", reason = "", provider = "";
        long fetchedAt, ergaenztAt;
        int algorithmVersion = FuelCalc.ALGO;

        boolean frozen() { return "fertig".equals(state); }

        String json() {
            StringBuilder b = new StringBuilder("{");
            FahrdatenStore.q(b, "schema", schema); FahrdatenStore.q(b, "id", id); FahrdatenStore.q(b, "state", state);
            FahrdatenStore.q(b, "attempts", attempts);
            FahrdatenStore.q(b, "quantitySource", quantitySource); FahrdatenStore.q(b, "litersUL", litersUL);
            FahrdatenStore.q(b, "coverage", coverage); FahrdatenStore.q(b, "distanceSource", distanceSource);
            FahrdatenStore.q(b, "profileId", profileId); FahrdatenStore.q(b, "priceSource", priceSource);
            FahrdatenStore.q(b, "currency", currency); FahrdatenStore.q(b, "anchorKind", anchorKind);
            FahrdatenStore.q(b, "anchorUtc", anchorUtc); FahrdatenStore.q(b, "tripStartUtc", tripStartUtc);
            FahrdatenStore.q(b, "stationId", stationId); FahrdatenStore.q(b, "radiusM", radiusM);
            FahrdatenStore.q(b, "stationCount", stationCount); FahrdatenStore.q(b, "e5Mean", e5Mean);
            FahrdatenStore.q(b, "e10Mean", e10Mean); FahrdatenStore.q(b, "effectivePrice", effectivePrice);
            FahrdatenStore.q(b, "receiptIds", receiptIds); FahrdatenStore.q(b, "amountCents", amountCents);
            FahrdatenStore.q(b, "referenceCents", referenceCents); FahrdatenStore.q(b, "quality", quality);
            FahrdatenStore.q(b, "reason", reason); FahrdatenStore.q(b, "provider", provider);
            FahrdatenStore.q(b, "fetchedAt", fetchedAt); FahrdatenStore.q(b, "ergaenztAt", ergaenztAt);
            FahrdatenStore.q(b, "algorithmVersion", algorithmVersion);
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }

        static Rec parse(String s) {
            Map<String, String> m = FahrdatenStore.parseFlat(s);
            if (m == null || !FahrdatenStore.validId(m.get("id"))) return null;
            Rec r = new Rec();
            r.schema = (int) FahrdatenStore.lng(m, "schema", 0);
            if (r.schema < 1) return null;
            r.id = m.get("id"); r.state = str(m, "state", "ausstehend"); r.attempts = (int) FahrdatenStore.lng(m, "attempts", 0);
            r.quantitySource = str(m, "quantitySource", ""); r.litersUL = FahrdatenStore.lng(m, "litersUL", -1);
            r.coverage = str(m, "coverage", ""); r.distanceSource = str(m, "distanceSource", "");
            r.profileId = str(m, "profileId", ""); r.priceSource = str(m, "priceSource", "keine");
            r.currency = str(m, "currency", "EUR"); r.anchorKind = str(m, "anchorKind", "");
            r.anchorUtc = FahrdatenStore.lng(m, "anchorUtc", 0); r.tripStartUtc = FahrdatenStore.lng(m, "tripStartUtc", 0);
            r.stationId = str(m, "stationId", ""); r.radiusM = FahrdatenStore.lng(m, "radiusM", -1);
            r.stationCount = (int) FahrdatenStore.lng(m, "stationCount", 0);
            r.e5Mean = FahrdatenStore.lng(m, "e5Mean", -1); r.e10Mean = FahrdatenStore.lng(m, "e10Mean", -1);
            r.effectivePrice = FahrdatenStore.lng(m, "effectivePrice", -1);
            r.receiptIds = str(m, "receiptIds", ""); r.amountCents = FahrdatenStore.lng(m, "amountCents", -1);
            r.referenceCents = FahrdatenStore.lng(m, "referenceCents", -1); r.quality = str(m, "quality", "");
            r.reason = str(m, "reason", ""); r.provider = str(m, "provider", "");
            r.fetchedAt = FahrdatenStore.lng(m, "fetchedAt", 0); r.ergaenztAt = FahrdatenStore.lng(m, "ergaenztAt", 0);
            r.algorithmVersion = (int) FahrdatenStore.lng(m, "algorithmVersion", 0);
            return r;
        }

        private static String str(Map<String, String> m, String k, String def) { String v = m.get(k); return v == null ? def : v; }
    }

    /** Pfad nur aus einer gueltigen ID gebildet, sonst null. */
    static File file(File dir, String id) {
        if (dir == null || !FahrdatenStore.validId(id)) return null;
        return new File(dir, id + SUFFIX);
    }

    static boolean exists(File dir, String id) { File f = file(dir, id); return f != null && f.isFile(); }

    /** Datensatz lesen; null = keiner, ungueltig oder unlesbar. */
    static Rec read(File dir, String id) {
        File f = file(dir, id);
        if (f == null || !f.isFile() || f.length() > 64 * 1024) return null;
        try {
            Rec r = Rec.parse(new String(FahrdatenStore.readAll(f), StandardCharsets.UTF_8));
            return r != null && id.equals(r.id) ? r : null;
        } catch (IOException e) { return null; }
    }

    /**
     * Atomar schreiben. Ein eingefrorener Datensatz bleibt unveraendert (false); ein spaeterer Abruf ersetzt nie die
     * Vergleichsbasis. Nur fuer Fahrten, deren Archiv noch existiert (keine verwaisten Zusatzdaten).
     */
    static boolean write(File dir, Rec r) throws IOException {
        File f = file(dir, r == null ? null : r.id);
        if (f == null) return false;
        if (!new File(dir, r.id + FahrdatenStore.CSV).isFile()) return false;
        Rec old = read(dir, r.id);
        if (old != null && old.frozen()) return false;
        FahrdatenStore.writeAtomic(f, r.json());
        return true;
    }

    /**
     * Nachgelieferte Daten (z. B. Historie): nur offene Preisfelder eines eingefrorenen Datensatzes einmalig fuellen,
     * Zeitpunkt der Ergaenzung vermerken. Vorhandene Werte bleiben. @return true wenn etwas ergaenzt wurde.
     */
    static boolean complete(File dir, String id, Rec extra, long nowUtc) throws IOException {
        Rec old = read(dir, id);
        if (old == null || extra == null || old.ergaenztAt != 0) return false;
        boolean ch = false;
        if (old.e5Mean <= 0 && extra.e5Mean > 0) { old.e5Mean = extra.e5Mean; ch = true; }
        if (old.e10Mean <= 0 && extra.e10Mean > 0) { old.e10Mean = extra.e10Mean; ch = true; }
        if (old.effectivePrice <= 0 && extra.effectivePrice > 0) {
            old.effectivePrice = extra.effectivePrice; old.priceSource = extra.priceSource; old.provider = extra.provider;
            old.stationCount = extra.stationCount; old.radiusM = extra.radiusM; ch = true;
        }
        if (!ch) return false;
        old.ergaenztAt = nowUtc;
        FahrdatenStore.writeAtomic(file(dir, id), old.json());
        return true;
    }

    static boolean delete(File dir, String id) {
        File f = file(dir, id);
        return f == null || !f.exists() || f.delete();
    }
}
