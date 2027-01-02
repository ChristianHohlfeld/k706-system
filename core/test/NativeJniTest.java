package local.k706.guard;

import android.content.Context;
import android.provider.Settings;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Random;

/**
 * v2.6: JNI-Test der echten libk706 (fuer den Host gebaut, gleicher Quelltext wie im APK) auf der Host-JVM.
 * Aufruf (je Szenario ein eigener Prozess, weil NativeGate einmal je Prozess entscheidet):
 *   java -Djava.library.path=<dir> local.k706.guard.NativeJniTest <szenario> <arbeitsordner>
 * Szenarien: fresh | gate-render | gate-fft | gate-loading | gate-switch | gate-off | crash-data | after-crash | data | render
 * v2.6.1 (Astra-Blocker, Host-Fenster = pbuffer, Fehler per NativeTestHooks):
 *   gl-ok | gl-initfail | gl-inithang | gl-swapfail | gl-noframe | gl-pending-dies + gl-pending-after |
 *   gl-teardown | gl-teardown-hung | crash-unbound + after-crash-unbound
 * v2.6.2 (Astra-Full-Review): gl-query-hang | gl-query-hung | gl-teardown-slow (Blocker A) | gl-freeze | gl-steady (Blocker B) |
 *   gl-hidden-pending (Waechter beim Verbergen) | gate-old-markers | gate-bans-unwritable + gate-bans-after (versionierte
 *   Markierungen, atomare Sperren) | gl-fbo (beide FBOs geprueft, Fehler weitergereicht) | gl-status-redraw (redraw)
 */
public class NativeJniTest {
    static int fails;
    static void check(boolean ok, String what) { System.out.println((ok ? "  ok   " : "  FAIL ") + what); if (!ok) fails++; }

    public static void main(String[] a) throws Exception {
        String sc = a[0];
        File dir = new File(a[1]);
        File nd = new File(dir, "native");
        nd.mkdirs();
        Context c = new Context(dir);
        System.out.println("Szenario " + sc);
        switch (sc) {
            case "fresh":
                Native.init(c);
                check(Native.loaded && Native.active && Native.fft, "ohne Markierung: nativ aktiv (" + Native.why + ")");
                check(!new File(nd, "loading").exists(), "Lade-Markierung nach erfolgreichem Laden entfernt");
                check(Native.bans().isEmpty(), "keine Sperren");
                break;
            case "gate-render":
                write(new File(nd, "crash"), "render 11 1 " + BuildInfo.CODE + "\n");
                Native.init(c);
                check(!Native.active && Native.fft, "Absturz im Renderer -> Canvas/Java, FFT bleibt nativ (" + Native.why + ")");
                check(!new File(nd, "crash").exists(), "Markierung verbraucht");
                check(Native.bans().startsWith("1 " + BuildInfo.CODE + " "), "Sperre fuer diesen versionCode: " + Native.bans());
                break;
            case "gate-render-again":                    // Sperre gilt beim naechsten Start weiter
                Native.init(c);
                check(!Native.active && Native.fft, "Sperre haelt ueber Neustart (" + Native.why + ")");
                break;
            case "gate-fft":
                write(new File(nd, "crash"), "fft 7 1 " + BuildInfo.CODE + "\n");
                Native.init(c);
                check(Native.active && !Native.fft, "Absturz in FFT -> nur FFT in Java (" + Native.why + ")");
                break;
            case "gate-loading":
                write(new File(nd, "loading"), BuildInfo.CODE + " 1");
                Native.init(c);
                check(!Native.active && !Native.fft && !Native.loaded, "Tod beim Laden -> alles Java, Bibliothek nicht geladen (" + Native.why + ")");
                break;
            case "gate-switch":
                Settings.Global.values.put("k706_renderer", "java");
                Native.init(c);
                check(!Native.active && Native.fft, "Schalter k706_renderer=java (" + Native.why + ")");
                break;
            case "gate-off":
                Settings.Global.values.put("k706_native", "off");
                Native.init(c);
                check(!Native.active && !Native.fft && !Native.loaded, "Schalter k706_native=off (" + Native.why + ")");
                break;
            case "crash-data":                           // echter Signalabsturz in nativem Code (Bereich Daten)
                Native.init(c);
                check(Native.active, "aktiv vor dem Absturz");
                System.out.flush();
                Native.crashTest(Native.DOM_DATA);
                check(false, "Prozess haette sterben muessen");
                break;
            case "after-crash": {
                String m = read(new File(nd, "crash"));
                check(m.startsWith("data 11 ") && m.trim().endsWith(" " + BuildInfo.CODE), "Signal-Handler hat 'data 11 <zeit> <versionCode>' geschrieben: " + m.trim());
                Native.init(c);
                check(!Native.active && Native.fft, "naechster Start: Daten/Renderer in Java (" + Native.why + ")");
                break;
            }
            case "crash-unbound":                        // Absturz in libk706 auf einem Thread ohne Bereich
                Native.init(c);
                check(Native.active, "aktiv vor dem Absturz");
                System.out.flush();
                Native.crashTest(0);
                check(false, "Prozess haette sterben muessen");
                break;
            case "after-crash-unbound": {
                String m = read(new File(nd, "crash"));
                check(m.startsWith("other 11 "), "Handler markiert Absturz ohne Bereichszuordnung (PC in libk706): " + m.trim());
                Native.init(c);
                check(!Native.active && !Native.fft, "naechster Start: alles Java (" + Native.why + ")");
                break;
            }
            case "gl-ok": glOk(c, nd); break;
            case "gl-initfail": glInitFail(c, nd); break;
            case "gl-inithang": glInitHang(c, nd); break;
            case "gl-swapfail": glSwapFail(c, nd); break;
            case "gl-noframe": glNoFrame(c, nd); break;
            case "gl-pending-dies": glPendingDies(c, nd); break;
            case "gl-pending-after":
                check(new File(nd, "glpending").exists(), "glpending vom Vorgaengerprozess vorhanden");
                Native.init(c);
                check(!Native.active && Native.fft, "naechster Start: Renderer gesperrt -> Canvas (" + Native.why + ")");
                check(Native.bans().contains(Native.DOM_RENDER + " " + BuildInfo.CODE + " "), "Sperre Renderer: " + Native.bans());
                check(!new File(nd, "glpending").exists(), "glpending verbraucht");
                break;
            case "gl-teardown": glTeardown(c); break;
            case "gl-teardown-hung": glTeardownHung(c); break;
            // v2.6.2
            case "gl-teardown-slow": glTeardownSlow(c); break;
            case "gl-query-hang": glQueryHang(c, false); break;
            case "gl-query-hung": glQueryHang(c, true); break;
            case "gl-freeze": glFreeze(c, nd); break;
            case "gl-steady": glSteady(c); break;
            case "gl-hidden-pending": glHiddenPending(c, nd); break;
            case "gl-fbo": glFbo(c, nd); break;
            case "gl-status-redraw": glStatusRedraw(c); break;
            case "gl-kacheln": glKacheln(c); break;
            case "gl-warmup": {
                // CI (llvmpipe auf frischem Runner): Mesa/LLVM einmal laden und Shader JIT-kompilieren, bevor die Szenarien
                // die 2,5-s-Startfrist (Native.INIT_WAIT_MS) pruefen. Prueft selbst keine Frist.
                long t0 = now();
                Native.init(c);
                int st = Native.renderWait(30000);
                long dt = now() - t0;
                byte[] px = Native.offscreen(640, 360, 0, 0, 0);
                System.out.println("  info GL-Aufwaermen: Zustand " + st + " nach " + dt + " ms, Offscreen " + (px != null) + " nach " + (now() - t0) + " ms (" + Native.why + ")");
                check(st == Native.RS_READY, "GL-Initialisierung abgeschlossen (ohne Frist)");
                break;
            }
            case "gate-install": {
                // v2.6.5: pm install -r beendet den frisch gestarteten Prozess beim Laden (SIGKILL) -> keine Sperre
                long inst = System.currentTimeMillis() - 1_000;
                android.content.pm.PackageManager.lastUpdateTime = inst;
                write(new File(nd, "loading"), BuildInfo.CODE + " " + (inst + 300));
                write(new File(nd, "glpending"), BuildInfo.CODE + " " + (inst + 400));
                Native.init(c);
                check(Native.active && Native.fft && Native.bans().isEmpty(), "Markierungen aus der Installationsphase: nativ aktiv, keine Sperre (" + Native.why + ")");
                check(!new File(nd, "glpending").exists() && !new File(nd, "loading").exists(), "Installations-Markierungen verbraucht");
                write(new File(nd, "inst.test"), String.valueOf(inst));
                // v2.11 Fenstergrenzen (-2.000 ms einschliesslich bis +INSTALL_GRACE_MS ausschliesslich)
                long i0 = 1_800_000_000_000L; String v = BuildInfo.CODE + " ";
                check(!Native.installPhase(v + (i0 - 2_001), i0) && Native.installPhase(v + (i0 - 2_000), i0), "Grenze -2.001 / -2.000 ms");
                check(Native.installPhase(v + (i0 + Native.INSTALL_GRACE_MS - 1), i0) && !Native.installPhase(v + (i0 + Native.INSTALL_GRACE_MS), i0),
                        "Grenze +" + (Native.INSTALL_GRACE_MS - 1) + " / +" + Native.INSTALL_GRACE_MS + " ms");
                check(read(new File(nd, "excused")).trim().equals(BuildInfo.CODE + " " + inst), "Entschuldigung je Installationsgeneration vermerkt");
                break;
            }
            case "gate-install-again": {
                // v2.11: zweiter ungeklaerter Abbruch derselben Installationsgeneration -> keine zweite Entschuldigung
                long inst = Long.parseLong(read(new File(nd, "inst.test")).trim());
                android.content.pm.PackageManager.lastUpdateTime = inst;
                write(new File(nd, "loading"), BuildInfo.CODE + " " + (inst + 500));
                Native.init(c);
                check(!Native.active && !Native.fft && !Native.loaded, "zweiter Abbruch im Installationsfenster -> alles Java (" + Native.why + ")");
                check(Native.bans().startsWith(Native.DOM_ALL + " " + BuildInfo.CODE + " "), "Sperre alle Bereiche: " + Native.bans());
                break;
            }
            case "gate-install-newgen": {
                // neue Installation (andere lastUpdateTime, z. B. naechstes Update oder verschobene Uhr): wieder genau eine Entschuldigung
                long inst = System.currentTimeMillis() - 500;
                android.content.pm.PackageManager.lastUpdateTime = inst;
                write(new File(nd, "glpending"), BuildInfo.CODE + " " + (inst + 100));
                Native.init(c);
                check(Native.active && Native.bans().isEmpty(), "neue Installationsgeneration: Abbruch einmal entschuldigt (" + Native.why + ")");
                break;
            }
            case "gate-install-late": {
                // dieselbe Markierung deutlich nach der Installation: weiterhin Tod beim Laden -> alles gesperrt
                long inst = System.currentTimeMillis() - 120_000;
                android.content.pm.PackageManager.lastUpdateTime = inst;
                write(new File(nd, "loading"), BuildInfo.CODE + " " + (inst + Native.INSTALL_GRACE_MS + 5_000));
                Native.init(c);
                check(!Native.active && !Native.fft && !Native.loaded, "Tod beim Laden nach der Installationsphase -> alles Java (" + Native.why + ")");
                check(Native.bans().startsWith(Native.DOM_ALL + " " + BuildInfo.CODE + " "), "Sperre alle Bereiche: " + Native.bans());
                break;
            }
            case "gate-old-markers": {
                // Markierungen aelterer Versionen (unversioniert bis v2.6.1 bzw. anderer versionCode) sperren nichts
                write(new File(nd, "crash"), "render 11 1\ndata 11 2 " + (BuildInfo.CODE - 1) + "\n");
                write(new File(nd, "loading"), "1700000000000");
                write(new File(nd, "glpending"), (BuildInfo.CODE - 1) + " 1700000000000");
                Native.init(c);
                check(Native.active && Native.fft && Native.bans().isEmpty(), "alte crash/loading/glpending-Markierungen: nativ aktiv, keine Sperre (" + Native.why + ")");
                check(!new File(nd, "crash").exists() && !new File(nd, "glpending").exists() && !new File(nd, "loading").exists(), "alte Markierungen verworfen");
                break;
            }
            case "gate-bans-unwritable": {
                // Sperren nicht speicherbar ("bans" ist ein Ordner): Markierung bleibt fuer den naechsten Start
                write(new File(nd, "crash"), "render 11 1 " + BuildInfo.CODE + "\n");
                check(new File(nd, "bans").mkdirs(), "Sperrdatei blockiert (Ordner)");
                Native.init(c);
                check(!Native.active, "Absturz dieser Version -> kein nativer Renderer (" + Native.why + ")");
                check(new File(nd, "crash").exists() && read(new File(nd, "crash")).startsWith("render 11 1 "), "Speichern gescheitert -> Absturzmarkierung NICHT geloescht");
                check(!new File(nd, "bans.tmp").exists(), "keine halbe Temp-Datei");
                break;
            }
            case "gate-bans-after": {
                check(new File(nd, "bans").delete(), "Sperrdatei wieder beschreibbar");
                Native.init(c);
                check(!Native.active && Native.fft, "naechster Start: Sperre aus der stehen gebliebenen Markierung (" + Native.why + ")");
                check(Native.bans().startsWith(Native.DOM_RENDER + " " + BuildInfo.CODE + " ") && !new File(nd, "crash").exists(), "Sperre gespeichert, erst danach Markierung entfernt: " + Native.bans());
                break;
            }
            case "data": data(c); break;
            case "render": render(c, a.length > 2 ? a[2] : null); break;
            default: throw new IllegalArgumentException(sc);
        }
        System.out.println(fails == 0 ? "OK " + sc : fails + " Fehler in " + sc);
        System.exit(fails == 0 ? 0 : 1);
    }

