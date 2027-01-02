package local.k706.guard;

import android.content.Context;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;

/**
 * 2.22.4: Drehsensor (Gyroskop) fuer die Ortung, falls das Radio einen hat. Nach bisherigem Stand hat der K706 keinen
 * (docs/v2.5-cockpit.md); dann meldet sich hier nichts an, und es laeuft kein Thread. Die Diagnose zeigt, was gefunden wurde.
 *
 * Java reicht nur die Rohwerte weiter. Die Drehung um die Hochachse rechnet der native Teil aus der Richtung der Schwerkraft,
 * deshalb ist die Einbaulage gleichgueltig. Sie zaehlt dort erst, wenn sie zu den GPS-Kursen passt. Angemeldet nur bei sichtbarem HOME.
 */
final class Drehsensor {
    private static final String TAG = "K706Dreh";
    private static final int TAKT_US = 20_000;
    private static HandlerThread thread;
    private static Handler h;
    private static SensorManager sm;
    private static boolean an;                           // guarded by Drehsensor.class
    private static volatile String zustand = "nicht gestartet";

    private Drehsensor() {}

    private static final SensorEventListener HOERER = new SensorEventListener() {
        @Override public void onSensorChanged(SensorEvent e) {
            if (e.values == null || e.values.length < 3 || !Native.active) return;
            try { Native.onDreh(e.sensor.getType() == Sensor.TYPE_GYROSCOPE, e.timestamp / 1_000_000L, e.values[0], e.values[1], e.values[2]); }
            catch (Throwable t) { Log.w(TAG, "weitergabe", t); stop(); }
        }
        @Override public void onAccuracyChanged(Sensor s, int genauigkeit) {}
    };

    static synchronized void start(Context c) {
        if (an) return;
        try {
            if (sm == null) sm = c.getApplicationContext().getSystemService(SensorManager.class);
            Sensor dreh = sm == null ? null : sm.getDefaultSensor(Sensor.TYPE_GYROSCOPE);
            Sensor schwere = sm == null ? null : sm.getDefaultSensor(Sensor.TYPE_GRAVITY);
            if (schwere == null && sm != null) schwere = sm.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
            if (dreh == null || schwere == null) { zustand = dreh == null ? "nicht vorhanden" : "ohne Schwerkraftsensor nicht nutzbar"; return; }
            if (thread == null) { thread = new HandlerThread("dreh"); thread.start(); h = new Handler(thread.getLooper()); }
            an = sm.registerListener(HOERER, schwere, TAKT_US, 0, h) && sm.registerListener(HOERER, dreh, TAKT_US, 0, h);
            if (!an) sm.unregisterListener(HOERER);
            zustand = an ? dreh.getName() : "Anmeldung abgelehnt";
        } catch (RuntimeException e) { Log.w(TAG, "start", e); zustand = "Fehler beim Anmelden"; }
    }

    static synchronized void stop() {
        if (!an) return;
        an = false;
        try { sm.unregisterListener(HOERER); } catch (RuntimeException e) { Log.w(TAG, "stop", e); }
    }

    /** Eine Zeile fuer die Diagnoseseite. */
    static String describe() { return "Drehsensor für den Standort: " + zustand; }
}
