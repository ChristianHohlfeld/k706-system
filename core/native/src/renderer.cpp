#include "renderer.h"
// 3D-Fahrt (2.21)
#include "welt3d.h"
#include "welt3d_app.h"
#include "messung.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/choreographer.h>
#include <android/looper.h>
#include <android/native_window.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <future>
#include "crash.h"
#include "k706.h"

namespace k706 {

static const int64_t VSYNC_NS = FrameScheduler::VSYNC_NS;

static std::string fmtStr(const char* f, unsigned v) { char b[160]; snprintf(b, sizeof b, f, v); return b; }

Renderer& Renderer::get() { static Renderer* r = new Renderer(); return *r; }

void Renderer::start(const std::string& fontDir) {
    bool exp = false;
    if (!started.compare_exchange_strong(exp, true)) return;
    evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    th = std::thread([this, fontDir] { run(fontDir); });
    th.detach();
}

void Renderer::wake() {
    uint64_t one = 1;
    if (evfd < 0) return;
    wakes.fetch_add(1);
    ssize_t r = write(evfd, &one, sizeof one); (void)r;
}

void Renderer::post(std::function<void(Painter&)> fn, bool redraw) {
    { std::lock_guard<std::mutex> l(mu); q.push_back(std::move(fn)); if (redraw) redrawReq = true; }
    if (redraw && visibleMirror.load()) stamp();
    wake();
}

/** v2.6.2 (Blocker B): ausstehende Aktualisierung bei sichtbarem Cockpit vermerken (aelteste gewinnt). */
void Renderer::stamp() {
    int64_t z = 0;
    reqNs.compare_exchange_strong(z, nanoTime());
}

void Renderer::dataChanged() {
    if (!started) return;
    if (visibleMirror.load()) stamp();
    if (dataDirty.exchange(true)) return;          // schon gemeldet
    // Unsichtbar: nur merken. setVisible(true) weckt den Thread ohnehin, drain() holt die Meldung dann nach.
    if (visibleMirror.load()) wake();
}

// ------------------------------------------------------------------ Zustand fuer den Rueckfall-Waechter
void Renderer::fail(const std::string& why) {
    {
        std::lock_guard<std::mutex> l(hmu);
        if (stateA.load() == RS_FAILED) return;
        failWhy = why;
        stateA.store(RS_FAILED);
    }
    hcv.notify_all();
    KLOGW("Renderer gestoert: %s -> Rueckfall auf Canvas", why.c_str());
}

int Renderer::waitInit(int timeoutMs) {
    std::unique_lock<std::mutex> l(hmu);
    hcv.wait_for(l, std::chrono::milliseconds(timeoutMs), [this] { return stateA.load() != RS_PENDING; });
    return stateA.load();
}

RenderHealth Renderer::health() {
    RenderHealth h;
    {
        std::lock_guard<std::mutex> l(hmu);
        h.state = stateA.load(); h.why = failWhy; h.winFrames = winFrames.load();
    }
    // Alter der aeltesten unerfuellten Anforderung bzw. des laufenden Bildes (haengt der Treiber im Swap, waechst es)
    int64_t r = reqNs.load(), f = frameNs.load(), oldest = r && f ? std::min(r, f) : (r ? r : f);
    h.stallMs = oldest ? std::max<int64_t>(0, (nanoTime() - oldest) / 1000000) : 0;
    return h;
}

int Renderer::scratchAllocs() const { return g ? g->scratchAllocs.load() : 0; }

// ------------------------------------------------------------------ Fenster (Astra-Blocker 3)
bool Renderer::setWindow(ANativeWindow* w, int timeoutMs) {
    if (!started) { if (w) ANativeWindow_release(w); return true; }
    // Ab hier beginnt der Render-Thread keinen Zugriff auf die bisherige Surface mehr: beginAccess() prueft die
    // Generation unter amu, laufende Bilder pruefen sie nach jedem blockierenden EGL-Aufruf und vor dem Swap.
    uint32_t gen;
    { std::lock_guard<std::mutex> l(amu); gen = winGen.fetch_add(1) + 1; }
    post([this, w, gen](Painter&) {
        applyWindow(w, gen);
        hung.store(false);
        { std::lock_guard<std::mutex> l(amu); if ((int32_t)(gen - ackGen) > 0) ackGen = gen; }
        acv.notify_all();
    });
    auto t0 = std::chrono::steady_clock::now();
    auto acked = [this, gen] { return (int32_t)(ackGen - gen) >= 0; };
    bool wasHung = hung.load();
    std::unique_lock<std::mutex> l(amu);
    // Haengt der Render-Thread bereits nachweislich, nicht erneut lange blockieren (UI-Thread, ANR-Gefahr).
    if (acv.wait_until(l, t0 + std::chrono::milliseconds(wasHung ? 50 : timeoutMs), acked)) return true;
    if (!wasHung && inFlight) {
        // v2.6.2 (Blocker A): ein vor dem Abbau begonnener Surface-Zugriff laeuft noch (Treiber blockiert). Ein Timeout
        // allein garantiert nichts: auf das tatsaechliche Ende warten (hoechstens HARD_WAIT_MS ab Aufruf). Danach
        // beginnt der Render-Thread keinen Zugriff mehr (Generation) und bestaetigt den Abbau sofort.
        acv.wait_until(l, t0 + std::chrono::milliseconds(HARD_WAIT_MS), [&] { return acked() || !inFlight; });
        if (!acked() && !inFlight) acv.wait_for(l, std::chrono::milliseconds(300), acked);
        if (acked()) return true;
    }
    bool still = inFlight;
    l.unlock();
    hung.store(true);
    fail(w ? "Render-Thread bestaetigt das neue Fenster nicht (haengt)"
           : still ? "Render-Thread bestaetigt den Surface-Abbau nicht (Treiber blockiert im Surface-Zugriff)"
                   : "Render-Thread bestaetigt den Surface-Abbau nicht (haengt)");
    return false;
}

/** Render-Thread: Surface-Zugriff beginnen, nur wenn die Surface noch zur neuesten Fenster-Generation gehoert. */
bool Renderer::beginAccess() {
    std::lock_guard<std::mutex> l(amu);
    if (winGen.load() != curWinGen) return false;
    inFlight = true;
    return true;
}

void Renderer::endAccess() {
    { std::lock_guard<std::mutex> l(amu); inFlight = false; }
    acv.notify_all();
}

void Renderer::applyWindow(ANativeWindow* w, uint32_t gen) {
    curWinGen = gen;
    if (win == w) {                                // gleiches Fenster (surfaceChanged): zusaetzliche Referenz zurueck
        if (w) ANativeWindow_release(w);
        return;
    }
    destroySurface();
    if (win) ANativeWindow_release(win);
    win = w;
    winFrames.store(0); swapFails = 0;
    if (win && visible) { reqNs.store(nanoTime()); }   // neues Fenster: erstes Bild steht aus (RenderWatch: erstes Bild)
    if (!win || !ctx || failed()) return;
    EGLint fmt = 0;
    eglGetConfigAttrib((EGLDisplay)dpy, (EGLConfig)cfg, EGL_NATIVE_VISUAL_ID, &fmt);
    ANativeWindow_setBuffersGeometry(win, 0, 0, fmt);
    EGLSurface s = eglCreateWindowSurface((EGLDisplay)dpy, (EGLConfig)cfg, (EGLNativeWindowType)win, nullptr);
    if (s == EGL_NO_SURFACE) { fail(fmtStr("eglCreateWindowSurface 0x%x", eglGetError())); return; }
    surf = s;
    if (!eglMakeCurrent((EGLDisplay)dpy, s, s, (EGLContext)ctx)) fail(fmtStr("eglMakeCurrent (Fenster) 0x%x", eglGetError()));
    messbar_();
}

void Renderer::destroySurface() {
    if (g) g->shownValid = false;                   // v2.15: neues/kein Fenster -> naechstes Bild immer zeichnen
    if (!surf) return;
    EGLSurface ps = pbuf ? (EGLSurface)pbuf : EGL_NO_SURFACE;
    eglMakeCurrent((EGLDisplay)dpy, ps, ps, (EGLContext)ctx);
    eglDestroySurface((EGLDisplay)dpy, (EGLSurface)surf);
    surf = nullptr;
}

void Renderer::setVisible(bool v) {
    visibleMirror.store(v);
    // v2.6.2: unsichtbar gibt es keine ausstehende Aktualisierung; sichtbar fordert ein Bild an (alte Vermerke verfallen)
    reqNs.store(v ? nanoTime() : 0);
    post([this, v](Painter& p) {
        visible = v;
        welt3d::pause(!v); // 3D-Fahrt (2.21)
        if (!v) welt3d_app::verborgen(); // 3D-Fahrt (2.21): App im Hintergrund -> Speicher der Welt frei
        if (!v) { messung::variante(-1, false); messung::zustand(false, false); }
        if (!v) { p.release(false); p.clearFade(); p.hidden(); }
        else lastDrawStartNs = 0;
        if (g) g->shownValid = false;               // v2.15: nach dem Wiederanzeigen nie ein Bild auslassen
    });
}

void Renderer::touch(int action, float x, float y) {
    // v2.11 (Gegencheck 12): nur bei DOWN, UP und tatsaechlicher Zustandsaenderung (Schieber bewegt, Druck verlassen)
    // ein Bild anfordern – ein ruhig gehaltener Finger (MOVE ohne Aenderung) zeichnet nicht mehr bei jedem Ereignis.
    post([action, x, y](Painter& p) {
        float lx = p.toLogicalX(x), ly = p.toLogicalY(y);
        bool changed = true;
        switch (action) {
            case 0: p.down(lx, ly); break;                                              // DOWN
            case 2:                                                                     // MOVE
                if (p.drag(lx, ly)) break;
                if (p.pressed >= 0 && p.hitIndex(lx, ly) != p.pressed) p.release(false);
                else changed = false;
                break;
            case 1: p.release(p.pressed >= 0 && p.hitIndex(lx, ly) == p.pressed); break;   // UP
            default: p.release(false);                                                  // CANCEL
        }
        if (changed) Renderer::get().requestFrame();
    }, false);
}

void Renderer::touch2(int action, float x0, float y0, float x1, float y1) {
    post([action, x0, y0, x1, y1](Painter& p) {
        p.touch2(action, p.toLogicalX(x0), p.toLogicalY(y0), p.toLogicalX(x1), p.toLogicalY(y1));
        Renderer::get().requestFrame();
    }, false);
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
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, nullptr, nullptr)) { initWhy = fmtStr("eglInitialize 0x%x", eglGetError()); return false; }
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
    if (n < 1) { initWhy = "keine EGL-Konfiguration"; return false; }
    cfg = c;
    EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, ca);
    if (x == EGL_NO_CONTEXT) { initWhy = fmtStr("eglCreateContext 0x%x", eglGetError()); return false; }
    ctx = x;
    EGLint pa[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    pbuf = eglCreatePbufferSurface(d, c, pa);
    if (pbuf == EGL_NO_SURFACE) pbuf = nullptr;            // ohne pbuffer: oberflaechenloser Kontext (KHR_surfaceless_context)
    EGLSurface ps = pbuf ? (EGLSurface)pbuf : EGL_NO_SURFACE;
    if (!eglMakeCurrent(d, ps, ps, x)) { initWhy = fmtStr("eglMakeCurrent 0x%x", eglGetError()); return false; }
    if (!eglSwapInterval(d, 1)) KLOGW("eglSwapInterval 0x%x (unkritisch)", eglGetError());
    const char* rn = (const char*)glGetString(GL_RENDERER); const char* vn = (const char*)glGetString(GL_VERSION);
    if (!rn || !vn) { initWhy = "glGetString leer (kein GL-Kontext)"; return false; }
    glNameLocal = std::string(rn) + " · " + vn;
    KLOGI("GL %s, Fenster-MSAA %d", glNameLocal.c_str(), msaa);
    return true;
}

