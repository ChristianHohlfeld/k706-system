#include "renderer.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/choreographer.h>
#include <android/looper.h>
#include <android/native_window.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>
#include <future>
#include "crash.h"
#include "k706.h"

namespace k706 {

static const int64_t VSYNC_NS = 16666667;

Renderer& Renderer::get() { static Renderer* r = new Renderer(); return *r; }

void Renderer::start(const std::string& fontDir) {
    bool exp = false;
    if (!started.compare_exchange_strong(exp, true)) return;
    evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    th = std::thread([this, fontDir] { run(fontDir); });
    th.detach();
}

static void wake(int fd) { uint64_t one = 1; if (fd >= 0) { ssize_t r = write(fd, &one, sizeof one); (void)r; } }

void Renderer::post(std::function<void(Painter&)> fn, bool redraw) {
    { std::lock_guard<std::mutex> l(mu); q.push_back(std::move(fn)); if (redraw) redrawReq = true; }
    wake(evfd);
}

void Renderer::dataChanged() {
    if (!started) return;
    if (!dataDirty.exchange(true)) wake(evfd);
}

void Renderer::setWindow(ANativeWindow* w) {
    if (!started) { if (w) ANativeWindow_release(w); return; }
    auto done = std::make_shared<std::promise<void>>();
    auto f = done->get_future();
    post([this, w, done](Painter&) {
        if (win != w) {
            destroySurface();
            if (win) ANativeWindow_release(win);
            win = w;
            if (win) {
                EGLint fmt = 0;
                eglGetConfigAttrib((EGLDisplay)dpy, (EGLConfig)cfg, EGL_NATIVE_VISUAL_ID, &fmt);
                ANativeWindow_setBuffersGeometry(win, 0, 0, fmt);
                surf = eglCreateWindowSurface((EGLDisplay)dpy, (EGLConfig)cfg, (EGLNativeWindowType)win, nullptr);
                if (surf == EGL_NO_SURFACE) { KLOGW("eglCreateWindowSurface 0x%x", eglGetError()); surf = nullptr; }
                else eglMakeCurrent((EGLDisplay)dpy, (EGLSurface)surf, (EGLSurface)surf, (EGLContext)ctx);
            }
        } else if (w) ANativeWindow_release(w);   // gleiches Fenster: zusaetzliche Referenz zurueckgeben
        done->set_value();
    });
    f.wait_for(std::chrono::seconds(3));
}

void Renderer::destroySurface() {
    if (!surf) return;
    eglMakeCurrent((EGLDisplay)dpy, (EGLSurface)pbuf, (EGLSurface)pbuf, (EGLContext)ctx);
    eglDestroySurface((EGLDisplay)dpy, (EGLSurface)surf);
    surf = nullptr;
}

void Renderer::setVisible(bool v) {
    post([this, v](Painter& p) {
        visible = v;
        if (!v) { p.release(false); p.clearFade(); }
        else lastDrawStartNs = 0;
    });
}

void Renderer::touch(int action, float x, float y) {
    post([action, x, y](Painter& p) {
        float lx = p.toLogicalX(x), ly = p.toLogicalY(y);
        switch (action) {
            case 0: p.down(lx, ly); break;                                              // DOWN
            case 2: if (!p.drag(lx, ly) && p.pressed >= 0 && p.hitIndex(lx, ly) != p.pressed) p.release(false); break;   // MOVE
            case 1: p.release(p.pressed >= 0 && p.hitIndex(lx, ly) == p.pressed); break;   // UP
            default: p.release(false);                                                  // CANCEL
        }
    });
}

bool Renderer::back() {
    if (modeMirror.load() == Painter::HOME) return false;
    post([](Painter& p) { p.back(); });
    return true;
}

void Renderer::goHome() { post([](Painter& p) { p.goHome(); }); }

// ------------------------------------------------------------------ Thread
bool Renderer::initEgl() {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) return false;
    dpy = d;
    EGLConfig c = nullptr; EGLint n = 0;
    // Fenster + pbuffer mit 4x MSAA, dann ohne MSAA; ohne Fenster (Offscreen/Hosttest) zuletzt nur pbuffer bzw. beliebig
    struct Try { EGLint surf; int samples; };
    for (Try t : {Try{EGL_WINDOW_BIT | EGL_PBUFFER_BIT, 4}, Try{EGL_WINDOW_BIT | EGL_PBUFFER_BIT, 0}, Try{EGL_WINDOW_BIT, 0},
                  Try{EGL_PBUFFER_BIT, 0}, Try{0, 0}}) {
        EGLint a[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, t.surf,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 8,
                      EGL_SAMPLE_BUFFERS, t.samples ? 1 : 0, EGL_SAMPLES, t.samples, EGL_NONE};
        if (eglChooseConfig(d, a, &c, 1, &n) && n > 0) { msaa = t.samples; break; }
    }
    if (n < 1) { KLOGW("keine EGL-Konfiguration"); return false; }
    cfg = c;
    EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, ca);
    if (x == EGL_NO_CONTEXT) { KLOGW("eglCreateContext 0x%x", eglGetError()); return false; }
    ctx = x;
    EGLint pa[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    pbuf = eglCreatePbufferSurface(d, c, pa);
    if (pbuf == EGL_NO_SURFACE) pbuf = nullptr;            // ohne pbuffer: oberflaechenloser Kontext (KHR_surfaceless_context)
    EGLSurface ps = pbuf ? (EGLSurface)pbuf : EGL_NO_SURFACE;
    if (!eglMakeCurrent(d, ps, ps, x)) { KLOGW("eglMakeCurrent 0x%x", eglGetError()); return false; }
    eglSwapInterval(d, 1);
    glName = std::string((const char*)glGetString(GL_RENDERER)) + " · " + (const char*)glGetString(GL_VERSION);
    KLOGI("GL %s, Fenster-MSAA %d", glName.c_str(), msaa);
    return true;
}

