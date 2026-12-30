#include "car.h"
#include "drive.h"
#include "live.h"
#include "torque.h"
#include "limit.h"
#include "flow.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace k706 {

CarC& car() { static CarC c; return c; }

int Samples::copyAfter(int64_t after, int64_t* ot, float* ov, int max) const {
    int m = 0;
    for (int i = 0; i < n && m < max; i++) {
        int j = at(i);
        if (t[j] <= after) continue;
        ot[m] = t[j]; ov[m] = v[j]; m++;
    }
    return m;
}

bool Samples::stats(int64_t now, int64_t windowMs, float out[3]) const {
    std::vector<int64_t> d; d.reserve(n);
    int64_t prev = -1; int cnt = 0;
    for (int i = 0; i < n; i++) {
        int j = at(i);
        if (t[j] < now - windowMs) continue;
        cnt++;
        if (prev >= 0) d.push_back(t[j] - prev);
        prev = t[j];
    }
    if (d.empty()) return false;
    std::sort(d.begin(), d.end());
    int m = (int)d.size();
    int i95 = (int)std::ceil(m * 0.95) - 1; if (i95 > m - 1) i95 = m - 1; if (i95 < 0) i95 = 0;
    out[0] = (float)d[m / 2]; out[1] = (float)d[i95]; out[2] = cnt * 1000.f / windowMs;
    return true;
}

void CarC::reset() {
    std::lock_guard<std::mutex> g(mu);
    d = CarData(); rpmLog = Samples(); speedLog = Samples();
    accT = 0; accRpm = accSpeed = pendRpm = pendSpeed = -1;
    flowAccel().reset();
    // v2.15 (CI): auch die Interpolation aus den CAN-Proben – sonst bleibt nach reset() die letzte Probe (Zeitstempel des
    // alten Zustands) in live() stehen; liegt sie zeitlich vor "jetzt" (Testzeiten auf frisch gestarteter Maschine),
    // lieferte Track::at() ihren Wert statt "keine Messung".
    live().rpm.reset(); live().speed.reset();
    drive().reset();
}

int CarC::rpmHistory(int64_t after, int64_t* t, float* v, int max, uint64_t* version) {
    std::lock_guard<std::mutex> g(mu);
    if (version) *version = rpmLog.version;
    return rpmLog.copyAfter(after, t, v, max);
}

// v2.5.5: physikalisch unmoegliche Spruenge verwerfen, ausser der naechste Frame bestaetigt sie.
bool CarC::plausible(int64_t t, float r, float v) {
    int64_t dt = t - accT;
    if (accT == 0 || dt > 1500 || accSpeed < 0) { accept(t, r, v); return true; }
    float sec = std::max(0.05f, dt / 1000.f);
    bool ok = std::fabs(v - accSpeed) / sec <= 60.f && std::fabs(r - accRpm) / sec <= 10000.f;
    if (ok) { accept(t, r, v); return true; }
    if (pendSpeed >= 0 && std::fabs(v - pendSpeed) < 3.f && std::fabs(r - pendRpm) < 300.f) { accept(t, r, v); return true; }
    pendSpeed = v; pendRpm = r;
    d.glitchRejected++;
    return false;
}

