// Absturzschutz (v2.6): signalsichere Markierung nativer Abstuerze je Bereich. Die Java-Huelle (NativeGate)
// liest die Markierung beim naechsten Start und schaltet den betroffenen Bereich auf den Java-Rueckfall.
#pragma once
#include <cstdint>

namespace k706 {
enum Domain { DOM_NONE = 0, DOM_RENDER = 1, DOM_DATA = 2, DOM_FFT = 3 };
/** Einmalig: Pfad der Markierungsdatei setzen und Handler installieren (ueber libsigchain hinter ART). */
void crashInstall(const char* markerPath);
/** Bereich des aufrufenden Threads (RAII). */
struct DomainScope {
    explicit DomainScope(int d);
    ~DomainScope();
    int prev;
};
/** Eigenen Thread dauerhaft einem Bereich zuordnen (z. B. Render-Thread) inkl. Ausweich-Signalstapel. */
void crashBindThread(int domain);
/** Nur fuer Tests: Markierung so schreiben, wie es der Handler taete. */
void crashWriteMarker(int domain, int sig);
}