    // ------------------------------------------------------------------ Datenkern
    static byte[] g2(int rpm, float kmh, float volt, float temp, int odo, int fuel) {
        int sp = Math.round(kmh * 100), v = Math.round(volt * 100), t = Math.round(temp * 10);
        int[] d = {0x02, rpm >> 8, rpm & 255, sp >> 8, sp & 255, v >> 8, v & 255, (t >> 8) & 255, t & 255, (odo >> 16) & 255, (odo >> 8) & 255, odo & 255, fuel};
        return canFrame(0x41, d);
    }

    static byte[] canFrame(int type, int[] d) {
        byte[] b = new byte[1 + 3 + d.length + 1];
        b[0] = 0x41; b[1] = 0x2e; b[2] = (byte) type; b[3] = (byte) d.length;
        int s = type + d.length;
        for (int i = 0; i < d.length; i++) { b[4 + i] = (byte) d[i]; s += d[i] & 255; }
        b[4 + d.length] = (byte) (s ^ 0xff);
        return b;
    }

    static void data(Context c) {
        Native.init(c);
        check(Native.active, "aktiv");
        Native.ortungLaden("1 -0.02 0 1"); check("".equals(Native.ortungGelernt()), "Gelerntes der Ortung: ohne Fahrt nichts zu speichern");
        Native.homeFix(1, 1, 1, -1, -1, -1, true, -1, -1); Native.onDreh(false, 1, 0, 0, 9.81f); Native.onDreh(true, 1, 0, 0, .1f);
        float[] f = new float[8]; long[] l = new long[13]; int[] i = new int[15]; byte[] v = new byte[48];
        int ev = Native.onMcu(g2(3420, 108.0f, 14.2f, 8.5f, 123456, 38));
        check((ev & Native.EV_CAN) != 0 && (ev & Native.EV_G2) != 0, "Gruppe 2 erkannt (ev=" + ev + ")");
        Native.carState(f, l, i, v);
        check(f[1] == 3420 && Math.abs(f[0] - 108f) < 0.01f, "Drehzahl/Tempo: " + f[1] + " / " + f[0]);
        check(Math.abs(f[2] - 14.2f) < 0.01f && Math.abs(f[3] - 8.5f) < 0.01f && f[4] == 38, "Spannung/Temperatur/Tank: " + f[2] + " " + f[3] + " " + f[4]);
        check(l[0] == 123456 && l[6] == 1 && i[8] == 1, "km-Stand, Framezaehler, Sitzung: " + l[0] + " " + l[6] + " " + i[8]);
        // Pruefsumme falsch -> verworfen
        byte[] bad = g2(1000, 50, 14, 10, 1, 30); bad[bad.length - 1] ^= 1;
        ev = Native.onMcu(bad);
        Native.carState(f, l, i, v);
        check((ev & Native.EV_G2) == 0 && f[1] == 3420 && l[6] == 1, "falsche Pruefsumme verworfen");
        // Gruppe 1: Tueren/Handbremse/Gurt
        ev = Native.onMcu(canFrame(0x41, new int[]{0x01, 0x80 | 0x20 | 0x03}));
        Native.carState(f, l, i, v);
        check((ev & Native.EV_G1) != 0 && (i[0] & 0x1f) == 0x03 && i[3] == 1 && i[1] == 1, "Gruppe 1: Tueren " + i[0] + ", Handbremse, Gurt");
        // MCU-Spannung, Rueckwaertsgang
        Native.onMcu(new byte[]{0x29, (byte) 0x8C});
        Native.onMcu(new byte[]{0x28, 1});
        Native.carState(f, l, i, v);
        check(Math.abs(f[7] - 14.0f) < 0.01f && i[10] == 1, "MCU 0x29/0x28: " + f[7] + " V, Rueckwaerts " + i[10]);
        // Ausreisser (Drehzahlsprung in 10 ms) wird verworfen
        Native.onMcu(g2(3430, 108.2f, 14.2f, 8.5f, 123456, 38));
        Native.onMcu(g2(9000, 250f, 14.2f, 8.5f, 123456, 38));
        Native.carState(f, l, i, v);
        check(f[1] < 4000 && l[11] >= 1, "Ausreisser verworfen (rpm " + f[1] + ", verworfen " + l[11] + ")");

        // Tempowarnung: CAN-Quelle waehlen und mit Kartenlimit bewerten (Java liefert den Kartenschnappschuss)
        long now = now();
        long[] sl = new long[4]; float[] sf = new float[2];
        int src = Native.limitSelect(now, sl, sf);
        check(src == 1 && Math.abs(sf[0] - 108.2f) < 0.3f, "Quelle CAN, " + sf[0] + " km/h");
        int[] st = new int[8]; long[] su = new long[1]; String why = "";
        // 2.22.2: CAN-Werte gelten 500 ms. Stockt der Rechner laenger, ist die Messreihe unbrauchbar und wird wiederholt (hoechstens 5-mal).
        for (int lauf = 0; lauf < 5; lauf++) {
            long zuletzt = now(), luecke = 0;
            for (int k = 0; k < 40; k++) {     // 4 s lang 10 Hz: 108 km/h bei Limit 80 -> Warnung nach Bestaetigung
                long t = now(); luecke = Math.max(luecke, t - zuletzt); zuletzt = t;
                Native.onMcu(g2(3420, 108f, 14.2f, 8.5f, 123456, 38));
                src = Native.limitSelect(t, sl, sf);
                Native.limitEvaluate(t, src, sf[0], sl[0], sl[1], 80, 80, true, false, false, 1, t + 10_000, "frei", 1);
                sleep(100);
            }
            why = Native.limitState(now(), st, su); luecke = Math.max(luecke, now() - zuletzt);
            if (luecke < 400) break;
            System.out.println("  Rechner stockte " + luecke + " ms, Messreihe wiederholt");
        }
        check(st[1] == 80 && st[0] == 108 && st[3] == 1 && st[2] == 28, "Warnung 108 > 80, Ueberschreitung " + st[2] + " (" + why + ")");
        check(!Native.limitDescribe(now()).isEmpty(), "Beschreibung: " + Native.limitDescribe(now()));
        // Limit nicht nutzbar -> keine Warnung
        long t = now();
        Native.limitEvaluate(t, src, sf[0], sl[0], sl[1], 80, 80, false, false, false, 2, -1, "unsicher", 1);
        Native.limitState(now(), st, su);
        check(st[3] == 0, "unsichere Zuordnung: keine Warnung");

        // Drehmoment: Parameter setzen, gleichmaessige Beschleunigung
        Native.torqueParams(new float[]{1310, 80, 0.32f, 2.22f, 0.011f, 0.308f, 0.90f, 0.16f, 3.6f, 12f, 0.008f});
        float kmh = 60;
        for (int k = 0; k < 40; k++) { Native.onMcu(g2(Math.round(2000 + k * 15), kmh, 14.2f, 15f, 123460, 38)); kmh += 0.25f; sleep(100); }
        float[] tf = new float[8]; long[] tl = new long[3];
        String tw = Native.torqueOut(tf, tl);
        check(!Float.isNaN(tf[0]) && tf[0] > 20 && tf[0] < 400 && tl[0] != 0, "Drehmoment " + tf[0] + " Nm, " + tf[1] + " kW (" + tw + ")");

        // v2.8: Elektronik aus -> Platzhalter (-50,0 °C, Tank 0) gelten als unbekannt, nicht als Messwert
        int[] i2 = new int[19]; long[] l2 = new long[16];
        byte[] off = canFrame(0x41, new int[]{0x02, 0, 0, 0, 0, 0x05, 0x0f, 0xfe, 0x0c, 0x03, 0x43, 0x73, 0x00});
        Native.onMcu(off); Native.onMcu(off);      // zweimal: der Sprung auf 0 wird erst mit Bestaetigung uebernommen
        Native.carState(f, l2, i2, v);
        check(Float.isNaN(f[3]) && f[4] < 0 && i2[15] == 1 && Math.abs(f[2] - 12.95f) < 0.01f, "Elektronik aus: Temperatur " + f[3] + ", Tank " + f[4] + ", kombiOff " + i2[15]);
        Native.onMcu(g2(800, 0f, 12.9f, 7.5f, 123456, 41)); Native.onMcu(g2(800, 0f, 12.9f, 7.5f, 123456, 41));
        Native.carState(f, l2, i2, v);
        check(Math.abs(f[3] - 7.5f) < 0.01f && f[4] == 41 && i2[15] == 0, "Zuendung an: Werte wieder gueltig");
        // v2.8: Dimmer 0x14, Licht 0x24 Byte 0, 41/01 Datenbytes 2..5 auch mit gesetztem Bit 7
        Native.onMcu(canFrame(0x14, new int[]{0x75}));
        Native.onMcu(canFrame(0x24, new int[]{0x04, 0x02}));
        Native.onMcu(canFrame(0x41, new int[]{0x01, 0x40, 0x80, 0x00, 0xa0, 0x40}));
        Native.carState(f, l2, i2, v);
        check(i2[16] == 0x75 && i2[17] == 0x04 && (i2[0] & 0x3f) == 0 && i2[18] == 1 && i2[6] == 0x8000a040 && l2[13] > 0 && l2[14] > 0,
              "Dimmer " + Integer.toHexString(i2[16]) + ", 0x24 " + Integer.toHexString(i2[17]) + ", 41/01 " + Integer.toHexString(i2[6]));
        // v2.9 Tuerstatus: nur 0x24 stempelt die Haube (lastDoor24, l[15]); 41/01 laesst ihn unveraendert
        long door24 = l2[15];
        Native.onMcu(canFrame(0x41, new int[]{0x01, 0x01}));
        Native.carState(f, l2, i2, v);
        check(door24 > 0 && l2[15] == door24 && l2[5] >= door24, "0x24-Stempel " + door24 + " -> " + l2[15] + ", Tueren " + l2[5]);
        // FFT: gleiche Spitze und Prominenz wie die Java-Referenz (Fft.java + EngineSound-Suche)
        Random r = new Random(7);
        int same = 0, total = 0; float maxDiff = 0;
        for (int k = 0; k < 40; k++) {
            short[] buf = new short[N_FFT];
            double hz = 600 + r.nextInt(10000), amp = k % 5 == 0 ? 0 : 200 + r.nextInt(6000);
            for (int s = 0; s < buf.length; s++) buf[s] = (short) Math.max(-32768, Math.min(32767, amp * Math.sin(2 * Math.PI * hz * s / RATE_FFT) + r.nextGaussian() * 300));
            float[] out = new float[2];
            int nb = Native.fftPeak(buf, RATE_FFT, out);
            float[] ref = javaPeak(buf);
            total++;
            if (nb == (int) ref[0]) same++;
            if (nb == (int) ref[0] && nb > 0) maxDiff = Math.max(maxDiff, Math.abs(out[0] - ref[1]));
        }
        check(same == total && maxDiff < 0.05f, "FFT-Spitze gleich wie Java: " + same + "/" + total + ", Prominenz-Abweichung " + maxDiff + " dB");
    }

