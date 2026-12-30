// 2.20 Bremse und Gang (Claude-Bremse-Gang.md Abschnitt 4, Claude-Pruefung-Astra.md 1.2, Astra K706-Bremse-Gang.md Rev. 2 §4):
// Zustandslogik im Car-Thread, strikt lesend. Der Renderer liest je Bild nur einen fertig klassifizierten Schnappschuss
// (view) und decodiert keine CAN-Bits.
//  - Gang 1-5: nur geschaetzt aus U/min / km/h (41/02), immer als Schaetzung gekennzeichnet; Stand nie "N".
//  - Rueckwaerts: nur aus Signalen (MCU 0x28; CAN-Box 0x24-Bit erst nach Freischaltung), nie aus dem Verhaeltnis.
//  - Handbremse: 41/01 Byte 1 Bit 0x20, gueltig 10 s bzw. bis Kombi aus.
//  - Fussbremse: Pedalbit (0x24) erst nach Freischaltung (Teil A); vorher nur "starke Verzoegerung" aus 41/02.
// Fristen werden beim Lesen ausgewertet (kein Timer); view liefert die naechste Frist fuer genau ein Folgebild.
#pragma once
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>

namespace k706 {

enum { DS_UNK = -1, DS_OFF = 0, DS_ON = 1 };
enum GearKind { GK_UNKNOWN = 0, GK_STAND = 1, GK_GEAR = 2, GK_COAST = 3, GK_REVERSE = 4 };
/** Sichtbarer Bremsstatus der Hauptzeile: PEDAL — (kein bestaetigtes Signal), gelbe Verzoegerung, Pedal an/geloest (nur nach Teil A). */
enum BrakeKind { BK_NONE = 0, BK_DECEL = 1, BK_PEDAL_ON = 2, BK_PEDAL_OFF = 3 };
enum { RS_MCU28 = 1, RS_CAN24 = 2 };

/** Vorgabe-Gangmitten (U/min je km/h, Forenuebersetzung + Reifen 205/55 R16); nur der 5. ist durch echte Proben gestuetzt. */
static const float GEAR_MID_DEFAULT[5] = {147.1f, 81.9f, 54.2f, 40.2f, 31.6f};

struct DriveCfg {
    int pedal = 0;          // Bitcode im 0x24 Byte 0: 0x100 = invertiert | Maske; 0 = aus (vor Teil A)
    int rev = 0;            // dito Rueckwaertsgang
    float mid[5] = {GEAR_MID_DEFAULT[0], GEAR_MID_DEFAULT[1], GEAR_MID_DEFAULT[2], GEAR_MID_DEFAULT[3], GEAR_MID_DEFAULT[4]};
    bool midsSet = false;   // eigene Mitten aus k706_gang_mitten
    bool calibrated = false;// k706_gang_kalibriert = 1: Regel "zwischen zwei Baendern >= 400 ms -> ausgekuppelt" aktiv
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
    bool stable = false;     // GESCHAETZT (sonst UNSICHER); estimated ist bei GK_GEAR/GK_COAST immer wahr
    bool held = false;       // Haltephase nach zwei Proben ausserhalb (immer unsicher)
    int candidate = 0;       // Band der letzten Probe (nur Diagnose, nie zeichnen)
    float ratio = NAN;       // U/min je km/h der letzten Probe (nur Diagnose)
    int brake = BK_NONE;
    int pedal = DS_UNK;      // nur mit freigeschaltetem Bit
    int decel = DS_UNK;      // starke Verzoegerung (geschaetzt)
    float accel = NAN;       // Median m/s²
    int hand = DS_UNK;
    int reverse = DS_UNK;
    int revSrc = 0;          // RS_* frischer Quellen mit Wert 1
    int body24 = -1;         // Rohbyte 0x24 Byte 0 (nur Diagnose/Protokoll)
    int64_t gearAt = 0;      // Zeit der letzten NEU qualifizierten Vorwaertszahl (Effektausloeser Gang)
    int64_t pedalAt = 0;     // Zeit des letzten Wechsels des bestaetigten Pedals auf AN (Effektausloeser Bremse)
    /** Sichtbarer Schluessel: nur angezeigte Zustaende (Alter, Kandidat, Verhaeltnis duerfen nichts ausloesen). */
    uint32_t key() const;
    bool unsure() const { return gearKind == GK_GEAR && (!stable || held); }
};

class DriveState {
  public:
    void configure(const DriveCfg& c);
    DriveCfg config() { std::lock_guard<std::mutex> g(mu); return cfg; }
    /** Jeder gueltige CAN-Box-Frame (Pruefsumme ok): Verbindung lebt (Kombi.heldValid fuer 0x24). */
    void onCan(int64_t t);
    /** Echte, plausible 41/02-Probe. standSince wie CarData (0 = keine Nullfolge). */
    void onG2(int64_t t, float rpm, float kmh, int session, bool kombiOff, int64_t standSince);
    void onBody1(int64_t t, bool handbrake);
    void onBody24(int64_t t, int byte0);
    void onMcuReverse(int64_t t, int v);
    /** Java: mcu_service-Verbindung (gen zaehlt je Neuverbindung) und ACC. Neue Generation, Trennung oder ACC aus -> MCU-Werte ungueltig. */
    void link(int gen, bool up, bool acc);
    /** Schnappschuss; *nextMs = Abstand zur naechsten zeitlich bedingten Aenderung (INT64_MAX = keine). */
    DriveView view(int64_t now, int64_t* nextMs = nullptr);
    std::string describe(int64_t now);
    void reset();
  private:
    struct Src { int v = -1; int64_t t = 0; int64_t offAt = 0; uint32_t epoch = 0; };
    std::mutex mu;
    DriveCfg cfg;
    // Verbindung
    int linkGen = 0; bool linkUp = true, accOn = true; uint32_t epoch = 1;
    int64_t canLast = 0, canSince = 0;
    // 41/02
    int64_t lastT = 0; float lastKmh = -1, lastRatio = NAN; int lastSession = 0; bool kombiOff = false, stand = false;
    int runGear = 0, runCount = 0; int64_t runStart = 0;
    int curGear = 0; int64_t gearAt = 0, inSince = 0; double devSum = 0, runSum = 0; int devN = 0; bool stable = false;
    int outCount = 0; int64_t holdUntil = 0;
    int coastRun = 0; int64_t betweenSince = 0; bool coast = false;
    int candidate = 0; float ratio = NAN;
    float aW[3] = {NAN, NAN, NAN}; int64_t aT0[3] = {0, 0, 0}; int aN = 0;
    int decel = DS_UNK; int64_t onSince = 0, offSince = 0; float accMed = NAN;
    // Handbremse
    int hb = -1; int64_t hbT = 0;
    // 0x24
    int b24 = -1; int64_t b24T = 0;
    bool pedalOn = false; int64_t pedalZero = 0, pedalAt = 0;
    Src mcuR, canR;
    void clearGear() { runGear = 0; runCount = 0; runSum = 0; curGear = 0; outCount = 0; holdUntil = 0; devSum = 0; devN = 0; stable = false; }
    bool held24(int64_t now) const;
    bool mcuFresh() const { return mcuR.v >= 0 && mcuR.epoch == epoch && linkUp && accOn; }
    int srcVal(const Src& s, int64_t now) const { return s.v == 1 || (s.v == 0 && s.offAt != 0 && now - s.offAt < 300) ? 1 : s.v; }
    int revAt(int64_t now, int* srcMask);
    int bandOf(float r) const;
};
DriveState& drive();

}  // namespace k706
