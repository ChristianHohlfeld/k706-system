package local.k706.guard;

import java.util.*;

/**
 * v2.15 Fahrtenbuch-Ansicht: alle Anzeigetexte und Protokollzeilen fuer den nativen Renderer (setLines 5/6/7), reine
 * Java-Logik (Host-Test TripReaderTest). Felder durch '\t' getrennt, alles vorformatiert (Dezimalkomma, "—", Einheiten,
 * "ca." fuer Schaetzungen, Ortszeit).
 */
final class TripText {
    static final int LIST_PAGE = 48;
    static final double THUMB_TOL = 90, DETAIL_TOL = 15;
    static final int EVENTS_MAX = 400;
    /** Geraeteuhr vor 2020 = sicher falsch. */
    static final long CLOCK_MIN = 1_577_836_800_000L;

    private TripText() {}

    // ------------------------------------------------------------------ Sicht auf eine Fahrt
    static final class View {
        String id;
        long start, end, durMs = -1, moveMs = -1, savedWall;
        double km = Double.NaN, kmInt = Double.NaN, vmax = Double.NaN, avg = Double.NaN, rpmMax = Double.NaN;
        boolean kmOdo, complete = true, gps = true, hasPos, run, pause, hasSummary, clockBad;
        long samples = -1, gapMs, cutBytes = -1, salvaged = -1;
        int resumes;
        String endReason = "", error, timeSource = "Gerätezeit";
        Map<String, String> m = Collections.emptyMap();
    }

    static View view(TripReader.Item it, TripReader.Live live, TripReader.Detail d) {
        View v = new View();
        v.id = it.id;
        v.run = it.run; v.pause = it.pause;
        Map<String, String> m = it.sum;
        v.hasSummary = m != null;
        if (m != null) v.m = m;
        v.start = m != null ? FahrdatenStore.lng(m, "startMs", 0) : 0;
        if (v.start <= 0) v.start = FahrdatenStore.idTime(it.id);
        if (v.run && live != null && live.runStartWall > 0) v.start = live.runStartWall;
        v.end = m != null ? FahrdatenStore.lng(m, "endeMs", 0) : 0;
        if (m != null) {
            v.durMs = m.containsKey("dauerMs") ? FahrdatenStore.lng(m, "dauerMs", -1) : FahrdatenStore.lng(m, "dauerS", -1) * 1000;
            v.moveMs = m.containsKey("fahrzeitMs") ? FahrdatenStore.lng(m, "fahrzeitMs", -1) : FahrdatenStore.lng(m, "fahrzeitS", -1) * 1000;
            v.samples = FahrdatenStore.lng(m, "proben", -1);
            v.km = FahrdatenStore.dbl(m, "km", Double.NaN);
            v.kmInt = FahrdatenStore.dbl(m, "kmIntegriert", Double.NaN);
            v.kmOdo = "kmStand".equals(m.get("kmQuelle"));
            v.vmax = FahrdatenStore.dbl(m, "vmaxKmh", Double.NaN);
            v.rpmMax = FahrdatenStore.dbl(m, "rpmMax", Double.NaN);
            v.avg = v.moveMs > 0 ? FahrdatenStore.dbl(m, "vSchnittKmh", Double.NaN) : Double.NaN;
            v.complete = !"false".equals(m.get("vollstaendig"));
            v.endReason = m.get("endeGrund") == null ? "" : m.get("endeGrund");
            v.error = m.get("fehler");
            v.resumes = (int) FahrdatenStore.lng(m, "unterbrechungen", 0);
            v.gapMs = m.containsKey("lueckeMs") ? FahrdatenStore.lng(m, "lueckeMs", 0) : FahrdatenStore.lng(m, "lueckeS", 0) * 1000;
            v.gps = !"false".equals(m.get("gps"));
            v.hasPos = v.gps && FuelFetch.validPos(FahrdatenStore.dbl(m, "startLat", Double.NaN), FahrdatenStore.dbl(m, "startLon", Double.NaN));
            v.cutBytes = FahrdatenStore.lng(m, "abgeschnittenBytes", -1);
            v.salvaged = FahrdatenStore.lng(m, "gerettetBytes", -1);
            v.savedWall = FahrdatenStore.lng(m, "offenWandMs", 0);
            if (it.fromOpen) v.durMs = Math.max(v.durMs, FahrdatenStore.lng(m, "offenRelMs", -1));
        }
        if (v.samples == 0) {                                     // unbekannte Nullen ohne Messungen = fehlend
            v.km = v.kmInt = v.vmax = v.avg = v.rpmMax = Double.NaN; v.moveMs = -1;
        }
        if (d != null) {
            if (d.gpsOff) { v.gps = false; v.hasPos = false; }
            if ((m == null || v.samples <= 0) && d.derived.samples > 0) {   // ohne Zusammenfassung: zugaenglicher Teil der Messungen
                FahrdatenStore.Summary s = d.derived;
                v.samples = s.samples; v.kmInt = s.kmInt; v.km = FahrdatenStore.round(s.kmInt, 1); v.kmOdo = false;
                v.vmax = s.vmax; v.rpmMax = s.rpmMax; v.moveMs = s.moveMs;
                v.avg = s.moveMs > 0 ? FahrdatenStore.round(s.kmInt / (s.moveMs / 3_600_000.0), 1) : Double.NaN;
                if (v.durMs <= 0) v.durMs = d.lastMs;
            }
            if (!v.hasPos && !d.gpsOff) for (int i = 0; i < d.mN; i++) if (d.validPos(i)) { v.hasPos = true; break; }
        }
        if (v.run && live != null && live.runRelMs >= 0) v.durMs = live.runRelMs;
        // Geraeteuhr pruefen: vor 2020 oder GPS-Zeit ausserhalb der Fahrt -> GPS-Zeit als Quelle
        long gu = m == null ? 0 : FahrdatenStore.lng(m, "gpsUtcStart", 0);
        long endGuess = v.start + Math.max(0, v.durMs);
        boolean bad = v.start < CLOCK_MIN || (gu > 0 && (gu < v.start - 120_000 || gu > endGuess + 120_000));
        if (bad) {
            v.clockBad = true;
            if (d != null && d.gpsUtcVal > 0) { v.start = d.gpsUtcVal - d.gpsUtcAt; v.timeSource = "GPS-Zeit"; }
            else if (gu > 0) { v.start = gu; v.timeSource = "GPS-Zeit (ca.)"; }
            else v.timeSource = "Gerätezeit unsicher";
            if (v.end > 0 && v.durMs >= 0) v.end = v.start + v.durMs;
        }
        if (v.end <= 0 && v.durMs >= 0 && !v.run) v.end = v.start + v.durMs;
        return v;
    }