    static final int RATE_FFT = 32000, N_FFT = 4096;     // EngineSound.RATE / N

    /** Kopie von EngineSound.median/select (EngineSound selbst braucht AudioRecord und laeuft nicht auf dem Host). */
    static float median(float[] p, int c, float[] tmp) {
        int a = Math.max(1, c - 50), b = Math.min(p.length - 1, c + 50), n = b - a;
        System.arraycopy(p, a, tmp, 0, n);
        return select(tmp, n, n / 2);
    }
    static float select(float[] a, int n, int k) {
        int lo = 0, hi = n - 1;
        while (lo < hi) {
            float pv = a[(lo + hi) >>> 1];
            int i = lo, j = hi;
            while (i <= j) {
                while (a[i] < pv) i++;
                while (a[j] > pv) j--;
                if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
            }
            if (k <= j) hi = j; else if (k >= i) lo = i; else return a[k];
        }
        return a[k];
    }

    /** Java-Referenz: exakt die Schleife aus EngineSound.run (Java-Pfad). {bin, prominence} */
    static float[] javaPeak(short[] buf) {
        int N = buf.length, RATE = RATE_FFT;
        Fft f = new Fft(N);
        float[] p = new float[N / 2], tmp = new float[101];
        f.power(buf, 0, p);
        int lo = 500 * N / RATE, hi = 12000 * N / RATE, best = -1;
        float bestProm = 0;
        for (int i = lo; i < hi; i++) {
            if (p[i] < p[i - 1] || p[i] < p[i + 1]) continue;
            float prom = (float) (10 * Math.log10((p[i] + 1e-9f) / (median(p, i, tmp) + 1e-9f)));
            if (prom > bestProm) { bestProm = prom; best = i; }
        }
        return new float[]{best, bestProm};
    }

