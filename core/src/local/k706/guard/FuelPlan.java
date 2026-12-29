package local.k706.guard;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.text.ParsePosition;
import java.text.SimpleDateFormat;
import java.time.Instant;
import java.time.ZoneId;
import java.util.*;

/**
 * v2.17 Spritpreise je Fahrt (Astra-Spezifikation "Spritkosten im Fahrtenbuch") – reine, serialisierte Entscheidungslogik
 * ohne Android und ohne eigenes Netz (Host-Test FuelPlanTest mit kontrollierter Uhr und lokalem HTTP-Server). Alle
 * Ereignisse laufen auf EINEM Thread durch run(); HTTP fuehrt der Transport ausserhalb dieses Threads aus und liefert die
 * Antwort als Ereignis zurueck (FuelPrice: eigener HandlerThread + Netz-Thread).
 *
 * Ereignisse: Prozessstart/Update (start), Fahrtstart/-fortsetzung (tripStart), Fahrtende, GPS-Fix (nur solange ein
 * Startort gesucht wird), Standardnetz validiert ja/nein, einmaliger Termin (timer), Tageswechsel/Aufwachen (poke), Antwort.
 * Ohne offenen Bedarf: null HTTP. Kein Polling – Termine nur fuer Netzstabilitaet (5 s), Ende des Startort-Fensters,
 * Freigabe der Schluesselsperre innerhalb des Fahrtfensters und einmal fuer den fehlenden Tageswert bei aktiver Fahrt.
 *
 *  - Regional (Tankerkoenig): nur mit persoenlichem Schluessel UND bestaetigtem Anwendungsfall (Settings.Global
 *    k706_sprit_regional=1). Hoechstens zwei Sendeversuche je Fahrt, nur vor Start + 600 s und am Starttag, schluesselweit
 *    300 s Abstand, nie parallel. Versuch und Sperre werden VOR dem Versand gespeichert; die Antwort gilt nur fuer Fahrt-ID +
 *    Versuchs-ID. 429 -> keine weitere Anfrage dieser Fahrt, Pause max(15 min, Retry-After). 401/403 oder bestaetigte
 *    Schluesselsperre -> nur Tankerkoenig pausiert, bis ein anderer Schluessel importiert ist.
 *  - Bundeswert (Tankorakel): ein gueltiger Tagesabruf je Berliner Tag fuer alle Fahrten (vorlaeufig), gemeinsamer
 *    Historienabruf fuer fruehere Tage (fest). Fehlender Tageswert: fruehestens nach 15 min erneut; Historie nach Fehler
 *    oder Luecke fruehestens beim naechsten Ereignis nach 6 h.
 *  - Zeit: innerhalb eines Gerätestarts elapsedRealtime; UTC + Boot-Kennung gesichert. Nach Neustart nur bei plausibler Uhr
 *    zurueckgerechnet; unklare Uhr -> volle Sperrzeit ab jetzt, kein Live-Fenster, Tageszuordnung zurueckgestellt.
 */
final class FuelPlan {
    static final long NET_STABLE_MS = 5_000, WINDOW_MS = 600_000, KEY_GAP_MS = 300_000, REUSE_MS = 300_000,
            PAUSE_429_MS = 15 * 60_000L, DAILY_RETRY_MS = 15 * 60_000L, HISTORY_RETRY_MS = 6 * 3_600_000L,
            FIX_MAX_AGE_MS = 30_000, APPROX_MS = 60_000, APPROX_NODIST_MS = 15_000, FIX_GRACE_MS = 2_000, MIGRATION_WAIT_MS = 300_000;
    static final float FIX_ACC_M = 100;
    static final long APPROX_DIST_M = 500;
    static final int MAX_ATTEMPTS = 2, CACHE_MAX = 8;
    static final int TK = 0, FC = 1, HI = 2;
    static final String[] KIND = {"tankerkoenig", "tageswert", "historie"};
    static final String STATE_FILE = "sprit-zustand.json";
    /** Plausible Uhr: ab 2025-01-01 (Beginn der Tankorakel-Reihe davor), hoechstens 30 Jahre spaeter. */
    static final long FLOOR_UTC = 1_735_689_600_000L, CEIL_UTC = FLOOR_UTC + 30L * 365 * 86_400_000L;
    static final ZoneId BERLIN = ZoneId.of("Europe/Berlin");
    static final long NONE = FuelStore.NONE;
    static final String CALC_REGIONAL = "Ø aller gültigen Preise im kleinsten Kreis (5/10/20 km) mit ≥ 3 Stationen · eigene Berechnung";

    interface Clock {
        long elapsed();
        /** UTC (ms) oder -1, wenn die Uhr nicht plausibel ist. */
        long utc();
        String boot();
    }

    interface Keys {
        /** Schluessel hinterlegt (ohne ihn zu entschluesseln). */
        boolean present();
        /** Anwendungsfall bestaetigt (Settings.Global k706_sprit_regional=1). */
        boolean confirmed();
        /** Entschluesselter Schluessel oder null – nur unmittelbar vor dem Versand. */
        String key();
    }

    interface Transport { void send(Req r); }

    static final class Req {
        final int kind; final String url, trip; final int attempt; final long sentE, sentU; final double lat, lon;
        Req(int kind, String url, String trip, int attempt, long sentE, long sentU, double lat, double lon) {
            this.kind = kind; this.url = url; this.trip = trip; this.attempt = attempt; this.sentE = sentE; this.sentU = sentU; this.lat = lat; this.lon = lon;
        }
        @Override public String toString() { return KIND[kind] + (trip == null ? "" : " " + trip + "#" + attempt); }   // nie die URL
    }