    /** {statusKey, statusText, Detailtext, caution 0/1} in der Statusfolge Läuft, Pausiert, Teilweise, Lücke, Ohne GPS, GPS-Spur. */
    static String[] status(View v, TripReader.Detail d) {
        if (v.run) return new String[]{"run", "Läuft", v.savedWall > 0 ? "Bis " + TripFmt.clock(v.savedWall) + " gespeichert" : "Noch nichts gespeichert", "0"};
        if (v.pause) return new String[]{"pause", "Pausiert", "Fortsetzbar" + (v.savedWall > 0 ? " · bis " + TripFmt.clock(v.savedWall) + " gespeichert" : ""), "1"};
        boolean tail = d != null && d.tailBad;
        if (!v.hasSummary || !v.complete || tail || v.cutBytes > 0 || v.error != null) {
            String why;
            if (tail) why = "Teilarchiv · letzter Block nicht lesbar (" + TripFmt.bytes(d.skippedBytes) + ")";
            else if (!v.hasSummary) why = "Zusammenfassung fehlt · Messungen aus dem Archiv";
            else if (v.cutBytes > 0) why = "Archiv repariert · " + TripFmt.bytes(v.cutBytes) + " abgeschnitten" + (v.salvaged > 0 ? ", " + TripFmt.bytes(v.salvaged) + " gerettet" : "");
            else if (v.error != null) why = "Fehler: " + TripFmt.text(v.error);
            else why = v.endReason.isEmpty() ? "Nicht vollständig gespeichert" : TripFmt.text(v.endReason);
            return new String[]{"part", "Teilweise", why, "1"};
        }
        if (v.resumes > 0) {
            String t = v.resumes == 1 ? "1 Lücke" : v.resumes + " Lücken";
            return new String[]{"gap", t, "Unterbrochen " + v.resumes + "× · " + TripFmt.dur(v.gapMs) + " ohne Aufzeichnung", "1"};
        }
        if (!v.gps || !v.hasPos) return new String[]{"nogps", "Ohne GPS", !v.gps ? "GPS-Aufzeichnung aus" : "Keine Positionen erfasst", "0"};
        return new String[]{"gps", "GPS-Spur", "", "0"};
    }

    static String kmText(View v) { return TripFmt.km(v.km, v.kmOdo); }

    static String kmSource(View v) { return Double.isNaN(v.km) ? "" : v.kmOdo ? "Kilometerstand" : "integriert"; }

    static String span(View v) { return TripFmt.span(v.start, v.end, v.run); }

    // ------------------------------------------------------------------ Sprit
    /**
     * v2.16: Liter aus den Motordaten der Fahrt (Zusammenfassung ab 2.16, sonst aus dem gelesenen Archiv: d.derived bzw.
     * model aus dem Zwischenspeicher der Liste), am Tank abgeglichen (cal, null = reines Modell). Keine Nutzereingabe.
     * v2.17: Preise je Sorte aus dem Zusatzdatensatz (FuelPlan) – Kosten fuer E5 und E10 (getankte Sorte unbekannt).
     */
    static FuelCalc.Result fuel(Map<String, String> sum, View v, FuelStore.Rec rec, FuelModel.Cal cal) { return fuel(sum, v, rec, cal, null); }

