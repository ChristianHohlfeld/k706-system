package local.k706.guard;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Startet den Dienst beim Boot, nach Updates und ueber den Wiederbelebungs-Alarm. */
public class StartReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context c, Intent i) {
        GuardService.start(c, i == null ? "?" : i.getAction());
    }
}
