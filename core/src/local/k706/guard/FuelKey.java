package local.k706.guard;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * v2.17 Persoenlicher Tankerkoenig-Schluessel (Registrierung: https://onboarding.tankerkoenig.de/ – kein Demo-Schluessel).
 *
 *  - Einmaliger Import vom USB-Stick ueber die Android-Dateiauswahl (Preisquelle -> "Tankerkönig-Schlüssel" tippen). Die
 *    Datei darf den Schluessel in beliebiger Form enthalten (z. B. "apikey=…"), genau eine UUID wird uebernommen.
 *  - Verschluesselt mit AES-GCM (256 bit, frischer IV je Verschluesselung durch den Keystore) unter einem Schluessel im
 *    Android-Keystore. Gespeichert werden nur Version + IV + Chiffrat mit Tag in noBackupFilesDir (geraetegeschuetzt) –
 *    keine Klartextkopie, nicht im Backup, nicht im APK, nie im Log, nie in Exporten. Uebersteht regulaere Updates
 *    (gleiche App-UID, Keystore-Eintrag bleibt).
 *  - Die v2.16-Klartextdatei files/tankerkoenig.key wird einmal uebernommen und danach ueberschrieben und geloescht.
 *  - Ein importierter Schluessel allein ruft nichts ab: zusaetzlich muss der Anwendungsfall bestaetigt sein
 *    (adb shell settings put global k706_sprit_regional 1).
 */
final class FuelKey {
    static final String TAG = "K706Sprit";
    static final String ALIAS = "k706-tankerkoenig", FILE = "tankerkoenig.key.enc", CONFIRM = "k706_sprit_regional";
    static final int REQ = 0x5917;
    private static final byte VERSION = 1;

    private FuelKey() {}

    static File file(Context c) { return new File(c.createDeviceProtectedStorageContext().getNoBackupFilesDir(), FILE); }

    static boolean present(Context c) { return file(c).isFile(); }

    static boolean confirmed(Context c) {
        try { return "1".equals(android.provider.Settings.Global.getString(c.getContentResolver(), CONFIRM)); }
        catch (RuntimeException e) { return false; }
    }

    private static SecretKey secret() throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
        ks.load(null);
        if (ks.containsAlias(ALIAS)) return ((KeyStore.SecretKeyEntry) ks.getEntry(ALIAS, null)).getSecretKey();
        KeyGenerator g = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        g.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256).build());
        return g.generateKey();
    }

    /** Verschluesselt speichern (IV vom Keystore, nie wiederverwendet). */
    static boolean store(Context c, String key) {
        if (!FuelFetch.validKey(key)) return false;
        try {
            Cipher ci = Cipher.getInstance("AES/GCM/NoPadding");
            ci.init(Cipher.ENCRYPT_MODE, secret());
            byte[] iv = ci.getIV(), ct = ci.doFinal(key.getBytes(StandardCharsets.US_ASCII));
            if (iv == null || iv.length < 12) return false;
            byte[] out = new byte[2 + iv.length + ct.length];
            out[0] = VERSION; out[1] = (byte) iv.length;
            System.arraycopy(iv, 0, out, 2, iv.length);
            System.arraycopy(ct, 0, out, 2 + iv.length, ct.length);
            File f = file(c), tmp = new File(f.getPath() + ".tmp");
            f.getParentFile().mkdirs();
            try (FileOutputStream o = new FileOutputStream(tmp)) { o.write(out); o.getFD().sync(); }
            if (!tmp.renameTo(f)) { tmp.delete(); return false; }
            return true;
        } catch (Exception e) { Log.w(TAG, "Schluessel speichern: " + e.getClass().getSimpleName()); return false; }
    }

    /** Entschluesselter Schluessel oder null – nur unmittelbar vor dem Versand (FuelPlan.Keys.key). */
    static String read(Context c) {
        File f = file(c);
        if (!f.isFile() || f.length() > 1024) return null;
        try {
            byte[] b = FahrdatenStore.readAll(f);
            if (b.length < 2 || b[0] != VERSION || b[1] < 12 || b.length <= 2 + b[1]) return null;
            Cipher ci = Cipher.getInstance("AES/GCM/NoPadding");
            ci.init(Cipher.DECRYPT_MODE, secret(), new GCMParameterSpec(128, Arrays.copyOfRange(b, 2, 2 + b[1])));
            String k = new String(ci.doFinal(Arrays.copyOfRange(b, 2 + b[1], b.length)), StandardCharsets.US_ASCII);
            return FuelFetch.validKey(k) ? k : null;
        } catch (Exception e) { Log.w(TAG, "Schluessel lesen: " + e.getClass().getSimpleName()); return null; }
    }

    /** v2.16-Klartextdatei einmal uebernehmen, danach ueberschreiben und loeschen. */
    static void migrateLegacy(Context c) {
        File dir = c.createDeviceProtectedStorageContext().getFilesDir();
        File f = new File(dir, FuelFetch.KEY_FILE);
        if (!f.isFile()) return;
        String k = FuelFetch.readKey(dir);
        if (k != null && !present(c) && !store(c, k)) return;              // Uebernahme gescheitert: Datei vorerst behalten
        try (FileOutputStream o = new FileOutputStream(f)) { o.write(new byte[(int) Math.min(256, f.length())]); o.getFD().sync(); } catch (Exception ignored) {}
        if (f.delete()) Log.i(TAG, "Klartext-Schluesseldatei uebernommen und geloescht");
    }

    /** Dateiauswahl oeffnen (USB-Stick). */
    static void pick(Activity a) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try { a.startActivityForResult(i, REQ); return; } catch (ActivityNotFoundException ignored) {}
        try { a.startActivityForResult(new Intent(Intent.ACTION_GET_CONTENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), REQ); }
        catch (ActivityNotFoundException e) { Toast.makeText(a, "Keine Dateiauswahl auf diesem Gerät", Toast.LENGTH_LONG).show(); }
    }

    /** Ergebnis der Dateiauswahl: hoechstens 4 KiB lesen, genau einen Schluessel uebernehmen (eigener Thread). */
    static void onResult(Activity a, int req, int res, Intent data) {
        if (req != REQ) return;
        final Uri u = res == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (u == null) return;
        final Context app = a.getApplicationContext();
        new Thread(() -> {
            String msg;
            try (InputStream in = app.getContentResolver().openInputStream(u)) {
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                byte[] b = new byte[1024]; int n;
                while (in != null && (n = in.read(b)) > 0 && o.size() <= 4096) o.write(b, 0, n);
                String k = o.size() > 4096 ? null : FuelFetch.findKey(new String(o.toByteArray(), StandardCharsets.UTF_8));
                if (k == null) msg = "Keine gültige Schlüsseldatei (genau ein Tankerkönig-Schlüssel erwartet)";
                else if (!store(app, k)) msg = "Schlüssel konnte nicht verschlüsselt gespeichert werden";
                else { msg = "Tankerkönig-Schlüssel verschlüsselt gespeichert" + (confirmed(app) ? "" : " · Abruf erst nach Freischaltung"); FuelPrice.keyChanged(); }
            } catch (Exception e) { msg = "Schlüsseldatei nicht lesbar"; }
            final String m = msg;
            Log.i(TAG, "Import: " + (m.startsWith("Tankerkönig-Schlüssel verschlüsselt") ? "ok" : "abgelehnt"));
            a.runOnUiThread(() -> Toast.makeText(app, m, Toast.LENGTH_LONG).show());
        }, "k706-sprit-import").start();
    }

    /** Zeile im Preisblatt (ohne Schluessel). */
    static String line(Context c) {
        if (!present(c)) return "Nicht hinterlegt · Tippen: von USB importieren";
        return confirmed(c) ? "Verschlüsselt hinterlegt · regional aktiv" : "Verschlüsselt hinterlegt · Freischaltung fehlt (Bundeswert)";
    }
}
