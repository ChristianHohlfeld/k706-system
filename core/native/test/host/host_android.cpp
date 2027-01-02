// Host-Ersatz der benutzten NDK-Funktionen (ALooper, AChoreographer, ANativeWindow) fuer den JNI-Test auf der
// Host-JVM. Ein Looper je Thread (thread_local), Choreographer-Rueckrufe als Zeitgeber im selben poll().
#include <android/choreographer.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <poll.h>
#include <time.h>
#include <thread>
#include <vector>
#include "host_hooks.h"

namespace hosttest {
Faults& faults() { static Faults f; return f; }
}

struct ALooper {
    struct Fd { int fd, ident, events; ALooper_callbackFunc cb; void* data; };
    std::vector<Fd> fds;
    struct Cb { long long due; AChoreographer_frameCallback cb; void* data; };
    std::vector<Cb> frames;
};
struct AChoreographer { int dummy; };

static thread_local ALooper* tl = nullptr;
static thread_local AChoreographer tlc;

static long long nowNs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

extern "C" {
ALooper* ALooper_prepare(int) { if (!tl) tl = new ALooper(); return tl; }
int ALooper_addFd(ALooper* l, int fd, int ident, int events, ALooper_callbackFunc cb, void* data) {
    l->fds.push_back({fd, ident, events, cb, data}); return 1;
}
int ALooper_pollOnce(int timeoutMillis, int*, int*, void**) {
    ALooper* l = tl;
    if (!l) return -4;
    long long now = nowNs(), wait = timeoutMillis < 0 ? -1 : timeoutMillis;
    for (auto& c : l->frames) { long long ms = (c.due - now + 999999) / 1000000; if (ms < 0) ms = 0; if (wait < 0 || ms < wait) wait = ms; }
    std::vector<pollfd> p;
    for (auto& f : l->fds) p.push_back({f.fd, POLLIN, 0});
    int r = poll(p.data(), p.size(), (int)wait);
    if (r > 0)
        for (size_t i = 0; i < p.size() && i < l->fds.size(); i++)
            if (p[i].revents & POLLIN) l->fds[i].cb(l->fds[i].fd, ALOOPER_EVENT_INPUT, l->fds[i].data);
    now = nowNs();
    std::vector<ALooper::Cb> due, keep;
    for (auto& c : l->frames) (c.due <= now ? due : keep).push_back(c);
    l->frames.swap(keep);
    for (auto& c : due) c.cb((long)(c.due + (now - c.due) / 16666667LL * 16666667LL), c.data);   // wie Android: Zeit des Displaytakts
    return r > 0 ? -2 : -3;
}
AChoreographer* AChoreographer_getInstance(void) { return &tlc; }
void AChoreographer_postFrameCallbackDelayed(AChoreographer*, AChoreographer_frameCallback cb, void* data, long delayMillis) {
    if (!tl || hosttest::faults().noVsync.load()) return;
    long long now = nowNs(), vs = 16666667LL;
    long long due = ((now + delayMillis * 1000000LL) / vs + 1) * vs;      // naechster "Vsync"
    tl->frames.push_back({due, cb, data});
}
void AChoreographer_postFrameCallback(AChoreographer* c, AChoreographer_frameCallback cb, void* data) { AChoreographer_postFrameCallbackDelayed(c, cb, data, 0); }
}
// Fenster und EGL-Ersatz: host_egl.cpp (nur in der Host-libk706 fuer den JNI-Test)