void Renderer::run(std::string fontDir) {
    if (onThreadStart) onThreadStart();        // JVM-Anbindung vor der Bereichszuordnung
    crashBindThread(DOM_RENDER);
    ALooper* looper = ALooper_prepare(0);
    ALooper_addFd(looper, evfd, 1, ALOOPER_EVENT_INPUT, &Renderer::onFd, this);
    choreo = AChoreographer_getInstance();
    if (!initEgl()) { KLOGW("EGL nicht verfuegbar – Renderer inaktiv"); }
    g = new Gfx();
    if (ctx && !g->init()) KLOGW("Shader-Initialisierung fehlgeschlagen");
    fonts = new Fonts();
    fonts->loadSystem(fontDir.c_str());
    painter = new Painter(*g, *fonts);
    painter->interactive = true;
    painter->sink = [this](int c, int a, const std::string& s) { if (sink) sink(c, a, s); };
    for (;;) ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
}

int Renderer::onFd(int fd, int, void* data) {
    uint64_t v; while (read(fd, &v, sizeof v) > 0) {}
    Renderer* r = (Renderer*)data;
    r->drain();
    return 1;
}

void Renderer::drain() {
    std::deque<std::function<void(Painter&)>> todo;
    bool redraw;
    { std::lock_guard<std::mutex> l(mu); todo.swap(q); redraw = redrawReq; redrawReq = false; }
    for (auto& f : todo) f(*painter);
    modeMirror.store(painter->mode);
    int64_t now = nanoTime();
    if (redraw) want(now);
    if (dataDirty.exchange(false)) {
        // Astra-Fix 1 (nativ): Messwerte ziehen das naechste Bild hoechstens bis zum 4. Displaytakt nach dem
        // letzten Bild vor – nie schneller als der adaptive Takt, aber ohne lange Wartezeit im Stillstand.
        want(std::max(now, lastFrameNs + 4 * VSYNC_NS - VSYNC_NS / 2));
    }
    arm();
}

void Renderer::want(int64_t atNs) { if (atNs < dueNs) dueNs = atNs; }

void Renderer::arm() {
    if (!visible || !surf || dueNs == INT64_MAX || !choreo) return;
    if (pending > 0) return;                      // ein Rueckruf genuegt; er prueft dueNs selbst
    int64_t delayMs = (dueNs - nanoTime()) / 1000000;
    pending++;
    if (delayMs <= 0) AChoreographer_postFrameCallback((AChoreographer*)choreo, &Renderer::onFrame, this);
    else AChoreographer_postFrameCallbackDelayed((AChoreographer*)choreo, &Renderer::onFrame, this, (long)std::min<int64_t>(delayMs, 2000));
}

void Renderer::onFrame(long, void* data) {
    Renderer* r = (Renderer*)data;
    r->pending--;
    int64_t now = nanoTime();
    if (r->visible && r->surf && r->dueNs != INT64_MAX && now >= r->dueNs - VSYNC_NS / 2) r->frame();
    r->arm();
}

