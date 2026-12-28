package local.k706.guard;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * v2.11 Host-Test (Gegencheck 07): serialisierter Dimmer-Schreibweg (DimControl), Sicherung, Ruecklesen, Licht-Bestaetigung,
 * Gueltigkeit spontaner Box-Werte. Simuliert Android-Einstellungen und die Root-Shell.
 */
public class BrightnessTest {
    static int fails, checks;
    static void check(boolean ok, String what) { checks++; if (!ok) { fails++; System.out.println("  FAIL " + what); } else System.out.println("  ok   " + what); }

    /** Simulierte Android-Einstellungen + Root-Shell ("settings put/get system"). */
    static final class FakeSink implements DimControl.Sink {
        final Map<String, Integer> real = new HashMap<>();
        volatile boolean canWrite = true, putFails, rootFails;
        /** Root-Schreiben, dessen Befehl diesen Text enthaelt, wartet auf gate. */
        volatile String holdOn; volatile CountDownLatch gate, entered = new CountDownLatch(1);
        final List<String> rootCalls = new ArrayList<>();
        FakeSink(int b, int m) { real.put(DimControl.KEY_B, b); real.put(DimControl.KEY_M, m); }
        @Override public boolean canWrite() { return canWrite; }
        @Override public synchronized int getInt(String k, int def) { Integer v = real.get(k); return v == null ? def : v; }
        @Override public synchronized boolean putInt(String k, int v) { if (putFails) return false; real.put(k, v); return true; }
        @Override public String root(String cmd) throws Exception {
            synchronized (this) { rootCalls.add(cmd); }
            if (holdOn != null && cmd.contains(holdOn)) { entered.countDown(); gate.await(5, TimeUnit.SECONDS); }
            if (rootFails) throw new java.io.IOException("adbd weg");
            StringBuilder out = new StringBuilder();
            for (String part : cmd.split(";")) {
                Matcher put = Pattern.compile("settings put system (\\S+) (-?\\d+)").matcher(part.trim());
                Matcher get = Pattern.compile("settings get system (\\S+)").matcher(part.trim());
                synchronized (this) {
                    if (put.matches()) real.put(put.group(1), Integer.parseInt(put.group(2)));
                    else if (get.matches()) out.append(real.get(get.group(1))).append('\n');
                }
            }
            return out.toString();
        }
    }

    static final class MemStore implements DimControl.Store {
        int v = -1, m = -1; boolean saveFails;
        @Override public synchronized int saved() { return v; }
        @Override public synchronized int savedMode() { return m; }
        @Override public synchronized boolean save(int value, int mode) { if (saveFails) return false; v = value; m = mode; return true; }
        @Override public synchronized boolean clear() { v = -1; m = -1; return true; }
    }

    static DimControl ctl(FakeSink s, MemStore st, java.util.concurrent.Executor ex) {
        DimControl d = new DimControl(s, st, ex);
        d.stepSleepMs = 0; d.retryMs = 0;
        return d;
    }

    static void idle(ExecutorService ex) throws Exception { ex.submit(() -> {}).get(5, TimeUnit.SECONDS); }