    // ------------------------------------------------------------------ Renderer (Mesa, ohne Fenster)
    static void render(Context c, String outDir) throws Exception {
        Native.init(c);
        check(Native.active, "aktiv");
        for (int id = 0; id < CockpitTypeData.COUNT; id++) Native.setFont(id, CockpitTypeData.inflate(id));
        Native.setPrefs("i:theme=2;");
        Native.setVersion("v2.6.1");
        Native.setStatus(true, true, false, false, 0);
        Native.onMcu(g2(3420, 108f, 14.2f, 8.5f, 123456, 38));
        byte[][] img = new byte[4][];
        String[] names = {"home-nacht", "home-tag", "einstellungen", "designs"};
        img[0] = Native.offscreen(1280, 720, 2, 0, -1);
        img[1] = Native.offscreen(1280, 720, 1, 0, 80);
        Native.setLines(1, new String[]{"— (Test)", "1390 kg", "kein Index"});
        img[2] = Native.offscreen(1280, 720, 2, 3, -1);
        img[3] = Native.offscreen(1280, 720, 2, 6, -1);
        for (int k = 0; k < img.length; k++) {
            byte[] px = img[k];
            check(px != null && px.length == 1280 * 720 * 4, names[k] + ": Bild geliefert");
            if (px == null) continue;
            int distinct = 0; java.util.HashSet<Integer> seen = new java.util.HashSet<>();
            for (int q = 0; q < px.length; q += 4 * 97) if (seen.add(((px[q] & 255) << 16) | ((px[q + 1] & 255) << 8) | (px[q + 2] & 255))) distinct++;
            check(distinct > 20, names[k] + ": " + distinct + " Farben (nicht leer)");
            if (outDir != null) ppm(new File(outDir, names[k] + ".ppm"), px);
        }
        check(!java.util.Arrays.equals(img[0], img[1]), "Tag und Nacht unterscheiden sich");
        float[] s = Native.stats();
        check(Native.glInfo.length() > 0, "GL: " + Native.glInfo);
        check(s.length == 17 && s[13] >= 0 && s[14] >= 1 && s[15] >= -1, "Bildtakt in der Statistik: " + s[13] + " Hz, Teiler " + s[14] + ", Verzug " + s[15]);
        // Seitensteuerung (Home-/Zurueck-Taste der Java-Huelle); ohne Fenster zeichnet der Host nur offscreen
        Native.openPage(3, 0);
        check(waitMode(3), "Seite Einstellungen geoeffnet");
        check(Native.back() && waitMode(0), "Zurueck -> HOME");
        check(!Native.back(), "Zurueck auf HOME: nichts zu schliessen");
        Native.openPage(2, 0); waitMode(2); Native.goHome();
        check(waitMode(0), "Home-Taste -> HOME");
    }

    // ------------------------------------------------------------------ v2.6.1 GL-Rueckfall (Blocker 1)
    static final long[] RS = new long[2];
    static long winFrames() { Native.renderState(RS); return RS[1]; }
    static void fonts() {
        try { for (int id = 0; id < CockpitTypeData.COUNT; id++) Native.setFont(id, CockpitTypeData.inflate(id)); }
        catch (Exception e) { check(false, "Schriften: " + e); }
    }

    /** Host-Fenster anlegen, Surface setzen, sichtbar. */
    static boolean show(int w, int h) {
        NativeTestHooks.newWindow(w, h);
        boolean ok = Native.setSurface(new android.view.Surface());
        Native.setVisible(true);
        return ok;
    }

    /**
     * RenderWatch wie GlDashView (alle 20 ms) bis OK/FALLBACK; Rueckgabe {Ergebnis, Dauer ms, Uhrzeit des
     * entscheidenden step-Aufrufs} – die Uhrzeit ist genau der now-Wert, mit dem RenderWatch entschieden hat.
     */
    static long[] watchUntil(RenderWatch w, long maxMs, Runnable during) {
        long t0 = now(), at; int r;
        do {
            at = now();
            r = w.step(at, true);
            if (r != RenderWatch.WAIT) break;
            if (during != null) during.run();
            sleep(20);
        } while (now() - t0 < maxMs);
        return new long[]{r, now() - t0, at};
    }

