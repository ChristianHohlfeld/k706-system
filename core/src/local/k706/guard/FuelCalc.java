package local.k706.guard;

import java.math.BigDecimal;
import java.math.RoundingMode;
import java.util.*;

/**
 * v2.15 Sprit je Fahrt (K706-Design §5 "Sprit" A/B/C) – reine Rechenlogik ohne Android und ohne Netz (Host-Test FuelCalcTest).
 *
 *  - Festkomma: Menge in µL (long), Preis in µEUR/L (long), Produkte mit BigDecimal; Euro = µL × µEUR/L / 10^12,
 *    kaufmaennisch auf Cent erst ganz am Ende. Mehrere Abschnitte erst addieren, dann runden.
 *  - v2.16: Verbrauch aus den Motordaten der Fahrt (FuelModel: Drehzahl x Motorleistung, Reibung, Wirkungsgrad), am
 *    Tankstand abgeglichen – keine Nutzereingabe mehr. byProfile bleibt als reine Rechenfunktion (Tests, Vergleich).
 *  - Verbrauch nur aus einer echten Messung (heute keine validierte Quelle) oder aus dem vom Nutzer gesetzten Profil
 *    (L/100 km). Ohne Profil keine Liter ("Verbrauchsprofil fehlt"), nie ein erfundener Standardwert.
 *    L/100 km bleibt bei 0 km leer, bei reiner Standzeit liefert nur eine Messung Liter.
 *  - Strecke: Summary km/kmQuelle respektieren (Kilometerstand nur bei Differenz >= 5 und < 2000 km, sonst integriert).
 *  - Preis: Beleg (Bestand mit gleitendem Einstandspreis) vor Marktpreis. v2.17: Marktpreis je Sorte einzeln (fuelMean:
 *    kleinster Kreis 5/10/20 km mit >= 3 Stationen dieser Sorte) oder Bundeswert (FuelPlan); Kosten je Sorte (cost), kein
 *    Mischpreis aus E5 und E10 mehr.
 *  - Qualitaet = die schwaechere beider Quellen; Schaetzungen mit "ca.", keine "0,00 €" als Ersatz, Datenluecke = keine
 *    Gesamtsumme.
 */
final class FuelCalc {
    static final int ALGO = 1;
    static final String ATTRIBUTION = "Preise: Tankerkönig / MTS-K bzw. Tankorakel (Rohdaten Tankerkönig / MTS-K), CC BY 4.0 · eigene Mittelwert- und Kostenberechnung";
    /** Qualitaetsstufen: 3 = zugeordnet (Messmenge + vollstaendig preisbekannter Bestand), 1 = Schaetzung, 0 = fehlt. */
    static final int Q_ASSIGNED = 3, Q_ESTIMATE = 1, Q_NONE = 0;
    static final int[] RADII_KM = {5, 10, 20};
    static final int MIN_STATIONS = 3;
    /** Plausible Literpreise (µEUR/L) fuer E5/E10 in Deutschland; ausserhalb = Station auslassen. */
    static final long PRICE_MIN = 500_000, PRICE_MAX = 5_000_000;

    private FuelCalc() {}

    // ------------------------------------------------------------------ Zahlen
    private static final BigDecimal E6 = BigDecimal.valueOf(1_000_000), E12 = BigDecimal.valueOf(1_000_000_000_000L);

    /** Dezimaltext ("1.819", "1,819") -> µ-Einheiten, -1 bei ungueltig. */
    static long micro(String s) {
        if (s == null) return -1;
        s = s.trim().replace(',', '.');
        if (s.isEmpty() || s.equals("null") || s.equals("false") || s.equals("true")) return -1;
        try {
            BigDecimal b = new BigDecimal(s);
            if (b.signum() < 0) return -1;
            return b.multiply(E6).setScale(0, RoundingMode.HALF_UP).longValueExact();
        } catch (ArithmeticException | NumberFormatException e) { return -1; }
    }

    /** Profil L/100 km (Nutzerangabe) -> µL je 100 km; -1 wenn fehlend/unplausibel (0 < x < 100). */
    static long profile(float l100) {
        if (Float.isNaN(l100) || Float.isInfinite(l100) || !(l100 > 0) || !(l100 < 100)) return -1;
        return micro(Float.toString(l100));                 // 6.7f -> "6.7" -> 6 700 000 (kein Binaerrest)
    }

    /** Euro (exakt) aus µL und µEUR/L. */
    static BigDecimal euros(long ul, long microPerL) {
        return BigDecimal.valueOf(ul).multiply(BigDecimal.valueOf(microPerL)).divide(E12);
    }

