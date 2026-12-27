package local.k706.guard;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.media.AudioManager;
import android.os.Build;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * Radio-seitiges Selbst-Update (unabhaengig von mag).
 * Das K706 fragt selbst das neueste GitHub-Release von ChristianHohlfeld/k706-system ab,
 * laedt die signierte APK, prueft SHA-256 und Signaturzertifikat, installiert sie per Root
 * und zeigt danach den einheitlichen Update-Toast.
 *
 * Token (nur Lesen): <device-protected files>/github.token, chmod 600.
 * Ohne Token passiert nichts.
 *
 * v2.6.3: Unter Android 9/10 liest getPackageArchiveInfo die Zertifikate einer APK-Datei nur mit
 * GET_SIGNATURES (GET_SIGNING_CERTIFICATES allein liefert signingInfo == null und signatures == null).
 * Bis 2.6.2 lehnte der Updater deshalb jede APK als "Signaturzertifikat weicht ab" ab und lud sie
 * alle 2 Minuten neu. Jetzt: beide Flags, Vergleich ueber alle gelieferten Zertifikate, und eine bereits
 * geladene APK mit passender SHA-256 wird wiederverwendet; eine abgelehnte SHA-256 wird nicht erneut geladen.
 *
 * v2.11 (Astra-Gegencheck 02/11, Entscheidung Chris: "Updates sollen weiter auch waehrend der Fahrt installiert werden"):
 *  - Die Installation bleibt vollautomatisch und haengt NICHT vom Fahrzustand ab (keine Parkfreigabe, keine Bestaetigung,
 *    keine Sperre ueber Tempo/GPS). Nur ein laufendes Telefonat verschiebt sie wie bisher um eine Runde.
 *  - Vor "pm install -r" wird die laufende Fahrtenbuch-Fahrt gesichert, nicht beendet (v2.12 Fahrdaten.suspendForUpdate,
 *    hoechstens ~3 s); der neue Prozess setzt dieselbe Fahrt fort. Das Ergebnis wird protokolliert, die Installation folgt
 *    in jedem Fall.
 *  - release.json ist Pflicht und wird verbindlich gegen SHA256SUMS und die APK geprueft (SHA-256 und versionCode).
 *    Ein gemischter Stand (Upload laeuft noch) installiert nie, sondern wird in der naechsten Runde erneut geprueft.
 *  - Eindeutige Zustaende in status.txt: nach dem Neustart "installiert" bzw. "nicht abgeschlossen".
 */
final class SelfUpdate {
    static final String TAG = "K706Update";
    static final String REPO = "ChristianHohlfeld/k706-system";
    static final long INTERVAL_MS = 2 * 60_000;
    /** GET_SIGNATURES ist unter Android 9/10 noetig, damit getPackageArchiveInfo die Zertifikate der Datei liest. */
    @SuppressWarnings("deprecation")
    static final int SIG_FLAGS = PackageManager.GET_SIGNATURES | PackageManager.GET_SIGNING_CERTIFICATES;
    private static volatile boolean started;
    private static Context app;

    static synchronized void start(Context c) {
        if (started) return;
        started = true;
        app = c.getApplicationContext().createDeviceProtectedStorageContext();
        Thread t = new Thread(SelfUpdate::loop, "k706-update");
        t.setDaemon(true);
        t.start();
    }

    private static File dir() {
        File d = new File(app.getFilesDir(), "update");
        //noinspection ResultOfMethodCallIgnored
        d.mkdirs();
        return d;
    }

    private static File tokenFile() {
        return new File(app.getFilesDir(), "github.token");
    }

    private static void loop() {
        try { Thread.sleep(20_000); } catch (InterruptedException ignored) {}
        showPendingToast();
        while (true) {
            try { checkOnce(); } catch (Throwable e) { Log.w(TAG, "check", e); writeStatus("Fehler: " + e); }
            try { Thread.sleep(INTERVAL_MS); } catch (InterruptedException ignored) {}
        }
    }

