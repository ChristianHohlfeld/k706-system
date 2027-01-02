package local.k706.guard;

import android.app.Dialog;

/** 2.22.8: das eine offene Dialogfenster ueber dem Cockpit. Die Home-Taste schliesst es, sonst bliebe es vor dem Startbild stehen. Nur UI-Thread. */
final class Fenster {
    private Fenster() {}
    private static Dialog offen;

    static void merke(Dialog d) { offen = d; }

    static void schliessen() {
        Dialog d = offen; offen = null;
        try { if (d != null && d.isShowing()) d.dismiss(); } catch (RuntimeException ignored) {}   // Activity schon weg
    }
}
