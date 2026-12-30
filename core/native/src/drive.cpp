#include "drive.h"
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace k706 {

DriveState& drive() { static DriveState d; return d; }

// ------------------------------------------------------------------ Einstellungen
static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}
static bool hexOk(const std::string& s, int maxLen) {
    if (s.empty() || (int)s.size() > maxLen) return false;
    for (char ch : s) if (!std::isxdigit((unsigned char)ch)) return false;
    return true;
}

int driveBitParse(const std::string& in) {
    std::string s = trim(in);
    bool inv = false;
    if (!s.empty() && s.back() == '!') { inv = true; s = trim(s.substr(0, s.size() - 1)); }
    size_t c = s.find(':');
    if (c == std::string::npos) return 0;
    std::string fr = trim(s.substr(0, c)), mk = trim(s.substr(c + 1));
    if (!hexOk(fr, 2) || !hexOk(mk, 2)) return 0;
    if (std::strtol(fr.c_str(), nullptr, 16) != 0x24) return 0;   // nur CAN-Box 0x24 Byte 0
    int m = (int)std::strtol(mk.c_str(), nullptr, 16);
    if (m <= 0 || m > 0xFF) return 0;
    return (inv ? 0x100 : 0) | m;
}

bool driveMidsParse(const std::string& in, float out[5]) {
    std::vector<float> v;
    std::string cur;
    auto flush = [&]() -> bool {
        std::string t = trim(cur); cur.clear();
        if (t.empty()) return true;
        for (char ch : t) if (!(std::isdigit((unsigned char)ch) || ch == '.')) return false;
        char* e = nullptr; double x = std::strtod(t.c_str(), &e);
        if (!e || *e) return false;
        v.push_back((float)x);
        return true;
    };
    for (char ch : in) {
        if (ch == ',' || ch == ';' || std::isspace((unsigned char)ch)) { if (!flush()) return false; }
        else cur += ch;
    }
    if (!flush() || v.size() != 5) return false;
    for (int i = 0; i < 5; i++) if (!(v[i] >= 10.f && v[i] <= 300.f)) return false;
    // ±7 % um jede Mitte duerfen sich nicht beruehren: c[i] * 0,93 > c[i+1] * 1,07
    for (int i = 0; i < 4; i++) if (!(v[i] * 0.93f > v[i + 1] * 1.07f)) return false;
    for (int i = 0; i < 5; i++) out[i] = v[i];
    return true;
}

DriveCfg driveCfgParse(const std::string& pedal, const std::string& rev, const std::string& mids, const std::string& cal) {
    DriveCfg c;
    c.pedal = driveBitParse(pedal);
    c.rev = driveBitParse(rev);
    if (c.pedal != 0 && (c.pedal & 0xFF) == (c.rev & 0xFF)) c.rev = 0;    // ein Bit kann nicht beides sein
    float m[5];
    if (driveMidsParse(mids, m)) { for (int i = 0; i < 5; i++) c.mid[i] = m[i]; c.midsSet = true; }
    std::string k = trim(cal);
    c.calibrated = k == "1" || k == "true";
    return c;
}

uint32_t DriveView::key() const {
    uint32_t hk = hand == DS_ON ? 2u : hand == DS_OFF ? 1u : 0u;
    return 1u | (uint32_t)gearKind << 1 | (uint32_t)(gearKind == GK_GEAR ? gear : 0) << 4 | (unsure() ? 1u : 0u) << 7
         | (uint32_t)brake << 8 | hk << 10;
}

// ------------------------------------------------------------------ Eingaenge (Car-Thread)
void DriveState::configure(const DriveCfg& c) {
    std::lock_guard<std::mutex> g(mu);
    bool pedalChanged = c.pedal != cfg.pedal, revChanged = c.rev != cfg.rev, calChanged = c.calibrated != cfg.calibrated;
    bool midsChanged = false;
    for (int i = 0; i < 5; i++) midsChanged |= c.mid[i] != cfg.mid[i];
    cfg = c;
    // Neue Bitzuordnung: Zustand aus dem zuletzt empfangenen 0x24-Byte neu ableiten (kein Wert aus der alten Zuordnung)
    if (pedalChanged) {
        pedalOn = false; pedalZero = 0; pedalAt = 0;
        if (cfg.pedal != 0 && b24 >= 0) { pedalOn = ((b24 & (cfg.pedal & 0xFF)) != 0) != ((cfg.pedal & 0x100) != 0); if (pedalOn) pedalAt = b24T; }
    }
    if (revChanged) {
        canR = Src();
        if (cfg.rev != 0 && b24 >= 0) { canR.v = ((b24 & (cfg.rev & 0xFF)) != 0) != ((cfg.rev & 0x100) != 0) ? 1 : 0; canR.t = b24T; }
    }
    if (midsChanged || calChanged) { clearGear(); coast = false; coastRun = 0; betweenSince = 0; }
}

