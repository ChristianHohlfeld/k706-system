// Host-Testhaken (nur Tests, nie im APK): Fehlerinjektion fuer EGL/Choreographer und Buchfuehrung ueber
// Fenster-Referenzen und Zugriffe auf bereits zerstoerte Fenster (v2.6.1, Astra-Blocker 1 und 3).
#pragma once
#include <atomic>
#include <cstdint>

namespace hosttest {
struct Faults {
    std::atomic<int> ctxFail{0};        // eglCreateContext liefert EGL_NO_CONTEXT
    std::atomic<int> ctxDelayMs{0};     // eglCreateContext haengt so lange
    std::atomic<int> swapFail{0};       // eglSwapBuffers scheitert (EGL_BAD_ALLOC)
    std::atomic<int> swapDelayMs{0};    // eglSwapBuffers dauert so lange
    std::atomic<int> swapDelayOnce{0};  // nur der naechste Swap dauert swapDelayOnce ms
    std::atomic<int> noVsync{0};        // Choreographer liefert keine Rueckrufe
    std::atomic<int> inSwap{0};         // Render-Thread steckt gerade in eglSwapBuffers (2 = in eglQuerySurface)
    // v2.6.2 (Astra-Full-Review)
    std::atomic<int> queryHangOnce{0};  // naechste Abfrage EGL_HEIGHT: echte Abfrage, dann so lange blockiert (inSwap = 2)
    std::atomic<int> fboFailNth{0};     // der n-te naechste glCheckFramebufferStatus meldet unvollstaendig
    std::atomic<int> kachelGpu{0};      // 2.22.7: 1 = drei Bildpuffer, gleiche Kacheln wie im vorigen Bild werden ausgelassen
    std::atomic<int> fboChecks{0};      // Zahl der glCheckFramebufferStatus-Aufrufe
};
Faults& faults();
/** Neues Fenster (wird beim naechsten ANativeWindow_fromSurface geliefert). */
void newWindow(int w, int h);
/** Android-Seite: Surface des aktuellen Fensters ist jetzt zerstoert (nach surfaceDestroyed). */
void destroyWindow();
/** Zugriffe (MakeCurrent/Query/Swap) auf Surfaces bereits zerstoerter Fenster. */
int64_t violations();
/** Offene ANativeWindow-Referenzen ueber alle Fenster. */
int64_t openRefs();
int64_t swaps();
/** 2.22.7 (kachelGpu): Bilder und Bilder mit altem oder schwarzem Inhalt auf dem nachgestellten Display. */
int64_t kachelBilder(); int64_t kachelFalsch();
}
