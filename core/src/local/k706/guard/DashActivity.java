package local.k706.guard;

import android.app.Activity;
import android.content.SharedPreferences;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;

/**
 * K706-Homescreen (CATEGORY_HOME). Laeuft im selben, einzigen Prozess wie der Waechter.
 * Vollbild ohne Status-/Navigationsleiste. Startet den Systemdienst mit, falls er nicht laeuft.
 * Absturzschutz: >= 3 UI-Abstuerze in 10 min -> Waechter stellt Lawnchair als Startbildschirm her.
 */
public class DashActivity extends Activity {
    private DashView v;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        installCrashCounter();
        GuardService.start(this, "dash");
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN
                | WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        getWindow().setStatusBarColor(DashView.Painter.BG);
        getWindow().setNavigationBarColor(DashView.Painter.BG);
        v = new DashView(this);
        setContentView(v);
        immersive();
    }

    @Override protected void onResume() {
        super.onResume();
        Prefs.get(this).edit().putBoolean("dashVisible", true).apply();
        immersive();
        v.invalidate();
    }

    @Override protected void onPause() {
        super.onPause();
        Prefs.get(this).edit().putBoolean("dashVisible", false).apply();
    }

    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }

    /** Als Startbildschirm: Zurueck schliesst nur Overlays, verlaesst den Homescreen nie. */
    @Override public void onBackPressed() { v.back(); }

    private void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    private static boolean hooked;

    private void installCrashCounter() {
        if (hooked) return;
        hooked = true;
        final SharedPreferences p = Prefs.get(this);
        final Thread.UncaughtExceptionHandler prev = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((th, e) -> {
            try { Prefs.recordCrash(p); } catch (Throwable ignored) {}
            if (prev != null) prev.uncaughtException(th, e);
        });
    }
}
