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
#include "bildtakt.h"

struct ANativeWindow;

namespace k706 {

struct FrameStats {
    float workP50 = -1, workP95 = -1, workP99 = -1, workMax = -1, gapP50 = -1, gapP95 = -1, missedPct = -1, fps = -1;
    int64_t frames = 0, missed = 0, timed = 0;
    int64_t skipped = 0;       // v2.15: bitgleiche Bilder ohne GPU-Arbeit und Swap (Strom)
    int msaa = 0; std::string gl;
    float hz = 0, verzugMs = 0; bool verzugGemessen = false; int teiler = 1; int64_t halbe = 0;   // 2.22.5 Bildtakt (bildtakt.h)
};

/** Zustand des GL-Renderers fuer den Rueckfall-Waechter der Java-Huelle (Astra-Blocker 1). */
enum RenderState { RS_FAILED = -1, RS_PENDING = 0, RS_READY = 1 };
struct RenderHealth {
    int state = RS_PENDING;
    int64_t winFrames = 0;     // erfolgreich praesentierte Bilder auf dem aktuellen Fenster
    int64_t stallMs = 0;       // v2.6.2: Alter der aeltesten ausstehenden Aktualisierung bzw. des laufenden Bildes (0 = keine)
    std::string why;
};

class Renderer {
  public:
    static Renderer& get();
    void start(const std::string& fontDir);
    /**
     * Fenster setzen (nullptr = weg), synchron (Astra-Blocker 3, v2.6.2 Blocker A): ab dem Aufruf beginnt der
     * Render-Thread keinen Zugriff auf die alte Surface mehr (Fenster-Generation, geprueft unter amu vor jedem Bild,
     * nach jedem blockierenden EGL-Aufruf und unmittelbar vor dem Swap). true erst, wenn er die EGL-Surface
     * zerstoert und das Fenster freigegeben hat. Laeuft nach timeoutMs noch ein Surface-Zugriff (Treiber blockiert
     * in Query/MakeCurrent/Zeichnen/Swap), wird auf dessen tatsaechliches Ende gewartet, hoechstens HARD_WAIT_MS.
     * false = keine Bestaetigung (Render-Thread haengt) -> Zustand RS_FAILED, die Huelle faellt zurueck.
     */
    bool setWindow(ANativeWindow* w, int timeoutMs = 2000);
    /** Obergrenze fuer das Warten auf einen laufenden Surface-Zugriff (UI-Thread, unter der 5-s-ANR-Grenze). */
    static const int HARD_WAIT_MS = 4000;
    void setVisible(bool v);
    /** Wartet hoechstens timeoutMs auf das Ende der GL-Initialisierung; Rueckgabe RenderState. */
    int waitInit(int timeoutMs);
    RenderHealth health();
    uint64_t wakeCount() const { return wakes.load(); }
    int scratchAllocs() const;
    void touch(int action, float x, float y);
    /** 2.21: zwei Kontakte (4 = zweiter Finger, 5 = Bewegung, 6 = ein Finger hebt ab, 7 = Abbruch). */
    void touch2(int action, float x0, float y0, float x1, float y1);
    /** Aufgabe im Render-Thread (Prefs, HostInfo, Schriften ...). */
    void post(std::function<void(Painter&)> fn, bool redraw = true);
    /** Nur im Render-Thread (aus einer post-Aufgabe): Aufgabe hat sichtbaren Zustand geaendert -> Bild anfordern. */
    void requestFrame() { taskRedraw = true; }
    /** Nur Host-Tests (Render-Thread): gemeinsamer GL-Zustand. */
    Gfx* gfx() { return g; }
    /** Neue Messwerte: Bild spaetestens im 4. Displaytakt (nie schneller als der adaptive Takt). */
    void dataChanged();
    bool back();
    void goHome();
    int mode() const { return modeMirror.load(); }
    bool shown() const { return visibleMirror.load(); }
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
    bool beginAccess();
    void endAccess();
    bool stale() const { return winGen.load() != curWinGen; }
    void stamp();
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
    bool taskRedraw = false;                  // Render-Thread: requestFrame() aus einer Aufgabe
    bool forcePresent = false;                // v2.15: naechstes Bild nicht auslassen (Bedienung/Aufgabe)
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
    // v2.6.2 (Blocker A): Surface-Zugriff des Render-Threads. winGen wird unter amu erhoeht; beginAccess() prueft
    // die Generation unter amu und setzt inFlight. setWindow wartet auf ackGen (Abbau erledigt) bzw. das Ende von inFlight.
    std::mutex amu;
    std::condition_variable acv;
    bool inFlight = false;
    uint32_t ackGen = 0;
    // v2.6.2 (Blocker B): aelteste unerfuellte Bildanforderung bei sichtbarem Cockpit und Beginn des laufenden Bildes
    // (Monotonzeit ns, 0 = keine) – vom UI-Thread lesbar, auch wenn der Render-Thread im Treiber haengt.
    std::atomic<int64_t> reqNs{0}, frameNs{0};
    // Render-Thread-Zustand
    uint32_t curWinGen = 0;
    void* dpy = nullptr; void* ctx = nullptr; void* cfg = nullptr; void* surf = nullptr; void* pbuf = nullptr;
    ANativeWindow* win = nullptr;
    bool visible = false;
    int msaa = 0, swapFails = 0;
    Gfx* g = nullptr; Fonts* fonts = nullptr; Painter* painter = nullptr; Painter* offPainter = nullptr;
    void* choreo = nullptr;
    FrameScheduler sched;
    // 2.22.5 Bildtakt: Zeit des Choreographers fuer das naechste Bild, und ob das vorige Bild es zum naechsten Takt wollte
    Bildtakt takt; int64_t rueckrufNs = 0; bool dicht = false;
    struct Messbild { uint64_t id = 0; int64_t takt = 0, seit = 0; } messbild; bool messbar = false; int64_t messAb = 0;   // T-4
    void* fNaechsteId = nullptr; void* fZeiten = nullptr;
    void messbar_(); void messeVor(); void messeNach();
    int64_t termin(int64_t t0, int64_t t1, int64_t next);
    int64_t lastFrameNs = 0, lastDrawStartNs = 0;
    int shownW = 0, shownH = 0;
    std::string initWhy, glNameLocal;
    // Statistik
    std::mutex smu;
    int64_t workNs[600] = {}, gapNs[600] = {}; int workIdx = 0, workCnt = 0, gapIdx = 0, gapCnt = 0;
    int64_t fpsT0 = 0; int fpsN = 0;
    FrameStats st;      // inkl. msaa und gl: nur unter smu (kein Datenrennen mit stats())
};

}  // namespace k706
