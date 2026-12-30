#pragma once
#include "brake_probe.h"
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>

namespace k706 {

enum { DS_UNK = -1, DS_OFF = 0, DS_ON = 1 };
enum GearKind { GK_UNKNOWN = 0, GK_STAND = 1, GK_GEAR = 2, GK_COAST = 3, GK_REVERSE = 4 };
enum BrakeKind { BK_NONE = 0, BK_DECEL = 1, BK_PEDAL_ON = 2, BK_PEDAL_OFF = 3 };
enum { RS_MCU28 = 1, RS_CAN24 = 2 };

// FXQ: Zahnzahlen gegen einen plausiblen q5-Anker aus zwei Paaren normiert.
// Kein Beweis der Fahrzeugausstattung. Nur nach dynamischer Bestätigung.
static const float GEAR_MID_DEFAULT[5] = {144.9704f, 80.5861f, 53.3499f, 39.4477f, 31.2500f};

struct DriveCfg {
    int pedal = 0;          // alte Konfiguration, in 2.21 deaktiviert
    int rev = 0;            // deaktiviert, nur MCU 28
    float mid[5] = {GEAR_MID_DEFAULT[0], GEAR_MID_DEFAULT[1], GEAR_MID_DEFAULT[2], GEAR_MID_DEFAULT[3], GEAR_MID_DEFAULT[4]};
    bool midsSet = false;   // eigene Mitten aus k706_gang_mitten
    bool calibrated = false;// ignoriert
};

/** "24:01" bzw. "24:01!" (CAN-Box 0x24, Byte 0, Maske hex, "!" invertiert) -> Bitcode; alles andere -> 0 (aus). */
int driveBitParse(const std::string& s);
/** Fuenf Mitten "147.1,81.9,54.2,40.2,31.6": streng fallend, je 10..300, Abstand so, dass sich die ±7-%-Baender nicht
 *  beruehren. @return true und out gefuellt, sonst false (Vorgabe bleibt). */
bool driveMidsParse(const std::string& s, float out[5]);
/** Einstellungstexte -> Konfiguration (ungueltig -> aus bzw. Vorgabe). */
DriveCfg driveCfgParse(const std::string& pedal, const std::string& rev, const std::string& mids, const std::string& cal);

struct DriveView {
    int gearKind = GK_UNKNOWN;
    int gear = 0;            // 1..5 nur bei GK_GEAR
    bool stable = false;     // nur modellbestaetigte Zahlen, nie ein Gangsensor
    bool held = false;       // in 2.21 immer false
    int candidate = 0;       // Band der letzten Probe (nur Diagnose, nie zeichnen)
    float ratio = NAN;       // U/min je km/h der letzten Probe (nur Diagnose)
    int brake = BK_NONE;
    int pedal = DS_UNK;      // 2.21 immer DS_UNK
    int decel = DS_UNK;      // 2.21 immer DS_UNK
    float accel = NAN;       // 2.21 immer NAN
    int hand = DS_UNK;
    int reverse = DS_UNK;
    int revSrc = 0;          // RS_* frischer Quellen mit Wert 1
    int body24 = -1;         // Rohbyte 0x24 Byte 0 (nur Diagnose/Protokoll)
    int64_t gearAt = 0;      // letzter echter Modellwechsel, 0 bei erster Festlegung
    int64_t pedalAt = 0;     // 2.21 immer 0
    /** Sichtbarer Schluessel: nur angezeigte Zustaende (Alter, Kandidat, Verhaeltnis duerfen nichts ausloesen). */
    uint32_t key() const;
    bool inferred = false;
    int shiftFrom = 0;  // nur wenn gearAt != 0
    int learned = 0;    // Anzahl zweifach belegter Baender
    bool ready = false; // Vollprofil konsistent
    bool forwardContext = false; // aktuelle Bewegungsphase, nur Diagnose
    bool rConflict = false;      // MCU meldet R und 41/02 widerspricht
    bool rQuarantine = false;    // nur nach starker Doppelerkennung
    int lockedVotes = 0;         // 1 erster dynamischer Nachweis, 2 gelernt
    const char* glyph() const;
    bool unsure() const { return gearKind == GK_GEAR && (!stable || held); }
};

// Zähler pro Prozess bzw. seit reset(). Keine Zeitreihen, Orts- oder Personenmerkmale.
struct GearCounters {
    uint64_t rawOn=0, rawOff=0, changes=0, g2=0, gaps=0, eligible=0;
    uint64_t veto=0, isolated=0, oneDeferred=0, rBand=0;
    uint64_t shown[5]{}, unknownRDigits=0, axWindows=0, profileTimeout=0;
};

class DriveState {
  public:
    void configure(const DriveCfg& c);
    DriveCfg config() { std::lock_guard<std::mutex> g(mu); return cfg; }
    /** Jeder gueltige CAN-Box-Frame (Pruefsumme ok): Verbindung lebt (Kombi.heldValid fuer 0x24). */
    void onCan(int64_t t);
    /** Echte, plausible 41/02-Probe. standSince wie CarData (0 = keine Nullfolge). */
    void onG2(int64_t t, float rpm, float kmh, int session, bool kombiOff, int64_t standSince);
    // Optional. Nur geprüfte, schwerkraft- und offsetkompensierte
    // Fahrzeug-Längsbeschleunigung in m/s², nach vorn positiv.
    void onLongitudinal(int64_t t, float ms2);
    void onBody1(int64_t t, bool handbrake);
    void onBody24(int64_t t, int byte0);
    void onMcuReverse(int64_t t, int v);
    /** Java: mcu_service-Verbindung (gen zaehlt je Neuverbindung) und ACC. Neue Generation, Trennung oder ACC aus -> MCU-Werte ungueltig. */
    void link(int gen, bool up, bool acc);
    /** Schnappschuss; *nextMs = Abstand zur naechsten zeitlich bedingten Aenderung (INT64_MAX = keine). */
    DriveView view(int64_t now, int64_t* nextMs = nullptr);
    std::string describe(int64_t now);
    void reset();
    GearCounters gearCounters() { std::lock_guard<std::mutex> g(mu); return counters; }
    BrakeProbeStats brakeStats() { std::lock_guard<std::mutex> g(mu); return probe.stats(); }
    // Nur an der Persistenzgrenze benutzen, niemals im Zeichenpfad.
    uint64_t revision() { std::lock_guard<std::mutex> g(mu); return rev; }
    std::string exportModel(uint64_t* snapshotRevision = nullptr);
    bool importModel(const std::string& blob); // vor dem ersten Link
    void forgetModel();
  private:
    struct Bin { float q = 0; int votes = 0; };
    struct Model { Bin b[5]; };
    struct Pt { int64_t t = -1; float v = 0, n = 0, q = 0, ax = NAN; };
    struct Run { Pt p[24]; int count = 0, slot = 0; bool voted = false; };
    struct Shift { Pt p; int from = 0; bool separated = false; };
    std::mutex mu;
    DriveCfg cfg;
    BrakeProbe probe;
    GearCounters counters;
    bool hadVeto=false;
    Model model, replacement;
    int lastVote = 0, learned = 0;
    bool ready = false;
    uint64_t rev = 0;
    int linkGen = 0, session = 0, reverse = DS_UNK, hb = DS_UNK, b24 = -1;
    bool up = false, haveSession = false, off = false, stand = false;
    int64_t rAt = -1, hbAt = -1, bAt = -1, canAt = -1, gAt = -1;
    Run run;
    float ax = NAN;
    int64_t axAt = -1;
    bool forward = false;
    bool conflict = false, quarantine = false;
    int vetoBand = 0;
    float vetoScale = 0;
    int64_t vetoAt = -1;
    float pendingOne = 0;
    int64_t oneAt = -1;
    int64_t rEdge = -1;
    int64_t rLikeAt = -1;
    bool rLike = false;
    float rLikeQ=0;
    void dropLock();
    bool profileOK(int slot,float q) const;
    int inertia() const;
    bool freshOn(int64_t t) const;
    bool blocked(int64_t t) const;
    Shift shift;
    Pt prev;
    int locked = 0, candidate = 0, from = 0;
    int64_t shiftAt = 0;
    // An unverified FXQ band is a hypothesis, not a gearbox identity.
    // A continuous single-band observation cannot validate its ordinal number.
    int hypothesis = 0;
    int64_t hypothesisAt = -1;
    bool hypothesisExpired = false;
    static constexpr int64_t HYPOTHESIS_MS = 30000;
    bool hypothesisVisible(int64_t t) const {
        return hypothesisAt >= 0 && t >= hypothesisAt && t - hypothesisAt < HYPOTHESIS_MS;
    }
    void clearMotion();
    void clearSignals();
    void refresh();
    int slotOf(float q) const;
    void vote(int slot, float q);
    void sample(Pt x);
    int reverseAt(int64_t t) const;
};
DriveState& drive();

} // namespace k706
