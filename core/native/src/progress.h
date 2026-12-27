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

struct MilestoneInfo { int bit; const char* title; const char* how; const char* reward; };
extern const MilestoneInfo MILESTONES[MS_COUNT];

/**
 * Garage interaktiv nur im bestaetigten Stand: frische CAN-Geschwindigkeit 0 seit mindestens 3 s. Fehlende oder
 * veraltete CAN-Daten geben nichts frei; GPS entscheidet nie. Zustand: Beginn des Stillstands (0 = keiner).
 */
struct StandstillGate {
    static const int64_t HOLD_MS = 3000;
    int64_t since = 0;
    bool update(bool canFresh, float canKmh, int64_t now);
};

}  // namespace k706