    /** Kaufmaennisch auf Cent. */
    static long cents(BigDecimal eur) { return eur.setScale(2, RoundingMode.HALF_UP).movePointRight(2).longValueExact(); }

    // ------------------------------------------------------------------ A · Strecke und Verbrauch
    static final class Distance {
        long meters = -1;
        /** "kmStand" | "integriert" | null */
        String source;
        String label = "Strecke fehlt";
    }

    /** Strecke aus der Zusammenfassung (km/kmQuelle respektieren, Kilometerstand nur bei 5 <= Differenz < 2000 km). */
    static Distance distance(Map<String, String> sum) {
        Distance d = new Distance();
        if (sum == null) return d;
        long o0 = FahrdatenStore.lng(sum, "kmStandStart", -1), o1 = FahrdatenStore.lng(sum, "kmStandEnde", -1);
        boolean odoOk = o0 >= 0 && o1 >= o0 && o1 - o0 >= 5 && o1 - o0 < 2000;
        String q = sum.get("kmQuelle");
        if (odoOk && (q == null || q.equals("kmStand"))) {
            d.meters = (o1 - o0) * 1000; d.source = "kmStand"; d.label = "Kilometerstand";
            return d;
        }
        double ki = FahrdatenStore.dbl(sum, "kmIntegriert", Double.NaN);
        if (Double.isNaN(ki) && "integriert".equals(q)) ki = FahrdatenStore.dbl(sum, "km", Double.NaN);
        if (!Double.isNaN(ki) && ki >= 0) {
            d.meters = Math.round(ki * 1000); d.source = "integriert"; d.label = "integriert";
        }
        return d;
    }

    static final class Quantity {
        /** "messwert" | "profil" | "keine" */
        String source = "keine";
        long litersUL = -1;
        /** Unabgedeckte Fahrtzeit (ms) ohne durchgaengigen Zaehler -> Teilwert ohne Gesamtsumme. */
        long missingMs;
        boolean complete;
        int quality = Q_NONE;
        long profileUL100 = -1;
        /** v2.16: Modellwert vor dem Tankabgleich (µL) und angewandter Faktor (NaN = reines Modell). */
        long modelUL = -1; double factor = Double.NaN;
        Distance dist = new Distance();
        String reason = "Nicht erfasst";
    }

    /**
     * Schaetzung aus dem Nutzerprofil: Liter = Strecke × Profil / 100. gapMs = Unterbrechungen der Aufzeichnung; mit
     * Kilometerstand (durchgaengiger Zaehler) bleibt die Strecke vollstaendig, integriert wird sie zum Teilwert.
     */
    static Quantity byProfile(Distance d, long profUL100, long gapMs) {
        Quantity q = new Quantity();
        q.dist = d; q.profileUL100 = profUL100; q.source = "profil";
        if (profUL100 <= 0) { q.source = "keine"; q.reason = "Verbrauchsprofil fehlt"; return q; }
        if (d == null || d.meters < 0) { q.reason = "Strecke fehlt"; return q; }
        if (d.meters == 0) { q.reason = "Keine Strecke · nur eine Messung liefert Liter"; return q; }
        q.litersUL = BigDecimal.valueOf(d.meters).multiply(BigDecimal.valueOf(profUL100))
                .divide(BigDecimal.valueOf(100_000), 0, RoundingMode.HALF_UP).longValueExact();
        q.missingMs = "kmStand".equals(d.source) ? 0 : Math.max(0, gapMs);
        q.complete = q.missingMs == 0;
        q.quality = Q_ESTIMATE;
        q.reason = q.complete ? "Profil" : "Teilwert · " + TripFmt.dur(q.missingMs) + " fehlen";
        return q;
    }

    /**
     * v2.16 Verbrauch aus den Motordaten (FuelModel), optional mit Tankabgleich (factor, NaN = reines Modell). gapMs =
     * Zeit ohne Daten bei laufendem Motor (Modell-Luecken + Unterbrechungen der Aufzeichnung) -> Teilwert ohne Betrag.
     */
    static Quantity byModel(Distance d, long modelUL, long gapMs, double factor) {
        Quantity q = new Quantity();
        q.dist = d == null ? new Distance() : d; q.source = "modell";
        if (modelUL < 0) { q.source = "keine"; q.reason = "Keine Motordaten"; return q; }
        q.modelUL = modelUL; q.factor = factor;
        q.litersUL = Double.isNaN(factor) ? modelUL : Math.round(modelUL * factor);
        q.missingMs = Math.max(0, gapMs);
        q.complete = q.missingMs == 0;
        q.quality = Q_ESTIMATE;
        q.reason = q.complete ? "Motordaten" : "Teilwert · " + TripFmt.dur(q.missingMs) + " fehlen";
        return q;
    }