    static final class Resp {
        /** HTTP-Status; -1 = Versandabbruch/Zeitlimit/keine Antwort. */
        final int code; final String body; final long retryAfterMs;
        Resp(int code, String body, long retryAfterMs) { this.code = code; this.body = body; this.retryAfterMs = retryAfterMs; }
    }

    static final class Fix {
        final long e; final double lat, lon; final float acc;
        Fix(long e, double lat, double lon, float acc) { this.e = e; this.lat = lat; this.lon = lon; this.acc = acc; }
        boolean good() { return acc >= 0 && acc <= FIX_ACC_M && FuelFetch.validPos(lat, lon); }
    }

    /** Regionaler Abruf je Startzelle und Tag (Wiederverwendung < 300 s, vorlaeufig bei Ausfall nur aus derselben Zelle). */
    static final class Cell {
        double lat, lon; String day = ""; long sendU, sendE = NONE;
        FuelStore.Fuel e5 = new FuelStore.Fuel(), e10 = new FuelStore.Fuel();
    }

    /** Anbieterweite Sperren und gemeinsame Tageswerte (eigene Datei, nicht bei den Fahrten). */
    static final class State {
        String boot = "";
        long tkSendE = NONE, tkSendU, tkPauseE = NONE, tkPauseU, tkPauseDur;
        String tkLock = "";
        long fc5 = -1, fc10 = -1; String fc5Day = "", fc10Day = ""; long fcAtU;
        long fcTryE = NONE, fcTryU, fcPauseE = NONE, fcPauseU, fcPauseDur, fcTimerE = NONE; boolean fcTimerUsed;
        long hiBlockE = NONE, hiBlockU, hiPauseE = NONE, hiPauseU, hiPauseDur; String hiFirst = "", hiLast = "";
        long migE = NONE, migU; int migrated;
        final List<Cell> cells = new ArrayList<>();
        final LinkedHashSet<String> open = new LinkedHashSet<>();
        final long[] sent = new long[3];
    }

    // ------------------------------------------------------------------ Zustand
    final File dir, stateFile;
    final Clock clock; final Keys keys; final Transport net;
    final String tkBase, fcUrl, hiUrl;
    final State st = new State();
    final Map<String, FuelStore.Rec> trips = new LinkedHashMap<>();
    String active;
    boolean netUp; long netSince = NONE;
    final Req[] inflight = new Req[3];
    long wake = Long.MAX_VALUE;
    volatile boolean wantFix;
    volatile String status = "kein Bedarf";
    private final Set<String> dirty = new HashSet<>();
    private boolean stDirty;
    /** Diagnose: (Zeit, Art) jeder gesendeten Anfrage seit Prozessstart (ohne URL). */
    final List<String> log = new ArrayList<>();

    FuelPlan(File dir, File stateFile, Clock clock, Keys keys, Transport net, String tkBase, String fcUrl, String hiUrl) {
        this.dir = dir; this.stateFile = stateFile; this.clock = clock; this.keys = keys; this.net = net;
        this.tkBase = tkBase; this.fcUrl = fcUrl; this.hiUrl = hiUrl;
    }

    // ------------------------------------------------------------------ Zeit
    static boolean plausible(long utc) { return utc >= FLOOR_UTC && utc <= CEIL_UTC; }

    static String day(long utc) { return Instant.ofEpochMilli(utc).atZone(BERLIN).toLocalDate().toString(); }

    private long utc() { long u = clock.utc(); return plausible(u) ? u : -1; }

    String today() { long u = utc(); return u < 0 ? "" : day(u); }

    /** Vergangener Zeitpunkt (e im gesicherten Boot, u UTC) als elapsed jetzt; unbekannt -> jetzt (volle Sperrzeit). */
    private long past(long e, long u, boolean sameBoot) {
        if (sameBoot) return e;
        if (u <= 0) return NONE;
        long now = clock.elapsed(), nu = utc();
        if (nu < 0 || u > nu) return now;
        return now - (nu - u);
    }

    /** Zukuenftige Frist; unbekannt -> jetzt + volle Dauer. */
    private long until(long e, long u, long dur, boolean sameBoot) {
        if (sameBoot) return e;
        if (u <= 0) return NONE;
        long now = clock.elapsed(), nu = utc();
        if (nu < 0) return now + Math.max(0, dur);
        return now + (u - nu);
    }

    // ------------------------------------------------------------------ Ereignisse
    /** Prozessstart, Update, Aufwachen nach Absturz: Zustand laden, Fristen wiederherstellen, verwaiste Reservierungen loesen. */
    void start(long skipNewerThanWall) {
        loadState();
        if (st.migrated < 2) migrate(skipNewerThanWall);
        for (String id : new ArrayList<>(st.open)) {
            FuelStore.Rec r = FuelStore.read(dir, id);
            if (r == null) { st.open.remove(id); stDirty = true; continue; }
            restoreTrip(r);
            r.ended = true;                                        // laeuft sie noch, meldet Fahrdaten sie gleich wieder
            trips.put(id, r);
        }
        run();
    }

    /** Neue oder (nach Update/Prozessende) fortgesetzte Fahrt. pre = juengster guter Fix bis jetzt (oder null). */
    void tripStart(String id, long startE, long startU, Fix pre) {
        if (!FahrdatenStore.validId(id)) return;
        if (active != null && !active.equals(id)) tripEnd(active);
        FuelStore.Rec t = trips.get(id);
        if (t == null) t = FuelStore.read(dir, id);
        if (t != null) {                                           // Fortsetzung: Originalstart und -fristen bleiben
            restoreTrip(t);
            t.ended = false;
        } else {
            t = new FuelStore.Rec();
            t.id = id; t.startE = startE; t.boot = clock.boot();
            long u = plausible(startU) ? startU : -1;
            t.startUtc = Math.max(0, u);
            t.day = u < 0 ? "" : day(u);
            t.live = u >= 0;
            if (!t.live) { t.regional = "aus"; t.why = "Uhr unklar · kein Live-Fenster"; }
            if (pre != null && pre.good() && pre.e <= startE && startE - pre.e <= FIX_MAX_AGE_MS) setCell(t, pre, FuelStore.CELL_EXACT);
        }
        trips.put(id, t);
        active = id;
        if (st.open.add(id)) stDirty = true;
        dirty.add(id);
        flush();                                                   // Fahrt sofort speichern
        run();
    }