void DriveState::link(int gen, bool up, bool acc) {
    std::lock_guard<std::mutex> g(mu);
    if (gen != linkGen || (up && !linkUp) || (acc && !accOn)) epoch++;
    linkGen = gen; linkUp = up; accOn = acc;
}

void DriveState::onCan(int64_t t) {
    std::lock_guard<std::mutex> g(mu);
    if (canLast == 0 || canSince == 0 || t < canLast || t - canLast > 5000) canSince = t;
    canLast = t;
}

bool DriveState::held24(int64_t now) const {
    if (b24 < 0 || b24T == 0) return false;
    if (now - b24T < 10000) return true;                                     // Kombi.heldValid(ttl 10 s, live 5 s)
    return canSince != 0 && b24T >= canSince && canLast != 0 && now - canLast < 5000;
}

int DriveState::revAt(int64_t now, int* srcMask) {
    int on = 0, known = 0;
    if (mcuFresh()) { known |= RS_MCU28; if (srcVal(mcuR, now) == 1) on |= RS_MCU28; }
    if (cfg.rev != 0 && canR.v >= 0 && held24(now)) { known |= RS_CAN24; if (srcVal(canR, now) == 1) on |= RS_CAN24; }
    if (srcMask) *srcMask = on;
    return on ? DS_ON : known ? DS_OFF : DS_UNK;
}

void DriveState::onMcuReverse(int64_t t, int v) {
    std::lock_guard<std::mutex> g(mu);
    bool was = mcuFresh() && srcVal(mcuR, t) == 1;
    if (mcuR.epoch != epoch) mcuR = Src();
    mcuR.epoch = epoch;
    if (v == 1) { mcuR.v = 1; mcuR.offAt = 0; if (!was) clearGear(); }
    else if (v == 0) { if (mcuR.v == 1) mcuR.offAt = t; mcuR.v = 0; }
    else { mcuR.v = -1; mcuR.offAt = 0; }
    mcuR.t = t;
}

void DriveState::onBody1(int64_t t, bool handbrake) {
    std::lock_guard<std::mutex> g(mu);
    hb = handbrake ? 1 : 0; hbT = t;
}

void DriveState::onBody24(int64_t t, int byte0) {
    std::lock_guard<std::mutex> g(mu);
    bool wasR = revAt(t, nullptr) == DS_ON;
    b24 = byte0 & 0xFF; b24T = t;
    if (cfg.pedal != 0) {
        bool bit = ((b24 & (cfg.pedal & 0xFF)) != 0) != ((cfg.pedal & 0x100) != 0);
        if (bit) { if (!pedalOn) pedalAt = t; pedalOn = true; pedalZero = 0; }
        else if (pedalOn && pedalZero == 0) pedalZero = t;
    }
    if (cfg.rev != 0) {
        bool bit = ((b24 & (cfg.rev & 0xFF)) != 0) != ((cfg.rev & 0x100) != 0);
        if (bit) { canR.v = 1; canR.offAt = 0; }
        else { if (canR.v == 1) canR.offAt = t; canR.v = 0; }
        canR.t = t;
        if (bit && !wasR) clearGear();
    }
}

int DriveState::bandOf(float r) const {
    if (!std::isfinite(r)) return 0;
    for (int i = 0; i < 5; i++) if (std::fabs(r / cfg.mid[i] - 1.f) <= 0.07f) return i + 1;
    return 0;
}

