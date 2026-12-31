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
// 2.21.0 R3: Das FXQ-Startprofil ist nur eine Hypothese. Eine Zahl erscheint erst, wenn das Fahrzeug die
// Struktur zum Modell passt (PF_OK) oder – nach Widerlegung (PF_NO) – die heuristische Rangfolge passt.
// Das beweist keine mechanische Nummer; release_acceptance.cpp dokumentiert offene Release-Blocker.
enum { PF_OPEN = 0, PF_OK = 1, PF_NO = 2 };

// FXQ: Zahnzahlen gegen einen plausiblen q5-Anker aus zwei Paaren normiert.
// Kein Beweis der Fahrzeugausstattung. Nur nach dynamischer Bestätigung.
static const float GEAR_MID_DEFAULT[5] = {144.9704f, 80.5861f, 53.3499f, 39.4477f, 31.2500f};

struct DriveCfg {
    int pedal = 0;          // alte Konfiguration, in 2.21 deaktiviert
    int rev = 0;            // deaktiviert, nur MCU 28
    float mid[5] = {GEAR_MID_DEFAULT[0], GEAR_MID_DEFAULT[1], GEAR_MID_DEFAULT[2], GEAR_MID_DEFAULT[3], GEAR_MID_DEFAULT[4]};
    bool midsSet = false;   // eigene Mitten aus k706_gang_mitten
    bool calibrated = false;// ignoriert
    bool launchOne = false; // R3: 1 schon beim Anfahren (nur Tests; im Release aus, siehe drive.cpp)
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
    int profile = PF_OPEN;       // PF_*: offen (Strich), bestaetigt (Profilzahlen), widerlegt (Rangfolge)
    int bands = 0;               // beobachtete Vorwaertsbaender (nur Diagnose)
    const char* glyph() const;
    bool unsure() const { return gearKind == GK_GEAR && (!stable || held); }
};

// Zähler pro Prozess bzw. seit reset(). Keine Zeitreihen, Orts- oder Personenmerkmale.
struct GearCounters {
    uint64_t rawOn=0, rawOff=0, changes=0, g2=0, gaps=0, eligible=0;
    uint64_t veto=0, isolated=0, oneDeferred=0, rBand=0;
    uint64_t shown[5]{}, unknownRDigits=0, axWindows=0;
    // R3: auswertbare Proben ohne Zahl, Profil bestaetigt/widerlegt (Ereignisse), Luecken > 700 ms,
    // Dauerband-Freigaben, 1 aus dem Anfahren, Proben mit Zahl aus der gelernten Rangfolge.
    uint64_t dash=0, confirmed=0, refuted=0, longGaps=0, steady=0, launchOne=0, rankShown=0;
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
    /** Summen ueber alle Fahrten (gespeicherter Stand + dieser Prozess). Keine Zeitreihen, keine Orte. */
    GearCounters gearTotals() { std::lock_guard<std::mutex> g(mu); return totals(); }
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
    // R bleibt bis zur echten AUS-Meldung sichtbar. Widerlegt (Vorwaertsverhaeltnis ab 18 km/h, EIN mitten in
    // bestaetigter Vorwaertsfahrt, isolierte Dauer-1) verschwindet es bis zur naechsten echten Flanke.
    bool rRefuted = false;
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
    // ---- R3: Beobachter, Profilurteil, Rangfolge --------------------------------------------------
    static constexpr int NB = 8;
    static constexpr int64_t GAP_MS = 700;   // laengere Luecke: Bewegung verwerfen, Zahl aus
    struct Band { float q = 0, saved = 0; int visits = 0; bool fwd = false; unsigned link = 0; int age = 0; };
    Band lad[NB];                     // unsortiert, feste Plaetze (visits == 0: frei)
    int profile = PF_OPEN;
    float kScale = 1;                 // gemeinsamer Massstab der passenden Baender (nur PF_OK)
    Model rank;                       // Mitten der gelernten Rangfolge (nur PF_NO)
    Run orun;                         // profilunabhaengiger Lauf
    int64_t oEnd = -1;                // letzte Probe des zuletzt gezaehlten Bands
    int oPrev = -1, oCounted = -1;    // voriges Band dieser Richtungsphase, zuletzt gezaehlter Besuch
    int64_t runT0 = -1;               // Dauerband: Beginn und Grenzen des laufenden Abschnitts
    float runLo = 0, runHi = 0, runN = 0, runV = 0;
    bool runLaunch = false;
    GearCounters base;                // gespeicherte Summen frueherer Prozesse
    int64_t totAt = -1;
    GearCounters totals() const;
    const Model& cur() const { return profile == PF_NO ? rank : model; }
    int profSlot(float q) const;
    int rankSlot(float q) const;
    void observe(const Pt& x);
    void visit(float q, const Pt& x, bool rising);
    void removeBand(int i);
    void judge(bool quiet = false);
    void renumber();
    void breakDir();
    bool fwdNear(float q) const;
    int fwdBands() const;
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