    void tripEnd(String id) {
        FuelStore.Rec t = trips.get(id);
        if (id != null && id.equals(active)) active = null;
        if (t == null || t.ended) { run(); return; }
        t.ended = true;
        long u = utc();
        t.endUtc = Math.max(0, u);
        if ("offen".equals(t.regional) && !t.reserved) { t.regional = "aus"; t.why = t.cell.isEmpty() ? "Fahrt vor Startort beendet" : "Fahrt beendet"; }
        dirty.add(id);
        run();
    }

    /** Fix waehrend der Startortsuche (Messzeit e, Genauigkeit acc m, unabhaengig gemessene Strecke seit Start; -1 = keine). */
    void fix(long e, double lat, double lon, float acc, long distM) {
        FuelStore.Rec t = active == null ? null : trips.get(active);
        Fix f = new Fix(e, lat, lon, acc);
        if (t != null && !t.ended && t.cell.isEmpty() && t.startE != NONE && f.good()) {
            long rel = e - t.startE;
            if (rel <= 0) { if (-rel <= FIX_MAX_AGE_MS) setCell(t, f, FuelStore.CELL_EXACT); }
            else if (rel <= APPROX_MS && (distM >= 0 ? distM <= APPROX_DIST_M : rel <= APPROX_NODIST_MS)) setCell(t, f, FuelStore.CELL_APPROX);
            if (!t.cell.isEmpty()) dirty.add(t.id);
        }
        run();
    }

    /** Standardnetz mit INTERNET + VALIDATED (true) oder nicht; doppelte Meldungen aendern nichts. */
    void net(boolean validated) {
        if (validated == netUp) return;
        netUp = validated;
        netSince = validated ? clock.elapsed() : NONE;
        run();
    }

    void timer() { run(); }

    /** Tageswechsel, Aufwachen, geaenderte Freischaltung: nur neu entscheiden. */
    void poke() { run(); }

    void response(Req q, Resp r) {
        if (q == null || inflight[q.kind] != q) return;
        inflight[q.kind] = null;
        try {
            if (q.kind == TK) onRegional(q, r);
            else if (q.kind == FC) onForecast(r);
            else onHistory(r);
        } catch (RuntimeException e) { status = "Antwort verworfen: " + e.getClass().getSimpleName(); }
        run();
    }

    // ------------------------------------------------------------------ Startort
    private void setCell(FuelStore.Rec t, Fix f, String kind) {
        t.cellLat = FuelFetch.round(f.lat); t.cellLon = FuelFetch.round(f.lon); t.cell = kind;   // nur gerundet gespeichert
        if (!FuelFetch.inGermany(t.cellLat, t.cellLon) && "offen".equals(t.regional)) { t.regional = "aus"; t.why = "Startort außerhalb Deutschlands · nur Bundeswert"; }
        reuse(t);
    }

    /** Gueltiger Regionalpreis derselben Zelle und desselben Tages, bei Fahrtstart juenger als 300 s: uebernehmen (Originalzeit). */
    private void reuse(FuelStore.Rec t) {
        if (t.day.isEmpty() || Double.isNaN(t.cellLat) || t.startE == NONE || !t.boot.equals(clock.boot())) return;
        for (int i = st.cells.size() - 1; i >= 0; i--) {
            Cell c = st.cells.get(i);
            if (c.lat != t.cellLat || c.lon != t.cellLon || !c.day.equals(t.day) || c.sendE == NONE) continue;
            if (t.startE - c.sendE >= REUSE_MS || t.startE - c.sendE < -REUSE_MS) continue;
            boolean any = false;
            if (t.e5.worseThan(c.e5, t.day)) { t.e5 = c.e5.copy(); any = true; }
            if (t.e10.worseThan(c.e10, t.day)) { t.e10 = c.e10.copy(); any = true; }
            if (any || (c.e5.fixed() || c.e10.fixed())) {
                if ("offen".equals(t.regional)) { t.regional = "fertig"; t.why = "Regionalpreis derselben Zelle wiederverwendet"; }
                dirty.add(t.id);
            }
            return;
        }
    }