    static void glOk(Context c, File nd) {
        Native.init(c);
        check(Native.active && !new File(nd, "loading").exists(), "GL-Start bestaetigt, Lade-Markierung danach entfernt (" + Native.why + ")");
        fonts();
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen (bestaetigt)");
        int r0 = w.step(now(), true);
        check(r0 == RenderWatch.OK || new File(nd, "glpending").exists(), "vor dem ersten Bild: glpending gesetzt");
        long[] r = watchUntil(w, 3000, null);
        check(r[0] == RenderWatch.OK, "erstes Bild praesentiert nach " + r[1] + " ms (" + winFrames() + " Bilder)");
        check(!new File(nd, "glpending").exists() && Native.bans().isEmpty() && Native.active, "glpending entfernt, keine Sperre, nativ aktiv");
        // Verbesserung 1: Vertex-/Hilfspuffer werden wiederverwendet (keine neue Reservierung je Bild)
        for (int k = 0; k < 10; k++) { Native.onMcu(g2(2000 + k * 10, 50 + k, 14.1f, 9f, 123456, 38)); sleep(20); }
        int a0 = NativeTestHooks.scratchAllocs(); long f0 = winFrames();
        // Gezaehlt wird, bis genug Bilder da sind: Auf einem stark belasteten Rechner braucht das mehr als eine Sekunde.
        for (int k = 0; k < 60 || (winFrames() - f0 < 10 && k < 900); k++) { Native.onMcu(g2(2100 + k % 300 * 10, 60 + k % 200 * 0.5f, 14.1f, 9f, 123456, 38)); sleep(17); }
        long f1 = winFrames(); int a1 = NativeTestHooks.scratchAllocs();
        check(f1 - f0 >= 10 && a1 == a0 && a1 <= 3, "Leinwand-Puffer wiederverwendet: " + (f1 - f0) + " Bilder, Arbeitsspeicher angelegt " + a0 + " -> " + a1);
        // Verbesserung 2: unsichtbar wecken Fahrzeugdaten den Render-Thread nicht
        Native.setVisible(false);
        sleep(100);
        long wk0 = NativeTestHooks.wakes(), fr0 = winFrames();
        for (int k = 0; k < 200; k++) Native.onMcu(g2(2500 + k, 70, 14.1f, 9f, 123456, 38));
        sleep(150);
        long wk1 = NativeTestHooks.wakes(), fr1 = winFrames();
        check(wk1 == wk0 && fr1 == fr0, "unsichtbar: 200 Messwerte -> " + (wk1 - wk0) + " Weckrufe, " + (fr1 - fr0) + " Bilder");
        Native.setVisible(true);
        sleep(150);
        check(winFrames() > fr1, "wieder sichtbar: Messwert von vorher wird gezeichnet (" + (winFrames() - fr1) + " Bilder)");
        check(Native.setSurface(null) && NativeTestHooks.openRefs() == 0, "Surface-Abbau bestaetigt, Fenster freigegeben");
    }

    static void glInitFail(Context c, File nd) {
        System.loadLibrary("k706");
        NativeTestHooks.fault("ctxFail", 1);
        Native.init(c);
        check(Native.loaded && !Native.active && Native.fft, "eglCreateContext scheitert -> Canvas/Java, FFT nativ (" + Native.why + ")");
        check(Native.why.contains("eglCreateContext 0x3003"), "Grund aus dem Render-Thread: " + Native.why);
        check(Native.bans().startsWith(Native.DOM_RENDER + " " + BuildInfo.CODE + " "), "Renderer gesperrt: " + Native.bans());
        check(!new File(nd, "loading").exists(), "Lade-Markierung erst nach dem Entscheid entfernt");
    }

    static void glInitHang(Context c, File nd) throws Exception {
        System.loadLibrary("k706");
        NativeTestHooks.fault("ctxDelayMs", 4000);
        final boolean[] seen = new boolean[1];
        Thread obs = new Thread(() -> { sleep(1200); seen[0] = new File(nd, "loading").exists(); });
        obs.start();
        long t0 = now();
        Native.init(c);
        long dt = now() - t0;
        obs.join();
        check(seen[0], "1,2 s nach Start: GL-Initialisierung haengt, Lade-Markierung steht noch (nicht vorzeitig geloescht)");
        check(!Native.active && dt >= Native.INIT_WAIT_MS - 50 && dt < Native.INIT_WAIT_MS + 1500, "nach " + dt + " ms Rueckfall auf Canvas (" + Native.why + ")");
        check(Native.bans().startsWith(Native.DOM_RENDER + " "), "Renderer gesperrt: " + Native.bans());
        check(!new File(nd, "loading").exists(), "Lade-Markierung nach dem Entscheid entfernt");
    }

    static void glSwapFail(Context c, File nd) {
        Native.init(c);
        check(Native.active, "aktiv");
        fonts();
        NativeTestHooks.fault("swapFail", 1);
        RenderWatch w = new RenderWatch();
        NativeTestHooks.newWindow(1280, 720);
        check(Native.setSurface(new android.view.Surface()), "Surface uebernommen");
        check(w.step(now(), true) == RenderWatch.WAIT && new File(nd, "glpending").exists(), "sichtbare Surface ohne Bild: glpending gesetzt");
        Native.setVisible(true);
        long[] r = watchUntil(w, 3000, null);
        check(r[0] == RenderWatch.FALLBACK, "eglSwapBuffers scheitert -> Rueckfall nach " + r[1] + " ms: " + w.why);
        check(!Native.active && Native.why.startsWith("Rueckfall Canvas: eglSwapBuffers 0x3003"), "Canvas/Java aktiv: " + Native.why);
        check(Native.bans().startsWith(Native.DOM_RENDER + " " + BuildInfo.CODE + " ") && !new File(nd, "glpending").exists(), "glpending durch Sperre ersetzt: " + Native.bans());
        check(Native.setSurface(null), "Surface-Abbau nach Rueckfall bestaetigt");
    }

    static void glNoFrame(Context c, File nd) {
        Native.init(c);
        check(Native.active, "aktiv");
        NativeTestHooks.fault("noVsync", 1);
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen");
        final boolean[] mid = new boolean[1];
        final long t0 = now();
        long[] r = watchUntil(w, RenderWatch.FIRST_FRAME_MS + 2000, () -> { if (now() - t0 > 2000 && now() - t0 < 2100) mid[0] = new File(nd, "glpending").exists(); });
        check(mid[0], "nach 2 s ohne Bild: glpending steht noch");
        check(r[0] == RenderWatch.FALLBACK && r[1] >= RenderWatch.FIRST_FRAME_MS - 50 && r[1] < RenderWatch.FIRST_FRAME_MS + 500,
                "kein erstes Bild -> Rueckfall nach " + r[1] + " ms: " + w.why);
        check(!Native.active && Native.bans().startsWith(Native.DOM_RENDER + " ") && !new File(nd, "glpending").exists(), "Canvas, Renderer gesperrt");
    }

    static void glPendingDies(Context c, File nd) {
        Native.init(c);
        NativeTestHooks.fault("noVsync", 1);
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        check(w.step(now(), true) == RenderWatch.WAIT && new File(nd, "glpending").exists(), "Warten auf erstes Bild, glpending gesetzt");
        System.out.println(fails == 0 ? "OK gl-pending-dies" : fails + " Fehler in gl-pending-dies");
        System.out.flush();
        Runtime.getRuntime().halt(fails == 0 ? 0 : 1);              // Prozess endet ohne Aufraeumen (Zuendung aus / Absturz ausserhalb)
    }