    /** Echte Messmenge (kuenftige validierte Quelle); ohne durchgaengigen Zaehler macht jede Luecke einen Teilwert. */
    static Quantity measured(long litersUL, long missingMs, boolean continuousCounter, Distance d) {
        Quantity q = new Quantity();
        q.source = "messwert"; q.litersUL = litersUL; q.dist = d == null ? new Distance() : d;
        q.missingMs = continuousCounter ? 0 : Math.max(0, missingMs);
        q.complete = litersUL >= 0 && q.missingMs == 0;
        q.quality = q.complete ? Q_ASSIGNED : Q_NONE;
        q.reason = q.complete ? "Messwert" : "Teilwert · " + TripFmt.dur(q.missingMs) + " fehlen";
        return q;
    }

    // ------------------------------------------------------------------ B · Belegbestand (gleitender Einstandspreis)
    /** Tankbestand mit Wert; Bestand und Wert sinken bei Verbrauch proportional, nie negativ. */
    static final class Stock {
        long litersUL;
        /** Wert des Bestands in Cent (exakt, auch Bruchteile). */
        BigDecimal valueCents = BigDecimal.ZERO;
        /** false = Startbestand oder dessen Wert unbekannt -> keine scheinbar exakte Zuordnung. */
        boolean known;
        /** Bestand enthaelt zuvor geschaetzte Verbraeuche -> Zuordnung bleibt Schaetzung. */
        boolean estimated;
        long lastPriceMicro = -1;

        Stock(boolean knownStart, long startUL, long startCents) {
            known = knownStart;
            if (knownStart) { litersUL = Math.max(0, startUL); valueCents = BigDecimal.valueOf(Math.max(0, startCents)); }
        }

        /** Beleg: bezahlter reiner Kraftstoffbetrag (Cent) fuer gekaufte Liter. */
        void buy(long ul, long cents) {
            if (ul <= 0 || cents < 0) return;
            lastPriceMicro = BigDecimal.valueOf(cents).multiply(BigDecimal.valueOf(10_000_000_000L))
                    .divide(BigDecimal.valueOf(ul), 0, RoundingMode.HALF_UP).longValueExact();
            litersUL += ul;
            valueCents = valueCents.add(BigDecimal.valueOf(cents));
        }

        /** Einstandspreis in µEUR/L (gerundet, nur zur Anzeige), -1 ohne Bestand. */
        long priceMicro() {
            if (litersUL <= 0) return -1;
            return valueCents.multiply(BigDecimal.valueOf(10_000_000_000L)).divide(BigDecimal.valueOf(litersUL), 0, RoundingMode.HALF_UP).longValueExact();
        }

        /**
         * Verbrauch buchen: Wert proportional mindern. @return zugeordnete Kosten in Cent (exakt) oder null, wenn der
         * Bestand nicht reicht oder unbekannt ist (keine Zuordnung, kein negativer Bestand).
         */
        BigDecimal consume(long ul, boolean estimatedUse) {
            if (ul < 0) return null;
            if (!known || litersUL <= 0 || ul > litersUL) {
                litersUL = Math.max(0, litersUL - ul);
                if (litersUL == 0) valueCents = BigDecimal.ZERO;
                known = false;
                return null;
            }
            BigDecimal part = valueCents.multiply(BigDecimal.valueOf(ul)).divide(BigDecimal.valueOf(litersUL), 12, RoundingMode.HALF_UP);
            valueCents = valueCents.subtract(part);
            litersUL -= ul;
            if (estimatedUse) estimated = true;
            return part;
        }
    }

    // ------------------------------------------------------------------ Preis
    static final class Price {
        /** "beleg" | "beleg-letzter" | "station" | "markt-tankort" | "markt-start" | "keine" */
        String source = "keine";
        long microPerL = -1;
        int quality = Q_NONE;
        String label = "Preis fehlt";
        long e5 = -1, e10 = -1;
        int stations, radiusKm;
        long anchorUtc, fetchedAt;
        String reason = "Preis fehlt";
    }

    static Price receiptPrice(Stock s) {
        Price p = new Price();
        if (s == null) return p;
        if (s.known && !s.estimated && s.priceMicro() > 0) {
            p.source = "beleg"; p.microPerL = s.priceMicro(); p.quality = Q_ASSIGNED; p.label = "Beleg · zugeordnet"; p.reason = "";
        } else if (s.lastPriceMicro > 0) {
            p.source = "beleg-letzter"; p.microPerL = s.lastPriceMicro; p.quality = Q_ESTIMATE; p.label = "ca. · letzter Beleg"; p.reason = "";
        }
        return p;
    }