    // ------------------------------------------------------------------ Entscheidung
    private void run() {
        long now = clock.elapsed();
        String today = today();
        wake = Long.MAX_VALUE;
        String boot = clock.boot();
        long nu = utc();
        boolean netOk = netUp && netSince != NONE && now - netSince >= NET_STABLE_MS;
        long netAt = netUp && netSince != NONE ? netSince + NET_STABLE_MS : Long.MAX_VALUE;
        boolean need = false;
        String why = "kein Bedarf";

        // Tageszuordnung nachholen (Uhr war unklar): nur im selben Gerätestart, kein Live-Fenster
        for (FuelStore.Rec t : trips.values()) {
            if (t.day.isEmpty() && nu >= 0 && t.startE != NONE && boot.equals(t.boot)) {
                t.startUtc = nu - (now - t.startE); t.day = day(t.startUtc); dirty.add(t.id);
            }
        }

        // 1) aktive Fahrt: Startort-Fenster und regionaler Abruf
        FuelStore.Rec a = active == null ? null : trips.get(active);
        boolean wf = false;
        if (a != null && !a.ended) {
            if (a.cell.isEmpty()) {
                if (a.startE == NONE || now > a.startE + APPROX_MS + FIX_GRACE_MS) {
                    a.cell = FuelStore.CELL_NO; dirty.add(a.id);
                    if ("offen".equals(a.regional)) { a.regional = "aus"; a.why = "Kein Startort in den ersten 60 s · nur Bundeswert"; }
                } else { wf = true; wake = Math.min(wake, a.startE + APPROX_MS + FIX_GRACE_MS + 1); }
            }
            String r = regional(a, now, today, netOk, netAt);
            if (r != null) { why = r; need = true; }
        }
        wantFix = wf;

        // 2) Tageswerte, Rueckfall und Historie je Sorte
        boolean needFc = false, needHi = false, activeNeedsFc = false;
        for (FuelStore.Rec t : trips.values()) {
            if (t.day.isEmpty()) continue;
            if (inflight[TK] != null && t.id.equals(inflight[TK].trip)) continue;           // laufenden Regionalabruf abwarten
            for (int k = 0; k < 2; k++) {
                boolean ten = k == 1;
                FuelStore.Fuel cur = t.fuel(ten);
                if (cur.fixed()) continue;
                fallback(t, ten);
                if (t.day.equals(today)) {
                    String d = ten ? st.fc10Day : st.fc5Day;
                    if (today.equals(d)) apply(t, ten, FuelStore.Fuel.of(ten ? st.fc10 : st.fc5, FuelStore.SRC_DAY, today, FuelStore.PROV, st.fcAtU, 0, 0, ""));
                    else { needFc = true; if (t.id.equals(active)) activeNeedsFc = true; }
                } else if (!today.isEmpty() && t.day.compareTo(today) < 0 && !(t.day.compareTo(st.hiLast) <= 0 && !st.hiLast.isEmpty())) {
                    needHi = true;
                }
            }
        }
        if (needFc) {
            need = true;
            long at = Math.max(st.fcPauseE == NONE ? Long.MIN_VALUE : st.fcPauseE, st.fcTryE == NONE ? Long.MIN_VALUE : st.fcTryE + DAILY_RETRY_MS);
            if (inflight[FC] != null) why = "Tageswert wird abgerufen";
            else if (!netOk) { wake = Math.min(wake, netAt); why = "Tageswert wartet auf Netz"; }
            else if (at > now) {
                why = "Tageswert erneut ab " + (at - now) / 1000 + " s";
                if (activeNeedsFc && !st.fcTimerUsed) { st.fcTimerE = at; wake = Math.min(wake, at); }
            } else {
                if (st.fcTimerE != NONE && now >= st.fcTimerE) { st.fcTimerUsed = true; st.fcTimerE = NONE; }
                send(new Req(FC, fcUrl, null, 0, now, nu, Double.NaN, Double.NaN));
            }
        }
        if (needHi) {
            need = true;
            long at = Math.max(st.hiPauseE == NONE ? Long.MIN_VALUE : st.hiPauseE, st.hiBlockE == NONE ? Long.MIN_VALUE : st.hiBlockE);
            if (inflight[HI] != null) why = "Historie wird abgerufen";
            else if (!netOk) { wake = Math.min(wake, netAt); }
            else if (at <= now) send(new Req(HI, hiUrl, null, 0, now, nu, Double.NaN, Double.NaN));   // sonst erst beim naechsten Ereignis
        }

        // 3) erledigte Fahrten aus der offenen Liste nehmen
        for (Iterator<Map.Entry<String, FuelStore.Rec>> it = trips.entrySet().iterator(); it.hasNext(); ) {
            FuelStore.Rec t = it.next().getValue();
            if (t.id.equals(active) || t.reserved || (inflight[TK] != null && t.id.equals(inflight[TK].trip))) continue;
            boolean fin = t.ended && (t.bothFixed()
                    || (t.day.isEmpty() && !boot.equals(t.boot))                                         // Tag nie mehr bestimmbar
                    || (!t.day.isEmpty() && !st.hiLast.isEmpty() && t.day.compareTo(st.hiLast) <= 0 && !t.day.equals(today)));   // Historie deckte den Tag ab
            if (!fin) continue;
            flushOne(t);
            it.remove();
            if (st.open.remove(t.id)) stDirty = true;
        }
        if (!need && wake == Long.MAX_VALUE) why = trips.isEmpty() ? "kein Bedarf" : why;
        status = why;
        flush();
    }

    /** Regionaler Teil der aktiven Fahrt; Rueckgabe = Statustext oder null ohne Bedarf. */
    private String regional(FuelStore.Rec t, long now, String today, boolean netOk, long netAt) {
        if (!"offen".equals(t.regional)) return null;
        String stop = null;
        if (!t.live) stop = "kein Live-Fenster";
        else if (t.bothFixed()) stop = "Preise fest";
        else if (t.attempts >= MAX_ATTEMPTS && !t.reserved) stop = "zwei Versuche verbraucht";
        else if (t.startE == NONE) stop = "Start unbekannt";
        else if (now >= t.startE + WINDOW_MS && !t.reserved) stop = "Zeitfenster (600 s) vorbei · Bundeswert";
        else if (!today.isEmpty() && !today.equals(t.day)) stop = "Tageswechsel · Bundeswert";
        else if (FuelStore.CELL_NO.equals(t.cell)) stop = "kein Startort";
        if (stop != null) { t.regional = "aus"; t.why = stop; dirty.add(t.id); return null; }
        if (t.reserved || inflight[TK] != null) return "Regionalabruf läuft";
        if (t.cell.isEmpty()) return "wartet auf Startort";
        if (today.isEmpty()) return "Uhr unklar";
        if (!keys.present() || !keys.confirmed()) return null;                                  // nicht freigeschaltet: Bundeswert
        long rel = Long.MIN_VALUE;
        if (st.tkSendE != NONE) rel = Math.max(rel, st.tkSendE + KEY_GAP_MS);
        if (st.tkPauseE != NONE) rel = Math.max(rel, st.tkPauseE);
        if (st.migE != NONE) rel = Math.max(rel, st.migE + MIGRATION_WAIT_MS);
        long end = t.startE + WINDOW_MS;
        if (rel > now) {
            if (rel < end) { wake = Math.min(wake, rel); t.nextUtc = utcAt(rel); dirty.add(t.id); }
            return "Regional wartet auf Freigabe (" + (rel - now) / 1000 + " s)";
        }
        if (!netOk) { if (netAt < end) wake = Math.min(wake, netAt); return "Regional wartet auf Netz"; }
        String key = keys.key();
        if (key == null || !FuelFetch.validKey(key)) return null;
        if (!st.tkLock.isEmpty() && st.tkLock.equals(fp(key))) return "Tankerkönig-Schlüssel gesperrt · Bundeswert";
        // Transaktion: Versuch reservieren und Sperre sichern, DANN senden
        t.attempts++; t.attemptId = t.attempts; t.reserved = true; t.nextUtc = 0;
        long nu = utc();
        st.tkSendE = now; st.tkSendU = Math.max(0, nu); stDirty = true;
        dirty.add(t.id);
        flush();
        send(new Req(TK, FuelFetch.url(tkBase, t.cellLat, t.cellLon, key), t.id, t.attemptId, now, nu, t.cellLat, t.cellLon));
        return "Regionalabruf läuft";
    }

