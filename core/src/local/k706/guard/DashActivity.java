package local.k706.guard;

import android.app.Activity;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;

/**
 * K706-Homescreen (CATEGORY_HOME). Laeuft im selben, einzigen Prozess wie der Waechter.
 * v2.5: echtes immersives Vollbild – Statusleiste und Navigationsleiste werden bei jedem Fokus-,
 * Sichtbarkeits- und Wake-Wechsel erneut ausgeblendet. Bleibt die QF-Systemleiste dauerhaft stehen,
 * unterdrueckt DashView die eigene Kopfzeile und passt den Rest darunter ein (keine doppelte Leiste).
 * v2.6: Renderer ueber DashSurface – GlDashView (nativ, Standard) oder DashView (Canvas-Rueckfall).
 * Absturzschutz: >= 3 UI-Abstuerze in 10 min -> Waechter stellt Lawnchair als Startbildschirm her.
 */
public class DashActivity extends Activity {
    static volatile boolean visible;
    private DashSurface v;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private int reHide;
    private boolean gestartet;           // 2.22.9: zwischen onStart und onStop
    private final Runnable hide = this::immersive;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        installCrashCounter();
        GuardService.start(this, "dash");
        Window w = getWindow();
        w.requestFeature(Window.FEATURE_NO_TITLE);
        w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN
                | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN
                | WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
        w.clearFlags(WindowManager.LayoutParams.FLAG_FORCE_NOT_FULLSCREEN);
        WindowManager.LayoutParams lp = w.getAttributes();
        lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        w.setAttributes(lp);
        // v2.6: nativer OpenGL-ES-Renderer (libk706) oder Canvas-Rueckfall – je Prozessstart entschieden (NativeGate)
        Native.init(this);
        v = Native.active ? new GlDashView(this) : new DashView(this);
        if (v instanceof GlDashView) ((GlDashView) v).setOnFallback(this::canvasFallback);
        int bg = DashView.Painter.palette(this).bg;
        w.setStatusBarColor(bg);
        w.setNavigationBarColor(bg);
        w.getDecorView().setBackgroundColor(bg);
        setContentView(v.view());
        w.getDecorView().setOnSystemUiVisibilityChangeListener(vis -> {
            boolean barShown = (vis & View.SYSTEM_UI_FLAG_FULLSCREEN) == 0;
            if (barShown && visible) {
                // Kurz eingeblendete Leiste: nach 1,5 s wieder weg. Platz bleibt reserviert, Cockpit springt nicht.
                reHide++;
                v.setSystemBarPersistent(reHide > 4);
                ui.removeCallbacks(hide);
                ui.postDelayed(hide, 1500);
            } else if (!barShown) { reHide = 0; v.setSystemBarPersistent(false); }
        });
        immersive();
    }

    /**
     * v2.6.1: Rueckfall im laufenden Prozess – der native GL-Renderer zeigt kein Bild (Fehler, haengt, kein erstes
     * Bild). Native.renderFallback hat ihn bereits gesperrt und die Daten auf Java umgestellt; hier nur die Ansicht.
     */
    private void canvasFallback() {
        if (!(v instanceof GlDashView) || isFinishing()) return;
        DashSurface old = v;
        old.onHidden();
        v = new DashView(this);
        setContentView(v.view());           // GlDashView verlaesst das Fenster -> surfaceDestroyed -> Surface frei
        if (gestartet) v.onShown();
        immersive();
    }

    /**
     * 2.22.9 (schwarzer Bildschirm nach YouTube): gezeichnet wird, solange das Cockpit SICHTBAR ist (onStart bis onStop), nicht erst, wenn es
     * aktiv ist (onResume bis onPause). Bleibt eine andere App im kleinen Fenster aktiv, ist das Cockpit sichtbar, aber pausiert.
     */
    @Override protected void onStart() {
        super.onStart();
        gestartet = true;
        v.onShown();
    }

    @Override protected void onStop() {
        super.onStop();
        gestartet = false;
        v.onHidden();
    }

    @Override protected void onResume() {
        super.onResume();
        visible = true;
        Prefs.get(this).edit().putBoolean("dashVisible", true).apply();
        reHide = 0;
        immersive();
        ui.postDelayed(hide, 300);          // nach QF-Launcherwechsel/Wake erneut
        ui.postDelayed(hide, 1200);
        v.onShown();
        CpuCap.resumed(this, true);          // v2.15.1: Sparprofil nur mit Cockpit vorn (+ Fokus, ohne Video)
    }

    /** v2.17 Ergebnis der Dateiauswahl (Tankerkoenig-Schluessel vom USB-Stick). */
    @Override protected void onActivityResult(int req, int res, android.content.Intent data) {
        super.onActivityResult(req, res, data);
        FuelKey.onResult(this, req, res, data);
    }

    @Override protected void onPause() {
        super.onPause();
        visible = false;
        ui.removeCallbacks(hide);
        Prefs.get(this).edit().putBoolean("dashVisible", false).apply();
        CpuCap.resumed(this, false);         // v2.15.1: andere App vorn / Bildschirm aus -> sofort Originaltakt
    }

    @Override public void onWindowFocusChanged(boolean f) {
        super.onWindowFocusChanged(f);
        CpuCap.focus(f);
        if (f) { immersive(); ui.postDelayed(hide, 250); }
    }

    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        int bg = DashView.Painter.palette(this).bg;
        getWindow().setStatusBarColor(bg);
        getWindow().setNavigationBarColor(bg);
        getWindow().getDecorView().setBackgroundColor(bg);
        immersive();
        v.view().invalidate();
    }

    /**
     * v2.5.1: Home-Taste zuverlaessig. Android/QF liefert einen erneuten HOME- oder LAUNCHER-Intent an die
     * laufende singleTask-Instanz (onNewIntent) – vorher ignoriert, deshalb blieb z. B. das App-Raster offen.
     */
    @Override protected void onNewIntent(android.content.Intent i) {
        super.onNewIntent(i);
        setIntent(i);
        Fenster.schliessen();                // 2.22.8: Home schliesst auch ein offenes Fenster (3D & Messung, Lizenzen, Designname)
        if (v != null) v.goHome();
        immersive();
    }

    /** Als Startbildschirm: Zurueck schliesst nur Unterseiten, verlaesst den Homescreen nie. */
    @Override public void onBackPressed() { v.back(); }

    private void immersive() {
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN);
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
