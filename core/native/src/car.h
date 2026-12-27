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