    private long utcAt(long e) { long nu = utc(); return nu < 0 ? 0 : nu + (e - clock.elapsed()); }

    private void send(Req q) {
        inflight[q.kind] = q;
        st.sent[q.kind]++;
        log.add((q.sentE / 1000) + " s " + q);
        if (log.size() > 64) log.remove(0);
        net.send(q);
    }

    /** Letzter bekannter passender Wert (vorlaeufig, Originaldatum): Bundeswert bis Starttag, regional nur aus derselben Zelle. */
    private void fallback(FuelStore.Rec t, boolean ten) {
        long p = ten ? st.fc10 : st.fc5; String d = ten ? st.fc10Day : st.fc5Day;
        if (p > 0 && !d.isEmpty() && d.compareTo(t.day) <= 0)
            apply(t, ten, FuelStore.Fuel.of(p, d.equals(t.day) ? FuelStore.SRC_DAY : FuelStore.SRC_DAY_OLD, d, FuelStore.PROV, st.fcAtU, 0, 0, ""));
        if (Double.isNaN(t.cellLat)) return;
        for (Cell c : st.cells) {
            if (c.lat != t.cellLat || c.lon != t.cellLon || c.day.compareTo(t.day) > 0) continue;
            FuelStore.Fuel f = ten ? c.e10 : c.e5;
            if (f.price > 0) {
                FuelStore.Fuel g = f.copy(); g.status = FuelStore.PROV; g.src = FuelStore.SRC_CELL;
                apply(t, ten, g);
            }
        }
    }

    private boolean apply(FuelStore.Rec t, boolean ten, FuelStore.Fuel f) {
        if (!t.fuel(ten).worseThan(f, t.day)) return false;
        if (ten) t.e10 = f; else t.e5 = f;
        dirty.add(t.id);
        return true;
    }

    // ------------------------------------------------------------------ Antworten
    private void onRegional(Req q, Resp r) {
        FuelStore.Rec t = trips.get(q.trip);
        if (t == null) t = FuelStore.read(dir, q.trip);
        long now = clock.elapsed();
        if (r.retryAfterMs > 0 && (r.code == 429 || r.code >= 500 || r.code == -1)) pause(TK, now, r.code == 429 ? Math.max(PAUSE_429_MS, r.retryAfterMs) : r.retryAfterMs);
        else if (r.code == 429) pause(TK, now, PAUSE_429_MS);
        boolean mine = t != null && t.reserved && t.attemptId == q.attempt;
        if (mine) { t.reserved = false; dirty.add(t.id); }
        String reason = null;
        if (r.code == 200) {
            List<FuelCalc.Station> s = FuelFetch.parse(r.body);
            if (s == null) {
                if (FuelFetch.keyRejected(r.body)) { lockKey(); reason = "Tankerkönig-Schlüssel gesperrt"; }
                else reason = FuelFetch.Json.parse(r.body) == FuelFetch.Json.BAD ? "Antwort unlesbar" : "Antwort abgelehnt (ok=false)";
            } else {
                FuelCalc.FuelMean m5 = FuelCalc.fuelMean(s, false), m10 = FuelCalc.fuelMean(s, true);
                String sendDay = q.sentU > 0 ? day(q.sentU) : "";
                Cell c = new Cell();
                c.lat = q.lat; c.lon = q.lon; c.day = sendDay; c.sendU = q.sentU; c.sendE = q.sentE;
                if (m5.price > 0) c.e5 = FuelStore.Fuel.of(m5.price, FuelStore.SRC_REGIONAL, sendDay, FuelStore.FIXED, q.sentU, m5.radiusKm, m5.n, CALC_REGIONAL);
                if (m10.price > 0) c.e10 = FuelStore.Fuel.of(m10.price, FuelStore.SRC_REGIONAL, sendDay, FuelStore.FIXED, q.sentU, m10.radiusKm, m10.n, CALC_REGIONAL);
                if (!sendDay.isEmpty()) {
                    st.cells.removeIf(x -> x.lat == c.lat && x.lon == c.lon && x.day.equals(c.day));
                    st.cells.add(c);
                    while (st.cells.size() > CACHE_MAX) st.cells.remove(0);
                    stDirty = true;
                }
                if (mine) {
                    if (!sendDay.equals(t.day) || !today().equals(t.day)) reason = "Tageswechsel · keine Live-Antwort für gestern";
                    else {
                        apply(t, false, c.e5); apply(t, true, c.e10);
                        t.regional = "fertig";
                        t.why = m5.price > 0 && m10.price > 0 ? "" : "Teilerfolg · " + (m5.price > 0 ? "E10" : m10.price > 0 ? "E5" : "E5 und E10")
                                + " mit zu wenigen Stationen · Bundeswert";
                    }
                }
                // andere offene Fahrten derselben Zelle (Start < 300 s nach diesem Versand) duerfen ihn uebernehmen
                for (FuelStore.Rec o : trips.values()) if (o != t && "offen".equals(o.regional) && !o.reserved) reuse(o);
            }
        } else if (r.code == 401 || r.code == 403) { lockKey(); reason = "Tankerkönig-Schlüssel abgelehnt (HTTP " + r.code + ")"; }
        else if (r.code == 429) reason = "Tankerkönig: zu viele Anfragen (429) · Bundeswert";
        else if (r.code == -1 || r.code >= 500) {
            if (mine) t.why = "Versuch " + q.attempt + " ohne Antwort" + (r.code > 0 ? " (HTTP " + r.code + ")" : "");
        } else reason = "Tankerkönig: HTTP " + r.code;
        if (mine && reason != null && "offen".equals(t.regional)) { t.regional = "aus"; t.why = reason; }
        else if (mine && reason != null && t.why.isEmpty()) t.why = reason;
        if (mine && t.ended && "offen".equals(t.regional)) { t.regional = "aus"; t.why = "Fahrt beendet"; }
        if (t != null && mine && !trips.containsKey(t.id)) flushOne(t);
    }

