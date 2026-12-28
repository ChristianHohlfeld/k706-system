package local.k706.guard;

import android.content.ComponentName;
import android.media.MediaMetadata;
import android.media.session.*;
import android.service.notification.NotificationListenerService;
import android.util.Log;
import java.util.List;

/** Liest die aktive Medien-Sitzung (FM-Radio, Spotify, BT-Audio, ...) und steuert sie. */
public class MediaListener extends NotificationListenerService {
    static volatile String title = "", artist = "", app = "";
    static volatile boolean playing;
    private static volatile MediaController current;
    private MediaSessionManager msm;
    private final MediaController.Callback cb = new MediaController.Callback() {
        @Override public void onPlaybackStateChanged(PlaybackState s) { pick(); }
        @Override public void onMetadataChanged(MediaMetadata m) { pick(); }
        @Override public void onSessionDestroyed() { pick(); }
    };
    private List<MediaController> sessions;

    @Override public void onListenerConnected() {
        msm = getSystemService(MediaSessionManager.class);
        ComponentName me = new ComponentName(this, MediaListener.class);
        try {
            msm.addOnActiveSessionsChangedListener(l -> { sessions = l; hook(); pick(); }, me);
            sessions = msm.getActiveSessions(me);
            hook();
            pick();
        } catch (SecurityException e) { Log.w("K706Media", e); }
    }

    @Override public void onListenerDisconnected() { CpuCap.mediaLost(); }   // v2.15.1

    private void hook() {
        if (sessions == null) return;
        for (MediaController c : sessions) {
            try { c.unregisterCallback(cb); c.registerCallback(cb); } catch (RuntimeException ignored) {}
        }
    }

    private void pick() {
        MediaController best = null;
        if (sessions != null) for (MediaController c : sessions) {
            PlaybackState s = c.getPlaybackState();
            if (s != null && s.getState() == PlaybackState.STATE_PLAYING) { best = c; break; }
            if (best == null) best = c;
        }
        current = best;
        if (best == null) { title = ""; artist = ""; app = ""; playing = false; CpuCap.media(false, ""); return; }
        MediaMetadata m = best.getMetadata();
        PlaybackState s = best.getPlaybackState();
        title = m == null ? "" : nz(m.getString(MediaMetadata.METADATA_KEY_TITLE));
        artist = m == null ? "" : nz(m.getString(MediaMetadata.METADATA_KEY_ARTIST));
        app = best.getPackageName();
        playing = s != null && s.getState() == PlaybackState.STATE_PLAYING;
        CpuCap.media(playing, app);                                     // v2.15.1: Video-Wiedergabe hebt den Deckel auf
    }

    private static String nz(String s) { return s == null ? "" : s; }

    /** 0 = zurueck, 1 = Play/Pause, 2 = weiter. */
    static void control(int what) {
        MediaController c = current;
        if (c == null) return;
        MediaController.TransportControls t = c.getTransportControls();
        if (what == 0) t.skipToPrevious();
        else if (what == 2) t.skipToNext();
        else if (playing) t.pause();
        else t.play();
    }
}