void DriveState::onG2(int64_t t, float rpm, float kmh, int session, bool kOff, int64_t standSince) {
    std::lock_guard<std::mutex> g(mu);
    // Harte Entwertung: erste Probe, Luecke > 1,5 s, Zeitsprung, Sitzungswechsel, Kombi aus (auch beim Wiedereinschalten)
    bool hard = lastT == 0 || t < lastT || t - lastT > 1500 || session != lastSession || kOff || kombiOff;
    if (hard) {
        clearGear(); coast = false; coastRun = 0; betweenSince = 0; stand = false; lastRatio = NAN;
        aN = 0; decel = DS_UNK; onSince = offSince = 0; accMed = NAN;
    }
    int64_t prevT = lastT; float prevKmh = lastKmh;
    lastT = t; lastSession = session; kombiOff = kOff;
    if (kOff || !(kmh >= 0) || !(rpm >= 0)) { lastKmh = -1; ratio = NAN; candidate = 0; return; }
    // Stand: < 3 km/h oder Nullfolge >= 1 s; verlassen erst ab 5 km/h
    if (kmh < 3.f || (standSince != 0 && t - standSince >= 1000)) stand = true;
    else if (kmh >= 5.f) stand = false;
    // Starke Verzoegerung (geschaetzt): Median der letzten drei Proben, an <= -2,0 fuer >= 300 ms, aus > -1,2 fuer >= 400 ms
    if (kmh < 5.f) { aN = 0; decel = DS_UNK; onSince = offSince = 0; accMed = NAN; }
    else if (!hard && prevKmh >= 0 && t > prevT) {
        float a = (kmh - prevKmh) / (3.6f * (float)(t - prevT) / 1000.f);
        if (aN == 3) { for (int i = 0; i < 2; i++) { aW[i] = aW[i + 1]; aT0[i] = aT0[i + 1]; } aN = 2; }
        aW[aN] = a; aT0[aN] = prevT; aN++;
        float s[3]; for (int i = 0; i < aN; i++) s[i] = aW[i];
        std::sort(s, s + aN);
        float med = aN == 3 ? s[1] : s[aN - 1];      // zwei Werte: der schwaechere (keine Verzoegerung aus einem Ausreisser)
        accMed = med;
        const float EPS = 1e-3f;
        auto first = [&](bool on) { for (int i = 0; i < aN; i++) if (on ? aW[i] <= -2.f + EPS : aW[i] > -1.2f + EPS) return aT0[i]; return t; };
        if (med <= -2.f + EPS) { if (onSince == 0) onSince = first(true); if (decel != DS_ON && t - onSince >= 300) decel = DS_ON; }
        else onSince = 0;
        if (med > -1.2f + EPS) { if (offSince == 0) offSince = first(false); if (decel == DS_ON && t - offSince >= 400) decel = DS_OFF; }
        else offSince = 0;
        if (decel == DS_UNK) decel = DS_OFF;
    }
    lastKmh = kmh;
    // Gang
    ratio = kmh >= 8.f && rpm >= 1000.f ? rpm / kmh : NAN;
    candidate = bandOf(ratio);
    bool coastNow = kmh >= 10.f && rpm / kmh < cfg.mid[4] * 0.92f;
    coastRun = coastNow ? coastRun + 1 : 0;
    bool between = cfg.calibrated && std::isfinite(ratio) && candidate == 0 && !coastNow;
    if (between) { if (betweenSince == 0) betweenSince = t; } else betweenSince = 0;
    coast = coastRun >= 2 || (between && t - betweenSince >= 400);
    if (revAt(t, nullptr) == DS_ON || stand) { clearGear(); lastRatio = ratio; return; }
    bool jump = std::isfinite(ratio) && std::isfinite(lastRatio) && std::fabs(ratio / lastRatio - 1.f) > 0.04f;
    lastRatio = ratio;
    if (jump) clearGear();                                           // Schlupf/Ausreisser: Zahl sofort verwerfen
    int band = candidate;
    if (band && band == runGear) { runCount++; runSum += ratio / cfg.mid[band - 1]; }
    else if (band) { runGear = band; runStart = t; runCount = 1; runSum = ratio / cfg.mid[band - 1]; }
    else { runGear = 0; runCount = 0; runSum = 0; }
    bool qual = runGear != 0 && runCount >= 3 && t - runStart >= 300;
    if (curGear) {
        if (band == curGear) {
            if (outCount >= 2) { inSince = t; devSum = 0; devN = 0; }     // nach Haltephase erneut 1 s bis STABIL
            outCount = 0; devSum += ratio / cfg.mid[band - 1]; devN++;
        } else {
            outCount++;
            if (outCount == 2) holdUntil = t + 600;
            if (outCount >= 2 && t >= holdUntil) { curGear = 0; outCount = 0; }
        }
    }
    if (qual && runGear != curGear) {
        curGear = runGear; gearAt = t; inSince = runStart; outCount = 0; devSum = runSum; devN = runCount;
    }
    stable = curGear != 0 && outCount < 2 && devN > 0 && t - inSince >= 1000 && std::fabs(devSum / devN - 1.0) <= 0.03;
}