    private void lockKey() {
        String k = keys.key();
        st.tkLock = k == null ? "unbekannt" : fp(k);
        stDirty = true;
    }

    private void pause(int kind, long now, long dur) {
        long until = now + dur, nu = utc();
        long uu = nu < 0 ? 0 : nu + dur;
        if (kind == TK) { if (st.tkPauseE == NONE || until > st.tkPauseE) { st.tkPauseE = until; st.tkPauseU = uu; st.tkPauseDur = dur; } }
        else if (kind == FC) { if (st.fcPauseE == NONE || until > st.fcPauseE) { st.fcPauseE = until; st.fcPauseU = uu; st.fcPauseDur = dur; } }
        else if (st.hiPauseE == NONE || until > st.hiPauseE) { st.hiPauseE = until; st.hiPauseU = uu; st.hiPauseDur = dur; }
        stDirty = true;
    }

    private void onForecast(Resp r) {
        long now = clock.elapsed();
        if (r.retryAfterMs > 0) pause(FC, now, r.retryAfterMs);
        FuelFetch.Daily d = r.code == 200 ? FuelFetch.forecast(r.body) : null;
        String today = today();
        boolean ok = false;
        if (d != null) {
            long nu = utc();
            // juengster bekannter Wert je Sorte (nie aelter als der gespeicherte ersetzen)
            if (d.e5 > 0 && d.e5Day.compareTo(st.fc5Day) >= 0) { st.fc5 = d.e5; st.fc5Day = d.e5Day; st.fcAtU = Math.max(0, nu); }
            if (d.e10 > 0 && d.e10Day.compareTo(st.fc10Day) >= 0) { st.fc10 = d.e10; st.fc10Day = d.e10Day; st.fcAtU = Math.max(0, nu); }
            ok = !today.isEmpty() && today.equals(st.fc5Day) && today.equals(st.fc10Day);
        }
        if (ok) { st.fcTryE = NONE; st.fcTryU = 0; st.fcTimerUsed = false; st.fcTimerE = NONE; }
        else { st.fcTryE = now; st.fcTryU = Math.max(0, utc()); }
        stDirty = true;
    }

    private void onHistory(Resp r) {
        long now = clock.elapsed();
        if (r.retryAfterMs > 0) pause(HI, now, r.retryAfterMs);
        FuelFetch.History h = r.code == 200 ? FuelFetch.history(r.body) : null;
        String today = today();
        boolean gap = h == null;
        if (h != null) {
            long nu = utc();
            for (FuelStore.Rec t : trips.values()) {
                if (t.day.isEmpty() || today.isEmpty() || t.day.compareTo(today) >= 0) continue;
                long[] v = h.days.get(t.day);
                for (int k = 0; k < 2; k++) {
                    if (t.fuel(k == 1).fixed()) continue;
                    long p = v == null ? -1 : v[k];
                    if (p > 0) apply(t, k == 1, FuelStore.Fuel.of(p, FuelStore.SRC_HISTORY, t.day, FuelStore.FIXED, Math.max(0, nu), 0, 0, "DE-Tagesmittel (Tankorakel-Historie)"));
                    else if (t.day.compareTo(h.last) > 0) gap = true;                       // noch nicht veroeffentlicht
                }
            }
            if (h.last.compareTo(st.hiLast) > 0) st.hiLast = h.last;
            if (st.hiFirst.isEmpty() || (!h.first.isEmpty() && h.first.compareTo(st.hiFirst) < 0)) st.hiFirst = h.first;
        }
        if (gap) { st.hiBlockE = now + HISTORY_RETRY_MS; st.hiBlockU = utc() < 0 ? 0 : utc() + HISTORY_RETRY_MS; }
        else { st.hiBlockE = NONE; st.hiBlockU = 0; }
        stDirty = true;
    }

