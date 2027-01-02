// Host-Ersatz fuer ANativeWindow und die fensterbezogenen EGL-Aufrufe (nur JNI-Test, nur Host-libk706):
// ein "Fenster" ist ein pbuffer in Fenstergroesse auf Mesa (EGL surfaceless). Daneben Fehlerinjektion
// (Kontext/Swap/Vsync) und Buchfuehrung: Referenzen je Fenster und jeder Zugriff auf die EGL-Surface eines
// Fensters, das Android bereits zerstoert hat (Astra-Blocker 3: darf nie vorkommen).
// Die Definitionen sind in der Host-libk706 versteckt (-fvisibility=hidden) und binden nur deren eigene Aufrufe;
// die echten Mesa-Funktionen kommen per dlsym aus libEGL.so.1.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "host_hooks.h"

struct ANativeWindow {
    int w, h;
    std::atomic<int> refs{0};
    std::atomic<bool> destroyed{false};
};

namespace {
std::mutex mu;
std::vector<ANativeWindow*> wins;            // alle je erzeugten Fenster (Buchfuehrung, nie freigegeben)
ANativeWindow* cur = nullptr;
std::map<EGLSurface, ANativeWindow*> surfWin;
std::atomic<int64_t> nViol{0}, nSwaps{0};
thread_local EGLint injected = 0;

void* real(const char* n) {
    static void* h = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    return h ? dlsym(h, n) : nullptr;
}
#define REAL(name) static auto r_##name = (decltype(&name))real(#name)

void use(EGLSurface s) {
    if (s == EGL_NO_SURFACE) return;
    std::lock_guard<std::mutex> l(mu);
    auto it = surfWin.find(s);
    if (it != surfWin.end() && it->second->destroyed.load()) nViol++;
}
// 2.22.7: Nachbildung des Fehlers vom Radio. Die GPU vergleicht jede Kachel mit dem zuletzt gezeichneten Bild statt mit dem Inhalt des
// Puffers, in den sie zeichnet; eine gleiche Kachel schreibt sie nicht. Neue Surface = neue, schwarze Puffer, die Pruefsummen bleiben.
std::atomic<int64_t> nKBild{0}, nKFalsch{0};
void kachelSwap(EGLDisplay d, EGLSurface s) {
    static std::vector<uint32_t> puffer[3], vorher, bild; static EGLSurface an = EGL_NO_SURFACE; static int nr = 0;
    EGLint w = 0, h = 0; eglQuerySurface(d, s, EGL_WIDTH, &w); eglQuerySurface(d, s, EGL_HEIGHT, &h);
    const size_t n = (size_t)w * h; bild.resize(n);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glPixelStorei(GL_PACK_ALIGNMENT, 4); glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, bild.data());
    if (an != s || puffer[0].size() != n) { an = s; for (auto& p : puffer) p.assign(n, 0xFF000000u); }
    if (vorher.size() != n) vorher.assign(n, 0);
    std::vector<uint32_t>& ziel = puffer[nr++ % 3];
    for (int y = 0; y < h; y += 16) for (int x = 0; x < w; x += 16) {
        bool gleich = true;
        for (int j = y; j < std::min(h, y + 16) && gleich; j++) gleich = !memcmp(&bild[(size_t)j * w + x], &vorher[(size_t)j * w + x], std::min(16, w - x) * 4);
        if (!gleich) for (int j = y; j < std::min(h, y + 16); j++) memcpy(&ziel[(size_t)j * w + x], &bild[(size_t)j * w + x], std::min(16, w - x) * 4);
    }
    nKBild++; if (ziel != bild) nKFalsch++;
    vorher = bild;
}
void sleepMs(int ms) { if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
}  // namespace

namespace hosttest {
void newWindow(int w, int h) {
    std::lock_guard<std::mutex> l(mu);
    cur = new ANativeWindow(); cur->w = w; cur->h = h;
    wins.push_back(cur);
}
void destroyWindow() { std::lock_guard<std::mutex> l(mu); if (cur) cur->destroyed.store(true); }
int64_t violations() { return nViol.load(); }
int64_t openRefs() { std::lock_guard<std::mutex> l(mu); int64_t n = 0; for (auto* w : wins) n += w->refs.load(); return n; }
int64_t swaps() { return nSwaps.load(); }
int64_t kachelBilder() { return nKBild.load(); }
int64_t kachelFalsch() { return nKFalsch.load(); }
}  // namespace hosttest

