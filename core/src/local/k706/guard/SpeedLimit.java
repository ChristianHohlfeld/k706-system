package local.k706.guard;

import android.content.Context;
import android.location.Location;
import android.os.SystemClock;
import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.util.*;

/**
 * Tempolimit aus lokalem OSM-Index (v2.5). Kartenschaetzung fuer einen normalen Pkw – Verkehrszeichen
 * und Kombiinstrument bleiben massgeblich. Keine Regelung, kein Ton, kein Netzwerk.
 *
 * Index: <externer App-Ordner>/osm/{meta.txt, tiles/<iy>_<ix>.bin}, erzeugt auf mag mit
 * ops/osm-speed-index.py, per ADB uebertragen und atomar umbenannt (osm.new -> osm).
 *
 * Zuordnung je neuem Fix (GPS-Callback, nie aus onDraw): Fixalter <= 2 s, Genauigkeit <= 15 m,
 * Kandidaten <= 20 m, Kurs (bei >= 10 km/h und Kursgenauigkeit <= 20 Grad) gegen Segmentrichtung,
 * Einbahn-Pruefung, Konsistenz ueber die letzten Positionen (Vorgaenger an der gemeinsamen Grenze zaehlt mit),
 * Eindeutigkeit gegenueber Kandidaten mit anderem Limit.
 *
 * v2.5.12 (Astra-Review) – drei getrennte Werte:
 *  - Kandidat: Wertwechsel oder Ende erst nach 2 zeitlich aufeinanderfolgenden (<= 2 s), eindeutigen Fixes auf
 *    derselben Route; kein 1-Fix-Wechsel mehr. Lockerung/Ende erst nach gemessenem Ueberqueren der Grenze.
 *  - limit (bestaetigt): bleibt fuer das neutrale Schild stehen, bis ein neues Limit / Ende bestaetigt ist oder
 *    2 km ohne Stuetze gefahren wurden – Strecke jetzt aus CAN- bzw. GPS-Tempo, auch ohne GPS-Callback.
 *  - usable (Warnfreigabe): nur mit eindeutiger Stuetze < 3 s und < 75 m, ohne Widerspruch. Mehrdeutige Treffer
 *    stuetzen nicht. Nach hartem Verlust zwei frische eindeutige Fixes, auch wenn der alte Wert wieder auftaucht.
 */
final class SpeedLimit {
    static final float TILE = 0.02f;
    /** Bestaetigtes Limit fuer das Schild: > 0 nur nach bestaetigter Zuordnung; -1 = kein Schild. */
    static volatile int limit = -1;
    static volatile boolean zone;
    static volatile long at;                      // Messzeit des Fixes, der das Limit zuletzt eindeutig stuetzte
    static volatile String status = "kein Index", meta = "", datenstand = "", abdeckung = "";
    static volatile boolean indexOk;
    static volatile float projectedM;
    static volatile int matches, ambiguous;

