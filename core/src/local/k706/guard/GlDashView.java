package local.k706.guard;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.Settings;
import android.util.Log;
import android.view.MotionEvent;
import android.view.PixelCopy;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;

import java.util.List;

/**
 * v2.6: duenne Java-Huelle um den nativen Cockpit-Renderer (libk706, C++/EGL/OpenGL ES 3).
 *
 * Gezeichnet wird ausschliesslich nativ auf einem eigenen Render-Thread (AChoreographer-getakteter Bildtakt,
 * FramePacer wie bisher). Diese Klasse liefert nur, was Android-APIs braucht:
 *   - Surface-Lebenszyklus und Touch-Ereignisse (unveraendert als Pixelkoordinaten),
 *   - SharedPreferences-Spiegel (vollstaendiger Satz bei jeder Aenderung), Version, Waechterstatus, Update-Hinweis,
 *   - Kachelziele, App-Liste mit Icons, Diagnose-/Einstellungstexte (nur wenn die Seite offen ist),
 *   - Befehle des Renderers (App starten, Ziel setzen, Prefs schreiben, Android-Einstellungen) auf dem UI-Thread.
 * Der Painter (DashView.Painter) wird hier nicht zum Zeichnen benutzt, nur fuer Zielaufloesung, App-Liste und Start.
 *
 * v2.6.1: Surface-Lebenszyklus synchron (setSurface kehrt erst nach bestaetigter Freigabe im Render-Thread zurueck)
 * und RenderWatch als Waechter gegen einen schwarzen Bildschirm: GL-Fehler, Swap-Fehler, haengender Render-Thread
 * oder kein erstes Bild bei sichtbarer Surface -> DashActivity tauscht diese Ansicht gegen den Canvas-Renderer.
 * v2.6.2: zusaetzlich Stillstand nach dem ersten Bild (Aktualisierung > 4 s ausstehend, Bildzaehler steht) -> Canvas;
 * Verbergen bzw. Surface-Abbau setzen den Waechter zurueck.
 */
final class GlDashView extends SurfaceView implements DashSurface, SurfaceHolder.Callback2, Native.Sink {
    private static final String TAG = "K706Gl";
    static final int ICON = 96;