    // ------------------------------------------------------------------ v2.6.1 Surface-Abbau (Blocker 3)
    static void glTeardown(Context c) throws Exception {
        Native.init(c);
        check(Native.active, "aktiv");
        fonts();
        NativeTestHooks.fault("swapDelayMs", 6);             // Bilder dauern laenger -> Abbau trifft laufende Bilder
        final boolean[] run = {true};
        Thread feed = new Thread(() -> { int k = 0; while (run[0]) { Native.onMcu(g2(1500 + (k++ % 3000), 40 + (k % 80), 14f, 9f, 1, 38)); sleep(4); } });
        feed.start();
        // Cold atlas upload is a first-frame case (the real RenderWatch deadline),
        // not one of the repeated surface-abandonment timings below.
        check(show(800, 480), "Kaltstart-Surface uebernommen");
        long cold = now();
        while (winFrames() < 2 && now() - cold < RenderWatch.FIRST_FRAME_MS) sleep(2);
        check(winFrames() >= 2, "Kaltstart vor Abbau-Serie: zwei Bilder nach " + (now() - cold) + " ms");
        check(Native.setSurface(null) && NativeTestHooks.openRefs() == 0, "Kaltstart-Surface synchron freigegeben");
        NativeTestHooks.destroyWindow();
        long maxWait = 0, sumWait = 0; int cycles = 40, ok = 0, refsOk = 0, drew = 0;
        for (int i = 0; i < cycles; i++) {
            NativeTestHooks.newWindow(800 + i * 8, 480);
            Native.setSurface(new android.view.Surface());
            Native.setVisible(true);
            long t0 = now();
            while (winFrames() < 2 && now() - t0 < 1000) sleep(2);
            if (winFrames() >= 2) drew++;
            sleep(i % 7);
            long ts = System.nanoTime();
            boolean r = Native.setSurface(null);                 // = surfaceDestroyed
            long dt = (System.nanoTime() - ts) / 1000;
            if (NativeTestHooks.openRefs() == 0) refsOk++;
            NativeTestHooks.destroyWindow();                     // Android gibt die Surface jetzt frei
            if (r) ok++;
            maxWait = Math.max(maxWait, dt); sumWait += dt;
        }
        // langsames Bild mitten im Swap (300 ms): Abbau wartet, bis es fertig ist
        NativeTestHooks.newWindow(1280, 720);
        Native.setSurface(new android.view.Surface());
        long t0 = now();
        while (winFrames() < 1 && now() - t0 < 1000) sleep(2);
        NativeTestHooks.fault("swapDelayOnce", 300);
        t0 = now();
        while (NativeTestHooks.inSwap() == 0 && now() - t0 < 1000) sleep(1);
        boolean inFlight = NativeTestHooks.inSwap() != 0;
        long ts = System.nanoTime();
        boolean r = Native.setSurface(null);
        long slow = (System.nanoTime() - ts) / 1_000_000;
        boolean refs0 = NativeTestHooks.openRefs() == 0;
        NativeTestHooks.destroyWindow();
        run[0] = false; feed.join();
        sleep(200);
        check(ok == cycles && refsOk == cycles && drew == cycles, cycles + " Abbau-Zyklen unter Last: bestaetigt " + ok + ", Fenster bei Rueckkehr freigegeben " + refsOk + ", je Fenster gezeichnet " + drew);
        System.out.println(String.format(java.util.Locale.ROOT, "  info Abbau-Wartezeit: Mittel %.2f ms, max %.2f ms", sumWait / 1000.0 / cycles, maxWait / 1000.0));
        check(inFlight && r && slow >= 150 && refs0, "Abbau waehrend 300-ms-Swap wartet auf das Bild: " + slow + " ms, danach freigegeben");
        check(NativeTestHooks.violations() == 0, "kein Zugriff auf eine zerstoerte Surface (" + NativeTestHooks.violations() + " Verstoesse, " + NativeTestHooks.swaps() + " Swaps)");
        check(Native.active && Native.bans().isEmpty(), "Renderer gesund, keine Sperre");
    }

    static void glTeardownHung(Context c) throws Exception {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        long t0 = now();
        while (winFrames() < 1 && now() - t0 < 1000) sleep(2);
        w.step(now(), true);
        NativeTestHooks.fault("swapDelayOnce", 6000);       // Render-Thread haengt 6 s im Treiber (> Renderer::HARD_WAIT_MS)
        Native.onMcu(g2(3000, 80, 14f, 9f, 1, 38));
        t0 = now();
        while (NativeTestHooks.inSwap() == 0 && now() - t0 < 1000) sleep(1);
        long ts = now();
        boolean r = Native.setSurface(null);
        long dt = now() - ts;
        NativeTestHooks.destroyWindow();
        check(!r && dt >= 3900 && dt < 4600, "haengender Render-Thread: Abbau nach " + dt + " ms als unbestaetigt gemeldet (laufender Zugriff bis zur Obergrenze abgewartet)");
        int wr = w.step(now(), false);
        check(wr == RenderWatch.FALLBACK && !Native.active && Native.why.contains("Surface-Abbau"), "Rueckfall auf Canvas: " + Native.why);
        ts = now();
        boolean r2 = Native.setSurface(null);
        check(now() - ts < 500, "weiterer Abbau blockiert den UI-Thread nicht erneut (" + (now() - ts) + " ms, " + r2 + ")");
        sleep(3000);                                          // Treiber kehrt zurueck, Render-Thread arbeitet die Warteschlange ab
        check(NativeTestHooks.violations() == 0, "nach dem Haenger kein Zugriff auf die zerstoerte Surface (" + NativeTestHooks.violations() + ")");
        check(NativeTestHooks.openRefs() == 0, "Fenster spaeter freigegeben (" + NativeTestHooks.openRefs() + " offen)");
    }

    // ------------------------------------------------------------------ v2.6.2 Blocker A: Surface-Zugriff nach Zerstoerung
    /**
     * Wie Astras Review-Test: Treiber blockiert NACH der echten Abfrage in eglQuerySurface (2850 ms), waehrenddessen
     * surfaceDestroyed. hung = true: Blockade (5500 ms) laenger als Renderer::HARD_WAIT_MS -> unbestaetigt, Rueckfall.
     */
    static void glQueryHang(Context c, boolean hung) {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen");
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        int hang = hung ? 5500 : 2850;
        NativeTestHooks.fault("queryHangOnce", hang);
        Native.touch(0, 200, 600);
        long t0 = now();
        while (NativeTestHooks.inSwap() != 2 && now() - t0 < 3000) sleep(1);
        check(NativeTestHooks.inSwap() == 2, "Render-Thread blockiert in eglQuerySurface (laufendes Bild)");
        long ts = now();
        boolean ack = Native.setSurface(null);                 // = surfaceDestroyed
        long dt = now() - ts, refs = NativeTestHooks.openRefs();
        NativeTestHooks.destroyWindow();                       // Android gibt die Surface jetzt frei
        long sw = NativeTestHooks.swaps();
        int wr = w.step(now(), false);
        sleep(hung ? 2500 : 1600);
        long late = NativeTestHooks.swaps() - sw, viol = NativeTestHooks.violations(), refsEnd = NativeTestHooks.openRefs();
        System.out.println("  info query" + (hung ? "-hung" : "") + ": ack=" + ack + ", wait=" + dt + " ms, refsAtReturn=" + refs + ", lateCalls=" + viol
                + ", lateSwaps=" + late + ", refsEnd=" + refsEnd + ", watch=" + wr + ", native=" + Native.active);
        check(viol == 0 && late == 0, "kein Zugriff und kein Swap auf die zerstoerte Surface (" + viol + " Zugriffe, " + late + " Swaps)");
        check(refsEnd == 0, "Fenster freigegeben (" + refsEnd + " offen)");
        if (!hung) {
            check(ack && refs == 0 && dt >= hang - 300 && dt < 4000,
                    "Abbau wartet auf das tatsaechliche Ende des laufenden Zugriffs: " + dt + " ms, bestaetigt, Fenster bei Rueckkehr frei (" + refs + ")");
            check(Native.active && Native.bans().isEmpty() && wr != RenderWatch.FALLBACK, "kein Rueckfall noetig, keine Sperre");
            check(show(1280, 720), "neue Surface uebernommen");
            long f0 = now();
            while (winFrames() < 1 && now() - f0 < 2000) sleep(5);
            check(winFrames() >= 1 && Native.setSurface(null) && NativeTestHooks.openRefs() == 0, "neue Surface zeichnet wieder, Abbau bestaetigt");
        } else {
            check(!ack && dt >= 3900 && dt < 4600, "Treiber blockiert laenger als " + 4000 + " ms: Abbau nach " + dt + " ms als unbestaetigt gemeldet");
            check(wr == RenderWatch.FALLBACK && !Native.active && Native.why.contains("Surface-Abbau"), "Rueckfall auf Canvas: " + Native.why);
        }
    }