    private static File root;
    private static long metaStamp, lastMetaCheck;
    private static final LinkedHashMap<String, List<Way>> cache = new LinkedHashMap<String, List<Way>>(16, 0.75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, List<Way>> e) { return size() > 16; }
    };
    private static final double[][] hist = new double[5][];   // lat, lon, t
    private static int histN;
    private static int candVal = -1, candCount, curWay = -1;
    private static Way candW; private static long candT;
    /** v2.5.1: aktuell befahrener Weg (Geometrie) fuer die Konnektivitaetspruefung; lost = Fixes ohne ihn. */
    private static Way cur;
    private static int lost;
    /** v2.5.12: zuletzt befahrene, zusammenhaengende Wege (juengster zuerst) fuer die Historienpruefung. */
    private static final Way[] chain = new Way[3];
    /** v2.5.12: Weg, der das bestaetigte Limit zuletzt gestuetzt hat (Grenzueberquerung bei Lockerung). */
    private static Way limitWay;
    /** Letzte Zuordnungen fuer Diagnose/Verifikation: "Weg-ID Wert Distanz Abstand-zum-Zweiten Status". */
    static final ArrayDeque<String> trace = new ArrayDeque<>();
    static volatile String traceText = "";

    static final class Way {
        int id, fwd, bwd, flags; int[] lat, lon;
    }

    /** Neutrales Schild: bestaetigtes Limit (1-250), sonst -1. */
    static int shown() {
        int l = limit;
        return l <= 0 || l > 250 ? -1 : l;
    }

    static final float STALE_M = 2_000;
    private static float sinceSupportM;
    static volatile boolean held;                // true = Schild gehalten (fuer die Warnung derzeit nicht freigegeben)

    // ---- v2.5.12 Warnfreigabe
    private static long trustedAt, lastSupportT, generation;
    private static double trustM;
    private static boolean trustUnknown = true, conflict = true;
    private static int reTrust;
    private static String conflictWhy = "kein Limit";
    static volatile String why = "kein Limit";

    /** Ein konsistenter Auszug fuer LimitWarn (unter dem Klassen-Lock erzeugt). */
    static final class Snap {
        final int limit, sign; final boolean usable, held, zone; final long generation, usableUntil; final String why;
        Snap(int limit, int sign, boolean usable, boolean held, boolean zone, long generation, long usableUntil, String why) {
            this.limit = limit; this.sign = sign; this.usable = usable; this.held = held; this.zone = zone;
            this.generation = generation; this.usableUntil = usableUntil; this.why = why;
        }
    }

    static synchronized Snap snap(long now) {
        int l = shown();
        boolean u = l > 0 && !trustUnknown && LimitGate.usable(now, trustedAt, trustM, indexOk, true, conflict);
        String w = u ? "frei" : !indexOk ? "kein Index" : l <= 0 ? "kein Limit" : conflict ? conflictWhy
                : trustUnknown ? "Strecke unbestimmt" : now - trustedAt >= LimitGate.TRUST_MS ? "Stütze > 3 s"
                : trustM >= LimitGate.TRUST_M ? "≥ 75 m ohne Stütze" : "gesperrt";
        why = w;
        held = l > 0 && !u;
        return new Snap(u ? l : -1, l, u, held, zone && l > 0, generation, u ? trustedAt + LimitGate.TRUST_MS : -1, w);
    }

    /**
     * Gefahrene Strecke aus zwei aufeinanderfolgenden echten Tempo-Messungen (CAN bevorzugt, sonst GPS).
     * Luecke > 2 s oder fehlende Vormessung -> Strecke seit der Stuetze unbestimmt -> Freigabe zurueck.
     */
    static synchronized void onSpeed(long t0, float v0, long t1, float v1) {
        if (!(v1 >= 0)) return;
        if (t0 <= 0 || !(v0 >= 0) || t1 <= t0 || t1 - t0 > 2_000) {
            if (t1 > trustedAt) trustUnknown = true;
            if (t0 > 0 && t1 > t0) sinceSupportM += v1 / 3.6f * Math.min(10_000, t1 - t0) / 1000f;
        } else {
            float m = (v0 + v1) / 2f / 3.6f * (t1 - t0) / 1000f;
            sinceSupportM += m;
            if (t1 > trustedAt) trustM += m;
        }
        if (limit > 0 && sinceSupportM > STALE_M) {
            limit = -1; zone = false; held = false; limitWay = null;
            hardLoss("abgelaufen (2 km ohne Bestätigung)");
            status = "abgelaufen (2 km ohne Bestätigung)";
        }
    }

    /** Befahrenen Weg setzen; Kette nur fortfuehren, wenn der neue Weg direkt anschliesst. */
    private static void setCur(Way w) {
        if (cur == null || lost >= 3 || (w != cur && !connected(cur, w))) Arrays.fill(chain, null);
        if (chain[0] != w) { System.arraycopy(chain, 0, chain, 1, chain.length - 1); chain[0] = w; }
        cur = w; lost = 0;
    }

    private static void trust(long t) { trustedAt = t; trustM = 0; trustUnknown = false; }

    /** Harter Verlust: Warnung sofort aus, Wiederfreigabe erst nach 2 frischen eindeutigen Stuetzen. */
    private static void hardLoss(String w) {
        if (!conflict) generation++;
        conflict = true; conflictWhy = w; reTrust = 0;
    }

    /** Eindeutige Stuetze fuer das bestaetigte Limit. */
    private static void support(long fixT, Way w) {
        sinceSupportM = 0; at = fixT; limitWay = w; matches++;
        if (conflict) {
            reTrust = fixT > lastSupportT && fixT - lastSupportT <= 2_000 ? reTrust + 1 : 1;
            if (reTrust >= 2) { conflict = false; trust(fixT); }
        } else trust(fixT);
        lastSupportT = fixT;
    }

    /** Status ohne das Schild zu loeschen (weiche Luecke: weder Stuetze noch Widerspruch). */
    private static void hold(String why) {
        status = limit > 0 ? why + " · halte " + limit : why;
        candCount = 0;
    }

    static synchronized void onFix(Context c, Location l, long fixT) {
        checkIndex(c);
        if (!indexOk) { clear("kein Index"); return; }
        if (SystemClock.elapsedRealtime() - fixT > 2_000) { hold("Fix zu alt"); cur = null; lost = 0; return; }
        if (!l.hasAccuracy() || l.getAccuracy() > 15) { hold("Genauigkeit > 15 m"); return; }
        double la = l.getLatitude(), lo = l.getLongitude();
        final double rawLa = la, rawLo = lo;
        System.arraycopy(hist, 0, hist, 1, hist.length - 1);
        hist[0] = new double[]{la, lo, fixT};
        histN = Math.min(hist.length, histN + 1);

        float kmh = l.hasSpeed() ? l.getSpeed() * 3.6f : -1;
        boolean useCourse = l.hasBearing() && kmh >= 10 && (!l.hasBearingAccuracy() || l.getBearingAccuracyDegrees() <= 20);
        float course = l.getBearing();
        boolean still = kmh >= 0 && kmh < 3;

        // v2.5.6: Latenz ausgleichen – Position entlang des Kurses um (Fixalter + 0,3 s) vorausprojizieren.
        // v2.5.12: nur fuer die Kandidatensuche; Lockerung/Ende erst nach gemessenem Ueberqueren (rawLa/rawLo).
        if (useCourse && kmh >= 30) {
            double lagS = Math.min(1.5, (SystemClock.elapsedRealtime() - fixT) / 1000.0 + 0.3);
            double m = kmh / 3.6 * lagS, br = Math.toRadians(course);
            la += m * Math.cos(br) / 110_540.0;
            lo += m * Math.sin(br) / (111_320.0 * Math.cos(Math.toRadians(la)));
            projectedM = (float) m;
        } else projectedM = 0;
        List<Way> cand = near(la, lo);
        if (cand == null) { hold("keine Abdeckung"); hardLoss("keine Abdeckung"); cur = null; lost = 0; return; }
        double cosLat = Math.cos(Math.toRadians(la));
        Way best = null; double bestScore = 1e9; int bestVal = -1;
        // zweitbester Kandidat mit ANDEREM Wert
        double otherScore = 1e9;
        List<Object[]> scored = new ArrayList<>();
        for (Way w : cand) {
            double[] r = nearest(w, la, lo, cosLat);
            double d = r[0];
            if (d > 20) continue;
            boolean forward = true; double hd = 0;
            if (useCourse) {
                double diff = angDiff(course, r[1]);
                forward = diff <= 90;
                hd = forward ? diff : 180 - diff;
                if (hd > 35) continue;
                if ((w.flags & 2) != 0 && !forward) continue;   // Einbahn gegen Zeichenrichtung
                if ((w.flags & 4) != 0 && forward) continue;
            } else if (!still && kmh >= 10) continue;          // Fahrt ohne brauchbaren Kurs: nicht raten
            // Konnektivitaet: solange der bisherige Weg noch plausibel ist, nur ihn oder direkt verbundene
            // Wege (gemeinsamer Knoten) zulassen -> kein Sprung auf Parallelstrasse, Bruecke oder Rampe ohne Abzweig.
            if (cur != null && lost < 3 && w.id != cur.id && !connected(cur, w)) continue;
            // Konsistenz mit vorherigen Positionen. v2.5.12: bei einem direkt anschliessenden Folgeabschnitt duerfen
            // Punkte vor der gemeinsamen Grenze auf dem Vorgaenger liegen (kein kuenstliches Verwerfen des neuen Wegs).
            boolean onChain = cur != null && lost < 3;
            double cons = 0; int cn = 0;
            for (int i = 1; i < histN; i++) {
                if (fixT - hist[i][2] > 6_000) break;
                double dh = nearest(w, hist[i][0], hist[i][1], cosLat)[0];
                if (onChain) for (Way p : chain) if (p != null && p != w) dh = Math.min(dh, nearest(p, hist[i][0], hist[i][1], cosLat)[0]);
                cons += dh; cn++;
            }
            if (cn > 0) { cons /= cn; if (cons > 25) continue; }
            int val = forward ? w.fwd : w.bwd;
            if (!useCourse) val = w.fwd == w.bwd ? w.fwd : 254;      // Richtung unbekannt -> nur richtungsgleiche Werte
            double score = d + hd * 0.3 + cons * 0.5;
            scored.add(new Object[]{w, score, val});
        }
        if (scored.isEmpty()) {
            lost++;
            if (lost >= 3) cur = null;
            hold("keine Strasse eindeutig"); hardLoss("keine Strasse eindeutig"); log(-1, -1, 0, 0, kmh); return;
        }
        for (Object[] s : scored) if ((double) s[1] < bestScore) { bestScore = (double) s[1]; best = (Way) s[0]; bestVal = (int) s[2]; }
        for (Object[] s : scored) if ((int) s[2] != bestVal && (double) s[1] < otherScore) otherScore = (double) s[1];
        if (otherScore - bestScore < 8) {
            ambiguous++;
            // v2.5.12: mehrdeutig stuetzt nie; konkurrierender Wert -> keine Warnung auf altem Wert
            if (limit > 0 && bestVal != limit) hardLoss("mehrdeutig");
            hold("mehrdeutig"); log(best.id, bestVal, bestScore, otherScore - bestScore, kmh); return; }
        setCur(best);
        if (still && curWay >= 0 && best.id != curWay) { hold("Stillstand, Segment unklar"); return; }

        int show = bestVal >= 1 && bestVal <= 250 ? bestVal : -1;   // none/signals/walk/bedingt -> kein Schild
        int key = show > 0 ? show : bestVal == 251 ? 251 : -1;
        // Kandidatenserie: gleicher Wert, zeitlich aufeinanderfolgend (neuer Zeitstempel, <= 2 s) und auf derselben
        // Route (gleicher oder direkt verbundener Weg). Lange Luecke, Doppel-Zeitstempel oder Sprung -> neue Serie.
        boolean series = key == candVal && candW != null && fixT > candT && fixT - candT <= 2_000
                && (best.id == candW.id || connected(candW, best));
        if (series) candCount++; else { candVal = key; candCount = 1; }
        candW = best; candT = fixT;
        curWay = best.id;
        // Lockerung (hoeheres Limit) oder Ende erst, wenn die gemessene (nicht projizierte) Position den alten Weg
        // tatsaechlich verlassen hat.
        boolean crossed = true;
        if (limit > 0 && limitWay != null && limitWay.id != best.id && (key == 251 || show > limit)) {
            double cosRaw = Math.cos(Math.toRadians(rawLa));
            crossed = nearest(best, rawLa, rawLo, cosRaw)[0] <= nearest(limitWay, rawLa, rawLo, cosRaw)[0];
        }
        boolean confirmed = candCount >= 2 && crossed;
        if (show > 0 && show == limit) {                 // eindeutige Stuetze fuer das angezeigte Schild
            support(fixT, best);
            zone = (best.flags & 1) != 0 && show <= 30;
            status = conflict ? "bestätige erneut " + show : "zugeordnet";
        } else if (confirmed && show > 0) {              // bestaetigter Wechsel auf ein neues Limit (atomar)
            limit = show;
            zone = (best.flags & 1) != 0 && show <= 30;
            generation++;
            conflict = false; reTrust = 0;
            support(fixT, best);
            status = "zugeordnet";
        } else if (confirmed && bestVal == 251 && limit > 0) {   // bestaetigtes Ende: kein Limit mehr
            limit = -1; zone = false; held = false; limitWay = null;
            hardLoss("kein Limit (none)");
            status = "kein Limit (none)";
        } else if (limit > 0) {
            // Widerspruch zum bestaetigten Wert: Schild bleibt (Chris), Warnung ruht bis zur Klaerung
            String w = show > 0 ? "bestätige " + show : bestVal == 251 ? "bestätige Ende" : bestVal == 252 ? "Wechselzeichen" : bestVal == 254 ? "bedingt/unklar"
                    : bestVal == 253 ? "Schrittgeschwindigkeit" : "Limit fehlt in OSM";
            hardLoss(w);
            status = w + " · halte " + limit;
        } else if (show <= 0) {
            status = bestVal == 251 ? "kein Limit (none)" : bestVal == 252 ? "Wechselzeichen" : bestVal == 253 ? "Schrittgeschwindigkeit"
                    : bestVal == 254 ? "bedingt/unklar" : "Limit fehlt in OSM";
        } else status = "bestätige " + show;
        log(best.id, bestVal, bestScore, otherScore - bestScore, kmh);
    }

    private static boolean connected(Way a, Way b) {
        for (int i = 0; i < a.lat.length; i++)
            for (int j = 0; j < b.lat.length; j++)
                if (a.lat[i] == b.lat[j] && a.lon[i] == b.lon[j]) return true;
        return false;
    }

    private static void log(int way, int val, double score, double margin, float kmh) {
        String e = String.format(Locale.ROOT, "%d %s %.0f %s %.0fkmh %s", way, val < 0 ? "-" : String.valueOf(val), score,
                margin > 1e8 ? "eind" : String.format(Locale.ROOT, "%.0f", margin), kmh, status);
        synchronized (trace) {
            trace.addLast(e);
            while (trace.size() > 30) trace.removeFirst();
            traceText = String.join(" | ", trace);
        }
    }

    private static void clear(String why) {
        limit = -1; zone = false; held = false; sinceSupportM = 0; status = why; candCount = 0; curWay = -1;
        limitWay = null; trustedAt = 0; hardLoss(why);
        if ("Fix zu alt".equals(why) || "kein Index".equals(why) || "keine Abdeckung".equals(why)) { cur = null; lost = 0; }
    }

    /** Distanz (m) des Punkts zur Linie und Segmentrichtung (Grad, Zeichenrichtung). */
    private static double[] nearest(Way w, double la, double lo, double cosLat) {
        double best = 1e18, brg = 0;
        for (int i = 0; i + 1 < w.lat.length; i++) {
            double ay = w.lat[i] / 1e6, ax = w.lon[i] / 1e6, by = w.lat[i + 1] / 1e6, bx = w.lon[i + 1] / 1e6;
            double x1 = (ax - lo) * cosLat * 111_320, y1 = (ay - la) * 110_540;
            double x2 = (bx - lo) * cosLat * 111_320, y2 = (by - la) * 110_540;
            double dx = x2 - x1, dy = y2 - y1, len2 = dx * dx + dy * dy;
            double t = len2 == 0 ? 0 : Math.max(0, Math.min(1, -(x1 * dx + y1 * dy) / len2));
            double px = x1 + t * dx, py = y1 + t * dy, d = px * px + py * py;
            if (d < best) { best = d; brg = (Math.toDegrees(Math.atan2(dx, dy)) + 360) % 360; }
        }
        return new double[]{Math.sqrt(best), brg};
    }

    private static double angDiff(double a, double b) {
        double d = Math.abs(((a - b) % 360 + 360) % 360);
        return d > 180 ? 360 - d : d;
    }

    private static List<Way> near(double la, double lo) {
        int iy = (int) Math.floor(la / TILE), ix = (int) Math.floor(lo / TILE);
        List<Way> out = new ArrayList<>();
        Set<Integer> ids = new HashSet<>();
        boolean any = false;
        double fy = la / TILE - iy, fx = lo / TILE - ix;
        int dyLo = fy < 0.1 ? -1 : 0, dyHi = fy > 0.9 ? 1 : 0, dxLo = fx < 0.1 ? -1 : 0, dxHi = fx > 0.9 ? 1 : 0;
        for (int y = iy + dyLo; y <= iy + dyHi; y++)
            for (int x = ix + dxLo; x <= ix + dxHi; x++) {
                List<Way> t = tile(y, x);
                if (t == null) continue;
                any = true;
                for (Way w : t) if (ids.add(w.id)) out.add(w);
            }
        return any ? out : null;
    }

    private static List<Way> tile(int y, int x) {
        String k = y + "_" + x;
        if (cache.containsKey(k)) return cache.get(k);
        File f = new File(root, "tiles/" + k + ".bin");
        List<Way> l = null;
        if (f.isFile()) {
            try (DataInputStream in = new DataInputStream(new BufferedInputStream(new FileInputStream(f), 65536))) {
                if (in.readInt() != 0x4B374F31) throw new IllegalStateException("Kachel " + k + " ungueltig");
                int n = in.readInt();
                l = new ArrayList<>(n);
                for (int i = 0; i < n; i++) {
                    Way w = new Way();
                    w.id = in.readInt(); w.fwd = in.readUnsignedByte(); w.bwd = in.readUnsignedByte(); w.flags = in.readUnsignedByte();
                    int m = in.readShort();
                    w.lat = new int[m]; w.lon = new int[m];
                    for (int j = 0; j < m; j++) { w.lat[j] = in.readInt(); w.lon[j] = in.readInt(); }
                    l.add(w);
                }
            } catch (Exception e) { status = "Kachel defekt: " + e.getMessage(); indexOk = false; l = null; }
        }
        cache.put(k, l);
        return l;
    }

    /** Index alle 60 s auf Wechsel pruefen; neuer Stand -> Cache und Zuordnung verwerfen. */
    private static void checkIndex(Context c) {
        long now = SystemClock.elapsedRealtime();
        if (lastMetaCheck != 0 && now - lastMetaCheck < 60_000) return;
        lastMetaCheck = now;
        File base = c.getExternalFilesDir(null);
        if (base == null) { indexOk = false; status = "kein Speicher"; return; }
        root = new File(base, "osm");
        File m = new File(root, "meta.txt");
        if (!m.isFile()) { indexOk = false; status = "kein Index"; return; }
        if (m.lastModified() == metaStamp && indexOk) return;
        metaStamp = m.lastModified();
        cache.clear(); clear("Index geladen");
        try (FileInputStream in = new FileInputStream(m)) {
            byte[] b = new byte[(int) Math.min(4096, m.length())];
            int n = in.read(b);
            meta = new String(b, 0, Math.max(0, n), "UTF-8");
            datenstand = val(meta, "datenstand"); abdeckung = val(meta, "abdeckung");
            indexOk = meta.contains("OpenStreetMap");
        } catch (Exception e) { indexOk = false; status = "meta.txt: " + e.getMessage(); }
    }

    private static String val(String m, String k) {
        for (String line : m.split("\n")) if (line.startsWith(k + "=")) return line.substring(k.length() + 1).trim();
        return "";
    }
}
