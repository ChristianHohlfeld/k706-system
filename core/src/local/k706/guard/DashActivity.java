package local.k706.guard;

import android.app.Activity;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;

/** Das Autoradio-Dashboard. Startet den Systemdienst mit, falls er nicht laeuft. */
public class DashActivity extends Activity {
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        GuardService.start(this, "dash");
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        getWindow().setStatusBarColor(DashView.Painter.BG);
        getWindow().setNavigationBarColor(DashView.Painter.BG);
        View v = new DashView(this);
        v.setBackgroundColor(DashView.Painter.BG);
        setContentView(v);
    }
}