    private final DashView.Painter helper;
    private final SharedPreferences prefs;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private boolean shown, sysBarPersistent, appsSent, appsLoading, hasSurface, fellBack;
    private final RenderWatch watch = new RenderWatch();
    private Runnable onFallback;
    private final Runnable watchTick = new Runnable() {
        @Override public void run() {
            ui.removeCallbacks(this);
            if (fellBack) return;
            checkRender();
            if (!fellBack && shown && hasSurface && watch.waiting()) ui.postDelayed(this, 100);
        }
    };
    private int page = DashView.Painter.HOME, sysTop;
    private final SharedPreferences.OnSharedPreferenceChangeListener prefListener = (sp, key) -> {
        pushPrefs();
        Fahrt3d.prefs(); // 3D-Fahrt (2.21)
        if (MyDesigns.KEY.equals(key) || MyDesigns.NAMES_KEY.equals(key)) pushDesigns();   // v2.9
    };
    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!shown) return;
            pushStatus();
            checkRender();
            // v2.6.2: droht ein Stillstand (Aktualisierung ausstehend), alle 100 ms pruefen statt jede Sekunde
            if (!fellBack && hasSurface && watch.waiting()) { ui.removeCallbacks(watchTick); ui.postDelayed(watchTick, 100); }
            ui.postDelayed(this, 1000);
        }
    };

    GlDashView(Context c) {
        super(c);
        helper = new DashView.Painter(c);
        prefs = Prefs.get(c);
        getHolder().addCallback(this);
        setFocusable(true);
        Native.sink = this;
        prefs.registerOnSharedPreferenceChangeListener(prefListener);
        pushPrefs();
        pushDesigns();
        Native.setVersion(helper.versionText);
        Native.setLines(8, Changelog.lines());                 // v2.18 Was ist neu (im APK, offline)
        pushTargets();
        pushStatus();
        loadFonts();
        Fahrt3d.init(c); // 3D-Fahrt (2.21)
    }

    /** DashActivity: Ansicht gegen den Canvas-Renderer tauschen (UI-Thread). */
    void setOnFallback(Runnable r) { onFallback = r; }

    // ------------------------------------------------------------------ 2.22.9 nie ein schwarzes Cockpit
    /** Wem Fenster und Sichtbarkeit des einen nativen Renderers gerade gehoeren: eine alte Ansicht nimmt sie der neuen nicht mehr weg. */
    private static GlDashView fensterVon, sichtbarVon;
    private final BildProbe probe = new BildProbe();
    private Runnable gezeichnet;             // Android wartet mit dem Zeigen des Fensters auf das erste Bild
    private long gezeichnetBis;
    private final Runnable bildDa = new Runnable() {
        @Override public void run() {
            ui.removeCallbacks(this);
            if (gezeichnet == null) return;
            if (!fellBack && hasSurface && Native.active && !watch.bildDa() && SystemClock.uptimeMillis() < gezeichnetBis) { ui.postDelayed(this, 16); return; }
            Runnable r = gezeichnet; gezeichnet = null; r.run();
        }
    };
    private final Runnable probeTick = this::pruefeBild;

    @Override public void surfaceRedrawNeeded(SurfaceHolder h) {}

    /** Bis zum ersten Bild (hoechstens 1,5 s) bleibt das vorige Fenster stehen, statt ein leeres, schwarzes zu zeigen. */
    @Override public void surfaceRedrawNeededAsync(SurfaceHolder h, Runnable fertig) {
        if (gezeichnet != null) gezeichnet.run();
        gezeichnet = fertig;
        gezeichnetBis = SystemClock.uptimeMillis() + 1500;
        bildDa.run();
    }

    private void probeStarten() {
        probe.neu();
        ui.removeCallbacks(probeTick);
        ui.postDelayed(probeTick, BildProbe.ERST_MS);
    }

    /** Liest das Bild der Surface in klein zurueck. Ist es ganz schwarz: Surface neu anlegen, hilft das nicht, Canvas. */
    private void pruefeBild() {
        if (fellBack || !shown || !Native.active) return;
        if (hasSurface && Native.mode() != DashView.Painter.HOME) { probe.ende(); return; }   // Unterseite: nur das Cockpit hat sicher helle Flaechen
        if (!hasSurface || !watch.bildDa()) { ui.postDelayed(probeTick, BildProbe.ERST_MS); return; }
        final Bitmap b = Bitmap.createBitmap(BildProbe.W, BildProbe.H, Bitmap.Config.ARGB_8888);
        try {
            PixelCopy.request(this, b, ergebnis -> {
                int[] px = new int[BildProbe.W * BildProbe.H];
                b.getPixels(px, 0, BildProbe.W, 0, 0, BildProbe.W, BildProbe.H);
                b.recycle();
                if (fellBack || !shown || !hasSurface) return;
                boolean leer = ergebnis == PixelCopy.ERROR_SOURCE_NO_DATA;
                if (!leer && ergebnis != PixelCopy.SUCCESS) return;                 // nicht lesbar: kein Urteil
                switch (probe.urteil(leer || BildProbe.schwarz(px))) {
                    case BildProbe.NOCHMAL: ui.postDelayed(probeTick, BildProbe.ERST_MS); break;
                    case BildProbe.NEU:
                        Log.w(TAG, "Cockpit schwarz: Surface neu");
                        setVisibility(INVISIBLE);                                   // Android baut die Surface ab ...
                        ui.postDelayed(() -> setVisibility(VISIBLE), 50);           // ... und legt sie neu an
                        ui.postDelayed(probeTick, 4 * BildProbe.ERST_MS);
                        break;
                    case BildProbe.AUFGEBEN: fallback("Cockpit bleibt schwarz"); break;
                    default: break;
                }
            }, ui);
        } catch (RuntimeException e) { Log.w(TAG, "Bildprobe", e); }              // z. B. Surface gerade weg
    }

    // ------------------------------------------------------------------ Lebenszyklus
    @Override public void surfaceCreated(SurfaceHolder h) { attachSurface(h); }
    @Override public void surfaceChanged(SurfaceHolder h, int f, int w, int hh) { attachSurface(h); }

    private void attachSurface(SurfaceHolder h) {
        if (fellBack) return;
        if (!Native.setSurface(h.getSurface())) { fallback("Render-Thread uebernimmt die Surface nicht"); return; }
        fensterVon = this;
        boolean neu = !hasSurface;
        hasSurface = true;
        if (neu && shown && !probe.laeuft()) probeStarten();
        watchTick.run();
    }

    /**
     * Astra-Blocker 3: Native.setSurface(null) kehrt erst zurueck, wenn der Render-Thread die EGL-Surface zerstoert
     * und das Fenster freigegeben hat – danach gibt Android die Surface frei. Ohne Bestaetigung (Render-Thread haengt)
     * zeichnet der Renderer nachweislich nicht mehr (Fenster-Generation), und die Huelle faellt auf Canvas zurueck.
     */
    @Override public void surfaceDestroyed(SurfaceHolder h) {
        hasSurface = false;
        ui.removeCallbacks(watchTick);
        watch.reset();                           // v2.6.2: Fristen neu, sobald wieder eine Surface sichtbar ist
        bildDa.run();                            // wartet Android noch auf ein Bild: freigeben
        if (fensterVon != this) return;          // der Renderer zeichnet schon auf dem Fenster einer neueren Ansicht
        fensterVon = null;
        if (!Native.setSurface(null) && !fellBack) fallback("Surface-Abbau nicht bestaetigt (Render-Thread haengt)");
    }

    private void checkRender() {
        if (fellBack) return;
        if (watch.step(SystemClock.uptimeMillis(), shown && hasSurface) == RenderWatch.FALLBACK) fallback(watch.why);
    }

    private void fallback(String why) {
        if (fellBack) return;
        fellBack = true;
        ui.removeCallbacks(watchTick);
        Native.renderFallback(why);              // sperrt den Renderer, Daten wieder ueber Java (idempotent)
        Log.w(TAG, "Canvas-Rueckfall: " + why);
        Runnable r = onFallback;
        if (r != null) ui.post(r);
    }

    @Override public void onShown() {
        if (!shown) probeStarten();
        shown = true;
        sichtbarVon = this;
        helper.onShown();
        TiltSensor.start(getContext());          // v2.15: 2D-Tank (eigener Thread, kehrt sofort zurueck)
        Drehsensor.start(getContext());          // 2.22.4: nur, wenn vorhanden
        pushTargets();
        pushPrefs();
        ui.removeCallbacks(tick);
        tick.run();
        Fahrt3d.visible(true); // 3D-Fahrt (2.21)
        Native.setVisible(true);
        watchTick.run();
    }

    /**
     * v2.6.2 (Astra): Verbergen setzt den Waechter zurueck. Sonst liefe die Erstbild-Frist einer Pause vor dem ersten
     * Bild weiter, und das Wiederanzeigen loeste sofort eine Fehlsperre aus.
     */
    @Override public void onHidden() {
        shown = false;
        ui.removeCallbacks(tick);
        ui.removeCallbacks(watchTick);
        ui.removeCallbacks(probeTick);
        watch.reset();
        if (sichtbarVon != this) return;         // 2.22.9: eine neuere Ansicht ist schon sichtbar
        sichtbarVon = null;
        Native.touch(3, 0, 0);
        Fahrt3d.visible(false); // 3D-Fahrt (2.21)
        Native.setVisible(false);
        TiltSensor.stop();                       // v2.15
        Drehsensor.stop();                       // 2.22.4
        TripBridge.cancelAll();                  // v2.15: grosse Lesauftraege beim Verbergen abbrechen
    }

    @Override public View view() { return this; }

    @Override public void setSystemBarPersistent(boolean b) {
        if (b == sysBarPersistent) return;
        sysBarPersistent = b;
        sysTop = b ? Math.max(24, getRootWindowInsets() == null ? 0 : getRootWindowInsets().getStableInsetTop()) : 0;
        pushStatus();
    }

    @Override public void goHome() { Native.goHome(); }
    @Override public boolean back() { return Native.back(); }

    @Override protected void onConfigurationChanged(Configuration c) { super.onConfigurationChanged(c); pushStatus(); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: a = 0; break;
            case MotionEvent.ACTION_UP: a = 1; performClick(); break;
            case MotionEvent.ACTION_MOVE:
                // 2.21 Minimap: mit zwei Kontakten nur Pinch (kein Ein-Finger-Zug, kein Tipp)
                if (e.getPointerCount() >= 2) { Native.touch2(5, e.getX(0), e.getY(0), e.getX(1), e.getY(1)); return true; }
                a = 2; break;
            case MotionEvent.ACTION_CANCEL: a = 3; break;
            case MotionEvent.ACTION_POINTER_DOWN:
                if (e.getPointerCount() == 2) Native.touch2(4, e.getX(0), e.getY(0), e.getX(1), e.getY(1));
                else Native.touch2(7, 0, 0, 0, 0);           // dritter Finger: Geste beenden
                return true;
            case MotionEvent.ACTION_POINTER_UP:
                Native.touch2(6, 0, 0, 0, 0);
                return true;
            default: return true;
        }
        Native.touch(a, e.getX(), e.getY());
        return true;
    }

    @Override public boolean performClick() { return super.performClick(); }

    // ------------------------------------------------------------------ Werte an den Renderer
    /** Vollstaendiger Satz der Cockpit-Einstellungen (der Renderer setzt vorher auf Standard zurueck). */
    static String prefsSpec(SharedPreferences p) {
        StringBuilder b = new StringBuilder();
        String[] ints = {"theme", "accent", "surface", "accent_custom", "over_color", "limit_sign", "over_style",
                         "flow", "flow_calm", "flow_cos_off", "garage", "garage_seen",   // v2.7 Flow + Garage
                         "pbelt", "pseat"};                                                  // v2.8 Beifahrer-Zuordnung
        for (String k : ints) if (p.contains(k)) { try { b.append("i:").append(k).append('=').append(p.getInt(k, 0)).append(';'); } catch (ClassCastException ignored) {} }
        b.append("i:cockpit_day=").append(DashView.Painter.slotId(p, CockpitStyle.DAY_KEY)).append(';');
        b.append("i:cockpit_night=").append(DashView.Painter.slotId(p, CockpitStyle.NIGHT_KEY)).append(';');
        b.append("b:oem_logo=").append(DashView.Painter.logoOn(p) ? 1 : 0).append(';');
        boolean dim = true;
        try { dim = p.getBoolean(Brightness.PREF, true); } catch (ClassCastException ignored) {}
        b.append("b:dim_follow=").append(dim ? 1 : 0).append(';');                   // v2.8
        b.append("b:weather_fx=").append(Weather.enabled(p) ? 1 : 0).append(';');    // v2.13
        float cap = 55f;
        try { cap = p.getFloat("tankCap", 55f); } catch (ClassCastException ignored) {}
        b.append("f:tankCap=").append(cap).append(';');
        // v2.15 (Astra Rev. 3): Familie als dichtes int 0..2 (Migration genau einmal in Family.get), Farboverride je Familie
        b.append("i:family=").append(Family.get(p)).append(';');
        for (int f = 0; f < Family.COUNT; f++) {
            b.append("i:famc").append(f).append('=').append(Family.color(p, f)).append(';');
            b.append("b:famon").append(f).append('=').append(Family.colorOn(p, f) ? 1 : 0).append(';');
        }
        return b.toString();
    }

    private void pushPrefs() { Native.setPrefs(prefsSpec(prefs)); }

    /** v2.15: native Schluessel auf die Java-Persistenz abbilden (Familie als String, Farbe/Aktivbit je Familie). */
    static String mapKey(String key) {
        if (key.length() == 5 && key.startsWith("famc") && key.charAt(4) >= '0' && key.charAt(4) <= '2') return Family.colorKey(key.charAt(4) - '0');
        if (key.length() == 6 && key.startsWith("famon") && key.charAt(5) >= '0' && key.charAt(5) <= '2') return Family.colorOnKey(key.charAt(5) - '0');
        return key;
    }

    /** v2.9 Meine Designs und umbenannte Vorlagen an den Renderer (setLines 2 und 3). */
    private void pushDesigns() {
        Native.setLines(2, MyDesigns.lines(MyDesignsUi.load(prefs)));
        Native.setLines(3, MyDesignsUi.names(prefs));
    }

    private void pushTargets() {
        helper.resolveTargets();
        String[] l = new String[3];
        for (int i = 0; i < 3; i++) {
            String pk = helper.target[i];
            String lab = pk == null ? null : helper.labels.get(pk);
            l[i] = lab == null ? "" : lab;
        }
        Native.setTargets(helper.target.clone(), l);
    }

    private void pushStatus() {
        int um = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
        String g = GuardService.status();
        boolean wifi = g.contains("WLAN: verbunden") || g.contains("eigener Hotspot"), vpn = g.contains("Tailscale: an");
        Native.setStatus(um != Configuration.UI_MODE_NIGHT_NO, wifi, vpn, g.startsWith("Pause"), sysBarPersistent ? sysTop : 0);
        pushThermal();
        // Update-Hinweis: gleiche Regeln wie im Canvas-Renderer (nur HOME, frei, kein Rueckwaertsgang/Warnung/Fahrt)
        long now = SystemClock.uptimeMillis();
        UpdateToast.alpha(now);                               // abgelaufene Einblendung beenden
        if (shown && Native.mode() == DashView.Painter.HOME && UpdateToast.dashStart == 0 && helper.toastAllowed()) {
            UpdateToast.takePending(getContext());
            if (UpdateToast.dashStart != 0) Native.setToast(UpdateToast.dashText, UpdateToast.dashStart);
        }
        if (page == DashView.Painter.DIAG) pushDiag();
        else if (page == DashView.Painter.SETTINGS) Native.setLines(1, settingsLines());
    }

    /** v2.15: native Seiten Fahrtenliste/Fahrt (Painter::TRIPS/TRIP). */
    static final int TRIPS = 9, TRIP = 10;
    /** v2.18: native Seite "Was ist neu" (Painter::VERSIONS), Zeilen aus Changelog (setLines 8). */
    static final int VERSIONS = 11;

    /** Einstellungszeilen + Aufnahmezustand ("1" = Fahrt laeuft) fuer den Punkt am Fahrtenbuch. */
    private static String[] settingsLines() {
        String[] a = DashView.Painter.settingsLines();
        String[] b = java.util.Arrays.copyOf(a, Math.max(a.length, 4) + 1);
        for (int i = a.length; i < b.length - 1; i++) b[i] = "";
        b[b.length - 1] = TripBridge.recording() ? "rec=1" : "rec=0";
        return b;
    }

    /**
     * v2.7: Thermalstatus (Android 10+) an den Flow-Waechter, nur bei Aenderung. v2.11 (Gegencheck 12): Fehler oder fehlende
     * API sind nicht "0 = keine Drosselung", sondern -1 (unbekannt) – der Waechter waehlt dann konservativ hoechstens "Dezent".
     */
    static final int THERMAL_UNKNOWN = -1;
    private int thermalSent = Integer.MIN_VALUE;
    private void pushThermal() {
        int s = THERMAL_UNKNOWN;
        if (Build.VERSION.SDK_INT >= 29) {
            try {
                PowerManager pm = (PowerManager) getContext().getSystemService(Context.POWER_SERVICE);
                if (pm != null) s = pm.getCurrentThermalStatus();
            } catch (RuntimeException e) { s = THERMAL_UNKNOWN; }
        }
        if (s < THERMAL_UNKNOWN) s = THERMAL_UNKNOWN;
        if (s != thermalSent) { thermalSent = s; Native.setThermal(s); }
    }

    private void pushDiag() {
        List<String> l = new java.util.ArrayList<>(DashView.Painter.diagLines(prefs, helper.versionText, DashView.Painter.updateStatus(getContext())));
        try { for (String t : TiltSensor.describe().split("\n")) if (!t.isEmpty()) l.add(t); } catch (RuntimeException ignored) {}   // v2.15 Tank-Sensor
        l.add(Drehsensor.describe());
        l.add(FuelPrice.describe());                                                                                                  // v2.17 Sprit
        Native.setLines(0, l.toArray(new String[0]));
    }

    /** Eingebettete OFL-Schriften (zlib im Code) im Hintergrund entpacken und an den Renderer geben. */
    private static volatile boolean fontsSent;
    private static void loadFonts() {
        if (fontsSent) return;
        fontsSent = true;
        new Thread(() -> {
            for (int id = 0; id < CockpitTypeData.COUNT; id++) {
                try { Native.setFont(id, CockpitTypeData.inflate(id)); }
                catch (Throwable e) { Log.w(TAG, "Schrift " + id, e); }
            }
            // v2.9 Maxim: Strecke einmal dekodieren, 518 400 ARGB-Werte uebergeben, Bitmap sofort freigeben
            try {
                android.graphics.Bitmap b = Cockpit.Fonts.decodeCircuit();
                if (b != null) {
                    int[] px = new int[MaximCircuit.W * MaximCircuit.H];
                    b.getPixels(px, 0, MaximCircuit.W, 0, 0, MaximCircuit.W, MaximCircuit.H);
                    b.recycle();
                    Native.setImage(0, px, MaximCircuit.W, MaximCircuit.H);
                }
            } catch (Throwable e) { Log.w(TAG, "Maxim-Strecke", e); }
        }, "k706-fonts").start();
    }

    private void loadApps() {
        if (appsLoading) return;
        if (appsSent && helper.apps != null) return;
        appsLoading = true;
        new Thread(() -> {
            try { sendApps(helper); } finally { ui.post(() -> { appsLoading = false; appsSent = true; }); }
        }, "apps").start();
    }

    /** App-Liste (Painter-Sortierung, MAG vorn) samt 96-px-Icons an den Renderer; blockiert (Hintergrund/Http). */
    static void sendApps(DashView.Painter h) {
        h.loadAppsNow();
        List<ResolveInfo> l = h.apps;
        if (l == null) return;
        int n = l.size();
        String[] lab = new String[n], key = new String[n], pkg = new String[n];
        int[] px = new int[n * ICON * ICON];
        boolean[] has = new boolean[n];
        Bitmap bm = Bitmap.createBitmap(ICON, ICON, Bitmap.Config.ARGB_8888);
        Canvas cv = new Canvas(bm);
        for (int i = 0; i < n; i++) {
            ResolveInfo ri = l.get(i);
            pkg[i] = ri.activityInfo.packageName;
            key[i] = pkg[i] + "/" + ri.activityInfo.name;
            Drawable d;
            synchronized (h) { String s = h.labels.get(key[i]); lab[i] = s == null ? pkg[i] : s; d = h.icons.get(key[i]); }
            if (d == null) continue;
            try {
                bm.eraseColor(0);
                d.setBounds(0, 0, ICON, ICON);
                d.draw(cv);
                bm.getPixels(px, i * ICON * ICON, ICON, 0, 0, ICON, ICON);
                has[i] = true;
            } catch (RuntimeException e) { Log.w(TAG, "icon " + pkg[i], e); }
        }
        bm.recycle();
        Native.setApps(lab, key, pkg, px, has, ICON);
    }

    // ------------------------------------------------------------------ Befehle des Renderers (UI-Thread)
    @Override public void command(int cmd, int arg, String s) {
        try {
            switch (cmd) {
                case 31: Fahrt3d.show(getContext()); break; // 3D-Fahrt (2.21)
                case Native.CMD_PREFS: applyPrefs(prefs, s); break;
                case Native.CMD_TILE: openTile(arg, s); break;
                case Native.CMD_LAUNCH: {
                    int sl = s.indexOf('/');
                    helper.launch(sl < 0 ? s : s.substring(0, sl), sl < 0 ? null : s.substring(sl + 1));
                    break;
                }
                case Native.CMD_LOAD_APPS: loadApps(); break;
                case Native.CMD_PICK_SET:
                    if (arg >= 0 && arg < 3) { prefs.edit().putString(DashView.Painter.TARGET_KEY[arg], s).apply(); pushTargets(); }
                    break;
                case Native.CMD_ANDROID_SETTINGS:
                    if (arg == 221) { AstraLicenses.show(getContext()); break; }
                    getContext().startActivity(new Intent(Settings.ACTION_SETTINGS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                    break;
                case Native.CMD_DESIGN: MyDesignsUi.command(getContext(), prefs, arg, s); break;   // v2.9; v2.11 mit Listenrevision
                case Native.CMD_TRIP_LIST: case Native.CMD_TRIP_OPEN: case Native.CMD_TRIP_WINDOW: case Native.CMD_TRIP_CANCEL: case Native.CMD_TRIP_DELETE:
                case Native.CMD_TRIP_LIVE:
                    TripBridge.command(getContext(), cmd, arg, s);   // v2.15 Fahrtenbuch (eigener Lesethread, nur lesend)
                    break;
                case Native.CMD_SPRIT_KEY:                           // v2.17 Schluessel-Import per Android-Dateiauswahl
                    if (getContext() instanceof android.app.Activity) FuelKey.pick((android.app.Activity) getContext());
                    break;
                case Native.CMD_PAGE:
                    page = arg;
                    if (arg == DashView.Painter.DIAG) pushDiag();
                    else if (arg == DashView.Painter.SETTINGS) Native.setLines(1, settingsLines());
                    else if (arg == DashView.Painter.HOME) pushTargets();
                    else if (arg == VERSIONS) Native.setLines(8, Changelog.lines());
                    if (arg != TRIPS && arg != TRIP) TripBridge.command(getContext(), Native.CMD_TRIP_CANCEL, 0, null);
                    break;
                default: break;
            }
        } catch (RuntimeException e) { Log.w(TAG, "Befehl " + cmd, e); }
    }

    /** "i:key=1;b:key=0;f:key=1.5;s:key=x;-key" in die SharedPreferences schreiben. */
    static void applyPrefs(SharedPreferences p, String spec) {
        SharedPreferences.Editor e = p.edit();
        java.util.Map<String, Integer> garage = new java.util.LinkedHashMap<>();
        for (String it : spec.split(";")) {
            if (it.isEmpty()) continue;
            if (it.charAt(0) == '-') {
                String k = it.substring(1);
                if (!"family".equals(k)) e.remove(mapKey(k));
                continue;
            }
            int c = it.indexOf(':'), q = it.indexOf('=');
            if (c < 0 || q < c) continue;
            String type = it.substring(0, c), key = mapKey(it.substring(c + 1, q)), val = it.substring(q + 1);
            try {
                if ("family".equals(key)) {               // v2.15: Familie als "apex|maxim|nitro" + Marker
                    int f = (int) Long.parseLong(val);
                    if (Family.valid(f)) Family.put(e, f);
                    continue;
                }
                switch (type) {
                    case "i":
                        // v2.11: Garage-Bits nie ersetzen, nur per ODER zusammenfuehren (aelterer Renderer-Stand verliert nichts)
                        if (GarageBits.merged(key)) garage.put(key, (int) Long.parseLong(val));
                        else e.putInt(key, (int) Long.parseLong(val));
                        break;
                    case "b": e.putBoolean(key, !"0".equals(val)); break;
                    case "f": e.putFloat(key, Float.parseFloat(val)); break;
                    default: e.putString(key, val); break;
                }
            } catch (NumberFormatException ex) { Log.w(TAG, "prefs " + it); }
        }
        e.apply();
        GarageBits.Store gs = Garage.store(p);
        for (java.util.Map.Entry<String, Integer> g : garage.entrySet()) GarageBits.merge(gs, g.getKey(), g.getValue());
    }

    /** Wie DashView.Painter.openTile: MAG, fehlendes Ziel -> Raster zur Zuordnung, Grok-URL, sonst starten. */
    private void openTile(int i, String pkg) {
        if (i < 0 || i > 2) return;
        if (DashView.Painter.MAG_PKG.equals(pkg)) { helper.openMag(); return; }
        if (pkg == null || pkg.isEmpty() || getContext().getPackageManager().getLaunchIntentForPackage(pkg) == null) {
            Native.openPage(DashView.Painter.PICK, i);
            loadApps();
            return;
        }
        if (i == 1) {
            String url = prefs.getString("grokUrl", "");
            if (!url.isEmpty()) {
                try {
                    getContext().startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)).setPackage(pkg).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                    return;
                } catch (RuntimeException ignored) {}
            }
        }
        helper.launch(pkg, null);
    }

    @Override protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        prefs.unregisterOnSharedPreferenceChangeListener(prefListener);
        ui.removeCallbacks(tick);
        ui.removeCallbacks(watchTick);
        if (Native.sink == this) Native.sink = null;
    }
}