void Renderer::run(std::string fontDir) {
    if (onThreadStart) onThreadStart();        // JVM-Anbindung vor der Bereichszuordnung
    crashBindThread(DOM_RENDER);
    ALooper* looper = ALooper_prepare(0);
    ALooper_addFd(looper, evfd, 1, ALOOPER_EVENT_INPUT, &Renderer::onFd, this);
    choreo = AChoreographer_getInstance();
    sched.post = [this](long delayMs, uint32_t gen) {
        void* tag = (void*)(uintptr_t)gen;      // Generation als Rueckruf-Kennung (Renderer ist ein Singleton)
        if (delayMs <= 0) AChoreographer_postFrameCallback((AChoreographer*)choreo, &Renderer::onFrame, tag);
        else AChoreographer_postFrameCallbackDelayed((AChoreographer*)choreo, &Renderer::onFrame, tag, delayMs);
    };
    // Astra-Blocker 1: jeder EGL-/GL-Fehler der Initialisierung fuehrt zu RS_FAILED (nicht nur ins Log)
    bool ok = initEgl();
    std::string why = ok ? "" : "EGL: " + initWhy;
    g = new Gfx();
    if (ok && !g->init()) { ok = false; why = "GL-Initialisierung (Shader/Puffer/Atlas) fehlgeschlagen"; }
    if (!choreo && ok) { ok = false; why = "kein AChoreographer"; }
    { std::lock_guard<std::mutex> l(smu); st.msaa = msaa; st.gl = glNameLocal; }
    fonts = new Fonts();
    fonts->loadSystem(fontDir.c_str());
    painter = new Painter(*g, *fonts);
    painter->interactive = true;
    painter->sink = [this](int c, int a, const std::string& s) { if (sink) sink(c, a, s); };
    if (ok) {
        { std::lock_guard<std::mutex> l(hmu); if (stateA.load() == RS_PENDING) stateA.store(RS_READY); }
        hcv.notify_all();
    } else fail(why);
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
    if (taskRedraw) {                               // Aufgabe mit tatsaechlicher Aenderung (requestFrame)
        taskRedraw = false; redraw = true;
        if (visible) stamp();
    }
    if (redraw) { sched.want(now); forcePresent = true; }   // v2.15: Bedienung/Aufgabe -> dieses Bild immer praesentieren
    if (dataDirty.exchange(false)) {
        // Astra-Fix 1 (nativ): Messwerte ziehen das naechste Bild hoechstens bis zum 4. Displaytakt nach dem
        // letzten Bild vor – nie schneller als der adaptive Takt, aber ohne lange Wartezeit im Stillstand.
        sched.want(std::max(now, lastFrameNs + 4 * VSYNC_NS - VSYNC_NS / 2));
    }
    arm();
}

