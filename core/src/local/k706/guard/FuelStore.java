package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Map;

/**
 * v2.15/v2.17 Sprit-Zusatzdatensatz je Fahrt: privat, schema-versioniert, <id>.sprit.json neben den Fahrtdateien. Das
 * CSV-/JSON-Archiv bleibt unveraendert. Atomar geschrieben (tmp + rename, fsync), nur solange das Fahrtarchiv existiert
 * (keine verwaisten Zusatzdaten; die Aufbewahrung loescht ihn mit der Fahrt). Nicht ueber Http oder Diagnose erreichbar.
 *
 * Schema 2 (v2.17, FuelPlan): Originalstart (UTC, elapsedRealtime, Boot-Kennung), Starttag Europe/Berlin, Startzelle
 * (0,01°, nur fuer Abruf und Cache, nie die Route) mit Genauigkeitsstatus, Versuche samt Reservierung, Endstatus, offener
 * Termin; je Sorte Preis, Quelle, Gueltigkeitstag, Abrufzeit, Status (offen/vorlaeufig/fest), Radius und Stationszahl.
 *
 * Schreibregel: feste Preise (regional, historisch, v2.15) werden nie ersetzt; vorlaeufige nur durch bessere (fest oder
 * naeher am Starttag). write() prueft das gegen den gespeicherten Stand – spaete oder doppelte Antworten verschlechtern nichts.
 *
 * Migration Schema 1 (v2.15/2.16): verlustfrei – der alte Datensatz bleibt als Text im Feld "v1" erhalten; ein v2.15-Mittel
 * mit E5 UND E10 wird je Sorte als fester Wert mit Berechnungsart "gleicher Stationssatz" uebernommen, der alte Mischpreis
 * (effectivePrice) wird nie als E5 oder E10 kopiert. Altfahrten erhalten kein neues regionales Zeitfenster.
 */
final class FuelStore {
    static final String SUFFIX = ".sprit.json";
    static final int SCHEMA = 2;
    static final String OPEN = "offen", PROV = "vorläufig", FIXED = "fest";
    /** Quellen je Sorte. */
    static final String SRC_REGIONAL = "regional", SRC_CELL = "regional-alt", SRC_DAY = "tag", SRC_DAY_OLD = "tag-alt",
            SRC_HISTORY = "historie", SRC_V215 = "v2.15";
    /** Startzelle: noch keine | exakt (Fix bis Fahrtstart) | angenaehert (bis 60 s nach Start) | ohne (nur Bundeswert). */
    static final String CELL_NONE = "", CELL_EXACT = "exakt", CELL_APPROX = "angenähert", CELL_NO = "ohne";
    static final long NONE = Long.MIN_VALUE;

    private FuelStore() {}

    /** Preis einer Sorte. */
    static final class Fuel {
        long price = -1;                 // µEUR/L
        String src = "", day = "", status = OPEN, calc = "";
        long at;                         // Abruf-/Versandzeit (UTC ms)
        int radiusKm, n;

        boolean fixed() { return FIXED.equals(status) && price > 0; }
        boolean provisional() { return PROV.equals(status) && price > 0; }

        Fuel copy() { Fuel f = new Fuel(); f.price = price; f.src = src; f.day = day; f.status = status; f.calc = calc; f.at = at; f.radiusKm = radiusKm; f.n = n; return f; }

        static Fuel of(long price, String src, String day, String status, long at, int radiusKm, int n, String calc) {
            Fuel f = new Fuel(); f.price = price; f.src = src; f.day = day; f.status = status; f.at = at; f.radiusKm = radiusKm; f.n = n; f.calc = calc;
            return f;
        }

        /**
         * Ist cand besser fuer eine Fahrt am Tag tripDay? Fest schlaegt alles, feste Werte bleiben; vorlaeufig schlaegt offen;
         * unter vorlaeufigen gewinnt der naehere Tag (nie ein spaeterer als der Starttag).
         */
        boolean worseThan(Fuel cand, String tripDay) {
            if (cand == null || cand.price <= 0 || fixed()) return false;
            if (!cand.day.isEmpty() && !tripDay.isEmpty() && cand.day.compareTo(tripDay) > 0) return false;   // keine spaeteren Tage
            if (cand.fixed()) return true;
            if (!cand.provisional()) return false;
            if (!provisional()) return true;
            return cand.day.compareTo(day) > 0;
        }

        void put(StringBuilder b, String p) {
            FahrdatenStore.q(b, p + "Preis", price); FahrdatenStore.q(b, p + "Quelle", src); FahrdatenStore.q(b, p + "Tag", day);
            FahrdatenStore.q(b, p + "Status", status); FahrdatenStore.q(b, p + "Abruf", at); FahrdatenStore.q(b, p + "RadiusKm", radiusKm);
            FahrdatenStore.q(b, p + "Stationen", n); FahrdatenStore.q(b, p + "Berechnung", calc);
        }

