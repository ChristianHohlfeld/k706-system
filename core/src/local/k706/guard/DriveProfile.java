package local.k706.guard;

import android.content.Context;
import java.io.File;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/**
 * Private per-installation gearbox model; no positions, history, VIN or backups.
 * 2.21.0 R3 (format 2213): besides the learned ratios it keeps the observed band ladder (which decides whether
 * the FXQ start profile is confirmed or refuted) and aggregate counters (samples with digit / with dash,
 * confirmations, refutations, data gaps) so the next release can read how the display behaved in the car.
 */
final class DriveProfile {
    private static ScheduledExecutorService worker;
    static synchronized void start(Context context) {
        if (worker != null || !Native.active) return;
        final String path = new File(context.getNoBackupFilesDir(), "gear-2213.model").getPath();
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