// ------------------------------------------------------------------ Schnappschuss (Render-Thread)
DriveView DriveState::view(int64_t now, int64_t* nextMs) {
    std::lock_guard<std::mutex> g(mu);
    DriveView v;
    int64_t next = INT64_MAX;
    auto at = [&](int64_t when) { if (when > now) next = std::min(next, when - now); };
    v.body24 = b24;
    v.candidate = candidate; v.ratio = ratio;
    // Rueckwaerts
    int mask = 0;
    v.reverse = revAt(now, &mask); v.revSrc = mask;
    if (mcuR.v == 0 && mcuR.offAt != 0) at(mcuR.offAt + 300);
    if (canR.v == 0 && canR.offAt != 0) at(canR.offAt + 300);
    // Gang
    bool g2ok = lastT != 0 && !kombiOff && now - lastT <= 1500;
    if (lastT != 0 && !kombiOff) at(lastT + 1501);
    if (curGear && outCount >= 2 && now >= holdUntil) { curGear = 0; outCount = 0; stable = false; }   // Haltephase ohne neue Probe abgelaufen
    if (v.reverse == DS_ON) v.gearKind = GK_REVERSE;
    else if (!g2ok) v.gearKind = GK_UNKNOWN;
    else if (stand) v.gearKind = GK_STAND;
    else if (curGear) {
        v.gearKind = GK_GEAR; v.gear = curGear; v.held = outCount >= 2; v.stable = stable && !v.held;
        if (v.held) at(holdUntil);
    } else v.gearKind = coast ? GK_COAST : GK_UNKNOWN;
    v.gearAt = v.gearKind == GK_GEAR ? gearAt : 0;
    // Bremse
    v.decel = g2ok ? decel : DS_UNK;
    v.accel = g2ok ? accMed : NAN;
    if (cfg.pedal != 0 && held24(now)) {
        if (pedalOn && pedalZero != 0 && now - pedalZero >= 150) { pedalOn = false; pedalZero = 0; }
        v.pedal = pedalOn ? DS_ON : DS_OFF;
        if (pedalOn && pedalZero != 0) at(pedalZero + 150);
    }
    if (cfg.pedal != 0 || cfg.rev != 0) {
        if (b24T != 0) at(b24T + 10000);
        if (canLast != 0) at(canLast + 5000);
    }
    v.pedalAt = v.pedal == DS_ON ? pedalAt : 0;
    v.brake = v.pedal == DS_ON ? BK_PEDAL_ON : v.pedal == DS_OFF ? BK_PEDAL_OFF : v.decel == DS_ON ? BK_DECEL : BK_NONE;
    // Handbremse
    if (hb >= 0 && hbT != 0 && now - hbT <= 10000 && !kombiOff) { v.hand = hb ? DS_ON : DS_OFF; at(hbT + 10001); }
    if (nextMs) *nextMs = next;
    return v;
}

std::string DriveState::describe(int64_t now) {
    DriveView v = view(now);
    DriveCfg c = config();
    static const char* const GK[] = {"UNBEKANNT", "STAND", "GANG", "AUSGEKUPPELT", "RUECKWAERTS"};
    static const char* const BK[] = {"PEDAL_KEIN_SIGNAL", "VERZOEGERUNG", "PEDAL_AN", "PEDAL_GELOEST"};
    auto tri = [](int x) { return x == DS_ON ? "AN" : x == DS_OFF ? "AUS" : "UNBEKANNT"; };
    char b[512];
    snprintf(b, sizeof b,
             "gang=%s%s zahl=%d stabil=%d halten=%d kandidat=%d verhaeltnis=%.1f rueck=%s quelle=%d bremse=%s pedal=%s verz=%s "
             "a=%.2f hand=%s b24=%d pedalbit=%x rueckbit=%x kalibriert=%d mitten=%.1f/%.1f/%.1f/%.1f/%.1f",
             GK[v.gearKind], v.gearKind == GK_GEAR || v.gearKind == GK_COAST ? "(geschaetzt)" : "", v.gear, v.stable ? 1 : 0, v.held ? 1 : 0,
             v.candidate, std::isfinite(v.ratio) ? v.ratio : -1.f, tri(v.reverse), v.revSrc, BK[v.brake], c.pedal ? tri(v.pedal) : "AUS(Teil A)",
             tri(v.decel), std::isfinite(v.accel) ? v.accel : 0.f, tri(v.hand), v.body24, c.pedal, c.rev, c.calibrated ? 1 : 0,
             c.mid[0], c.mid[1], c.mid[2], c.mid[3], c.mid[4]);
    return b;
}

void DriveState::reset() {
    std::lock_guard<std::mutex> g(mu);
    epoch++;                                    // alte MCU-Werte gelten nicht mehr
    canLast = canSince = 0;
    lastT = 0; lastKmh = -1; lastRatio = NAN; lastSession = 0; kombiOff = false; stand = false;
    clearGear(); gearAt = 0; inSince = 0;
    coastRun = 0; betweenSince = 0; coast = false; candidate = 0; ratio = NAN;
    aN = 0; decel = DS_UNK; onSince = offSince = 0; accMed = NAN;
    hb = -1; hbT = 0; b24 = -1; b24T = 0; pedalOn = false; pedalZero = 0; pedalAt = 0;
    mcuR = Src(); canR = Src();
}

}  // namespace k706
