package local.k706.guard;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Eingebettete Schriften und die Maxim-Strecke (v2.5.13/v2.9). Ab v2.15 (Astra Rev. 3) zeichnet der Canvas-Rueckfall
 * die drei Familien Apex, Maxim und Nitro selbst (DashView.Painter); die alten Zeichenprofile Amethyst, Clubsport,
 * Porzellan und Maxim (Rev. 2) sind entfallen. Geblieben sind der Schriftlader (Inter, Barlow Condensed) und
 * decodeCircuit fuer den nativen Renderer (GlDashView).
 */
final class Cockpit {
    private Cockpit() {}

    // ============================================================== Schriften (Abschnitt 8.2)
    static final class Fonts {
        static final Handler UI = new Handler(Looper.getMainLooper());
        static final ExecutorService EXEC = Executors.newSingleThreadExecutor(r -> {
            Thread t = new Thread(r, "k706-cockpit");
            t.setDaemon(true);
            t.setPriority(Thread.NORM_PRIORITY - 1);
            return t;
        });
        private static volatile Typeface[] faces = new Typeface[CockpitTypeData.COUNT];
        static volatile int gen;
        private static final boolean[] requested = new boolean[CockpitTypeData.COUNT];
        private static final boolean[] failed = new boolean[CockpitTypeData.COUNT];
        static final Typeface SYS = Typeface.create("sans-serif", Typeface.NORMAL),
                SYS_B = Typeface.create("sans-serif", Typeface.BOLD),
                COND_B = Typeface.create("sans-serif-condensed", Typeface.BOLD),
                COND_BI = Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC);

        private Fonts() {}

        /** v2.15: Schnitte der drei Familien (Inter fuer Daten, Barlow Condensed Bold/Bold Italic fuer Skala, Maxim, Nitro). */
        static void needFamilies(Context c) {
            request(c, new int[]{CockpitTypeData.INTER, CockpitTypeData.INTER_B, CockpitTypeData.BARLOW_B, CockpitTypeData.BARLOW_BI}, false);
        }

        /** JPEG aus MaximCircuit (Pruefsumme) dekodieren: inScaled=false, ARGB_8888, Groesse geprueft. Nie im UI-Thread. */
        static Bitmap decodeCircuit() {
            try {
                byte[] j = MaximCircuit.jpeg();
                if (j == null) { android.util.Log.w("K706Dash", "Maxim-Strecke: Pruefsumme falsch"); return null; }
                android.graphics.BitmapFactory.Options o = new android.graphics.BitmapFactory.Options();
                o.inScaled = false; o.inPreferredConfig = Bitmap.Config.ARGB_8888;
                Bitmap b = android.graphics.BitmapFactory.decodeByteArray(j, 0, j.length, o);
                if (b == null || b.getWidth() != MaximCircuit.W || b.getHeight() != MaximCircuit.H) {
                    android.util.Log.w("K706Dash", "Maxim-Strecke nicht dekodierbar");
                    if (b != null) b.recycle();
                    return null;
                }
                return b;
            } catch (RuntimeException | OutOfMemoryError e) {
                android.util.Log.w("K706Dash", "Maxim-Strecke", e);
                return null;
            }
        }

        /** Explizite Initialisierung (Designseite): alle Schnitte, fruehere Fehler erneut versuchen. */
        static void needAll(Context c) {
            int[] all = new int[CockpitTypeData.COUNT];
            for (int i = 0; i < all.length; i++) all[i] = i;
            request(c, all, true);
        }

        private static void request(Context c, int[] ids, boolean retry) {
            final Context app = c.getApplicationContext();
            final int[] todo;
            synchronized (Fonts.class) {
                int n = 0; int[] tmp = new int[ids.length];
                for (int id : ids) {
                    if (retry && failed[id]) { failed[id] = false; requested[id] = false; }
                    if (!requested[id] && !failed[id]) { requested[id] = true; tmp[n++] = id; }
                }
                if (n == 0) return;
                todo = java.util.Arrays.copyOf(tmp, n);
            }
            EXEC.execute(() -> {
                final Typeface[] got = new Typeface[CockpitTypeData.COUNT];
                boolean any = false;
                for (int id : todo) {
                    try { got[id] = readFace(app, id); any = true; }
                    catch (java.io.IOException | java.util.zip.DataFormatException | RuntimeException e) {
                        synchronized (Fonts.class) { failed[id] = true; }
                        android.util.Log.w("K706Dash", "Schrift " + id + " nicht ladbar, Systemschrift", e);
                    }
                }
                if (!any) return;
                UI.post(() -> {
                    Typeface[] n = faces.clone();
                    for (int i = 0; i < n.length; i++) if (got[i] != null) n[i] = got[i];
                    faces = n;
                    gen++;
                    DashView.dataChanged();
                });
            });
        }

        static Typeface readFace(Context app, int id) throws java.io.IOException, java.util.zip.DataFormatException {
            byte[] bytes = CockpitTypeData.inflate(id);
            java.io.File dir = app.createDeviceProtectedStorageContext().getCacheDir();
            if (dir == null) throw new java.io.IOException("No app cache");
            java.io.File file = java.io.File.createTempFile("k706-font-", ".ttf", dir);
            try {
                try (java.io.FileOutputStream out = new java.io.FileOutputStream(file)) { out.write(bytes); }
                return Typeface.createFromFile(file);
            } finally {
                if (!file.delete()) android.util.Log.w("K706Dash", "Font cache cleanup pending");
            }
        }

        static Typeface[] snapshot() { return faces; }

        static Typeface fallback(int id) {
            switch (id) {
                case CockpitTypeData.BARLOW_BI: return COND_BI;
                case CockpitTypeData.BARLOW_B: return COND_B;
                case CockpitTypeData.INTER_B: case CockpitTypeData.DM_B: case CockpitTypeData.MANROPE_B: case CockpitTypeData.ROBOTO_B: return SYS_B;
                default: return SYS;
            }
        }
    }
}
