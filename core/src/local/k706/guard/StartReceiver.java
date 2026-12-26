package local.k706.guard;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Startet den Dienst beim Boot, nach Updates und ueber den Wiederbelebungs-Alarm. */
public class StartReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context c, Intent i) {
        String a = i == null ? "?" : String.valueOf(i.getAction());
        GuardService.start(c, a);
        // Nach einem Paket-Update: war der Homescreen vorher sichtbar, kommt er sofort zurueck
        // (sonst holt Android eine alte Hintergrund-Task nach vorn).
        if (Intent.ACTION_MY_PACKAGE_REPLACED.equals(a) && Prefs.get(c).getBoolean("dashVisible", false)) {
            try {
                c.startActivity(new Intent(c, DashActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            } catch (RuntimeException ignored) {}
        }
    }
}