    // ------------------------------------------------------------------ Wiederaufnahme
    /** Fristen der Fahrt in den aktuellen Gerätestart uebertragen; verwaiste Reservierung loesen (Versuch zaehlt). */
    private void restoreTrip(FuelStore.Rec t) {
        String boot = clock.boot();
        if (!boot.equals(t.boot)) {
            long nu = utc();
            t.startE = t.startUtc > 0 && nu >= 0 && t.startUtc <= nu ? clock.elapsed() - (nu - t.startUtc) : NONE;
            t.boot = boot;
            dirty.add(t.id);
        }
        if (t.reserved && (inflight[TK] == null || !t.id.equals(inflight[TK].trip))) {
            t.reserved = false;
            t.why = "Versuch " + t.attemptId + " durch Neustart/Update unterbrochen";
            dirty.add(t.id);
        }
    }

    /** Einmalig: Altfahrten verlustfrei auf Schema 2; nur fehlende Bundeswerte, 5 min bis zur naechsten Regionalanfrage. */
    private void migrate(long skipNewerThanWall) {
        File[] fs = dir == null ? null : dir.listFiles((x, n) -> n.endsWith(FahrdatenStore.CSV) && FahrdatenStore.idOf(n) != null);
        int legacy = 0;
        if (fs != null) for (File f : fs) {
            if (f.lastModified() >= skipNewerThanWall) continue;                                     // eben begonnene Fahrt
            String id = FahrdatenStore.idOf(f.getName());
            FuelStore.Rec r = FuelStore.read(dir, id);
            if (r != null && r.schema == FuelStore.SCHEMA && r.v1.isEmpty() && !r.legacy) continue;
            if (r == null) {
                r = new FuelStore.Rec();
                r.id = id; r.legacy = true; r.live = false; r.ended = true; r.regional = "aus"; r.cell = FuelStore.CELL_NO;
                r.why = "Altfahrt ohne Abrufhistorie · nur Bundeswert";
                r.startUtc = startOf(id);
                r.day = plausible(r.startUtc) ? day(r.startUtc) : "";
            }
            try { if (!FuelStore.write(dir, r)) continue; } catch (IOException e) { continue; }
            legacy++;
            if (!r.bothFixed() && !r.day.isEmpty()) st.open.add(id);
        }
        if (legacy > 0) { st.migE = clock.elapsed(); st.migU = Math.max(0, utc()); }
        st.migrated = 2;
        stDirty = true;
    }