    /** v2.17 Preis einer Sorte aus dem Zusatzdatensatz als Price (fest = Schaetzung mit Quelle, vorlaeufig = Schaetzung). */
    static Price fuelPrice(FuelStore.Fuel f, boolean ten) {
        Price p = new Price();
        if (f == null || f.price <= 0) { p.reason = "Preis offen"; return p; }
        p.source = f.src; p.microPerL = f.price; p.quality = Q_ESTIMATE; p.reason = "";
        p.label = (ten ? "E10" : "E5") + " · " + (f.fixed() ? "fest" : "vorläufig");
        if (ten) p.e10 = f.price; else p.e5 = f.price;
        p.stations = f.n; p.radiusKm = f.radiusKm; p.fetchedAt = f.at;
        return p;
    }

    /** v2.17 Fahrtkosten einer Sorte: Liter x Preis dezimal exakt, erst der Fahrtbetrag auf Cent (HALF_UP). */
    static final class Cost {
        long cents = -1; BigDecimal exact; boolean provisional; final boolean ten; FuelStore.Fuel f = new FuelStore.Fuel();
        Cost(boolean ten) { this.ten = ten; }
    }

    static Cost cost(Quantity q, FuelStore.Fuel f, boolean ten) {
        Cost c = new Cost(ten);
        c.f = f == null ? new FuelStore.Fuel() : f;
        if (q == null || q.litersUL <= 0 || !q.complete || c.f.price <= 0) return c;
        c.exact = euros(q.litersUL, c.f.price);
        c.cents = cents(c.exact);
        c.provisional = !c.f.fixed();
        return c;
    }

    // ------------------------------------------------------------------ E5/E10-Mittel (Deutschland)
    static final class Station {
        String id; double distKm; long e5 = -1, e10 = -1; boolean open = true;
        Station(String id, double distKm, long e5, long e10, boolean open) { this.id = id; this.distKm = distKm; this.e5 = e5; this.e10 = e10; this.open = open; }
    }

    static boolean validPrice(long p) { return p >= PRICE_MIN && p <= PRICE_MAX; }

    /** v2.17 Mittel einer Sorte: Radius (km), Stationszahl, Preis (µEUR/L, -1 = zu wenige), best = Treffer im 20-km-Kreis. */
    static final class FuelMean { long price = -1; int radiusKm, n, best; }

    /**
     * v2.17 Je Sorte einzeln: offene Stationen mit gueltiger Distanz und positivem Preis, nach ID dedupliziert (erste gueltige
     * Meldung zaehlt), im kleinsten Kreis 5/10/20 km (Grenze eingeschlossen) mit mindestens drei Treffern alle Preise
     * arithmetisch gemittelt (µEUR/L, HALF_UP). Keine weitere Umkreissuche.
     */
    static FuelMean fuelMean(List<Station> all, boolean e10) {
        FuelMean m = new FuelMean();
        LinkedHashMap<String, Station> set = new LinkedHashMap<>();
        if (all != null) for (Station s : all) {
            if (s == null || s.id == null || s.id.isEmpty() || !s.open) continue;
            if (Double.isNaN(s.distKm) || Double.isInfinite(s.distKm) || s.distKm < 0) continue;
            if ((e10 ? s.e10 : s.e5) <= 0) continue;
            set.putIfAbsent(s.id, s);
        }
        for (int r : RADII_KM) {
            BigDecimal sum = BigDecimal.ZERO; int n = 0;
            for (Station s : set.values()) if (s.distKm <= r) { sum = sum.add(BigDecimal.valueOf(e10 ? s.e10 : s.e5)); n++; }
            if (r == RADII_KM[RADII_KM.length - 1]) m.best = n;
            if (n < MIN_STATIONS) continue;
            m.radiusKm = r; m.n = n; m.best = n;
            m.price = sum.divide(BigDecimal.valueOf(n), 0, RoundingMode.HALF_UP).longValueExact();
            return m;
        }
        return m;
    }

    /** Preisstand einer Station/Sorte: Gueltigkeitsbeginn (UTC ms) und Preis (µEUR/L, <= 0 = Ende/Abmeldung/Fehlerpreis). */
    static final class PricePoint {
        long validFrom; long micro;
        PricePoint(long validFrom, long micro) { this.validFrom = validFrom; this.micro = micro; }
    }