void Renderer::frame() {
    int64_t t0 = nanoTime();
    int64_t planned = dueNs;
    dueNs = INT64_MAX;
    EGLint w = 0, h = 0;
    eglQuerySurface((EGLDisplay)dpy, (EGLSurface)surf, EGL_WIDTH, &w);
    eglQuerySurface((EGLDisplay)dpy, (EGLSurface)surf, EGL_HEIGHT, &h);
    if (w <= 0 || h <= 0) return;
    eglMakeCurrent((EGLDisplay)dpy, (EGLSurface)surf, (EGLSurface)surf, (EGLContext)ctx);
    int64_t next;
    {
        Canvas c(*g, w, h, nullptr);
        next = painter->draw(c, w, h, true, painter->host.sysTop);
    }
    if (!eglSwapBuffers((EGLDisplay)dpy, (EGLSurface)surf)) {
        EGLint e = eglGetError();
        KLOGW("eglSwapBuffers 0x%x", e);
        if (e == EGL_CONTEXT_LOST) {
            painter->dropGl(); if (offPainter) offPainter->dropGl();
            g->destroy();
            destroySurface();
            eglDestroyContext((EGLDisplay)dpy, (EGLContext)ctx);
            EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
            ctx = eglCreateContext((EGLDisplay)dpy, (EGLConfig)cfg, EGL_NO_CONTEXT, ca);
            eglMakeCurrent((EGLDisplay)dpy, (EGLSurface)pbuf, (EGLSurface)pbuf, (EGLContext)ctx);
            g->init();
            if (win) { surf = eglCreateWindowSurface((EGLDisplay)dpy, (EGLConfig)cfg, (EGLNativeWindowType)win, nullptr); if (surf == EGL_NO_SURFACE) surf = nullptr; }
            next = 0;
        }
    }
    int64_t t1 = nanoTime();
    modeMirror.store(painter->mode);
    // Astra-Fix 3 (nativ): jedes Intervall messen; verpasst = mehr als einen halben Displaytakt nach dem
    // Displaytakt, auf dem das Bild geplant war (Planung + 1 Takt Raster).
    bool missed = planned != INT64_MAX && t0 > planned + VSYNC_NS + VSYNC_NS / 2;
    stat(t1 - t0, lastDrawStartNs ? t0 - lastDrawStartNs : -1, missed);
    lastDrawStartNs = t0; lastFrameNs = t1;
    want(next == 0 ? t1 : t1 + next * 1000000);
}

void Renderer::stat(int64_t work, int64_t gap, bool missedFrame) {
    std::lock_guard<std::mutex> l(smu);
    workNs[workIdx] = work; workIdx = (workIdx + 1) % 600; if (workCnt < 600) workCnt++;
    if (gap > 0) {
        gapNs[gapIdx] = gap; gapIdx = (gapIdx + 1) % 600; if (gapCnt < 600) gapCnt++;
        st.timed++;
        if (missedFrame) st.missed++;
    }
    st.frames++;
    int64_t now = nanoTime();
    if (fpsT0 == 0) fpsT0 = now;
    fpsN++;
    if (now - fpsT0 >= 5000000000LL) { st.fps = fpsN * 1e9f / (now - fpsT0); fpsT0 = now; fpsN = 0; }
}

static float pct(std::vector<int64_t>& s, double q) {
    if (s.empty()) return -1;
    int i = (int)std::min<double>(s.size() - 1, std::max(0.0, std::ceil(s.size() * q) - 1));
    return s[i] / 1e6f;
}

FrameStats Renderer::stats() {
    std::lock_guard<std::mutex> l(smu);
    FrameStats r = st;
    std::vector<int64_t> w(workNs, workNs + workCnt), gg(gapNs, gapNs + gapCnt);
    std::sort(w.begin(), w.end()); std::sort(gg.begin(), gg.end());
    r.workP50 = pct(w, .5); r.workP95 = pct(w, .95); r.workP99 = pct(w, .99); r.workMax = w.empty() ? -1 : w.back() / 1e6f;
    r.gapP50 = pct(gg, .5); r.gapP95 = pct(gg, .95);
    r.missedPct = r.timed ? 100.f * r.missed / r.timed : 0;
    r.msaa = msaa; r.gl = glName;
    return r;
}

std::vector<uint8_t> Renderer::offscreen(int w, int h, int theme, int mode, int limit, int timeoutMs) {
    auto pr = std::make_shared<std::promise<std::vector<uint8_t>>>();
    auto fu = pr->get_future();
    post([this, w, h, theme, mode, limit, pr](Painter& live) {
        std::vector<uint8_t> out;
        if (ctx) {
            if (!offPainter) offPainter = new Painter(*g, *fonts);
            Painter& p = *offPainter;
            p.prefs = live.prefs; p.host = live.host; p.host.sysTop = 0;
            p.hasForced = theme != 0;
            p.forcedPal = derivePal(theme == 1 ? PAL_DAY : PAL_NIGHT, p.prefs.accent, p.prefs.surface, p.prefs.accentCustom);   // wie Http (Bestand)
            p.previewLimit = limit;
            p.mode = mode; p.page = 0;
            if (mode == Painter::DESIGNS) p.openDesigns();
            TexRef tex = g->makeTarget(w, h, std::min(4, g->maxSamples));
            for (int i = 0; i < 8; i++) {
                Canvas c(*g, w, h, tex.get());
                int64_t n = p.draw(c, w, h, false, 0);
                if (mode != Painter::DESIGNS || n != 0) break;
            }
            std::vector<uint8_t> px((size_t)w * h * 4);
            glBindFramebuffer(GL_FRAMEBUFFER, tex->fbo);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            out.resize(px.size());
            for (int y = 0; y < h; y++) memcpy(&out[(size_t)y * w * 4], &px[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
        }
        pr->set_value(std::move(out));
    }, false);
    if (fu.wait_for(std::chrono::milliseconds(timeoutMs)) != std::future_status::ready) return {};
    return fu.get();
}

}  // namespace k706
