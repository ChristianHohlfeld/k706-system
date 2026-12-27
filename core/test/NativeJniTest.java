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
                write(new File(nd, "crash"), "render 11 1\n");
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
                write(new File(nd, "crash"), "fft 7 1\n");
                Native.init(c);
                check(Native.active && !Native.fft, "Absturz in FFT -> nur FFT in Java (" + Native.why + ")");
                break;
            case "gate-loading":
                write(new File(nd, "loading"), "1");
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
                check(m.startsWith("data 11 "), "Signal-Handler hat 'data 11 <zeit>' geschrieben: " + m.trim());
                Native.init(c);
                check(!Native.active && Native.fft, "naechster Start: Daten/Renderer in Java (" + Native.why + ")");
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
        int[] st = new int[8]; long[] su = new long[1];
        for (int k = 0; k < 40; k++) {     // 4 s lang 10 Hz: 108 km/h bei Limit 80 -> Warnung nach Bestaetigung
            long t = now();
            Native.onMcu(g2(3420, 108f, 14.2f, 8.5f, 123456, 38));
            src = Native.limitSelect(t, sl, sf);
            Native.limitEvaluate(t, src, sf[0], sl[0], sl[1], 80, 80, true, false, false, 1, t + 10_000, "frei", 1);
            sleep(100);
        }
        String why = Native.limitState(now(), st, su);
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
        Native.setVersion("v2.6.0");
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
        // Seitensteuerung (Home-/Zurueck-Taste der Java-Huelle); ohne Fenster zeichnet der Host nur offscreen
        Native.openPage(3, 0);
        check(waitMode(3), "Seite Einstellungen geoeffnet");
        check(Native.back() && waitMode(0), "Zurueck -> HOME");
        check(!Native.back(), "Zurueck auf HOME: nichts zu schliessen");
        Native.openPage(2, 0); waitMode(2); Native.goHome();
        check(waitMode(0), "Home-Taste -> HOME");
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
