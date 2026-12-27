// Fahrzeugdaten (Port der CAN-/MCU-Auswertung aus Car.java). Strikt lesend: hier entstehen keine Frames.
// Die Binder-Anbindung (mcu_service/IMcuListener) und die Lese-Anfragen 0x90 bleiben in der Java-Huelle.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include "k706.h"

namespace k706 {

/** Ringpuffer fuer zeitgestempelte Proben (Car.Samples). */
struct Samples {
    static const int CAP = 512;
    int64_t t[CAP]; float v[CAP]; int n = 0, head = 0;
    uint64_t version = 0;                       // zaehlt jede neue Probe (inkrementelles Kopieren)
    void add(int64_t time, float value) { t[head] = time; v[head] = value; head = (head + 1) % CAP; if (n < CAP) n++; version++; }
    int at(int i) const { return (head - n + i + CAP) % CAP; }
    /** Proben mit Zeit > after in zeitlicher Reihenfolge; @return Anzahl. */
    int copyAfter(int64_t after, int64_t* ot, float* ov, int max) const;
    bool stats(int64_t now, int64_t windowMs, float out[3]) const;
};

struct CarData {
    // CAN (CAN-Box, Kopf 0x2E)
    float speed = -1, rpm = -1, volt = -1, outTemp = NAN, fuel = -1, steerDeg = NAN, speed16 = -1;
    int64_t odo = -1;
    int doors = -1;
    bool belt = false, washer = false, handbrake = false, oilWarn = false, battWarn = false;
    int body1Extra = -1, swcKey = -1;
    // v2.8: Kombi meldet in 41/02 Platzhalter statt Messwerten ("Elektronik aus": Temperatur-Rohwert 0xFE0C = -50,0 °C,
    // Tank 0). Dann gelten Aussentemperatur und Tank als unbekannt (NAN / -1), nicht als -50 °C / leer.
    bool kombiOff = false;
    // v2.8: 0x14 = Dimmer der Kombi-Beleuchtung (0 = keine Dimmung/Licht aus, sonst ca. 0x40..0xFD)
    int dimmer = -1;
    // v2.8: 0x24 Byte 0 (Bit 2 = Licht/Beleuchtung an, Bit 1 = Rueckwaertsgang laut Mitschnitt 27.12.)
    int body24 = -1;
    int64_t lastDim = 0, last24 = 0;
    int64_t lastDoor24 = 0;      // v2.9 (Astra Tuerstatus): nur CAN-Box 0x24 traegt das Haubenbit 0x20, eigene Frist
    bool body1Ok = false;      // 41/01 mit 6 Datenbytes empfangen (body1Extra gueltig, auch wenn negativ)
    // v2.11 (Befund 08): Empfangszeit der ersten Probe einer lueckenlosen Folge echter 41/02-Nullwerte (0 = keine).
    // Echt = plausibel akzeptiert, kein Platzhalter (kombiOff), Abstand je Probe <= STAND_GAP_MS, gleiche Sitzung.
    int64_t standSince = 0;
    int64_t lastCan = 0, lastGroup1 = 0, lastGroup2 = 0, lastGroup3 = 0, lastDoors = 0, canFrames = 0;
    int64_t lastSpeed16 = 0, lastSteer = 0, lastMcuVolt = 0, lastMcu = 0, glitchRejected = 0, fastResp = 0;
    int session = 0;
    // MCU direkt
    float mcuVolt = -1;
    int mcuHandbrake = -1, mcuReverse = -1, mcuLight = -1, mcuAcc = -1;
    // GPS (aus der Java-Huelle: LocationListener)
    float gpsSpeed = -1, gpsAcc = -1, gpsBearing = -1, gpsBearingAcc = -1, latAcc = 0;
    int64_t fixTime = 0, latAt = 0, lastFix = 0;
    // Klima/Radar/Version (nur Diagnose)
    bool acSeen = false, radarSeen = false;
    char canVersion[48] = {0};

