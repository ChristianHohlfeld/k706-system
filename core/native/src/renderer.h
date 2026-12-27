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

struct ANativeWindow;

namespace k706 {

struct FrameStats {
    float workP50 = -1, workP95 = -1, workP99 = -1, workMax = -1, gapP50 = -1, gapP95 = -1, missedPct = -1, fps = -1;
    int64_t frames = 0, missed = 0, timed = 0;
    int msaa = 0; std::string gl;
};

class Renderer {
  public:
    static Renderer& get();
    void start(const std::string& fontDir);
    /** Fenster setzen (nullptr = weg). Kehrt erst zurueck, wenn der Render-Thread das alte Fenster losgelassen hat. */
    void setWindow(ANativeWindow* w);
    void setVisible(bool v);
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
    void want(int64_t atNs);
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
    std::atomic<int> modeMirror{0};
    bool redrawReq = false;
    // Render-Thread-Zustand
    void* dpy = nullptr; void* ctx = nullptr; void* cfg = nullptr; void* surf = nullptr; void* pbuf = nullptr;
    ANativeWindow* win = nullptr;
    bool visible = false;
    int msaa = 0;
    Gfx* g = nullptr; Fonts* fonts = nullptr; Painter* painter = nullptr; Painter* offPainter = nullptr;
    void* choreo = nullptr;
    int pending = 0;
    int64_t dueNs = INT64_MAX, lastFrameNs = 0, lastDrawStartNs = 0;
    // Statistik
    std::mutex smu;
    int64_t workNs[600] = {}, gapNs[600] = {}; int workIdx = 0, workCnt = 0, gapIdx = 0, gapCnt = 0;
    int64_t fpsT0 = 0; int fpsN = 0;
    FrameStats st;
    std::string glName;
};

}  // namespace k706
