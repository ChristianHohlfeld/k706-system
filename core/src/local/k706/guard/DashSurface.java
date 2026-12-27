package local.k706.guard;

import android.view.View;

/**
 * v2.6: gemeinsame Schnittstelle der beiden Homescreen-Renderer fuer DashActivity.
 * GlDashView = nativer OpenGL-ES-Renderer (libk706, Standard), DashView = Canvas-Renderer (Rueckfall / Schalter
 * settings put global k706_renderer java).
 */
interface DashSurface {
    void onShown();
    void onHidden();
    View view();
    void setSystemBarPersistent(boolean b);
    void goHome();
    boolean back();
}