        static Fuel from(Map<String, String> m, String p) {
            Fuel f = new Fuel();
            f.price = FahrdatenStore.lng(m, p + "Preis", -1); f.src = str(m, p + "Quelle"); f.day = str(m, p + "Tag");
            f.status = str(m, p + "Status"); f.at = FahrdatenStore.lng(m, p + "Abruf", 0);
            f.radiusKm = (int) FahrdatenStore.lng(m, p + "RadiusKm", 0); f.n = (int) FahrdatenStore.lng(m, p + "Stationen", 0);
            f.calc = str(m, p + "Berechnung");
            if (f.price <= 0 || !(FIXED.equals(f.status) || PROV.equals(f.status))) { f.price = -1; f.status = OPEN; }
            return f;
        }
    }

    static final class Rec {
        int schema = SCHEMA;
        String id;
        long startUtc, startE = NONE;
        String boot = "", day = "";
        /** false = kein regionales Live-Fenster (Altfahrt, unklare Uhr beim Start). */
        boolean live = true, legacy;
        double cellLat = Double.NaN, cellLon = Double.NaN;
        String cell = CELL_NONE;
        /** Regionalbedarf: offen | fertig | aus (mit Grund). */
        String regional = "offen", why = "";
        int attempts, attemptId;
        boolean reserved;
        boolean ended;
        long endUtc, nextUtc;
        Fuel e5 = new Fuel(), e10 = new Fuel();
        /** Unveraenderter Schema-1-Datensatz (verlustfreie Migration). */
        String v1 = "";

        Fuel fuel(boolean ten) { return ten ? e10 : e5; }
        boolean bothFixed() { return e5.fixed() && e10.fixed(); }

        String json() {
            StringBuilder b = new StringBuilder("{");
            FahrdatenStore.q(b, "schema", schema); FahrdatenStore.q(b, "id", id);
            FahrdatenStore.q(b, "startUtc", startUtc); FahrdatenStore.q(b, "startElapsed", startE == NONE ? null : (Object) startE);
            FahrdatenStore.q(b, "boot", boot); FahrdatenStore.q(b, "starttag", day);
            FahrdatenStore.q(b, "live", live); FahrdatenStore.q(b, "altfahrt", legacy);
            FahrdatenStore.q(b, "zelleLat", Double.isNaN(cellLat) ? null : (Object) cellLat);
            FahrdatenStore.q(b, "zelleLon", Double.isNaN(cellLon) ? null : (Object) cellLon);
            FahrdatenStore.q(b, "startort", cell);
            FahrdatenStore.q(b, "regional", regional); FahrdatenStore.q(b, "grund", why);
            FahrdatenStore.q(b, "versuche", attempts); FahrdatenStore.q(b, "versuchId", attemptId); FahrdatenStore.q(b, "reserviert", reserved);
            FahrdatenStore.q(b, "beendet", ended); FahrdatenStore.q(b, "endeUtc", endUtc); FahrdatenStore.q(b, "terminUtc", nextUtc);
            e5.put(b, "e5"); e10.put(b, "e10");
            FahrdatenStore.q(b, "algorithmVersion", FuelCalc.ALGO);
            if (!v1.isEmpty()) FahrdatenStore.q(b, "v1", v1);
            b.setLength(b.length() - 1);
            return b.append('}').toString();
        }

        static Rec parse(String s) {
            Map<String, String> m = FahrdatenStore.parseFlat(s);
            if (m == null || !FahrdatenStore.validId(m.get("id"))) return null;
            long schema = FahrdatenStore.lng(m, "schema", 0);
            if (schema == 1) return migrate(m, s);
            if (schema != 2) return null;
            Rec r = new Rec();
            r.id = m.get("id");
            r.startUtc = FahrdatenStore.lng(m, "startUtc", 0); r.startE = FahrdatenStore.lng(m, "startElapsed", NONE);
            r.boot = str(m, "boot"); r.day = str(m, "starttag");
            r.live = "true".equals(m.get("live")); r.legacy = "true".equals(m.get("altfahrt"));
            r.cellLat = FahrdatenStore.dbl(m, "zelleLat", Double.NaN); r.cellLon = FahrdatenStore.dbl(m, "zelleLon", Double.NaN);
            r.cell = str(m, "startort");
            r.regional = m.get("regional") == null ? "aus" : m.get("regional"); r.why = str(m, "grund");
            r.attempts = (int) FahrdatenStore.lng(m, "versuche", 0); r.attemptId = (int) FahrdatenStore.lng(m, "versuchId", 0);
            r.reserved = "true".equals(m.get("reserviert"));
            r.ended = "true".equals(m.get("beendet")); r.endUtc = FahrdatenStore.lng(m, "endeUtc", 0); r.nextUtc = FahrdatenStore.lng(m, "terminUtc", 0);
            r.e5 = Fuel.from(m, "e5"); r.e10 = Fuel.from(m, "e10");
            r.v1 = str(m, "v1");
            return r;
        }