/** Darf gezeichnet werden? Sichtbar, Surface der neuesten Fenster-Generation, Renderer gesund. */
void Renderer::arm() {
    bool active = visible && surf && choreo && !failed() && winGen.load() == curWinGen;
    sched.arm(nanoTime(), active);
}

/** Zeit des Choreographers in ns. Auf 32-Bit-Geraeten ist long zu kurz dafuer: aus dem Alter wiederhergestellt. */
static int64_t rueckrufZeit(long t, int64_t jetzt) {
    if (sizeof(long) >= 8) return (int64_t)t;
    return jetzt - (int64_t)(int32_t)((uint32_t)jetzt - (uint32_t)t);
}

void Renderer::onFrame(long zeit, void* data) {
    Renderer& r = get();
    // Astra-Blocker 2: ueberholte (veraltete) Rueckrufe verwerfen
    if (!r.sched.onCallback((uint32_t)(uintptr_t)data)) return;
    int64_t now = nanoTime();
    r.rueckrufNs = rueckrufZeit(zeit, now);
    if (r.visible && r.surf && !r.failed() && r.winGen.load() == r.curWinGen && r.sched.ready(now)) r.frame();
    r.arm();
}

/** EGL_CONTEXT_LOST: Kontext, GL-Objekte und Fenster-Surface neu anlegen. false = nicht wiederherstellbar. */
bool Renderer::recoverContext() {
    welt3d::gl_verloren(); // 3D-Fahrt (2.21), before a replacement context exists
    painter->dropGl(); if (offPainter) offPainter->dropGl();
    g->destroy();
    destroySurface();
    eglDestroyContext((EGLDisplay)dpy, (EGLContext)ctx);
    EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext x = eglCreateContext((EGLDisplay)dpy, (EGLConfig)cfg, EGL_NO_CONTEXT, ca);
    ctx = x == EGL_NO_CONTEXT ? nullptr : x;
    if (!ctx) { fail(fmtStr("Kontextverlust: eglCreateContext 0x%x", eglGetError())); return false; }
    EGLSurface ps = pbuf ? (EGLSurface)pbuf : EGL_NO_SURFACE;
    if (!eglMakeCurrent((EGLDisplay)dpy, ps, ps, (EGLContext)ctx)) { fail(fmtStr("Kontextverlust: eglMakeCurrent 0x%x", eglGetError())); return false; }
    if (!g->init()) { fail("Kontextverlust: GL-Initialisierung fehlgeschlagen"); return false; }
    if (win && !stale()) {                          // Fenster im Abbau: keine neue Surface mehr darauf
        EGLSurface s = eglCreateWindowSurface((EGLDisplay)dpy, (EGLConfig)cfg, (EGLNativeWindowType)win, nullptr);
        if (s == EGL_NO_SURFACE) { fail(fmtStr("Kontextverlust: eglCreateWindowSurface 0x%x", eglGetError())); return false; }
        surf = s; messbar_();
    }
    winFrames.store(0);
    return true;
}