    bool fresh(int64_t t, int64_t max, int64_t now) const { return t != 0 && now - t < max; }
    bool g1(int64_t now) const { return fresh(lastGroup1, 10000, now); }
    bool g2(int64_t now) const { return fresh(lastGroup2, 3500, now); }
    bool g3(int64_t now) const { return fresh(lastGroup3, 10000, now); }
    bool g2show(int64_t now) const { return fresh(lastGroup2, 3000, now); }
    bool doorsFresh(int64_t now) const { return doors >= 0 && fresh(lastDoors, 10000, now); }
    bool dimFresh(int64_t now) const { return dimmer >= 0 && fresh(lastDim, 10000, now); }
    /** Licht an laut 0x24 Byte 0 Bit 2; -1 = unbekannt (Frame fehlt/veraltet). */
    int lights(int64_t now) const { return body24 >= 0 && fresh(last24, 10000, now) ? ((body24 & 4) != 0) : -1; }
    /** 41/01 Datenbyte 2..5 (Bit-Abfrage fuer die Beifahrer-Zuordnung); -1 = unbekannt. */
    int body1Byte(int idx, int64_t now) const {
        if (!body1Ok || !g1(now) || idx < 2 || idx > 5) return -1;
        return (int)(((uint32_t)body1Extra >> (8 * (5 - idx))) & 0xFF);
    }
    bool fixFresh(int64_t maxMs, int64_t now) const { return fixTime != 0 && now - fixTime <= maxMs; }
    float displaySpeed(int64_t now) const {
        if (g2show(now) && speed >= 0) return speed;
        if (fixFresh(2000, now) && gpsSpeed >= 0 && gpsAcc >= 0 && gpsAcc <= 25) return gpsSpeed;
        return -1;
    }
    bool displaySpeedGps(int64_t now) const { return !(g2show(now) && speed >= 0) && displaySpeed(now) >= 0; }
    float displayVolt(int64_t now) const {
        if (g2show(now) && volt > 5 && volt < 20) return volt;
        if (fresh(lastMcuVolt, 3000, now) && mcuVolt > 5 && mcuVolt < 20) return mcuVolt;
        return -1;
    }
};

/** v2.8: Platzhalter der CAN-Box bei ausgeschaltetem Kombi (Temperatur-Rohwert -500 = -50,0 °C, Sensorbereich endet bei -40). */
inline bool kombiPlaceholder(int16_t rawTemp) { return rawTemp == -500; }
/** v2.11 (Befund 08): groesster Abstand zweier 41/02-Proben, der eine Stillstandsfolge nicht unterbricht. */
static const int64_t STAND_GAP_MS = 1500;

/** v2.11 (Befund 05): Beifahrer-Gurtwarnung nur bei Gurt offen (1) und Sitz nachweislich besetzt (1). Gleich Kombi.passengerWarn. */
inline bool passengerWarn(int belt, int seat) { return belt == 1 && seat == 1; }

/** Ergebnis-Bits von onMcu (die Java-Huelle spiegelt danach nur die betroffenen Werte). */
enum { EV_MCU = 1, EV_CAN = 2, EV_G1 = 4, EV_G2 = 8, EV_G3 = 16, EV_DOORS = 32, EV_STEER = 64, EV_OTHER = 128, EV_GLITCH = 256 };

class CarC {
  public:
    /** Ein MCU-Frame vom IMcuListener (Kommando + Nutzdaten). @return EV_*-Bits. */
    int onMcu(const uint8_t* b, int len, int64_t now);
    void onGps(int64_t fixT, float speedKmh, float acc, float bearing, float bearingAcc, float latAcc, int64_t latAt, int64_t now);
    CarData snapshot() { std::lock_guard<std::mutex> g(mu); return d; }
    int rpmHistory(int64_t after, int64_t* t, float* v, int max, uint64_t* version);
    uint64_t rpmVersion() { std::lock_guard<std::mutex> g(mu); return rpmLog.version; }
    bool rpmStats(int64_t now, int64_t win, float out[3]) { std::lock_guard<std::mutex> g(mu); return rpmLog.stats(now, win, out); }
    void reset();
    /** Nur Host-Tests und Offscreen-Vorschau ohne Fahrzeug: Zustand setzen und Drehzahlproben anhaengen. */
    void testInject(const CarData& x, const int64_t* t, const float* v, int n) {
        std::lock_guard<std::mutex> g(mu); d = x; for (int i = 0; i < n; i++) rpmLog.add(t[i], v[i]);
    }
  private:
    int can(const uint8_t* f, int flen, int64_t now);
    bool plausible(int64_t t, float r, float v);
    void accept(int64_t t, float r, float v) { accT = t; accRpm = r; accSpeed = v; pendSpeed = -1; pendRpm = -1; }
    std::mutex mu;
    CarData d;
    Samples rpmLog, speedLog;
    int64_t accT = 0; float accRpm = -1, accSpeed = -1, pendRpm = -1, pendSpeed = -1;
};
CarC& car();

}  // namespace k706