    /** Swap dauert 3 s (unter Renderer::HARD_WAIT_MS): Abbau wartet das Bild ab, bestaetigt, kein Rueckfall. */
    static void glTeardownSlow(Context c) {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        NativeTestHooks.fault("swapDelayOnce", 3000);
        Native.onMcu(g2(3000, 80, 14f, 9f, 1, 38));
        long t0 = now();
        while (NativeTestHooks.inSwap() == 0 && now() - t0 < 1000) sleep(1);
        long ts = now();
        boolean r = Native.setSurface(null);
        long dt = now() - ts, refs = NativeTestHooks.openRefs();
        NativeTestHooks.destroyWindow();
        long sw = NativeTestHooks.swaps();
        sleep(500);
        check(r && refs == 0 && dt >= 2700 && dt < 3600, "Abbau waehrend 3-s-Swap: wartet " + dt + " ms auf das Ende, bestaetigt, Fenster frei");
        check(NativeTestHooks.violations() == 0 && NativeTestHooks.swaps() == sw, "danach kein Zugriff/Swap auf die zerstoerte Surface");
        check(w.step(now(), false) != RenderWatch.FALLBACK && Native.active && Native.bans().isEmpty(), "Renderer gesund, keine Sperre");
    }

    // ------------------------------------------------------------------ v2.6.2 Blocker B: eingefrorenes Cockpit
    /** Wie Astras Review-Test (Swap blockiert 6,8 s nach dem ersten Bild) mit GlDashView-Takt: Sekundentakt, ab Verdacht 100 ms. */
    static void glFreeze(Context c, File nd) {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen");
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        sleep(300);
        NativeTestHooks.fault("swapDelayOnce", 6800);
        Native.touch(0, 200, 600);
        long t0 = now();
        while (NativeTestHooks.inSwap() != 1 && now() - t0 < 3000) sleep(1);
        check(NativeTestHooks.inSwap() == 1, "Swap blockiert");
        long start = now(), f0 = winFrames(), next = start + 1000;
        int r = RenderWatch.OK, k = 0;
        while (Native.active && now() - start < 7000) {
            if (k++ % 5 == 0) Native.onMcu(g2(2000 + k, 50 + (k % 30), 14f, 9f, 1, 38));      // Fahrt: neue Messwerte
            if (now() >= next || w.waiting()) { r = w.step(now(), true); next = now() + 1000; }
            sleep(w.waiting() ? 100 : 20);
        }
        long dt = now() - start;
        check(r == RenderWatch.FALLBACK && !Native.active, "Stillstand nach dem ersten Bild -> Canvas nach " + dt + " ms: " + w.why);
        check(dt >= RenderWatch.STALL_MS - 400 && dt <= RenderWatch.STALL_MS + 300, "spaetestens nach " + RenderWatch.STALL_MS + " ms (+ Pruefraster): " + dt + " ms");
        check(winFrames() == f0 && w.why.startsWith("Cockpit steht"), "Bildzaehler stand bei " + f0);
        check(Native.bans().startsWith(Native.DOM_RENDER + " " + BuildInfo.CODE + " ") && !new File(nd, "glpending").exists(), "Renderer gesperrt: " + Native.bans());
    }

    /** Keine Fehlsperre: Fahrt mit Messwerten, Leerlauf ohne Daten und eine lange Pause (verborgen) bleiben OK. */
    static void glSteady(Context c) {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen");
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        long t0 = now(), f0 = winFrames(), maxStall = 0;
        int bad = 0, k = 0;
        long[] st = new long[3];
        while (now() - t0 < 6000 || winFrames() - f0 <= 100 && now() - t0 < 60000) {   // Fahrt: 50 Messwerte/s, Waechter alle 100 ms; auf langsamen Rechnern laenger
            Native.onMcu(g2(2000 + (k % 500), 40 + (k % 60), 14f, 9f, 1, 38));
            if (k++ % 5 == 0) { if (w.step(now(), true) != RenderWatch.OK) bad++; Native.renderState(st); maxStall = Math.max(maxStall, st[2]); }
            sleep(20);
        }
        long f1 = winFrames();
        check(bad == 0 && f1 - f0 > 100, "Fahrt: " + (f1 - f0) + " Bilder, Waechter immer OK, groesster Stillstand " + maxStall + " ms");
        t0 = now();
        while (now() - t0 < 5000) { if (w.step(now(), true) != RenderWatch.OK) bad++; Native.setStatus(false, false, false, false, 0); sleep(250); }
        check(bad == 0, "5 s Leerlauf ohne Daten: Waechter OK (" + (winFrames() - f1) + " Bilder im Sekundentakt)");
        w.reset(); Native.setVisible(false);                     // verborgen (GlDashView.onHidden)
        for (int i = 0; i < 300; i++) { Native.onMcu(g2(2500, 60, 14f, 9f, 1, 38)); sleep(20); }
        Native.setVisible(true);
        t0 = now();
        while (now() - t0 < 1500) { if (w.step(now(), true) != RenderWatch.OK) bad++; sleep(100); }
        check(bad == 0 && Native.active, "nach 6 s verborgen mit Messwerten: Wiederanzeigen ohne Fehlsperre");
    }

    /** Gelber Befund GlDashView: Pause vor dem ersten Bild, dann Wiederanzeigen -> keine sofortige Fehlsperre. */
    static void glKacheln(Context c) {
        // 2.22.7 (Flackern auf dem Radio): Die nachgestellte GPU laesst Kacheln aus, die dem vorigen Bild gleichen. Jedes gezeigte Bild
        // muss trotzdem ganz stimmen: in Fahrt, im Stand und nach der Rueckkehr aus einer anderen App (mit und ohne neues Fenster).
        Native.init(c); fonts();
        NativeTestHooks.fault("kachelGpu", 1);
        RenderWatch w = new RenderWatch();
        check(show(1280, 720), "Surface uebernommen");
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        kachelLauf("Start und Fahrt", 40); kachelLauf("Stand", 0);
        w.reset(); Native.setVisible(false); sleep(200); Native.setVisible(true);
        kachelLauf("Rueckkehr, Fenster blieb", 0);
        w.reset(); Native.setVisible(false); check(Native.setSurface(null), "Surface-Abbau bestaetigt"); NativeTestHooks.destroyWindow(); sleep(200);
        check(show(1280, 720), "neues Fenster uebernommen");
        kachelLauf("Rueckkehr, neues Fenster", 0);
        // 2.22.8 (Home und Zurueck wirkungslos, Einstellungen stehen): Taste in den Einstellungen -> Cockpit, ohne Reste der Seite
        for (int i = 0; i < 4; i++) {
            Native.openPage(SEITE_EINSTELLUNGEN, 0); sleep(500);
            boolean da = Native.mode() == SEITE_EINSTELLUNGEN;
            if (i % 2 == 0) Native.back(); else { Native.setVisible(false); Native.goHome(); Native.setVisible(true); }   // Home: Pause, neuer Intent, Fortsetzen
            long t0 = now(); while (Native.mode() != 0 && now() - t0 < 1000) sleep(5);
            check(da && Native.mode() == 0, "Einstellungen, " + (i % 2 == 0 ? "Zurueck" : "Home") + ": Cockpit nach " + (now() - t0) + " ms");
            kachelLauf("danach", 0);
        }
        check(Native.setSurface(null) && NativeTestHooks.openRefs() == 0 && NativeTestHooks.violations() == 0, "Fenster freigegeben, kein Zugriff nach dem Abbau");
    }
    /** Mindestens acht Bilder zeichnen lassen; keines davon darf alten oder schwarzen Inhalt zeigen. */
    static long kachelB, kachelF;
    static final int SEITE_EINSTELLUNGEN = 3;                     // Painter::SETTINGS
    static void kachelLauf(String name, int kmh) {
        long t0 = now(), b0 = kachelB;
        for (int k = 0; (k < 20 || NativeTestHooks.kachelBilder() - b0 < 8) && now() - t0 < 20000; k++) { Native.onMcu(g2(900 + k % 5 * 10, kmh, 14f, 9f, 1, 38)); sleep(40); }
        long b = NativeTestHooks.kachelBilder(), f = NativeTestHooks.kachelFalsch();
        check(b - b0 >= 8 && f == kachelF, name + ": " + (b - b0) + " Bilder, davon mit altem oder schwarzem Inhalt " + (f - kachelF));
        kachelB = b; kachelF = f;
    }