    static FuelCalc.Result fuel(Map<String, String> sum, View v, FuelStore.Rec rec, FuelModel.Cal cal, Model model) {
        FuelCalc.Distance dist = FuelCalc.distance(v.samples == 0 ? null : sum);
        Model m = Model.of(sum);
        if (m == null) m = model;
        double k = cal == null ? Double.NaN : cal.factor();
        FuelCalc.Quantity q = m == null ? FuelCalc.byModel(dist, -1, 0, k) : FuelCalc.byModel(dist, m.ul, m.gapMs + Math.max(0, v.gapMs), k);
        FuelCalc.Result r = FuelCalc.compute(q, null, null);
        r.c5 = FuelCalc.cost(q, rec == null ? null : rec.e5, false);
        r.c10 = FuelCalc.cost(q, rec == null ? null : rec.e10, true);
        FuelCalc.Cost lo = r.c10.cents >= 0 && (r.c5.cents < 0 || r.c10.cents <= r.c5.cents) ? r.c10 : r.c5;
        FuelCalc.Cost hi = lo == r.c10 ? r.c5 : r.c10;
        boolean prov = r.c5.provisional || r.c10.provisional;
        if (lo.cents >= 0) {
            r.amountCents = r.c5.cents >= 0 ? r.c5.cents : r.c10.cents;
            r.exact = r.c5.cents >= 0 ? r.c5.exact : r.c10.exact;
            r.primary = FuelCalc.fuelPrice(r.c5.cents >= 0 ? r.c5.f : r.c10.f, r.c5.cents < 0);
            r.quality = FuelCalc.Q_ESTIMATE;
            r.amountText = hi.cents >= 0 && hi.cents != lo.cents ? TripFmt.eur(lo.cents).replace(" €", "") + "–" + TripFmt.eur(hi.cents) : "ca. " + TripFmt.eur(lo.cents);
            r.qualityText = (prov ? "Vorläufig" : "Schätzung") + (r.c5.cents >= 0 ? " · E5 " + TripFmt.eur(r.c5.cents) : "") + (r.c10.cents >= 0 ? " · E10 " + TripFmt.eur(r.c10.cents) : "");
            r.status = (prov ? "Vorläufig · " : "Schätzung · ") + "Motordaten und " + priceWord(r);
        } else if (q.litersUL > 0 && q.complete) {
            r.status = "Preis offen" + (rec != null && !rec.why.isEmpty() ? " · " + rec.why : "");
            r.qualityText = r.status;
        }
        return r;
    }

    private static String priceWord(FuelCalc.Result r) {
        boolean reg = isRegional(r.c5.f) || isRegional(r.c10.f), de = !isRegional(r.c5.f) && r.c5.cents >= 0 || !isRegional(r.c10.f) && r.c10.cents >= 0;
        return reg && de ? "Start- und Bundespreis" : reg ? "Preis am Start" : "Bundesdurchschnitt";
    }

    private static boolean isRegional(FuelStore.Fuel f) {
        return f != null && f.price > 0 && (FuelStore.SRC_REGIONAL.equals(f.src) || FuelStore.SRC_CELL.equals(f.src) || FuelStore.SRC_V215.equals(f.src));
    }

    /** Herkunft einer Sorte (ohne Preis). */
    static String source(FuelStore.Fuel f) {
        if (f == null || f.price <= 0) return "offen";
        switch (f.src) {
            case FuelStore.SRC_REGIONAL: return "Tankerkönig · Ø " + f.n + " Stationen im " + f.radiusKm + "-km-Kreis am Start";
            case FuelStore.SRC_V215: return "Tankerkönig · Ø gleicher Stationssatz (v2.15)" + (f.radiusKm > 0 ? " · " + f.radiusKm + " km" : "");
            case FuelStore.SRC_CELL: return "Tankerkönig · Startumkreis vom " + dayText(f.day);
            case FuelStore.SRC_DAY: return "Ø Deutschland (Tankorakel-Tageswert)";
            case FuelStore.SRC_DAY_OLD: return "Ø Deutschland vom " + dayText(f.day) + " (Tankorakel)";
            case FuelStore.SRC_HISTORY: return "Ø Deutschland, Tagesmittel (Tankorakel-Historie)";
            default: return f.src;
        }
    }

    static String state(FuelStore.Fuel f) { return f == null || f.price <= 0 ? "offen" : f.fixed() ? "fest" : "vorläufig"; }

    /** "2026-12-29" -> "29.12.2026". */
    static String dayText(String d) {
        return d != null && d.matches("\\d{4}-\\d{2}-\\d{2}") ? d.substring(8, 10) + "." + d.substring(5, 7) + "." + d.substring(0, 4) : TripFmt.NONE;
    }

    /** v2.17 Zeile "Tankerkönig-Schlüssel" im Preisblatt (Tippen = Import von USB); vom Android-Teil gesetzt. */
    static volatile String keyLine = "Nicht hinterlegt · Tippen: von USB importieren";

    /** v2.16 Modellwert einer Fahrt (µL) und Luecke bei laufendem Motor. */
    static final class Model {
        final long ul, gapMs;
        Model(long ul, long gapMs) { this.ul = ul; this.gapMs = gapMs; }

        static Model of(Map<String, String> sum) {
            long ul = FuelModel.summaryUL(sum);
            return ul < 0 ? null : new Model(ul, FuelModel.summaryGapMs(sum));
        }

        /** Aus dem gelesenen Archiv (alte Fahrten ohne Modellwert); null bei Abbruch durch Groessengrenze oder ohne Drehzahl. */
        static Model of(TripReader.Detail d) {
            if (d == null || d.truncatedByLimit || d.derived.fuel.coveredMs <= 0) return null;
            long miss = d.derived.fuel.gapMs;
            if (d.tailBad) miss += Math.max(1, d.durMs() - d.lastMs);                 // unlesbarer Rest: Teilwert
            return new Model(Math.round(d.derived.fuel.ml * 1000), miss);
        }
    }

    /** v2.16 Hinweis in der Liste nach einem Loeschauftrag. */
    static String deleteNotice(String r) {
        if (FahrdatenStore.DEL_OK.equals(r) || FahrdatenStore.DEL_MISSING.equals(r)) return "Fahrt gelöscht";
        if (FahrdatenStore.DEL_RUNNING.equals(r)) return "Laufende Fahrt wird nicht gelöscht";
        return "Fahrt konnte nicht gelöscht werden";
    }

    // ------------------------------------------------------------------ Liste (setLines 5)
    static String listHead(int offset, int total, String state, String hint) {
        return "L\t" + offset + "\t" + total + "\t" + state + (hint == null ? "" : "\t" + TripFmt.f(hint));
    }