// ------------------------------------------------------------------ 2.22.5 Bildtakt (bildtakt.h)
/** T-4: Kann dieses Fenster sagen, wann ein Bild auf dem Display stand? (Android 8+, sonst bleibt der feste Vorhalt) */
void Renderer::messbar_() {
    messbar = false; messbild = Messbild();
    const char* e = surf ? eglQueryString((EGLDisplay)dpy, EGL_EXTENSIONS) : nullptr;
    if (!e || !strstr(e, "EGL_ANDROID_get_frame_timestamps")) return;
    fNaechsteId = (void*)eglGetProcAddress("eglGetNextFrameIdANDROID"); fZeiten = (void*)eglGetProcAddress("eglGetFrameTimestampsANDROID");
    messbar = fNaechsteId && fZeiten && eglSurfaceAttrib((EGLDisplay)dpy, (EGLSurface)surf, EGL_TIMESTAMPS_ANDROID, EGL_TRUE);
    if (!messbar) (void)eglGetError();
}
/** Zweimal je Sekunde ein Bild verfolgen: Kennung vor dem Tausch merken, Zeit einige Bilder spaeter abholen. */
void Renderer::messeVor() {
    if (!messbar || messbild.id || !dicht || takt.takt() < messAb) return;
    EGLuint64KHR id = 0;
    if (((PFNEGLGETNEXTFRAMEIDANDROIDPROC)fNaechsteId)((EGLDisplay)dpy, (EGLSurface)surf, &id)) messbild = {(uint64_t)id, takt.takt(), 0}; else { messbar = false; (void)eglGetError(); }
    messAb = takt.takt() + 500000000LL;
}
void Renderer::messeNach() {
    if (!messbar || !messbild.id || ++messbild.seit < 6) return;
    const EGLint was = EGL_DISPLAY_PRESENT_TIME_ANDROID; EGLnsecsANDROID wann = EGL_TIMESTAMP_INVALID_ANDROID;
    if (((PFNEGLGETFRAMETIMESTAMPSANDROIDPROC)fZeiten)((EGLDisplay)dpy, (EGLSurface)surf, messbild.id, 1, &was, &wann)) { if (wann > 0) takt.gezeigt(messbild.takt, wann); } else (void)eglGetError();
    messbild = Messbild();
}
/** Termin des naechsten Bilds: laufende Bewegung auf dem Raster des Displays, alles andere wie bisher. */
int64_t Renderer::termin(int64_t t0, int64_t t1, int64_t next) {
    dicht = FrameScheduler::jeder(next);
    return dicht ? takt.naechstes(t1, takt.teiler()) : FrameScheduler::naechstes(t0, t1, next);
}

