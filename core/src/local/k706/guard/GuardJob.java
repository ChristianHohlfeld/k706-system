package local.k706.guard;

import android.app.job.JobParameters;
import android.app.job.JobService;

/** Zweites Sicherheitsnetz: bootfester Job alle 15 Minuten. */
public class GuardJob extends JobService {
    @Override public boolean onStartJob(JobParameters p) { GuardService.start(this, "job"); return false; }
    @Override public boolean onStopJob(JobParameters p) { return false; }
}