    static String listRow(View v, String[] st, FuelCalc.Result fr, String thumb) {
        String route;
        switch (st[0]) {
            case "run": route = "Unterwegs"; break;
            case "pause": route = "Pausiert · fortsetzbar"; break;
            case "part": route = "Teilweise gespeichert"; break;
            case "gap": route = st[1]; break;
            case "nogps": route = "Ohne GPS"; break;
            default: route = "GPS-Spur";
        }
        if (v.clockBad) route = v.timeSource + " · " + route;
        String avg = Double.isNaN(v.avg) ? TripFmt.NONE : TripFmt.unit(v.avg, 1, "km/h");
        return "T\t" + v.id + "\t" + TripFmt.date(v.start) + "\t" + span(v) + "\t" + TripFmt.f(route) + "\t" + kmText(v) + "\t"
                + TripFmt.dur(v.durMs) + "\t" + avg + "\t" + fr.amountText + "\t" + fr.litersText
                + (fr.c5.provisional || fr.c10.provisional ? " · vorläufig" : "") + "\t" + st[0] + "\t"
                + (st[0].equals("ok") ? "" : st[1]) + "\t" + (thumb == null ? "" : thumb);
    }

    // ------------------------------------------------------------------ Detail (setLines 6)
    static List<String> detail(int req, TripReader.Detail d, View v, FuelCalc.Result fr, FuelStore.Rec rec, FuelModel.Cal cal) {
        List<String> o = new ArrayList<>(600);
        o.add("D\t" + req + "\t" + v.id + "\tok");
        head(o, v, d, fr);
        route(o, d, v);
        for (TripReader.Series s : TripReader.series(d)) o.add(plot(s));
        for (TripReader.Row r : TripReader.events(d, EVENTS_MAX))
            o.add("E\t" + TripFmt.rel(r.ms) + "\t" + TripFmt.clockS(v.start + r.ms) + "\t" + TripFmt.f(r.text) + "\t" + r.origin + "\t" + r.kind);
        for (TripReader.Ev e : d.raw) o.add("X\t" + e.ms + "\t" + TripFmt.f(e.name) + "\t" + TripFmt.f(e.value));
        fuelLines(o, v, fr, rec, cal);
        quality(o, d, v);
        return o;
    }

    /**
     * v2.19 Zwischenstand der laufenden Fahrt (hoechstens 1 Hz, ohne Datei-I/O gebaut): nur Kopf, Status, Werte, Strecke und
     * Sprit – der Renderer fuehrt sie in die geoeffnete Fahrt zusammen ("live"), Verlauf/Ereignisse bleiben vom Oeffnen.
     */
    static List<String> live(int req, View v, FuelCalc.Result fr, FuelStore.Rec rec, FuelModel.Cal cal) {
        List<String> o = new ArrayList<>(48);
        o.add("D\t" + req + "\t" + v.id + "\tlive");
        head(o, v, null, fr);
        fuelLines(o, v, fr, rec, cal);
        return o;
    }

    private static void head(List<String> o, View v, TripReader.Detail d, FuelCalc.Result fr) {
        String[] st = status(v, d);
        o.add("H\t" + TripFmt.date(v.start) + " / " + span(v));
        o.add("S\t" + st[1] + "\t" + st[3] + "\t" + TripFmt.f(st[2]));
        o.add("O\tDatum\t" + TripFmt.date(v.start));
        o.add("O\tZeitspanne\t" + span(v) + (v.clockBad ? " · " + v.timeSource : ""));
        o.add("O\tStrecke\t" + kmText(v) + (kmSource(v).isEmpty() ? "" : " · " + kmSource(v)));
        o.add("O\tDauer\t" + TripFmt.dur(v.durMs));
        o.add("O\tFahrzeit\t" + (v.moveMs > 0 ? TripFmt.dur(v.moveMs) : TripFmt.NONE));
        o.add("O\tØ in Bewegung\t" + (Double.isNaN(v.avg) ? TripFmt.NONE : TripFmt.unit(v.avg, 1, "km/h")));
        o.add("O\tSpitze\t" + (Double.isNaN(v.vmax) ? TripFmt.NONE : TripFmt.unit(v.vmax, 0, "km/h")));
        o.add("O\tKosten\t" + fr.amountText);
        if (fr.q.litersUL > 0) o.add("O\tLiter\t" + fr.litersText);
        o.add("K\t" + kmText(v) + "\t" + kmSource(v));
    }

    private static void route(List<String> o, TripReader.Detail d, View v) {
        TripReader.Route r = TripReader.route(d, TripReader.DETAIL_PTS, DETAIL_TOL);
        if (r.gpsOff || !v.gps) { o.add("R\t"); o.add("RN\tKeine Positionen erfasst"); return; }
        if (r.validPoints == 0) {
            double a = FahrdatenStore.dbl(v.m, "startLat", Double.NaN), b = FahrdatenStore.dbl(v.m, "startLon", Double.NaN);
            double c = FahrdatenStore.dbl(v.m, "zielLat", Double.NaN), e = FahrdatenStore.dbl(v.m, "zielLon", Double.NaN);
            if (FuelFetch.validPos(a, b) && FuelFetch.validPos(c, e)) {
                TripReader.Detail p = new TripReader.Detail();
                p.mMs = new int[]{0, 1}; p.lat = new double[]{a, c}; p.lon = new double[]{b, e}; p.mN = 2;
                p.brk = new int[]{1}; p.brkN = 1;                   // zwei Einzelpunkte, keine erfundene Verbindung
                o.add("R\t" + TripReader.encode(TripReader.route(p, TripReader.DETAIL_PTS, DETAIL_TOL)));
                o.add("RN\tNur Endpunkte");
            } else { o.add("R\t"); o.add("RN\tKeine Positionen erfasst"); }
            return;
        }
        o.add("R\t" + TripReader.encode(r));
        // v2.19: nur Uhrzeiten des ersten und letzten Fixes, keine Koordinaten mehr in der Detailansicht (Karte kommt aus tripGeo)
        o.add("RT\t" + TripFmt.clockS(v.start + d.mMs[r.firstI]) + "\t" + TripFmt.clockS(v.start + d.mMs[r.lastI]));
    }

