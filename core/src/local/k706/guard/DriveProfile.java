package local.k706.guard;

import android.content.Context;
import java.io.File;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/** Private per-installation gearbox model; no positions, history, VIN or backups. */
final class DriveProfile {
    private static ScheduledExecutorService worker;
    static synchronized void start(Context context) {
        if (worker != null || !Native.active) return;
        final String path = new File(context.getNoBackupFilesDir(), "gear-2212.model").getPath();
        // Car thread calls before connecting, so the first frame cannot precede import.
        try { Native.driveModel(path, true); } catch (Throwable ignored) {}
        worker = Executors.newSingleThreadScheduledExecutor(r -> {
            Thread t = new Thread(r, "gear-store"); t.setPriority(Thread.MIN_PRIORITY); return t;
        });
        worker.scheduleWithFixedDelay(() -> {
            if (Native.active) try { Native.driveModel(path, false); } catch (Throwable ignored) {}
        }, 30, 30, TimeUnit.SECONDS);
    }
}
