// v2.7 "Meine Garage": einmalige Meilensteine der Cockpit-Einrichtung und ihre kosmetischen Freischaltungen.
// Unabhaengig vom Zeichnen (reine Funktionen). Bewertet wird nie das Fahren: keine Punkte fuer Tempo, Drehmoment,
// Beschleunigung, Strecke oder Serien – nur Einrichtung und Entdecken. Alle Designs/Funktionen bleiben frei.
#pragma once
#include <cstdint>
#include <string>

namespace k706 {

enum {
    MS_TARGETS = 1,      // alle drei Startkacheln belegt          -> Tipp-Welle "Ring"      (COS_RING)
    MS_DAYNIGHT = 2,     // Tag- und Nachtdesign uebernommen         -> Lichtlauf "Doppelt"    (COS_SWEEP2)
    MS_COLOR = 4,        // eigene Akzentfarbe gespeichert           -> Spur "Zweiton"         (COS_TWOTONE)
    MS_DIAG = 8,         // Diagnose geoeffnet ("unter die Haube")   -> Funken "Komet"         (COS_COMET)
    MS_LOGBOOK = 16,     // v2.8: erste Fahrt im privaten Fahrtenbuch -> Lichtlauf "Zielflagge" (COS_FLAG; Java: Garage.java)
    MS_NIGHT = 32,       // v2.8: Display folgte dem Kombi-Dimmer     -> Impuls "Nachtglut"     (COS_GLOW; Java: Garage.java)
    MS_ALL = 63, MS_COUNT = 6,
};

struct ProgressInput {
    int targetsSet = 0;          // belegte Startkacheln (0..3)
    bool designsApplied = false; // in diesem Bild "Uebernehmen" in den Cockpit-Designs
    bool customColor = false;    // Akzent = eigene Farbe
    bool diagOpen = false;       // Diagnose sichtbar
};

/** Neuer Stand: bisherige Bits bleiben (jeder Meilenstein zaehlt genau einmal). */
uint32_t progressUpdate(uint32_t have, const ProgressInput& in);
int progressCount(uint32_t have);
/** Wirksame kosmetische Bits: freigeschaltet, in der Garage gesehen und nicht abgewaehlt. */
int progressCosmetics(uint32_t have, uint32_t seen, uint32_t off);
/** Ungesehene Freischaltungen (Markierung am Garagen-Zugang). */
inline uint32_t progressUnseen(uint32_t have, uint32_t seen) { return have & ~seen & MS_ALL; }

struct MilestoneInfo { int bit; const char* title; const char* how; };   // v2.19 (9.1): keine Belohnungstexte mehr
extern const MilestoneInfo MILESTONES[MS_COUNT];

/**
 * Garage interaktiv nur im bestaetigten Stand: CAN-Geschwindigkeit 0 seit mindestens 3 s. GPS entscheidet nie.
 * v2.11 (Befund 08): gemessen an Empfangszeiten (CarData::standSince = erste Probe einer lueckenlosen Folge echter
 * Nullwerte, lastSample = juengste 41/02-Probe), nicht an der Zeichenzeit. Gesperrt bei Elektronik aus (Platzhalter),
 * fehlender Probe (aelter als gapMs), Sitzungswechsel, nach dem Verbergen (reset) und bei Bewegung. Kein Freigabe-
 * signal fuer irgendetwas ausser der Garagen-Bedienung (keine Installations- oder Sicherheitsfreigabe).
 */
struct StandstillGate {
    static const int64_t HOLD_MS = 3000;
    int64_t since = 0;           // gesehener Beginn der Folge (0 = keiner)
    int session = -1;
    bool update(int64_t standSince, int64_t lastSample, bool kombiOff, int sess, int64_t now, int64_t gapMs);
    void reset() { since = 0; session = -1; }
};

}  // namespace k706