    static String plot(TripReader.Series s) {
        double lo, hi;
        String maxText;
        switch (s.key) {
            case "kmh": case "gpsKmh": lo = 0; hi = up(s.max, 20); maxText = "Maximum " + TripFmt.unit(s.max, 0, s.unit); break;
            case "rpm": lo = 0; hi = up(s.max, 1000); maxText = "Maximum " + TripFmt.unit(s.max, 0, s.unit); break;
            case "tankL": lo = 0; hi = up(s.max, 10); maxText = range(s, 0); break;
            case "spannungV": lo = Math.floor(s.min * 2) / 2 - 0.5; hi = Math.ceil(s.max * 2) / 2 + 0.5; maxText = range(s, 1); break;
            case "aussenC": lo = Math.floor(s.min) - 1; hi = Math.ceil(s.max) + 1; maxText = range(s, 1); break;
            case "hoeheM": lo = Math.floor(s.min / 50) * 50; hi = Math.ceil(s.max / 50) * 50; if (hi <= lo) hi = lo + 50; maxText = range(s, 0); break;
            default: lo = Math.min(0, Math.floor(s.min / 10) * 10); hi = up(s.max, s.key.equals("drehmomentNm") ? 50 : 10);
                maxText = "Maximum " + TripFmt.unit(s.max, s.dec, s.unit);
        }
        if (hi <= lo) hi = lo + 1;
        StringBuilder b = new StringBuilder(BUCKETS_CHARS);
        b.append("P\t").append(s.key).append('\t').append(s.label).append('\t').append(s.unit).append('\t').append(maxText).append('\t')
         .append(s.durMs).append('\t');
        Kombi.num(b, (float) lo, 1).append('\t');
        Kombi.num(b, (float) hi, 1).append('\t');
        for (int i = 0; i < TripReader.BUCKETS; i++) {
            if (i > 0) b.append(',');
            if (Float.isNaN(s.bmin[i])) continue;
            Kombi.num(b, s.bmin[i], s.dec).append(':');
            Kombi.num(b, s.bmax[i], s.dec);
        }
        return b.toString();
    }

    private static final int BUCKETS_CHARS = 8 * 1024;

    private static double up(float v, double step) { return Math.max(step, Math.ceil(Math.max(0, v) / step) * step); }

    private static String range(TripReader.Series s, int dec) {
        return "Bereich " + TripFmt.num(s.min, dec) + TripFmt.DASH + TripFmt.num(s.max, dec) + " " + s.unit;
    }