extern "C" {
ANativeWindow* ANativeWindow_fromSurface(JNIEnv*, jobject surface) {
    if (!surface) return nullptr;
    std::lock_guard<std::mutex> l(mu);
    if (!cur) { cur = new ANativeWindow(); cur->w = 1280; cur->h = 720; wins.push_back(cur); }
    if (cur->destroyed.load()) return nullptr;
    cur->refs++;
    return cur;
}
void ANativeWindow_release(ANativeWindow* w) { if (w) w->refs--; }
int32_t ANativeWindow_setBuffersGeometry(ANativeWindow*, int32_t, int32_t, int32_t) { return 0; }

EGLSurface eglCreateWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType nw, const EGLint*) {
    REAL(eglCreatePbufferSurface);
    ANativeWindow* w = (ANativeWindow*)nw;
    if (!w || w->destroyed.load()) { injected = EGL_BAD_NATIVE_WINDOW; return EGL_NO_SURFACE; }
    EGLint a[] = {EGL_WIDTH, w->w, EGL_HEIGHT, w->h, EGL_NONE};
    EGLSurface s = r_eglCreatePbufferSurface(d, c, a);
    if (s != EGL_NO_SURFACE) { std::lock_guard<std::mutex> l(mu); surfWin[s] = w; }
    return s;
}
EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface s) {
    REAL(eglDestroySurface);
    { std::lock_guard<std::mutex> l(mu); surfWin.erase(s); }
    return r_eglDestroySurface(d, s);
}
EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface dr, EGLSurface rd, EGLContext c) {
    REAL(eglMakeCurrent);
    use(dr); if (rd != dr) use(rd);
    return r_eglMakeCurrent(d, dr, rd, c);
}
EGLBoolean eglQuerySurface(EGLDisplay d, EGLSurface s, EGLint a, EGLint* v) {
    REAL(eglQuerySurface);
    use(s);
    if (a == EGL_HEIGHT && hosttest::faults().queryHangOnce.load() > 0) {
        // v2.6.2 (Blocker A): Treiber blockiert NACH der echten Abfrage (wie Astras Review-Test)
        EGLBoolean r = r_eglQuerySurface(d, s, a, v);
        hosttest::Faults& hf = hosttest::faults();
        int ms = hf.queryHangOnce.exchange(0);
        hf.inSwap.store(2);
        sleepMs(ms);
        hf.inSwap.store(0);
        return r;
    }
    return r_eglQuerySurface(d, s, a, v);
}
EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s) {
    REAL(eglSwapBuffers);
    use(s);
    hosttest::Faults& f = hosttest::faults();
    f.inSwap.store(1);
    sleepMs(f.swapDelayMs.load());
    sleepMs(f.swapDelayOnce.exchange(0));
    if (f.swapFail.load()) { f.inSwap.store(0); injected = EGL_BAD_ALLOC; return EGL_FALSE; }
    if (f.kachelGpu.load()) kachelSwap(d, s);
    EGLBoolean ok = r_eglSwapBuffers(d, s);
    // Wie die Pufferschlange von Android: hoechstens ein Bild darf noch gerastert werden. Der pbuffer-Swap wartet nie; auf einem
    // ueberlasteten Rechner liefe der Software-Rasterer sonst Sekunden hinterher, und der Waechter saehe einen Stillstand.
    static thread_local GLsync vorher = nullptr; static thread_local EGLContext besitzer = EGL_NO_CONTEXT;
    if (ok) {
        const EGLContext jetzt = eglGetCurrentContext();
        if (vorher && besitzer == jetzt && glIsSync(vorher)) { glClientWaitSync(vorher, GL_SYNC_FLUSH_COMMANDS_BIT, 10000000000ULL); glDeleteSync(vorher); }
        vorher = jetzt == EGL_NO_CONTEXT ? nullptr : glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); besitzer = jetzt;
    }
    f.inSwap.store(0);
    if (ok) nSwaps++;
    return ok;
}
EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext share, const EGLint* a) {
    REAL(eglCreateContext);
    hosttest::Faults& f = hosttest::faults();
    sleepMs(f.ctxDelayMs.load());
    if (f.ctxFail.load()) { injected = EGL_BAD_ALLOC; return EGL_NO_CONTEXT; }
    return r_eglCreateContext(d, c, share, a);
}
// v2.6.2: FBO-Pruefung mit Fehlerinjektion (die echte Funktion kommt aus libGLESv2.so.2)
GLenum glCheckFramebufferStatus(GLenum target) {
    static auto r_check = (GLenum (*)(GLenum))[] {
        static void* h = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_GLOBAL);
        return h ? dlsym(h, "glCheckFramebufferStatus") : nullptr;
    }();
    hosttest::Faults& f = hosttest::faults();
    f.fboChecks++;
    GLenum st = r_check ? r_check(target) : (GLenum)GL_FRAMEBUFFER_UNSUPPORTED;
    if (f.fboFailNth.load() > 0 && f.fboFailNth.fetch_sub(1) == 1) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT;
    return st;
}
EGLint eglGetError(void) {
    REAL(eglGetError);
    if (injected) { EGLint e = injected; injected = 0; r_eglGetError(); return e; }
    return r_eglGetError();
}
}