void Renderer::frame() {
    int64_t t0 = nanoTime();
    takt.temperatur(messung::temperatur());
    bildzeit() = {takt.beginne(rueckrufNs, t0, dicht && takt.teiler() == 1), takt.vorhalt(), takt.teiler()};
    messung::takt((float)takt.hz(), takt.teiler(), takt.gemessen() ? (float)(takt.vorhalt() * 1000) : -1);
    struct Zeitende { ~Zeitende() { bildzeit().takt = 0; } } zeitende;
    // v2.6.2 (Blocker A): ganzes Bild als Surface-Zugriff klammern; ohne gueltige Generation kein Zugriff mehr
    if (!beginAccess()) return;
    int64_t planned = sched.take();
    // v2.6.2 (Blocker B): Anforderungen bis jetzt erfuellt dieses Bild; laufendes Bild selbst ist sichtbar (frameNs)
    int64_t req = reqNs.load();
    while (req && req <= t0 && !reqNs.compare_exchange_weak(req, 0)) {}
    if (req > t0) req = 0;
    frameNs.store(t0);
    bool presented = false;
    struct Done {
        Renderer* r; int64_t req; bool& presented;
        ~Done() {
            r->frameNs.store(0);
            if (!presented && req) {                   // nicht praesentiert: Anforderung bleibt ausstehend (aelteste gewinnt)
                int64_t cur = r->reqNs.load();
                while ((cur == 0 || cur > req) && !r->reqNs.compare_exchange_weak(cur, req)) {}
            }
            r->endAccess();
        }
    } done{this, req, presented};
    EGLint w = 0, h = 0;
    if (!eglQuerySurface((EGLDisplay)dpy, (EGLSurface)surf, EGL_WIDTH, &w)) { fail(fmtStr("eglQuerySurface 0x%x", eglGetError())); return; }
    if (stale()) return;                            // Abbau angefordert, waehrend der Treiber blockierte
    if (!eglQuerySurface((EGLDisplay)dpy, (EGLSurface)surf, EGL_HEIGHT, &h)) { fail(fmtStr("eglQuerySurface 0x%x", eglGetError())); return; }
    if (stale()) return;
    if (w <= 0 || h <= 0) { sched.want(t0 + 100 * 1000000LL); return; }   // Fenster ohne Groesse: spaeter erneut
    if (!eglMakeCurrent((EGLDisplay)dpy, (EGLSurface)surf, (EGLSurface)surf, (EGLContext)ctx)) {
        fail(fmtStr("eglMakeCurrent 0x%x", eglGetError()));
        return;
    }
    if (stale()) return;
    int64_t next;
    int64_t d0 = nanoTime();
    bool skipped = false; uint64_t fhash = 0;
    if (w != shownW || h != shownH) { g->shownValid = false; shownW = w; shownH = h; }
    {
        Canvas c(*g, w, h, nullptr);
        // v2.15 (Strom): bitgleiches Bild aus Daten-/Animationstakt -> keine GPU-Arbeit, kein Swap. Bilder nach Bedienung
        // oder Aufgaben (Tipp, Seite, Einstellung) werden immer praesentiert – selten, und die Antwort bleibt sichtbar frisch.
        c.skippable = !forcePresent;
        forcePresent = false;
        // 3D-Fahrt (2.21): page visibility; 2.22.5: in Fahrt ein Weltbild je Displaytakt, beim Laden im Stand 30 je Sekunde.
        welt3d::pause(painter->mode != Painter::HOME);
        if (painter->mode != Painter::HOME) { messung::variante(-1, false); messung::zustand(false, false); }
        next = painter->draw(c, w, h, true, painter->host.sysTop);
        if (welt3d::bewegt()) { const int64_t w = welt3d::faehrt() ? FrameScheduler::JEDER_MS : 33; next = next <= 0 ? w : std::min<int64_t>(next, w); }
        skipped = c.skipped; fhash = c.frameHash;
    }
    float drawMs = (nanoTime() - d0) / 1e6f;        // v2.7: Zeichenzeit ohne Swap (Flow-Waechter)
    // v2.6.2: unvollstaendige Ebenen-FBOs (Gfx::makeTarget) sind ein GL-Fehler, nicht nur ein Protokolleintrag
    if (!g->fboError.empty()) { std::string e = g->fboError; g->fboError.clear(); fail("FBO unvollstaendig: " + e); return; }
    if (skipped) {
        // Das Display zeigt genau dieses Bild bereits: Anforderung gilt als erfuellt, Takt wie nach einem Bild
        presented = true;
        int64_t t1 = nanoTime();
        modeMirror.store(painter->mode);
        lastFrameNs = t1; lastDrawStartNs = 0;
        { std::lock_guard<std::mutex> l(smu); st.skipped++; }
        sched.want(termin(t0, t1, next));
        return;
    }
    if (winFrames.load() == 0) {                  // erstes Bild auf diesem Fenster: GL-Fehler sind fatal
        GLenum e = glGetError();
        if (e != GL_NO_ERROR) { fail(fmtStr("GL-Fehler 0x%x im ersten Bild", e)); return; }
    }
    if (stale()) return;                            // unmittelbar vor dem Swap: Surface noch gueltig?
    messeVor();
    int64_t s0 = nanoTime();
    if (eglSwapBuffers((EGLDisplay)dpy, (EGLSurface)surf)) {
        swapFails = 0;
        winFrames.fetch_add(1);
        presented = true;
        g->shownHash = fhash; g->shownValid = fhash != 0;   // v2.15: Vergleichsbasis fuer das naechste Bild
        painter->frameCost(drawMs);
        messung::bild(nanoTime(), drawMs); // 3D-Fahrt (2.21), successful presentation only
        messeNach();
        flowGovernor().swap((nanoTime() - s0) / 1e6f);   // v2.11: Bufferwechsel getrennt von der Zeichenzeit (nur Statistik)
    } else {
        EGLint e = eglGetError();
        KLOGW("eglSwapBuffers 0x%x", e);
        g->shownValid = false;
        if (e == EGL_CONTEXT_LOST) {
            if (!recoverContext()) return;
            next = 0;
        } else if (winFrames.load() == 0 || ++swapFails >= 3) {
            // erstes Bild nicht praesentierbar oder dauerhaft gestoert: Canvas-Rueckfall statt schwarzem Bild
            fail(fmtStr("eglSwapBuffers 0x%x", e));
            return;
        }
    }
    int64_t t1 = nanoTime();
    modeMirror.store(painter->mode);
    // Astra-Fix 3 (nativ): jedes Intervall messen; verpasst = mehr als einen halben Displaytakt nach dem
    // Displaytakt, auf dem das Bild geplant war (Planung + 1 Takt Raster).
    bool missed = planned != INT64_MAX && t0 > planned + VSYNC_NS + VSYNC_NS / 2;
    stat(t1 - t0, lastDrawStartNs ? t0 - lastDrawStartNs : -1, missed);
    lastDrawStartNs = t0; lastFrameNs = t1;
    sched.want(termin(t0, t1, next));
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
    st.hz = (float)takt.hz(); st.verzugMs = (float)(takt.vorhalt() * 1000); st.verzugGemessen = takt.gemessen(); st.teiler = takt.teiler(); st.halbe = takt.halbe();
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
            g->fboError.clear();
            TexRef tex = g->makeTarget(w, h, std::min(4, g->maxSamples));
            for (int i = 0; tex && i < Painter::THUMB_PASSES; i++) {
                Canvas c(*g, w, h, tex.get());
                int64_t n = p.draw(c, w, h, false, 0);
                if (mode != Painter::DESIGNS || n != 0) break;
            }
            // v2.6.2: unvollstaendiges Ziel oder Ebenen-FBO -> kein (falsches) Bild, Fehler an den Aufrufer
            if (!tex || !g->fboError.empty()) {
                KLOGW("Offscreen %dx%d verworfen: FBO unvollstaendig (%s)", w, h, g->fboError.c_str());
                g->fboError.clear();
                pr->set_value(std::move(out));
                return;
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