    // ------------------------------------------------------------------ Sprit-Zeilen
    static void fuelLines(List<String> o, View v, FuelCalc.Result fr, FuelStore.Rec rec, FuelModel.Cal cal) {
        o.add("FB\t" + fr.amountText + "\t" + TripFmt.f(fr.qualityText));
        // v2.16: Verbrauchsquelle statt Profil-Eingabe (Tippen oeffnet die Details)
        String fm = "modell".equals(fr.q.source)
                ? "Motordaten · " + (Double.isNaN(fr.q.factor) ? (cal != null && cal.implausible() ? "Tankabgleich unplausibel" : "Tankabgleich sammelt")
                                                               : "Tankabgleich ×" + TripFmt.num(fr.q.factor, 2))
                : fr.q.reason;
        o.add("FM\t" + TripFmt.f(fm));
        String verbrauch = fr.litersText + (fr.q.litersUL > 0 && !fr.q.complete ? " · Teilwert" : "");
        o.add("F\tVerbrauch\t" + verbrauch + "\t0");
        // v2.17: je Sorte Kosten und €/L (Tippen -> Preisquelle), Sorte des Tanks unbekannt -> beide
        for (FuelCalc.Cost c : new FuelCalc.Cost[]{fr.c5, fr.c10}) {
            String sorte = c.ten ? "E10" : "E5";
            String val = c.f.price > 0 ? (c.cents >= 0 ? TripFmt.eur(c.cents) + " · " : "") + TripFmt.perLiter(c.f.price) : "Preis offen";
            o.add("F\t" + sorte + " · " + state(c.f) + "\t" + val + "\t1");
        }
        o.add("F\tDurchschnitt\t" + fr.l100Text + "\t0");
        o.add("F\tStatus\t" + TripFmt.f(fr.status) + "\t0");
        String prof = "modell".equals(fr.q.source) ? "Motordaten" + (Double.isNaN(fr.q.factor) ? "" : " · Tankabgleich ×" + TripFmt.num(fr.q.factor, 2)) : fr.q.reason;
        o.add("F\tHerkunft\t" + TripFmt.f(prof + " · E5 " + source(fr.c5.f) + " · E10 " + source(fr.c10.f)) + "\t0");
        FuelStore.Fuel any = fr.c5.f.price > 0 ? fr.c5.f : fr.c10.f;
        if (any.price > 0) {
            o.add("FS\tStand " + dayText(any.day) + " · " + source(any) + " · " + state(any));
            o.add("FS\t" + FuelCalc.ATTRIBUTION);
        } else o.add("FS\t" + TripFmt.f(fr.status.isEmpty() ? "Preis offen" : fr.status));
        String way = rechenweg(fr);
        if (way != null) o.add("FS\tRechenweg: " + way);
        // Verbrauchsquelle
        o.add("FQ\tQuelle\t" + ("modell".equals(fr.q.source) ? "Motordaten · Drehzahl × Leistung + Reibung, Schubabschaltung" : TripFmt.f(fr.q.reason)));
        o.add("FQ\tModell\t" + ("modell".equals(fr.q.source) ? TripFmt.liters(fr.q.modelUL, 2) + " · " : "") + FuelModel.paramText());
        o.add("FQ\tTankabgleich\t" + (cal == null ? "Noch nicht berechnet" : cal.text()));
        double t0 = FahrdatenStore.dbl(v.m, "tankStartL", Double.NaN), t1 = FahrdatenStore.dbl(v.m, "tankEndeL", Double.NaN);
        o.add("FQ\tTankstand Anfang/Ende\t" + TripFmt.unit(t0, 0, "L") + " / " + TripFmt.unit(t1, 0, "L")
                + (Double.isNaN(t0) && Double.isNaN(t1) ? "" : " · gerundet, kein Verbrauchszähler"));
        o.add("FQ\tStrecke\t" + (fr.q.dist.meters >= 0 ? TripFmt.km(fr.q.dist.meters / 1000.0, "kmStand".equals(fr.q.dist.source)) + " · " + fr.q.dist.label : TripFmt.NONE));
        // Preisquelle (hoechstens 8 Zeilen im Blatt)
        for (FuelCalc.Cost c : new FuelCalc.Cost[]{fr.c5, fr.c10}) {
            FuelStore.Fuel f = c.f;
            o.add("FP\t" + (c.ten ? "E10" : "E5") + "\t" + (f.price > 0 ? TripFmt.perLiter(f.price) + " · " + state(f) + " · " + TripFmt.f(source(f)) : "offen"));
        }
        String stand = TripFmt.NONE;
        if (any.price > 0) stand = dayText(any.day) + (any.at > 0 ? " · Abruf " + TripFmt.date(any.at) + " " + TripFmt.clock(any.at) + " " + TripFmt.zone(any.at) : "");
        o.add("FP\tStand\t" + stand);
        o.add("FP\tKosten E5 / E10\t" + TripFmt.eur(fr.c5.cents) + " / " + TripFmt.eur(fr.c10.cents) + " · Sorte unbekannt, Liter × €/L, auf Cent gerundet");
        String ort = rec == null ? TripFmt.NONE : FuelStore.CELL_EXACT.equals(rec.cell) ? "Fix bis Fahrtstart · auf 0,01° gerundet"
                : FuelStore.CELL_APPROX.equals(rec.cell) ? "angenähert (erster Fix bis 60 s nach Start) · 0,01°"
                : FuelStore.CELL_NO.equals(rec.cell) ? "keiner · nur Bundeswert" : "wird gesucht";
        o.add("FP\tStartort\t" + ort);
        o.add("FP\tRegional\t" + TripFmt.f(rec == null ? "Kein Preisdatensatz" : regionalText(rec)));
        o.add("FP\tTankerkönig-Schlüssel\t" + TripFmt.f(keyLine));
        o.add("FP\tQuellen\tTankerkönig / MTS-K · Tankorakel (Rohdaten Tankerkönig / MTS-K) · CC BY 4.0 " + FuelFetch.LICENSE + " · eigene Mittelwert- und Kostenberechnung");
    }

    static String regionalText(FuelStore.Rec r) {
        if ("fertig".equals(r.regional)) return r.why.isEmpty() ? "Abgerufen (" + r.attempts + " Versuch" + (r.attempts == 1 ? ")" : "e)") : r.why;
        if ("offen".equals(r.regional)) return r.why.isEmpty() ? "Offen · nur mit Schlüssel und Freischaltung" : r.why;
        return r.why.isEmpty() ? "Kein Abruf" : r.why;
    }

    /**
     * v2.17 je Sorte: "2,50 L (Motordaten) × 1,905 €/L = 4,7625 € → 4,76 € (E5); 2,50 L × 1,846 €/L = 4,615 € → 4,62 € (E10)";
     * ohne Sortenkosten der Einzelpreis der Rechenkette (compute mit Vergleichspreis). null ohne Betrag.
     */
    static String rechenweg(FuelCalc.Result fr) {
        StringBuilder b = new StringBuilder();
        for (FuelCalc.Cost c : new FuelCalc.Cost[]{fr.c5, fr.c10}) {
            if (c.exact == null) continue;
            boolean first = b.length() == 0;
            if (!first) b.append("; ");
            b.append(TripFmt.liters(fr.q.litersUL, 2)).append(first ? source(fr) : "")
             .append(" × ").append(TripFmt.dec(java.math.BigDecimal.valueOf(c.f.price, 6), 3)).append(" €/L = ")
             .append(TripFmt.dec(c.exact, Math.max(2, Math.min(6, c.exact.stripTrailingZeros().scale())))).append(" € → ")
             .append(TripFmt.eur(c.cents)).append(c.ten ? " (E10)" : " (E5)");
        }
        if (b.length() > 0) return b.toString();
        if (fr.exact == null || fr.primary == null || fr.primary.microPerL <= 0) return null;
        if ("modell".equals(fr.q.source))
            return TripFmt.liters(fr.q.litersUL, 2) + source(fr) + " × " + TripFmt.dec(java.math.BigDecimal.valueOf(fr.primary.microPerL, 6), 3) + " €/L = "
                    + TripFmt.dec(fr.exact, Math.max(2, Math.min(6, fr.exact.stripTrailingZeros().scale()))) + " € → " + fr.amountText;
        if (fr.q.dist.meters <= 0 || fr.q.profileUL100 <= 0) return null;
        return TripFmt.dec(java.math.BigDecimal.valueOf(fr.q.dist.meters, 3), 1) + " km × "
                + TripFmt.dec(java.math.BigDecimal.valueOf(fr.q.profileUL100, 6), 1) + " L/100 km × "
                + TripFmt.dec(java.math.BigDecimal.valueOf(fr.primary.microPerL, 6), 3) + " €/L = "
                + TripFmt.dec(fr.exact, Math.max(2, Math.min(6, fr.exact.stripTrailingZeros().scale()))) + " € → " + fr.amountText;
    }