int CarC::onMcu(const uint8_t* b, int len, int64_t now) {
    if (len < 2) return 0;
    int ev = EV_MCU;
    float g2rpm = -1, g2speed = -1, g2temp = NAN, g2fuel = -1; int64_t g2t = 0; bool g2 = false; int g2sess = 0;
    // 2.20 Bremse und Gang: Eingaenge fuer drive() (nach dem Car-Lock, wie Drehmoment)
    bool g2off = false; int64_t g2stand = 0, canT = 0, b1T = 0, b24T = 0; bool hand = false; int b24 = -1, rev = -2;
    {
        std::lock_guard<std::mutex> g(mu);
        int cmd = b[0];
        d.lastMcu = now;
        switch (cmd) {
            case 0x41: if (len >= 5 && b[1] == 0x2e) ev |= can(b + 1, len - 1, now); break;
            case 0x29: d.mcuVolt = b[1] / 10.f; d.lastMcuVolt = now; break;
            case 0x22: d.mcuLight = b[1]; break;
            case 0x23: d.mcuHandbrake = b[1]; break;
            case 0x24: d.mcuAcc = b[1]; break;
            case 0x28: d.mcuReverse = b[1]; break;
            default: break;
        }
        if (ev & EV_G2) { g2 = true; g2t = d.lastCan; g2rpm = d.rpm; g2speed = d.speed; g2temp = d.outTemp; g2fuel = d.fuel; g2sess = d.session;
                          g2off = d.kombiOff; g2stand = d.standSince; }
        if (ev & EV_CAN) canT = d.lastCan;
        if (ev & EV_G1) { b1T = d.lastGroup1; hand = d.handbrake; }
        if ((ev & EV_DOORS) && d.last24 == now) { b24T = d.last24; b24 = d.body24; }
        if (cmd == 0x28) rev = d.mcuReverse;
    }
    if (canT) drive().onCan(canT);
    if (b1T) drive().onBody1(b1T, hand);
    if (b24T) drive().onBody24(b24T, b24);
    if (rev != -2) drive().onMcuReverse(now, rev);
    if (g2) drive().onG2(g2t, g2rpm, g2speed, g2sess, g2off, g2stand);
    if (g2) {   // ausserhalb des Car-Locks: Interpolation, Tempowarnung (Messung), Drehmoment
        live().rpm.sample(g2t, g2rpm, now);
        live().speed.sample(g2t, g2speed, now);
        flowAccel().sample(g2t, g2speed, g2sess);     // v2.7: Beschleunigung nur aus CAN-Proben
        limitWarn().onCan(g2t, g2speed);
        torque().onCan(g2t, g2rpm, g2speed, g2temp, g2fuel, now);
    }
    return ev;
}