    /**
     * Letzter zum Ankerzeitpunkt gueltiger Preis (Gueltigkeitsbeginn <= Anker, auch Vorgaenger vor Tagesbeginn); ein
     * Ende-/Null-/Fehlerpreis beendet den Zustand; spaetere Aenderungen nie rueckwirkend. Unklare Reihenfolge (gleicher
     * Zeitpunkt, verschiedene Preise) -> -1 (Station auslassen).
     */
    static long priceAt(List<PricePoint> hist, long anchorUtc) {
        if (hist == null || hist.isEmpty()) return -1;
        List<PricePoint> h = new ArrayList<>(hist);
        Collections.sort(h, (a, b) -> Long.compare(a.validFrom, b.validFrom));
        long cur = -1; long curFrom = Long.MIN_VALUE;
        for (PricePoint p : h) {
            if (p.validFrom > anchorUtc) break;
            if (p.validFrom == curFrom && p.micro != cur) return -1;
            cur = p.micro; curFrom = p.validFrom;
        }
        return validPrice(cur) ? cur : -1;
    }

    // ------------------------------------------------------------------ Ergebnis
    static final class Result {
        Quantity q; Price assigned, market, primary;
        /** Primaerbetrag (Beleg vor Markt) und Vergleichsbetrag (Markt), Cent; -1 = keiner. */
        long amountCents = -1, referenceCents = -1;
        BigDecimal exact, exactRef;
        /** v2.17 Kosten je Sorte (Sorte des Tanks unbekannt -> beide ausweisen). */
        Cost c5 = new Cost(false), c10 = new Cost(true);
        int quality;
        String amountText = TripFmt.NONE, qualityText = "", litersText = TripFmt.NONE, l100Text = TripFmt.NONE, status = "";
    }

    /** Verbrauch × Preis; Qualitaet = schwaechere Quelle; Datenluecke oder fehlende Seite -> kein Betrag. */
    static Result compute(Quantity q, Price assigned, Price market) {
        Result r = new Result();
        r.q = q == null ? new Quantity() : q;
        r.assigned = assigned == null ? new Price() : assigned;
        r.market = market == null ? new Price() : market;
        r.primary = r.assigned.microPerL > 0 ? r.assigned : r.market;
        boolean liters = r.q.litersUL > 0;
        if (liters) r.litersText = (r.q.quality < Q_ASSIGNED ? "ca. " : "") + TripFmt.liters(r.q.litersUL, "messwert".equals(r.q.source) ? 3 : 2);
        if ("profil".equals(r.q.source) && r.q.profileUL100 > 0 && r.q.dist.meters > 0)
            r.l100Text = TripFmt.dec(BigDecimal.valueOf(r.q.profileUL100, 6), 1) + " L/100 km";
        else if (("messwert".equals(r.q.source) || "modell".equals(r.q.source)) && liters && r.q.complete && r.q.dist.meters > 0)
            r.l100Text = TripFmt.dec(BigDecimal.valueOf(r.q.litersUL).multiply(BigDecimal.valueOf(100))
                    .divide(BigDecimal.valueOf(r.q.dist.meters), 3, RoundingMode.HALF_UP).divide(BigDecimal.valueOf(1000), 3, RoundingMode.HALF_UP), 1) + " L/100 km";
        boolean total = liters && r.q.complete;
        if (total && r.primary.microPerL > 0) {
            r.exact = euros(r.q.litersUL, r.primary.microPerL);
            r.amountCents = cents(r.exact);
            r.quality = Math.min(r.q.quality, r.primary.quality);
        }
        if (total && r.market.microPerL > 0) { r.exactRef = euros(r.q.litersUL, r.market.microPerL); r.referenceCents = cents(r.exactRef); }
        if (r.amountCents >= 0) {
            r.amountText = (r.quality < Q_ASSIGNED ? "ca. " : "") + TripFmt.eur(r.amountCents);
            r.qualityText = r.quality >= Q_ASSIGNED ? "Zugeordnet" : "Schätzung";
            r.status = r.quality >= Q_ASSIGNED ? r.primary.label
                    : "Schätzung · " + ("profil".equals(r.q.source) ? "Profil" : "modell".equals(r.q.source) ? "Motordaten" : "Messwert")
                    + " und " + (r.primary == r.market ? "Markt" : "Beleg");
        } else {
            r.amountText = TripFmt.NONE;
            if (!r.q.complete && r.q.missingMs > 0) r.status = r.q.reason;                    // Teilwert · 48 s fehlen
            else if (!liters) r.status = r.q.reason;                                           // Verbrauchsprofil fehlt …
            else r.status = r.primary.reason.isEmpty() ? "Preis fehlt" : r.primary.reason;    // Liter ja, Preis offen
            r.qualityText = r.status;
        }
        return r;
    }
}
