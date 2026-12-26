package local.k706.guard;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.SystemClock;

/**
 * Update-Hinweis (v2.5). Kein System-Toast mehr: der Hinweis erscheint als lokale Canvas-Einblendung im
 * festen Meldungsplatz der Kopfzeile [464, 14, 816, 70) des Homescreens (Toast-Token #334247 / #FFFFFF,
 * Haken in Akzentfarbe, „K706 2.5 installiert“) – keine Ueberlappung, kein Ton, kein Fokuswechsel.
 *
 * Quellen: SelfUpdate (Radio-Pull, nach bestaetigter Installation: show(...)) und mag per ADB:
 *   adb shell am broadcast -a local.k706.guard.UPDATE_TOAST -n local.k706.guard/.UpdateToast --es version 2.5
 * Geschuetzt durch android.permission.DUMP. Je Build genau einmal (persistent quittiert). Ist HOME nicht
 * sichtbar, laeuft eine Fremd-App, die Rueckfahrkamera oder eine kritische Warnung, wird beim naechsten
 * geeigneten HOME-Aufruf nachgeholt.
 */
public class UpdateToast extends BroadcastReceiver {
    static volatile String last = "";
    static volatile long lastShownWall;
    /** Fuer den Homescreen: aktuell einzublendender Text und Startzeit (uptimeMillis), 0 = nichts. */
    static volatile String dashText = "";
    static volatile long dashStart;
    static final long IN = 140, HOLD = 2_200, OUT = 180;

    @Override public void onReceive(Context c, Intent i) {
        String v = nz(i.getStringExtra("version")), commit = nz(i.getStringExtra("commit")), text = nz(i.getStringExtra("text"));
        String sub = text.isEmpty() ? (commit.isEmpty() ? "" : "Stand " + shortSha(commit)) : text + (commit.isEmpty() ? "" : " · " + shortSha(commit));
        show(c.getApplicationContext(), "K706 aktualisiert" + (v.isEmpty() ? "" : " auf " + v), sub, SystemClock.uptimeMillis() + 10 * 60_000);
    }

    /** Signatur unveraendert (SelfUpdate). deadline wird nicht mehr gebraucht: nachgeholt wird persistent. */
    static void show(final Context c, final String title, final String sub, final long deadline) {
        String v = title.startsWith("K706 aktualisiert auf ") ? title.substring("K706 aktualisiert auf ".length()).trim() : "";
        String text = v.isEmpty() ? "K706 aktualisiert" : "K706 " + v + " installiert";
        SharedPreferences p = Prefs.get(c);
        String key = text + "|" + sub;
        if (key.equals(p.getString("toastAck", ""))) return;          // je Build genau einmal
        p.edit().putString("toastPending", text).putString("toastPendingKey", key).apply();
        last = text + (sub.isEmpty() ? "" : " – " + sub) + " (wartet auf HOME)";
        DashView.dataChanged();
    }

    /** Vom Homescreen bei sichtbarem HOME aufgerufen, wenn der Platz frei ist. */
    static void takePending(Context c) {
        SharedPreferences p = Prefs.get(c);
        String text = p.getString("toastPending", "");
        if (text.isEmpty() || dashStart != 0) return;
        dashText = text;
        dashStart = SystemClock.uptimeMillis();
        p.edit().putString("toastAck", p.getString("toastPendingKey", text)).remove("toastPending").remove("toastPendingKey").apply();
        last = text;
        lastShownWall = System.currentTimeMillis();
    }

    /** Deckkraft 0..1 der Einblendung; -1 = beendet. */
    static float alpha(long now) {
        if (dashStart == 0) return -1;
        long e = now - dashStart;
        if (e < IN) return e / (float) IN;
        if (e < IN + HOLD) return 1;
        if (e < IN + HOLD + OUT) return 1 - (e - IN - HOLD) / (float) OUT;
        dashStart = 0; dashText = "";
        return -1;
    }

    private static String nz(String s) { return s == null ? "" : s.trim(); }
    private static String shortSha(String s) { return s.length() > 8 ? s.substring(0, 8) : s; }
}
