package local.k706.guard;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.graphics.*;
import android.media.AudioManager;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Gravity;
import android.view.View;
import android.widget.Toast;

/**
 * Einheitlicher Update-Toast (v2.4). Wird NUR von mag nach einem erfolgreichen, gepruefen Rollout
 * ausgeloest – das Geraet selbst zeigt nach einer Installation nichts von sich aus.
 *
 *   adb shell am broadcast -a local.k706.guard.UPDATE_TOAST -n local.k706.guard/.UpdateToast \
 *       --es version 2.4 --es commit abc1234 --es text "Homescreen ueberarbeitet"
 *
 * Geschuetzt durch android.permission.DUMP (haben nur shell/root, also nur der ADB-Weg von mag).
 * Waehrend eines Telefonats wird gewartet (max. 10 min), danach erscheint der Toast.
 * Optik: Fl. #0B0D10, Text weiss, Akzent #4FC3F7, keine Rahmen, verschwindet nach ~4 s.
 */
public class UpdateToast extends BroadcastReceiver {
    static volatile String last = "";
    static volatile long lastShownWall;
    private static final Handler ui = new Handler(Looper.getMainLooper());

    @Override public void onReceive(Context c, Intent i) {
        String v = nz(i.getStringExtra("version")), commit = nz(i.getStringExtra("commit")), text = nz(i.getStringExtra("text"));
        String title = "K706 aktualisiert" + (v.isEmpty() ? "" : " auf " + v);
        String sub = text.isEmpty() ? (commit.isEmpty() ? "" : "Stand " + shortSha(commit)) : text + (commit.isEmpty() ? "" : " · " + shortSha(commit));
        show(c.getApplicationContext(), title, sub, SystemClock.uptimeMillis() + 10 * 60_000);
    }

    static void show(final Context c, final String title, final String sub, final long deadline) {
        ui.post(() -> {
            AudioManager am = c.getSystemService(AudioManager.class);
            int m = am == null ? AudioManager.MODE_NORMAL : am.getMode();
            if (m != AudioManager.MODE_NORMAL && SystemClock.uptimeMillis() < deadline) {
                ui.postDelayed(() -> show(c, title, sub, deadline), 5000);   // Telefonat: spaeter
                return;
            }
            Toast t = new Toast(c);
            t.setView(new Pill(c, title, sub));
            t.setDuration(Toast.LENGTH_LONG);
            t.setGravity(Gravity.TOP | Gravity.CENTER_HORIZONTAL, 0, 24);
            t.show();
            last = title + (sub.isEmpty() ? "" : " – " + sub);
            lastShownWall = System.currentTimeMillis();
        });
    }

    private static String nz(String s) { return s == null ? "" : s.trim(); }
    private static String shortSha(String s) { return s.length() > 8 ? s.substring(0, 8) : s; }

    /** Toast-Flaeche: abgerundet, Akzentpunkt, zwei Zeilen. */
    static final class Pill extends View {
        private final String title, sub;
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float d;

        Pill(Context c, String title, String sub) {
            super(c);
            this.title = title; this.sub = sub;
            d = c.getResources().getDisplayMetrics().density;
            p.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        }

        @Override protected void onMeasure(int w, int h) {
            p.setTextSize(24 * d);
            float tw = p.measureText(title);
            p.setTextSize(20 * d);
            tw = Math.max(tw, p.measureText(sub));
            setMeasuredDimension((int) (tw + 88 * d), (int) ((sub.isEmpty() ? 64 : 88) * d));
        }

        @Override protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            p.setColor(0xF20B0D10);
            c.drawRoundRect(0, 0, w, h, 22 * d, 22 * d, p);
            p.setColor(0xFF4FC3F7);
            c.drawCircle(30 * d, h / 2, 6 * d, p);
            p.setColor(0xFFFFFFFF); p.setTextSize(24 * d);
            c.drawText(title, 52 * d, sub.isEmpty() ? h / 2 + 8 * d : 38 * d, p);
            if (!sub.isEmpty()) {
                p.setColor(0xFFB8C4CF); p.setTextSize(20 * d);
                c.drawText(sub, 52 * d, 68 * d, p);
            }
        }
    }
}
