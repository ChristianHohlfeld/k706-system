// Render-Thread (Android): EGL/GLES 3 auf dem SurfaceView-Fenster, Bildtakt ueber AChoreographer.
// Gezeichnet wird nur bei Bedarf: Painter liefert die Verzoegerung bis zum naechsten noetigen Bild (FramePacer),
// neue Messwerte melden sich ueber dataChanged() an (hoechstens bis zum 4. Displaytakt vorgezogen, Astra-Fix 1).
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "painter.h"
#include "sched.h"

struct ANativeWindow;

namespace k706 {

struct FrameStats {
    float workP50 = -1, workP95 = -1, workP99 = -1, workMax = -1, gapP50 = -1, gapP95 = -1, missedPct = -1, fps = -1;
    int64_t frames = 0, missed = 0, timed = 0;
    int msaa = 0; std::string gl;
};

/** Zustand des GL-Renderers fuer den Rueckfall-Waechter der Java-Huelle (Astra-Blocker 1). */
enum RenderState { RS_FAILED = -1, RS_PENDING = 0, RS_READY = 1 };
struct RenderHealth {
    int state = RS_PENDING;
    int64_t winFrames = 0;     // erfolgreich praesentierte Bilder auf dem aktuellen Fenster
    std::string why;
};

class Renderer {
  public:
    static Renderer& get();
    void start(const std::string& fontDir);
    /**
     * Fenster setzen (nullptr = weg), synchron (Astra-Blocker 3): sofort danach zeichnet der Render-Thread nicht
     * mehr auf das alte Fenster; true erst, wenn er die EGL-Surface zerstoert und das Fenster freigegeben hat.
     * false = keine Bestaetigung in timeoutMs (Render-Thread haengt) -> Zustand RS_FAILED, die Huelle faellt zurueck.
     */
    bool setWindow(ANativeWindow* w, int timeoutMs = 2000);
    void setVisible(bool v);
    /** Wartet hoechstens timeoutMs auf das Ende der GL-Initialisierung; Rueckgabe RenderState. */
    int waitInit(int timeoutMs);
    RenderHealth health();
    uint64_t wakeCount() const { return wakes.load(); }
    int scratchAllocs() const;
    void touch(int action, float x, float y);
    /** Aufgabe im Render-Thread (Prefs, HostInfo, Schriften ...). */
    void post(std::function<void(Painter&)> fn, bool redraw = true);
    /** Neue Messwerte: Bild spaetestens im 4. Displaytakt (nie schneller als der adaptive Takt). */
    void dataChanged();
    bool back();
    void goHome();
    int mode() const { return modeMirror.load(); }
    /** Offscreen (Http /dash.png): RGBA-Zeilen von oben; leer bei Fehler/Zeitueberschreitung. */
    std::vector<uint8_t> offscreen(int w, int h, int theme, int mode, int limit, int timeoutMs);
    FrameStats stats();
    CommandSink sink;
    std::function<void()> onThreadStart;     // JNI: Thread an die VM haengen
  private:
    Renderer() {}
    void run(std::string fontDir);
    bool initEgl();
    void destroySurface();
    void drain();
    void arm();
    void wake();
    void fail(const std::string& why);
    bool failed() const { return stateA.load() == RS_FAILED; }
    void applyWindow(ANativeWindow* w, uint32_t gen);
    bool recoverContext();
    static int onFd(int fd, int events, void* data);
    static void onFrame(long frameTimeNanos, void* data);
    void frame();
    void stat(int64_t work, int64_t gap, bool missedFrame);
    std::thread th;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::function<void(Painter&)>> q;
    int evfd = -1;
    std::atomic<bool> started{false}, dataDirty{false};
    std::atomic<bool> visibleMirror{false};   // Aufrufer-Thread: unsichtbar -> Messwerte wecken den Thread nicht
    std::atomic<int> modeMirror{0};
    std::atomic<uint64_t> wakes{0};
    bool redrawReq = false;
    // Zustand fuer den Rueckfall-Waechter
    std::mutex hmu;
    std::condition_variable hcv;
    std::atomic<int> stateA{RS_PENDING};
    std::string failWhy;
    std::atomic<int64_t> winFrames{0};
    // Fenster-Generation: jeder setWindow-Aufruf zaehlt sofort hoch; der Render-Thread zeichnet nur, solange
    // seine Surface zur neuesten Generation gehoert (kein Bild mehr, sobald der Abbau angefordert ist)
    std::atomic<uint32_t> winGen{0};
    std::atomic<bool> hung{false};
    // Render-Thread-Zustand
    uint32_t curWinGen = 0;
    void* dpy = nullptr; void* ctx = nullptr; void* cfg = nullptr; void* surf = nullptr; void* pbuf = nullptr;
    ANativeWindow* win = nullptr;
    bool visible = false;
    int msaa = 0, swapFails = 0;
    Gfx* g = nullptr; Fonts* fonts = nullptr; Painter* painter = nullptr; Painter* offPainter = nullptr;
    void* choreo = nullptr;
    FrameScheduler sched;
    int64_t lastFrameNs = 0, lastDrawStartNs = 0;
    std::string initWhy, glNameLocal;
    // Statistik
    std::mutex smu;
    int64_t workNs[600] = {}, gapNs[600] = {}; int workIdx = 0, workCnt = 0, gapIdx = 0, gapCnt = 0;
    int64_t fpsT0 = 0; int fpsN = 0;
    FrameStats st;      // inkl. msaa und gl: nur unter smu (kein Datenrennen mit stats())
};

}  // namespace k706