    public static void main(String[] a) throws Exception {
        // 1. Bericht Fall 1: Start 202 + Automatik, Root-Schreiben fuer 29 verzoegert, Dimmer ungueltig -> Restore, dann altes
        //    Schreiben freigeben. Erwartet: 202, Automatik, Sicherung entfernt, kein spaeteres Ueberschreiben.
        {
            FakeSink s = new FakeSink(202, 1); MemStore st = new MemStore();
            s.canWrite = false; s.holdOn = "screen_brightness 29"; s.gate = new CountDownLatch(1);
            ExecutorService ex = Executors.newSingleThreadExecutor();
            DimControl d = ctl(s, st, ex);
            int[] unlocked = {0};
            d.onDimVerified = () -> unlocked[0]++;
            d.dimTo(29);
            check(st.saved() == 202 && st.savedMode() == 1, "Sicherung 202/Automatik vor der ersten Aenderung gespeichert");
            check(s.entered.await(5, TimeUnit.SECONDS), "Root-Schreiben fuer 29 haengt");
            d.restore();                                   // Dimmer ungueltig geworden
            s.gate.countDown();                            // altes Schreiben freigeben
            idle(ex);
            check(s.getInt(DimControl.KEY_B, -1) == 202, "Endwert 202 (war " + s.getInt(DimControl.KEY_B, -1) + ")");
            check(s.getInt(DimControl.KEY_M, -1) == 1, "Automatik wiederhergestellt (auch ohne direktes Schreibrecht, ueber Root)");
            check(st.saved() < 0, "Sicherung erst nach geprueftem Ruecklesen entfernt");
            Thread.sleep(50); idle(ex);
            check(s.getInt(DimControl.KEY_B, -1) == 202, "kein spaeteres Ueberschreiben");
            ex.shutdown();
        }
        // 1b. Gleiches Rennen mit direktem Schreibrecht und laufender Rampe: neueres Ziel/Restore bricht die Rampe ab.
        {
            FakeSink s = new FakeSink(202, 1); MemStore st = new MemStore();
            List<Runnable> q = new ArrayList<>();
            DimControl d = ctl(s, st, q::add);
            d.dimTo(29); d.restore();
            for (Runnable r : new ArrayList<>(q)) r.run();
            check(s.getInt(DimControl.KEY_B, -1) == 202 && s.getInt(DimControl.KEY_M, -1) == 1 && st.saved() < 0, "ueberholtes Ziel verworfen, Restore 202/Automatik");
        }
        // 2. Bericht Fall 2: direkter Schreibweg liefert putInt = false (und Root nicht erreichbar) -> Fehlerzustand, Sicherung bleibt.
        {
            FakeSink s = new FakeSink(202, 0); MemStore st = new MemStore();
            s.putFails = true; s.rootFails = true;
            List<Runnable> q = new ArrayList<>();
            DimControl d = ctl(s, st, q::add);
            int[] unlocked = {0};
            d.onDimVerified = () -> unlocked[0]++;
            d.dimTo(162);
            for (Runnable r : new ArrayList<>(q)) r.run();
            check(d.applied != 162 && d.applied == 202, "nicht als angewendet gemeldet (bestaetigt " + d.applied + ")");
            check(!d.error.isEmpty(), "Fehlerzustand: " + d.error);
            check(st.saved() == 202, "Sicherung erhalten");
            check(unlocked[0] == 0, "keine Nachtschicht-Freischaltung ohne bestaetigte Aenderung");
            // Restore scheitert ebenfalls -> Sicherung bleibt; spaeter klappt es
            q.clear(); d.restore(); for (Runnable r : new ArrayList<>(q)) r.run();
            check(st.saved() == 202, "gescheiterte Wiederherstellung: Sicherung bleibt");
            s.putFails = false; s.rootFails = false;
            q.clear(); d.restore(); for (Runnable r : new ArrayList<>(q)) r.run();
            check(st.saved() < 0 && s.getInt(DimControl.KEY_B, -1) == 202, "erneuter Versuch stellt her und entfernt die Sicherung");
        }
        // 2b. putInt false, Root funktioniert -> ueber Root bestaetigt; Nachtschicht genau einmal ausgeloest.
        {
            FakeSink s = new FakeSink(202, 1); MemStore st = new MemStore();
            s.putFails = true;
            List<Runnable> q = new ArrayList<>();
            DimControl d = ctl(s, st, q::add);
            int[] unlocked = {0};
            d.onDimVerified = () -> unlocked[0]++;
            d.dimTo(162); for (Runnable r : new ArrayList<>(q)) r.run();
            check(d.applied == 162 && "Root".equals(d.how) && s.getInt(DimControl.KEY_M, -1) == 0, "Rueckfall Root, Ruecklesen 162/manuell");
            check(unlocked[0] == 1, "Nachtschicht nach bestaetigter Aenderung");
        }
        // 3. Sicherung laesst sich nicht speichern -> nicht dimmen.
        {
            FakeSink s = new FakeSink(150, 1); MemStore st = new MemStore(); st.saveFails = true;
            List<Runnable> q = new ArrayList<>();
            DimControl d = ctl(s, st, q::add);
            d.dimTo(40);
            check(q.isEmpty() && s.getInt(DimControl.KEY_B, -1) == 150 && !d.error.isEmpty(), "ohne gespeicherte Sicherung keine Aenderung");
        }
        // 4. Neustart mit liegengebliebener Sicherung (z. B. nach Selbst-Update mitten im Dimmen): Original bleibt Original.
        {
            FakeSink s = new FakeSink(40, 0); MemStore st = new MemStore(); st.v = 180; st.m = 1;
            List<Runnable> q = new ArrayList<>();
            DimControl d = ctl(s, st, q::add);
            d.dimTo(60); for (Runnable r : new ArrayList<>(q)) r.run();
            check(st.saved() == 180 && st.savedMode() == 1, "vorhandene Sicherung nicht durch den gedimmten Wert ersetzt");
            q.clear(); d.restore(); for (Runnable r : new ArrayList<>(q)) r.run();
            check(s.getInt(DimControl.KEY_B, -1) == 180 && s.getInt(DimControl.KEY_M, -1) == 1 && st.saved() < 0, "nachgeholte Wiederherstellung 180/Automatik");
        }
        // 5. Licht-Bestaetigung: lights == -1 oder 0 regelt nicht; nur lights == 1.
        check(!Kombi.dimWanted(true, 0x75, -1), "Licht unbekannt (-1) -> keine Regelung");
        check(!Kombi.dimWanted(true, 0x75, 0), "Licht aus -> keine Regelung");
        check(Kombi.dimWanted(true, 0x75, 1), "Licht bestaetigt an -> Regelung");
        check(!Kombi.dimWanted(true, 0, 1) && !Kombi.dimWanted(true, -1, 1) && !Kombi.dimWanted(false, 0x75, 1), "kein Wert/Schalter aus -> keine Regelung");
        // 6. Gueltigkeit spontaner Box-Werte: aenderungsbasiertes 0x14 bleibt in der lebenden CAN-Verbindung gueltig.
        //    heldValid(now, rx, linkSince, lastCan, ttl, live)
        check(Kombi.heldValid(5_000, 1_000, 900, 4_900, 10_000, 5_000), "juenger als 10 s -> gueltig");
        check(Kombi.heldValid(60_000, 1_000, 900, 59_900, 10_000, 5_000), "60 s alt, gleiche lebende Verbindung -> gueltig (kein Ruecksprung)");
        check(!Kombi.heldValid(60_000, 1_000, 30_000, 59_900, 10_000, 5_000), "60 s alt, vor neuer Verbindung empfangen -> ungueltig");
        check(!Kombi.heldValid(60_000, 1_000, 900, 50_000, 10_000, 5_000), "60 s alt, CAN still (Zuendung aus) -> ungueltig");
        check(!Kombi.heldValid(60_000, 0, 900, 59_900, 10_000, 5_000), "nie empfangen -> ungueltig");
        // v2.13 (Chris: "Hat kein Dimmer"): 0x14 kommt beim Aufwachen der Box VOR dem ersten 41/02 (das bis 2.12 die Sitzung
        // hochzaehlte). Simuliert: Frames im 100-ms-Takt ab t=1000, 0x14 bei t=1000, erstes 41/02 bei t=1300 -> 10 min gueltig.
        {
            long link = 0, prev = 0;
            for (long t = 1_000; t <= 601_000; t += 100) { link = Kombi.linkStart(link, prev, t, 5_000); prev = t; }
            check(link == 1_000 && Kombi.heldValid(601_000, 1_000, link, prev, 10_000, 5_000), "0x14 vor dem ersten 41/02: nach 10 min weiter gueltig");
            long link2 = Kombi.linkStart(link, prev, prev + 8_000, 5_000);
            check(link2 == prev + 8_000 && !Kombi.heldValid(prev + 20_000, 1_000, link2, prev + 19_900, 10_000, 5_000),
                  "Luecke > 5 s (Zuendung aus/an) -> alter Dimmerwert ungueltig");
            check(Kombi.linkStart(0, 0, 500, 5_000) == 500 && Kombi.linkStart(500, 500, 4_000, 5_000) == 500, "Verbindungsbeginn: erster Frame, Takt < 5 s haelt");
        }
        // 7. Ruecklesen
        check(Kombi.readbackMatches("202\n1\n", 202, 1) && !Kombi.readbackMatches("202\n0\n", 202, 1) && !Kombi.readbackMatches("", 1, 1)
                && !Kombi.readbackMatches("29\nError: permission\n", 29, 0), "Ruecklesen Wert+Modus");
        System.out.println(fails == 0 ? "BrightnessTest OK — " + checks + " checks" : fails + " Fehler");
        if (fails != 0) System.exit(1);
    }
}
