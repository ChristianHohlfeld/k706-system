// v2.6.1 Bildtakt-Planung ueber AChoreographer mit Generationszaehler (Astra-Blocker 2).
// Ein frueherer Wunschtermin ueberholt einen bereits gestellten spaeteren Rueckruf: es wird sofort ein neuer
// Rueckruf mit neuer Generation gestellt, der alte wird beim Eintreffen als veraltet verworfen. Ein bereits
// gestellter Rueckruf, der rechtzeitig kommt, bleibt stehen (keine Rueckruf-Flut bei vielen Messwerten).
// Reine Logik ohne Android-Abhaengigkeit: Zeit und Posten kommen von aussen (Renderer bzw. Host-Test).
#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>

namespace k706 {

class FrameScheduler {
  public:
    static constexpr int64_t VSYNC_NS = 16666667;
    static constexpr int64_t MAX_DELAY_MS = 2000;   // laengere Wartezeiten in Etappen (Choreographer-Grenze)
    /** Rueckruf stellen: Verzoegerung in ms (0 = naechster Displaytakt), Generation als Rueckruf-Kennung. */
    std::function<void(long delayMs, uint32_t gen)> post;

    /** Naechstes Bild spaetestens zu atNs (frueherer Wunsch gewinnt). */
    void want(int64_t atNs) { if (atNs < due) due = atNs; }

    /** Rueckruf stellen, falls noetig. active = sichtbar, Surface da, Renderer gesund. true = neu gestellt. */
    bool arm(int64_t nowNs, bool active) {
        if (!active || due == INT64_MAX || !post) return false;
        int64_t delayMs = std::min<int64_t>(std::max<int64_t>(0, (due - nowNs) / 1000000), MAX_DELAY_MS);
        int64_t fireAt = nowNs + delayMs * 1000000;
        // laufender Rueckruf kommt rechtzeitig (hoechstens einen halben Takt spaeter): stehen lassen
        if (armed && armedAt <= fireAt + VSYNC_NS / 2) return false;
        gen++;
        if (armed) superseded++;
        armed = true; armedAt = fireAt;
        post((long)delayMs, gen);
        return true;
    }

    /** Rueckruf eingetroffen. false = veraltet (ueberholt), nichts tun. */
    bool onCallback(uint32_t g) {
        if (g != gen) { stale++; return false; }
        armed = false; armedAt = INT64_MAX;
        return true;
    }

    /** Bild faellig? (bis zu einem halben Takt vor dem Wunschtermin, Rueckrufe kommen auf dem Raster) */
    bool ready(int64_t nowNs) const { return due != INT64_MAX && nowNs >= due - VSYNC_NS / 2; }
    /** Wunschtermin verbrauchen; Rueckgabe = geplanter Termin. */
    int64_t take() { int64_t p = due; due = INT64_MAX; return p; }

    int64_t due = INT64_MAX;
    uint32_t gen = 0;
    bool armed = false;
    int64_t armedAt = INT64_MAX;
    int64_t stale = 0, superseded = 0;
};

}  // namespace k706