    private static String token() {
        File f = tokenFile();
        if (!f.isFile()) return null;
        try (FileInputStream in = new FileInputStream(f)) {
            String s = new String(readAll(in), "UTF-8").trim();
            return s.isEmpty() ? null : s;
        } catch (Exception e) { return null; }
    }

    private static byte[] readAll(InputStream in) throws Exception {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) > 0) b.write(buf, 0, n);
        return b.toByteArray();
    }

    private static HttpURLConnection open(String url, String tok, String accept) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(60000);
        c.setInstanceFollowRedirects(false);
        c.setRequestProperty("Authorization", "Bearer " + tok);
        c.setRequestProperty("Accept", accept);
        c.setRequestProperty("X-GitHub-Api-Version", "2022-11-28");
        c.setRequestProperty("User-Agent", "k706-selfupdate");
        return c;
    }

    /** GET, folgt Redirects auf die signierte Asset-URL OHNE den Token weiterzureichen. */
    private static byte[] get(String url, String tok, String accept) throws Exception {
        for (int i = 0; i < 5; i++) {
            HttpURLConnection c = open(url, tok, accept);
            int code = c.getResponseCode();
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                url = c.getHeaderField("Location");
                tok = null;
                c.disconnect();
                continue;
            }
            if (code != 200) { c.disconnect(); throw new Exception("HTTP " + code + " fuer " + url.replaceAll("\\?.*", "")); }
            try (InputStream in = c.getInputStream()) { return readAll(in); }
            finally { c.disconnect(); }
        }
        throw new Exception("zu viele Redirects");
    }

    private static void writeStatus(String s) {
        try (FileOutputStream o = new FileOutputStream(new File(dir(), "status.txt"))) {
            o.write((System.currentTimeMillis() + " " + s + "\n").getBytes("UTF-8"));
        } catch (Exception ignored) {}
        Log.i(TAG, s);
    }

    private static String hex(byte[] b) {
        StringBuilder sb = new StringBuilder();
        for (byte x : b) sb.append(String.format("%02x", x));
        return sb.toString();
    }

    private static int busyErrors;

    /** Telefonat aktiv? Ein Abfragefehler zaehlt als "belegt" (eine Runde Aufschub), nach 3 Fehlern in Folge nicht mehr. */
    private static boolean busy() {
        try {
            AudioManager am = app.getSystemService(AudioManager.class);
            int m = am == null ? AudioManager.MODE_NORMAL : am.getMode();
            busyErrors = 0;
            return m != AudioManager.MODE_NORMAL;
        } catch (Exception e) { return ++busyErrors <= 3; }
    }


    static void checkOnce() throws Exception {
        String tok = token();
        if (tok == null) { writeStatus("kein Token, Update aus"); return; }
        JSONObject rel = new JSONObject(new String(get("https://api.github.com/repos/" + REPO + "/releases/latest", tok,
                "application/vnd.github+json"), "UTF-8"));
        String tag = rel.optString("tag_name", "");
        JSONArray assets = rel.getJSONArray("assets");
        String apkUrl = null, sumsUrl = null, metaUrl = null;
        for (int i = 0; i < assets.length(); i++) {
            JSONObject a = assets.getJSONObject(i);
            String n = a.getString("name");
            if (n.equals("k706-core.apk")) apkUrl = a.getString("url");
            else if (n.equals("SHA256SUMS")) sumsUrl = a.getString("url");
            else if (n.equals("release.json")) metaUrl = a.getString("url");
        }
        if (apkUrl == null || sumsUrl == null || metaUrl == null) { writeStatus("Release " + tag + " unvollstaendig (APK/SHA256SUMS/release.json), spaeter erneut"); return; }

        JSONObject meta = new JSONObject(new String(get(metaUrl, tok, "application/octet-stream"), "UTF-8"));
        int remoteCode = meta.optInt("versionCode", -1);
        String remoteName = meta.optString("versionName", ""), commit = meta.optString("commit", ""), metaSha = meta.optString("sha256", "");
        PackageManager pm = app.getPackageManager();
        int installed = pm.getPackageInfo(app.getPackageName(), 0).versionCode;
        if (remoteCode >= 0 && remoteCode <= installed) {
            writeStatus("aktuell: installiert " + installed + ", Release " + tag + " (" + remoteCode + ")");
            return;
        }
        if (busy()) { writeStatus("Release " + tag + " verfuegbar, aber Telefonat aktiv, spaeter"); return; }

        String sums = new String(get(sumsUrl, tok, "application/octet-stream"), "UTF-8");
        String want = null;
        for (String line : sums.split("\n")) {
            String[] p = line.trim().split("\\s+");
            if (p.length >= 2 && p[1].replace("*", "").equals("k706-core.apk")) want = p[0].toLowerCase();
        }
        if (want == null) { writeStatus("SHA256SUMS fuer " + tag + " ohne k706-core.apk, nicht installiert"); return; }
        String mm = UpdateMeta.mismatch(metaSha, remoteCode, want, null, -1);
        if (mm != null) { writeStatus("Release " + tag + ": " + mm + " – gemischter Stand, spaeter erneut"); return; }
        File rejected = new File(dir(), "rejected.sha256");
        if (want.equals(readText(rejected))) {
            writeStatus("Release " + tag + " (" + (want.length() > 12 ? want.substring(0, 12) : want) + ") bereits abgelehnt, nicht erneut geladen");
            return;
        }

        File f = new File(dir(), "k706-core.apk");
        if (!(f.isFile() && want.equals(sha256(f)))) {
            byte[] apk = get(apkUrl, tok, "application/octet-stream");
            String got = hex(MessageDigest.getInstance("SHA-256").digest(apk));
            if (!want.equals(got)) { writeStatus("SHA-256 stimmt nicht fuer " + tag + ", nicht installiert"); return; }
            try (FileOutputStream o = new FileOutputStream(f)) { o.write(apk); }
        }
        // Root liest die Datei: fuer root lesbar machen
        //noinspection ResultOfMethodCallIgnored
        f.setReadable(true, false);

        PackageInfo arc = pm.getPackageArchiveInfo(f.getPath(), SIG_FLAGS);
        if (arc == null || !app.getPackageName().equals(arc.packageName)) { reject(rejected, want); writeStatus("APK ungueltig oder falsches Paket"); return; }
        if (arc.versionCode <= installed) { writeStatus("Release " + tag + " ist kein Update (" + arc.versionCode + " <= " + installed + ")"); return; }
        if (!sameSigner(pm, arc)) { reject(rejected, want); writeStatus("Signaturzertifikat weicht ab, nicht installiert"); return; }
        mm = UpdateMeta.mismatch(metaSha, remoteCode, want, sha256(f), arc.versionCode);
        if (mm != null) { writeStatus("Release " + tag + ": " + mm + " – spaeter erneut"); return; }
        if (busy()) { writeStatus("Telefonat aktiv, spaeter"); return; }

        // v2.12: laufende Fahrt sichern (Daten, Gzip, fsync, offen.json) – der neue Prozess setzt sie fort, statt sie zu teilen.
        // Blockiert die Installation nicht: sie folgt in jedem Fall.
        boolean closed = false;
        try { closed = Fahrdaten.suspendForUpdate("Update auf " + (remoteName.isEmpty() ? arc.versionName : remoteName)); }
        catch (Throwable e) { Log.w(TAG, "fahrdaten", e); }

        // Toast nach dem Neustart des Pakets zeigen
        try (FileOutputStream o = new FileOutputStream(new File(dir(), "pending_toast"))) {
            String txt = (remoteName.isEmpty() ? arc.versionName : remoteName) + "|" + commit + "|" + arc.versionCode;
            o.write(txt.getBytes("UTF-8"));
        }
        writeStatus("installiere " + (remoteName.isEmpty() ? arc.versionName : remoteName) + " (versionCode " + installed + " -> " + arc.versionCode
                + ", Fahrtenbuch " + (closed ? "gesichert" : "nicht bestaetigt gesichert") + ")");
        String out = Root.sh("pm install -r " + f.getPath() + " 2>&1");
        // Wenn wir hier ankommen, wurde der eigene Prozess nicht beendet -> Installation fehlgeschlagen
        writeStatus("Installation fehlgeschlagen (bleibt " + installed + "): " + out);
        try { Fahrdaten.resumeAfterUpdate(); } catch (Throwable e) { Log.w(TAG, "fahrdaten", e); }   // dieselbe Fahrt laeuft weiter
        //noinspection ResultOfMethodCallIgnored
        new File(dir(), "pending_toast").delete();
    }

    /** Alle gelieferten Zertifikate (signingInfo und, falls vorhanden, signatures). Leer, wenn keine gelesen wurden. */
    @SuppressWarnings("deprecation")
    private static List<Signature> signers(PackageInfo pi) {
        List<Signature> r = new ArrayList<>();
        if (Build.VERSION.SDK_INT >= 28 && pi.signingInfo != null) {
            Signature[] s = pi.signingInfo.hasMultipleSigners() ? pi.signingInfo.getApkContentsSigners() : pi.signingInfo.getSigningCertificateHistory();
            if (s != null) r.addAll(Arrays.asList(s));
        }
        if (pi.signatures != null) r.addAll(Arrays.asList(pi.signatures));
        return r;
    }

    static boolean sameSigner(PackageManager pm, PackageInfo arc) throws Exception {
        PackageInfo inst = pm.getPackageInfo(app.getPackageName(), SIG_FLAGS);
        List<Signature> a = signers(arc), b = signers(inst);
        if (a.isEmpty() || b.isEmpty()) {
            Log.w(TAG, "keine Zertifikate gelesen (APK " + a.size() + ", installiert " + b.size() + ")");
            return false;
        }
        for (Signature x : a) for (Signature y : b) if (Arrays.equals(x.toByteArray(), y.toByteArray())) return true;
        return false;
    }

    private static String sha256(File f) {
        try (FileInputStream in = new FileInputStream(f)) {
            return hex(MessageDigest.getInstance("SHA-256").digest(readAll(in)));
        } catch (Exception e) { return null; }
    }

    private static String readText(File f) {
        if (!f.isFile()) return null;
        try (FileInputStream in = new FileInputStream(f)) { return new String(readAll(in), "UTF-8").trim(); }
        catch (Exception e) { return null; }
    }

    /** Eine abgelehnte APK (gleiche SHA-256) nicht alle 2 Minuten neu laden; ein neues Release hat eine andere SHA-256. */
    private static void reject(File rejected, String sha) {
        try (FileOutputStream o = new FileOutputStream(rejected)) { o.write(sha.getBytes("UTF-8")); } catch (Exception ignored) {}
        //noinspection ResultOfMethodCallIgnored
        new File(dir(), "k706-core.apk").delete();
    }

    /** Nach erfolgreichem Selbst-Update: einheitlichen Toast zeigen. */
    static void showPendingToast() {
        try {
            File p = new File(dir(), "pending_toast");
            if (!p.isFile()) return;
            String s;
            try (FileInputStream in = new FileInputStream(p)) { s = new String(readAll(in), "UTF-8").trim(); }
            String[] parts = s.split("\\|", -1);
            int code = parts.length > 2 ? Integer.parseInt(parts[2]) : -1;
            int installed = app.getPackageManager().getPackageInfo(app.getPackageName(), 0).versionCode;
            //noinspection ResultOfMethodCallIgnored
            p.delete();
            if (code != installed) {
                writeStatus("Installation von " + parts[0] + " (" + code + ") nicht abgeschlossen, installiert ist " + installed);
                return;
            }
            final String v = parts[0], commit = parts.length > 1 ? parts[1] : "";
            UpdateToast.show(app, "K706 aktualisiert auf " + v, "per GitHub" + (commit.isEmpty() ? "" : " · " + (commit.length() > 8 ? commit.substring(0, 8) : commit)),
                    android.os.SystemClock.uptimeMillis() + 10 * 60_000);
            writeStatus("Update auf " + v + " installiert, Toast gezeigt");
        } catch (Throwable e) { Log.w(TAG, "toast", e); }
    }
}