    private static String source(FuelCalc.Result fr) {
        return "modell".equals(fr.q.source) ? " (Motordaten" + (Double.isNaN(fr.q.factor) ? "" : " ×" + TripFmt.num(fr.q.factor, 2)) + ")" : "";
    }

    // ------------------------------------------------------------------ Datei & Qualitaet
    static void quality(List<String> o, TripReader.Detail d, View v) {
        Map<String, String> m = v.m;
        o.add("Q\tDatei\t" + v.id + ".csv.gz · " + TripFmt.bytes(d.csvBytes));
        String fmt = m.get("format") != null ? m.get("format") : d.fmt;
        String ver = m.get("version") != null ? m.get("version") : d.appVersion;
        o.add("Q\tFormat\t" + (fmt == null || fmt.isEmpty() ? TripFmt.NONE : "v" + fmt) + (ver == null || ver.isEmpty() ? "" : " · App " + ver));
        if (m.containsKey("proben")) o.add("Q\tProben\t" + TripFmt.num(FahrdatenStore.lng(m, "proben", 0), 0));
        if (m.containsKey("fahrtRegel")) o.add("Q\tFahrtregel\t" + TripFmt.f(m.get("fahrtRegel")));
        if (m.containsKey("unterbrechungen")) o.add("Q\tUnterbrechungen\t" + FahrdatenStore.lng(m, "unterbrechungen", 0));
        if (m.containsKey("lueckeMs")) o.add("Q\tLücke\t" + TripFmt.dur(FahrdatenStore.lng(m, "lueckeMs", 0)) + " (" + TripFmt.num(FahrdatenStore.lng(m, "lueckeMs", 0), 0) + " ms)");
        else if (m.containsKey("lueckeS")) o.add("Q\tLücke\t" + TripFmt.dur(FahrdatenStore.lng(m, "lueckeS", 0) * 1000));
        if (m.containsKey("vollstaendig")) o.add("Q\tVollständig\t" + ("false".equals(m.get("vollstaendig")) ? "Nein" : "Ja"));
        if (m.containsKey("endeGrund")) o.add("Q\tEndegrund\t" + (m.get("endeGrund") == null || m.get("endeGrund").isEmpty() ? TripFmt.NONE : TripFmt.f(TripFmt.text(m.get("endeGrund")))));
        if (m.containsKey("fehler")) o.add("Q\tFehler\t" + TripFmt.f(TripFmt.text(String.valueOf(m.get("fehler")))));
        if (m.containsKey("archivGeprueft")) o.add("Q\tArchiv geprüft\t" + ("true".equals(m.get("archivGeprueft")) ? "Ja" : "Nein"));
        if (m.containsKey("abgeschnittenBytes")) o.add("Q\tAbgeschnitten\t" + TripFmt.num(FahrdatenStore.lng(m, "abgeschnittenBytes", 0), 0) + " Bytes");
        if (m.containsKey("gerettetBytes")) o.add("Q\tGerettet\t" + TripFmt.num(FahrdatenStore.lng(m, "gerettetBytes", 0), 0) + " Bytes");
        if (!v.hasSummary) o.add("Q\tZusammenfassung\tFehlt · Werte aus dem lesbaren Archiv");
        else if (v.run || v.pause) o.add("Q\tZusammenfassung\tGesicherter Zwischenstand");
        o.add("Q\tGPS-Aufzeichnung\t" + (v.gps ? "An" : "Aus"));
        o.add("Q\tZeitquelle\t" + v.timeSource);
        o.add("Q\tGelesen\tS " + TripFmt.num(d.sN, 0) + " · M " + TripFmt.num(d.mN, 0) + " · E " + TripFmt.num(d.eTotal, 0) + " Zeilen");
        o.add("Q\tGzip-Blöcke\t" + d.members + (d.tailBad ? " · letzter nicht lesbar" : d.pending ? " · Rest ausstehend" : ""));
        o.add("Q\tFehlerhafte Zeilen\t" + d.badLines);
    }