int CarC::can(const uint8_t* f, int flen, int64_t now) {
    if (flen < 4) return 0;
    int type = f[1], len = f[2];
    if (flen < 4 + len) return 0;
    int s = 0;
    for (int i = 1; i < 3 + len; i++) s += f[i];
    if ((uint8_t)(s ^ 0xff) != f[3 + len]) return 0;
    d.lastCan = now;
    d.canFrames++;
    int ev = EV_CAN;
    const int o = 3;
    switch (type) {
        case 0x41: {
            int sub = f[o];
            if (sub == 1 && len >= 2) {
                int x = f[o + 1];
                d.doors = (d.doors < 0 ? 0 : d.doors & 0x20) | (x & 0x1f);
                d.handbrake = (x & 0x20) != 0; d.washer = (x & 0x40) != 0; d.belt = (x & 0x80) != 0;
                d.lastGroup1 = d.lastDoors = now;
                // v2.11 (Befund 05): ein kurzes Paket erneuert die Gruppe, aber nicht die Zusatzbytes -> diese gelten dann als
                // unbekannt (nie alte Bytes als frisch weiterfuehren). Gleich in Car.java.
                if (len >= 6) { d.body1Extra = (int)(((uint32_t)f[o + 2] << 24) | (f[o + 3] << 16) | (f[o + 4] << 8) | f[o + 5]); d.body1Ok = true; }
                else { d.body1Extra = -1; d.body1Ok = false; }
                ev |= EV_G1 | EV_DOORS;
            } else if (sub == 2 && len >= 13) {
                float nRpm = (float)(f[o + 1] * 256 + f[o + 2]);
                float nSpeed = (f[o + 3] * 256 + f[o + 4]) * 0.01f;
                if (!plausible(d.lastCan, nRpm, nSpeed)) { d.standSince = 0; ev |= EV_GLITCH; break; }   // Widerspruch: kein Stand
                d.rpm = nRpm; d.speed = nSpeed;
                d.volt = (f[o + 5] * 256 + f[o + 6]) * 0.01f;
                int16_t rawT = (int16_t)((f[o + 7] << 8) | f[o + 8]);
                // v2.8 (Chris, Foto 18:42): bei ausgeschalteter Elektronik schickt die Box -50,0 °C und Tank 0 als Platzhalter
                d.kombiOff = kombiPlaceholder(rawT);
                d.outTemp = d.kombiOff ? NAN : rawT * 0.1f;
                d.odo = ((int64_t)f[o + 9] << 16) | (f[o + 10] << 8) | f[o + 11];
                d.fuel = d.kombiOff ? -1.f : (float)f[o + 12];
                bool newSession = d.lastGroup2 == 0 || d.lastCan - d.lastGroup2 > 10000;
                if (newSession) { d.session++; d.body1Extra = -1; d.body1Ok = false; }   // Wiederanlauf
                // v2.11 (Befund 08): Stillstand nur aus echten, lueckenlos empfangenen Nullwerten (Empfangszeit, nicht Zeichenzeit)
                bool zero = !d.kombiOff && d.speed >= 0 && d.speed < 0.5f;
                bool contiguous = !newSession && d.lastCan - d.lastGroup2 <= STAND_GAP_MS;
                if (!zero) d.standSince = 0;
                else if (d.standSince == 0 || !contiguous) d.standSince = d.lastCan;
                d.lastGroup2 = d.lastCan;
                rpmLog.add(d.lastCan, d.rpm);
                speedLog.add(d.lastCan, d.speed);
                d.fastResp++;
                ev |= EV_G2;
            } else if (sub == 3 && len >= 2) {
                int x = f[o + 1];
                d.oilWarn = (x & 0x80) != 0; d.battWarn = (x & 0x40) != 0;
                d.lastGroup3 = d.lastCan;
                ev |= EV_G3;
            }
            break;
        }
        case 0x14:   // v2.8: Dimmer der Kombi-Beleuchtung (Mitschnitt 27.12. 18:46: 0x4c -> 0x75 -> 0xfd beim Hochdrehen)
            if (len >= 1) { d.dimmer = f[o]; d.lastDim = d.lastCan; ev |= EV_OTHER; }
            break;
        case 0x16:
            if (len >= 2) { d.speed16 = (f[o] + f[o + 1] * 256) / 16.f; d.lastSpeed16 = d.lastCan; ev |= EV_OTHER; }
            break;
        case 0x20: if (len >= 1) { d.swcKey = f[o]; ev |= EV_OTHER; } break;
        case 0x21:
            if (len >= 5 && (f[o] | f[o + 1] | f[o + 2] | f[o + 3]) != 0) d.acSeen = true;
            ev |= EV_OTHER;
            break;
        case 0x22: case 0x23: if (len >= 4) d.radarSeen = true; ev |= EV_OTHER; break;
        case 0x24:
            if (len >= 2) { d.doors = f[o + 1] & 0x3f; d.lastDoors = d.lastDoor24 = d.lastCan; d.body24 = f[o]; d.last24 = d.lastCan; ev |= EV_DOORS; }
            break;
        case 0x26:
            if (len >= 2) {
                int raw = (int16_t)((f[o + 1] << 8) | f[o]);
                d.steerDeg = -raw / 10.f; d.lastSteer = d.lastCan; ev |= EV_STEER;
            }
            break;
        case 0x30: {
            int k = 0;
            for (int i = 0; i < len && k < (int)sizeof(d.canVersion) - 1; i++) if (f[o + i] != 0) d.canVersion[k++] = (char)f[o + i];
            d.canVersion[k] = 0;
            ev |= EV_OTHER;
            break;
        }
        default: break;
    }
    return ev;
}

void CarC::onGps(int64_t fixT, float speedKmh, float acc, float bearing, float bearingAcc, float latAcc, int64_t latAt, int64_t now) {
    std::lock_guard<std::mutex> g(mu);
    d.fixTime = fixT; d.lastFix = now; d.gpsSpeed = speedKmh; d.gpsAcc = acc; d.gpsBearing = bearing; d.gpsBearingAcc = bearingAcc;
    d.latAcc = latAcc; d.latAt = latAt;
}

}  // namespace k706