    static void glHiddenPending(Context c, File nd) {
        Native.init(c);
        NativeTestHooks.fault("noVsync", 1);                   // erstes Bild kommt (noch) nicht
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        check(w.step(now(), true) == RenderWatch.WAIT && new File(nd, "glpending").exists(), "Warten auf erstes Bild, glpending gesetzt");
        sleep(300);
        w.reset(); Native.setVisible(false);                     // Pause/Verbergen vor dem ersten Bild
        check(!new File(nd, "glpending").exists(), "verborgen: glpending zurueckgenommen (Prozessende im Hintergrund sperrt nicht)");
        sleep(RenderWatch.FIRST_FRAME_MS + 300);
        Native.setVisible(true);
        long t0 = now();                                         // Wiederanzeigen: ab hier muss die Frist neu laufen
        int r = w.step(t0, true);
        check(r == RenderWatch.WAIT && Native.active && new File(nd, "glpending").exists(), "Wiederanzeigen nach " + (RenderWatch.FIRST_FRAME_MS + 600) + " ms: keine Fehlsperre, Frist neu, glpending neu");
        // Gemessen wird ab t0 (= Zeitpunkt des Wiederanzeigens und Uhrzeit des ersten step), nicht ab dem Start der
        // Pruefschleife: haengt der erste step unter fremder Last (Dateischreiben in renderPending), beginnt die
        // Schleife spaeter, die Frist von RenderWatch aber nicht. Geprueft wird ohne Abschlag die volle Frist, und
        // zwar an der Uhrzeit, mit der RenderWatch selbst entschieden hat (Last kann sie nur spaeter machen); der Grund
        // nennt now - armedAt und muss genau fristMs sein, d. h. die Frist beginnt exakt beim Wiederanzeigen.
        long[] rr = watchUntil(w, RenderWatch.FIRST_FRAME_MS + 2000, null);
        long fristMs = rr[2] - t0, wallMs = now() - t0;
        check(rr[0] == RenderWatch.FALLBACK && w.why.equals("kein Bild nach " + fristMs + " ms bei sichtbarer Surface") && fristMs >= RenderWatch.FIRST_FRAME_MS && wallMs >= RenderWatch.FIRST_FRAME_MS,
                "Frist laeuft ab dem Wiederanzeigen: Rueckfall bei " + fristMs + " ms (Frist " + RenderWatch.FIRST_FRAME_MS + " ms, Uhr " + wallMs + " ms): " + w.why);
    }

    // ------------------------------------------------------------------ v2.6.2 FBO-Pruefung
    static void glFbo(Context c, File nd) {
        Native.init(c);
        fonts();
        int ms = NativeTestHooks.maxSamples();
        int ok4 = NativeTestHooks.fboProbe(256, 144, 4), ok1 = NativeTestHooks.fboProbe(256, 144, 1);
        boolean msaa = ms > 1;
        check((ok4 & 1) == 1 && ((ok4 >> 1) & 127) == (msaa ? 2 : 1) && (ok4 & 256) == 0, "MSAA-Ziel vollstaendig, " + ((ok4 >> 1) & 127) + " FBO-Pruefungen (GL_MAX_SAMPLES " + ms + ")");
        check((ok1 & 1) == 1 && ((ok1 >> 1) & 127) == 1, "Ziel ohne MSAA vollstaendig, 1 Pruefung");
        NativeTestHooks.fault("fboFailNth", 1);
        int f1 = NativeTestHooks.fboProbe(256, 144, 4);
        check((f1 & 1) == 0 && (f1 & 256) != 0, (msaa ? "Aufloese-FBO" : "FBO") + " unvollstaendig -> kein Ziel, Fehler gemeldet");
        if (msaa) {
            NativeTestHooks.fault("fboFailNth", 2);
            int f2 = NativeTestHooks.fboProbe(256, 144, 4);
            check((f2 & 1) == 0 && (f2 & 256) != 0, "MSAA-FBO unvollstaendig -> kein Ziel, Fehler gemeldet");
        }
        NativeTestHooks.fault("fboFailNth", 1);
        byte[] px = Native.offscreen(640, 360, 0, 0, 0);
        check(px == null, "Offscreen mit unvollstaendigem FBO -> kein (falsches) Bild");
        check(Native.offscreen(640, 360, 0, 0, 0) != null && Native.active, "danach Offscreen wieder normal, Renderer gesund");
        // Fenster: Ebenen-FBO unvollstaendig -> GL-Fehler -> Canvas-Rueckfall
        NativeTestHooks.fault("fboFailNth", 1);
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        long[] r = watchUntil(w, 3000, null);
        check(r[0] == RenderWatch.FALLBACK && w.why.startsWith("FBO unvollstaendig"), "Fenster: FBO-Fehler weitergereicht -> Rueckfall nach " + r[1] + " ms: " + w.why);
        check(!Native.active && Native.bans().startsWith(Native.DOM_RENDER + " ") && !new File(nd, "glpending").exists(), "Canvas, Renderer gesperrt");
    }

    // ------------------------------------------------------------------ v2.6.2 setStatus: Bild nur bei Aenderung
    static void glStatusRedraw(Context c) {
        Native.init(c);
        fonts();
        RenderWatch w = new RenderWatch();
        show(1280, 720);
        check(watchUntil(w, 5000, null)[0] == RenderWatch.OK, "erstes Bild");
        Native.setStatus(false, false, false, false, 0);
        sleep(300);
        // Leerlauf misst nur den Sekundentakt der Uhr; je Lauf 600 ms direkt nach einem Uhr-Bild
        long base = Long.MAX_VALUE, same = Long.MAX_VALUE;
        for (int round = 0; round < 3; round++) {
            alignAfterTick();
            long f0 = winFrames(); sleep(600); base = Math.min(base, winFrames() - f0);
            alignAfterTick();
            f0 = winFrames();
            for (int i = 0; i < 30; i++) { Native.setStatus(false, false, false, false, 0); sleep(20); }
            same = Math.min(same, winFrames() - f0);
        }
        alignAfterTick();
        long f0 = winFrames();
        Native.setStatus(false, true, false, false, 0);
        sleep(150);
        long changed = winFrames() - f0;
        check(base == 0 && same == 0, "30 unveraenderte Statusmeldungen: " + same + " Bilder (Leerlauf " + base + ")");
        check(changed >= 1, "geaenderter Status (WLAN): " + changed + " Bild(er)");
    }

    /** Wartet bis kurz nach einem Bild des Sekundentakts (die Uhr zeichnet ~5 ms nach jeder vollen Sekunde). */
    static void alignAfterTick() {
        long f = winFrames(), t0 = now();
        while (winFrames() == f && now() - t0 < 1500) sleep(2);
        sleep(30);
    }

    static boolean waitMode(int m) { for (int i = 0; i < 30; i++) { if (Native.mode() == m) return true; sleep(20); } return false; }

    static void ppm(File f, byte[] px) throws Exception {
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write(("P6\n1280 720\n255\n").getBytes(StandardCharsets.US_ASCII));
            byte[] row = new byte[1280 * 3];
            for (int y = 0; y < 720; y++) { for (int x = 0; x < 1280; x++) { int q = (y * 1280 + x) * 4; row[x * 3] = px[q]; row[x * 3 + 1] = px[q + 1]; row[x * 3 + 2] = px[q + 2]; } o.write(row); }
        }
    }

    /** = CLOCK_BOOTTIME des nativen Kerns (Host ohne Ruhezustand: CLOCK_MONOTONIC = System.nanoTime). */
    static long now() { return System.nanoTime() / 1_000_000L; }

    static void sleep(long ms) { try { Thread.sleep(ms); } catch (InterruptedException ignored) {} }
    static void write(File f, String s) throws Exception { try (FileOutputStream o = new FileOutputStream(f)) { o.write(s.getBytes(StandardCharsets.UTF_8)); } }
    static String read(File f) throws Exception { return f.isFile() ? new String(java.nio.file.Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8) : ""; }
}