    // ------------------------------------------------------------------ Messwerte am Cursor (setLines 7)
    static List<String> window(int req, TripReader.Detail d, View v, long ms) {
        List<String> o = new ArrayList<>(40);
        long dur = d.durMs();
        if (ms < 0) ms = 0;
        if (ms > dur) ms = dur;
        o.add("W\t" + req + "\t" + v.id + "\t" + ms + "\t" + TripFmt.rel(ms) + "\t" + TripFmt.clockS(v.start + ms));
        int si = TripReader.sAt(d, ms), mi = TripReader.mAt(d, ms);
        String so = si >= 0 ? off(ms - d.sMs[si]) : "", mo = mi >= 0 ? off(ms - d.mMs[mi]) : "";
        o.add("V\tTempo\t" + (si >= 0 ? TripFmt.unit(d.sKmh[si], 0, "km/h") + so : TripFmt.NONE));
        o.add("V\tDrehzahl\t" + (si >= 0 ? TripFmt.unit(d.sRpm[si], 0, "U/min") + so : TripFmt.NONE));
        o.add(mv(d, mi, TripReader.TANK, 0, "L", "Tankstand", mo));
        o.add(mv(d, mi, TripReader.VOLT, 1, "V", "Spannung", mo));
        o.add(mv(d, mi, TripReader.KW, 1, "kW", "Leistung · Modell", mo));
        o.add(mv(d, mi, TripReader.NM, 0, "Nm", "Moment · Modell", mo));
        o.add(state(d, mi, TripReader.LICHT, "Licht", "Ein", "Aus", mo));
        o.add(state(d, mi, TripReader.GURT_B, "Beifahrergurt", "Nicht angelegt", "Angelegt", mo));
        o.add(state(d, mi, TripReader.GURT_F, "Fahrergurt", "Nicht angelegt", "Angelegt", mo));
        o.add("V\tTüren\t" + doors(d, mi) + (mi >= 0 && !doors(d, mi).equals("Unbekannt") ? mo : ""));
        o.add(state(d, mi, TripReader.HANDBREMSE, "Handbremse", "Angezogen", "Gelöst", mo));
        o.add(state(d, mi, TripReader.RUECK, "Rückwärtsgang", "Eingelegt", "Nein", mo));
        o.add(state(d, mi, TripReader.SITZ_B, "Beifahrersitz", "Besetzt", "Frei", mo));
        o.add(mv(d, mi, TripReader.AUSSEN, 1, "°C", "Außentemperatur", mo));
        o.add(mv(d, mi, TripReader.ODO, 0, "km", "Kilometerstand", mo));
        o.add(mv(d, mi, TripReader.ACC, 2, "m/s²", "Beschleunigung · Modell", mo));
        o.add(mv(d, mi, TripReader.LIMIT, 0, "km/h", "Tempolimit · Anzeige", mo));
        o.add(state(d, mi, TripReader.WARN, "Tempowarnung", "Ja", "Nein", mo));
        o.add(mv(d, mi, TripReader.GPSKMH, 1, "km/h", "GPS-Tempo", mo));
        if (!d.gpsOff) {
            o.add(mv(d, mi, TripReader.ALT, 0, "m", "Höhe", mo));
            o.add(mv(d, mi, TripReader.KURS, 0, "°", "Kurs", mo));
            o.add("V\tPosition\t" + (mi >= 0 && d.validPos(mi) ? TripFmt.pos(d.lat[mi], d.lon[mi]) + mo : TripFmt.NONE));
        }
        o.add(mv(d, mi, TripReader.SATS, 0, "", "Satelliten", mo));
        o.add(mv(d, mi, TripReader.LENKUNG, 1, "°", "Lenkwinkel", mo));
        o.add(mv(d, mi, TripReader.DIMMER, 0, "", "Dimmer", mo));
        o.add("V\tGerätezeit\t" + (mi >= 0 && d.mWall[mi] > 0 ? TripFmt.clockS(d.mWall[mi]) + mo : TripFmt.NONE));
        return o;
    }

    private static String off(long dt) { return dt >= 100 ? " · " + TripFmt.MINUS + TripFmt.secs(dt) : ""; }

    private static String mv(TripReader.Detail d, int mi, int col, int dec, String unit, String label, String mo) {
        float x = mi >= 0 && d.mv[col].length > mi ? d.mv[col][mi] : Float.NaN;
        String val = Float.isNaN(x) ? TripFmt.NONE : (unit.isEmpty() ? TripFmt.num(x, dec) : TripFmt.unit(x, dec, unit)) + mo;
        return "V\t" + label + "\t" + val;
    }

    private static String state(TripReader.Detail d, int mi, int col, String label, String on, String off, String mo) {
        float x = mi >= 0 && d.mv[col].length > mi ? d.mv[col][mi] : Float.NaN;
        return "V\t" + label + "\t" + (Float.isNaN(x) ? "Unbekannt" : (x != 0 ? on : off) + mo);
    }

    private static final String[] DOOR_SHORT = {"VL", "VR", "HL", "HR", "Heck", "Haube"};

    private static String doors(TripReader.Detail d, int mi) {
        if (mi < 0) return "Unbekannt";
        float t = d.mv[TripReader.TUEREN][mi], k = d.mv[TripReader.TUEREN_OK][mi];
        if (Float.isNaN(t)) return "Unbekannt";
        int a = (int) t;
        if (!d.hasDoorMask) return String.format(Locale.ROOT, "Rohwert 0x%02x", a);
        int known = Float.isNaN(k) ? 0 : (int) k;
        if (known == 0) return "Unbekannt";
        List<String> open = new ArrayList<>();
        for (int b = 0; b < 6; b++) if ((known & (1 << b)) != 0 && (a & (1 << b)) != 0) open.add(DOOR_SHORT[b]);
        if (!open.isEmpty()) return String.join(", ", open) + " offen";
        return (known & 0x3f) == 0x3f ? "Alle zu" : "Bekannte zu";
    }
}