        /** Schema 1 -> 2: nichts geht verloren (v1), ein v2.15-Mittel bleibt je Sorte fest, nie der Mischpreis. */
        static Rec migrate(Map<String, String> m, String raw) {
            Rec r = new Rec();
            r.id = m.get("id");
            r.v1 = raw.trim();
            r.legacy = true; r.live = false; r.ended = true;
            r.startUtc = FahrdatenStore.lng(m, "tripStartUtc", 0);
            r.day = FuelPlan.plausible(r.startUtc) ? FuelPlan.day(r.startUtc) : "";
            r.attempts = (int) FahrdatenStore.lng(m, "attempts", 0);
            r.regional = "aus"; r.why = "Altfahrt (v2.15/2.16) · nur Bundeswert";
            r.cell = CELL_NO;
            long e5 = FahrdatenStore.lng(m, "e5Mean", -1), e10 = FahrdatenStore.lng(m, "e10Mean", -1);
            if ("fertig".equals(m.get("state")) && e5 > 0 && e10 > 0) {
                long at = FahrdatenStore.lng(m, "fetchedAt", 0);
                if (at <= 0) at = FahrdatenStore.lng(m, "anchorUtc", 0);
                String d = FuelPlan.plausible(at) ? FuelPlan.day(at) : r.day;
                int rad = (int) (FahrdatenStore.lng(m, "radiusM", -1) / 1000), n = (int) FahrdatenStore.lng(m, "stationCount", 0);
                String calc = "Ø gleicher Stationssatz mit E5 und E10 (v2.15)";
                r.e5 = Fuel.of(e5, SRC_V215, d, FIXED, at, rad, n, calc);
                r.e10 = Fuel.of(e10, SRC_V215, d, FIXED, at, rad, n, calc);
                r.regional = "fertig"; r.why = "v2.15-Abruf übernommen";
            }
            return r;
        }

        private static String str(Map<String, String> m, String k) { String v = m.get(k); return v == null ? "" : v; }
    }

    private static String str(Map<String, String> m, String k) { String v = m.get(k); return v == null ? "" : v; }

    /** Pfad nur aus einer gueltigen ID gebildet, sonst null. */
    static File file(File dir, String id) {
        if (dir == null || !FahrdatenStore.validId(id)) return null;
        return new File(dir, id + SUFFIX);
    }

    static boolean exists(File dir, String id) { File f = file(dir, id); return f != null && f.isFile(); }

    /** Datensatz lesen (Schema 1 wird im Speicher migriert); null = keiner, ungueltig oder unlesbar. */
    static Rec read(File dir, String id) {
        File f = file(dir, id);
        if (f == null || !f.isFile() || f.length() > 64 * 1024) return null;
        try {
            Rec r = Rec.parse(new String(FahrdatenStore.readAll(f), StandardCharsets.UTF_8));
            return r != null && id.equals(r.id) ? r : null;
        } catch (IOException e) { return null; }
    }

    /**
     * Atomar schreiben, nur fuer Fahrten, deren Archiv existiert. Feste Preise im gespeicherten Stand bleiben (auch gegen
     * einen veralteten Aufrufer), Versuchszaehler sinkt nie. @return false ohne Archiv oder bei ungueltiger ID.
     */
    static boolean write(File dir, Rec r) throws IOException {
        File f = file(dir, r == null ? null : r.id);
        if (f == null) return false;
        if (!new File(dir, r.id + FahrdatenStore.CSV).isFile()) return false;
        Rec old = read(dir, r.id);
        if (old != null) {
            if (old.e5.fixed() && !same(old.e5, r.e5)) r.e5 = old.e5;
            if (old.e10.fixed() && !same(old.e10, r.e10)) r.e10 = old.e10;
            if (old.attempts > r.attempts) r.attempts = old.attempts;
            if (r.v1.isEmpty()) r.v1 = old.v1;
        }
        FahrdatenStore.writeAtomic(f, r.json());
        return true;
    }

    private static boolean same(Fuel a, Fuel b) { return a.price == b.price && a.src.equals(b.src) && a.status.equals(b.status) && a.day.equals(b.day); }

    static boolean delete(File dir, String id) {
        File f = file(dir, id);
        return f == null || !f.exists() || f.delete();
    }
}
