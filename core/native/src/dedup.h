#pragma once
// v2.11 (Gegencheck 12): Renderer nicht fuer byte-identische Wiederholungen wecken.
//
// Jeder MCU-Frame setzte bisher EV_MCU und damit eine Anzeigeaenderung (dataChanged), auch wenn die CAN-Box dasselbe
// Telegramm immer wieder schickt. Fahrdaten-Gruppen (41/01-03) und Tueren wecken weiter immer (Tempo-Interpolation,
// Verlauf, Tuersymbol). Uebrige Frames (MCU 0x22-0x29, CAN 0x14/0x16/0x20/0x21/0x22/0x23/0x26/0x30) sind reine Funktionen
// ihrer Bytes: ein identischer Frame derselben Art kurz nach dem letzten aendert nichts Sichtbares. Nach einer Pause
// (> RECENT_MS, deutlich unter den Alterungsfristen von >= 3 s) weckt er wieder – ein zuvor als veraltet gezeigter Wert
// wird so sofort wieder frisch. Alterungsfristen und Watchdog laufen unabhaengig ueber die Bildplanung.
#include <cstdint>
#include <cstring>
#include <mutex>

namespace k706 {

class FrameDedup {
  public:
    static const int SLOTS = 32, MAXLEN = 48;
    static const int64_t RECENT_MS = 1000;
    /** @return true, wenn b identisch mit dem letzten Frame derselben Art ist und hoechstens RECENT_MS zurueckliegt. */
    bool repeat(const uint8_t* b, int n, int64_t now) {
        if (!b || n < 2 || n > MAXLEN) return false;
        uint32_t key = b[0];
        if (b[0] == 0x41 && n >= 3 && b[1] == 0x2e) key = 0x41000000u | (uint32_t)b[2] << 8 | (b[2] == 0x41 && n >= 5 ? b[4] : 0) | 0x10000u;
        std::lock_guard<std::mutex> l(mu);
        Slot* s = nullptr; Slot* oldest = &slot[0];
        for (Slot& x : slot) {
            if (x.used && x.key == key) { s = &x; break; }
            if (!x.used || x.t < oldest->t) oldest = &x;
        }
        bool rep = s && s->n == n && memcmp(s->b, b, (size_t)n) == 0 && now - s->t <= RECENT_MS && now >= s->t;
        if (!s) { s = oldest; s->used = true; s->key = key; }
        s->n = n; memcpy(s->b, b, (size_t)n); s->t = now;
        return rep;
    }
    void reset() { std::lock_guard<std::mutex> l(mu); for (Slot& x : slot) x.used = false; }

  private:
    struct Slot { bool used = false; uint32_t key = 0; int n = 0; uint8_t b[MAXLEN] = {}; int64_t t = 0; };
    Slot slot[SLOTS];
    std::mutex mu;
};

}  // namespace k706