    /** Startzeit einer Altfahrt: Zusammenfassung (startMs), sonst aus der ID (lokale Zeit des Radios). */
    private long startOf(String id) {
        File js = new File(dir, id + FahrdatenStore.JSON);
        if (js.isFile() && js.length() < 64 * 1024) {
            try {
                Map<String, String> m = FahrdatenStore.parseFlat(new String(FahrdatenStore.readAll(js), StandardCharsets.UTF_8));
                long s = m == null ? 0 : FahrdatenStore.lng(m, "startMs", 0);
                if (s > 0) return s;
            } catch (IOException ignored) {}
        }
        Date d = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).parse(id.substring(0, 15), new ParsePosition(0));
        return d == null ? 0 : d.getTime();
    }

    // ------------------------------------------------------------------ Speichern
    private void flush() {
        for (String id : dirty) {
            FuelStore.Rec t = trips.get(id);
            if (t != null && !flushOne(t)) { trips.remove(id); if (st.open.remove(id)) stDirty = true; if (id.equals(active)) active = null; }
        }
        dirty.clear();
        if (stDirty) saveState();
    }

    private boolean flushOne(FuelStore.Rec t) {
        try { return FuelStore.write(dir, t); } catch (IOException e) { status = "Speichern: " + e.getMessage(); return true; }
    }

    static String fp(String key) {
        try {
            byte[] h = MessageDigest.getInstance("SHA-256").digest(("k706-sprit:" + key.toLowerCase(Locale.ROOT)).getBytes(StandardCharsets.UTF_8));
            StringBuilder b = new StringBuilder();
            for (int i = 0; i < 8; i++) b.append(String.format(Locale.ROOT, "%02x", h[i]));
            return b.toString();
        } catch (Exception e) { return "?"; }
    }

    private void saveState() {
        stDirty = false;
        if (stateFile == null) return;
        State s = st;
        s.boot = clock.boot();
        StringBuilder b = new StringBuilder("{");
        FahrdatenStore.q(b, "schema", 1); FahrdatenStore.q(b, "boot", s.boot);
        q(b, "tkSendE", s.tkSendE); FahrdatenStore.q(b, "tkSendU", s.tkSendU);
        q(b, "tkPauseE", s.tkPauseE); FahrdatenStore.q(b, "tkPauseU", s.tkPauseU); FahrdatenStore.q(b, "tkPauseDur", s.tkPauseDur);
        FahrdatenStore.q(b, "tkLock", s.tkLock);
        FahrdatenStore.q(b, "fc5", s.fc5); FahrdatenStore.q(b, "fc5Day", s.fc5Day); FahrdatenStore.q(b, "fc10", s.fc10); FahrdatenStore.q(b, "fc10Day", s.fc10Day);
        FahrdatenStore.q(b, "fcAtU", s.fcAtU);
        q(b, "fcTryE", s.fcTryE); FahrdatenStore.q(b, "fcTryU", s.fcTryU);
        q(b, "fcPauseE", s.fcPauseE); FahrdatenStore.q(b, "fcPauseU", s.fcPauseU); FahrdatenStore.q(b, "fcPauseDur", s.fcPauseDur);
        FahrdatenStore.q(b, "fcTimerUsed", s.fcTimerUsed);
        q(b, "hiBlockE", s.hiBlockE); FahrdatenStore.q(b, "hiBlockU", s.hiBlockU);
        q(b, "hiPauseE", s.hiPauseE); FahrdatenStore.q(b, "hiPauseU", s.hiPauseU); FahrdatenStore.q(b, "hiPauseDur", s.hiPauseDur);
        FahrdatenStore.q(b, "hiFirst", s.hiFirst); FahrdatenStore.q(b, "hiLast", s.hiLast);
        q(b, "migE", s.migE); FahrdatenStore.q(b, "migU", s.migU); FahrdatenStore.q(b, "migrated", s.migrated);
        FahrdatenStore.q(b, "offen", String.join(",", s.open));
        FahrdatenStore.q(b, "zellen", s.cells.size());
        for (int i = 0; i < s.cells.size(); i++) {
            Cell c = s.cells.get(i);
            FahrdatenStore.q(b, "z" + i, c.lat + "|" + c.lon + "|" + c.day + "|" + c.sendU + "|" + (c.sendE == NONE ? "" : c.sendE) + "|"
                    + c.e5.price + "|" + c.e5.radiusKm + "|" + c.e5.n + "|" + c.e10.price + "|" + c.e10.radiusKm + "|" + c.e10.n);
        }
        b.setLength(b.length() - 1);
        b.append('}');
        try { FahrdatenStore.writeAtomic(stateFile, b.toString()); } catch (IOException e) { status = "Zustand: " + e.getMessage(); }
    }

    private static void q(StringBuilder b, String k, long v) { FahrdatenStore.q(b, k, v == NONE ? null : (Object) v); }

    private void loadState() {
        Map<String, String> m = null;
        if (stateFile != null && stateFile.isFile() && stateFile.length() < 256 * 1024) {
            try { m = FahrdatenStore.parseFlat(new String(FahrdatenStore.readAll(stateFile), StandardCharsets.UTF_8)); } catch (IOException ignored) {}
        }
        if (m == null) return;
        State s = st;
        boolean same = clock.boot().equals(m.get("boot"));
        s.tkSendU = FahrdatenStore.lng(m, "tkSendU", 0);
        s.tkSendE = past(FahrdatenStore.lng(m, "tkSendE", NONE), s.tkSendU, same);
        s.tkPauseU = FahrdatenStore.lng(m, "tkPauseU", 0); s.tkPauseDur = FahrdatenStore.lng(m, "tkPauseDur", 0);
        s.tkPauseE = until(FahrdatenStore.lng(m, "tkPauseE", NONE), s.tkPauseU, s.tkPauseDur, same);
        s.tkLock = str(m, "tkLock");
        s.fc5 = FahrdatenStore.lng(m, "fc5", -1); s.fc5Day = str(m, "fc5Day"); s.fc10 = FahrdatenStore.lng(m, "fc10", -1); s.fc10Day = str(m, "fc10Day");
        s.fcAtU = FahrdatenStore.lng(m, "fcAtU", 0);
        s.fcTryU = FahrdatenStore.lng(m, "fcTryU", 0); s.fcTryE = past(FahrdatenStore.lng(m, "fcTryE", NONE), s.fcTryU, same);
        s.fcPauseU = FahrdatenStore.lng(m, "fcPauseU", 0); s.fcPauseDur = FahrdatenStore.lng(m, "fcPauseDur", 0);
        s.fcPauseE = until(FahrdatenStore.lng(m, "fcPauseE", NONE), s.fcPauseU, s.fcPauseDur, same);
        s.fcTimerUsed = "true".equals(m.get("fcTimerUsed"));
        s.hiBlockU = FahrdatenStore.lng(m, "hiBlockU", 0);
        s.hiBlockE = until(FahrdatenStore.lng(m, "hiBlockE", NONE), s.hiBlockU, HISTORY_RETRY_MS, same);
        s.hiPauseU = FahrdatenStore.lng(m, "hiPauseU", 0); s.hiPauseDur = FahrdatenStore.lng(m, "hiPauseDur", 0);
        s.hiPauseE = until(FahrdatenStore.lng(m, "hiPauseE", NONE), s.hiPauseU, s.hiPauseDur, same);
        s.hiFirst = str(m, "hiFirst"); s.hiLast = str(m, "hiLast");
        s.migU = FahrdatenStore.lng(m, "migU", 0); s.migE = past(FahrdatenStore.lng(m, "migE", NONE), s.migU, same);
        s.migrated = (int) FahrdatenStore.lng(m, "migrated", 0);
        for (String id : str(m, "offen").split(",")) if (FahrdatenStore.validId(id)) s.open.add(id);
        int n = (int) Math.min(CACHE_MAX, FahrdatenStore.lng(m, "zellen", 0));
        for (int i = 0; i < n; i++) {
            String[] p = str(m, "z" + i).split("\\|", -1);
            if (p.length != 11) continue;
            try {
                Cell c = new Cell();
                c.lat = Double.parseDouble(p[0]); c.lon = Double.parseDouble(p[1]); c.day = p[2]; c.sendU = Long.parseLong(p[3]);
                c.sendE = same && !p[4].isEmpty() ? Long.parseLong(p[4]) : NONE;
                long e5 = Long.parseLong(p[5]), e10 = Long.parseLong(p[8]);
                if (e5 > 0) c.e5 = FuelStore.Fuel.of(e5, FuelStore.SRC_REGIONAL, c.day, FuelStore.FIXED, c.sendU, Integer.parseInt(p[6]), Integer.parseInt(p[7]), CALC_REGIONAL);
                if (e10 > 0) c.e10 = FuelStore.Fuel.of(e10, FuelStore.SRC_REGIONAL, c.day, FuelStore.FIXED, c.sendU, Integer.parseInt(p[9]), Integer.parseInt(p[10]), CALC_REGIONAL);
                s.cells.add(c);
            } catch (NumberFormatException ignored) {}
        }
        if (!same) stDirty = true;
    }

    private static String str(Map<String, String> m, String k) { String v = m.get(k); return v == null ? "" : v; }

    /** Kurzer Zustand fuer Diagnose (keine Positionen, kein Schluessel). */
    String describe() {
        return status + " · gesendet: regional " + st.sent[TK] + ", Tageswert " + st.sent[FC] + ", Historie " + st.sent[HI];
    }
}
