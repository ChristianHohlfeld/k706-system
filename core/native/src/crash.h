// Absturzschutz (v2.6): signalsichere Markierung nativer Abstuerze je Bereich. Die Java-Huelle (NativeGate)
// liest die Markierung beim naechsten Start und schaltet den betroffenen Bereich auf den Java-Rueckfall.
#pragma once
#include <csignal>
#include <cstdint>

namespace k706 {
enum Domain { DOM_NONE = 0, DOM_RENDER = 1, DOM_DATA = 2, DOM_FFT = 3 };
/**
 * Einmalig: Pfad der Markierungsdatei setzen und Handler installieren (ueber libsigchain hinter ART).
 * Zeilenformat der Markierung (v2.6.2): "<bereich> <signal> <ms> <versionCode>\n".
 * false = mindestens ein Signal liess sich nicht registrieren (alle bereits gesetzten werden zurueckgenommen);
 * die Huelle nutzt den nativen Kern dann nicht (ohne Absturzschutz kein nativer Betrieb).
 */
bool crashInstall(const char* markerPath, int versionCode = 0);
/** Nur fuer Tests: sigaction-Ersatz (nullptr = echtes sigaction), um Registrierungsfehler nachzustellen. */
void crashSetSigactionForTest(int (*fn)(int, const struct sigaction*, struct sigaction*));
/** Adressbereich des eigenen Codes (libk706) bekannt? Abstuerze unzugeordneter Threads darin -> Bereich "other". */
bool crashCodeRangeKnown();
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
