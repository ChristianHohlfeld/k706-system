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
    static constexpr int64_t VERLOREN_NS = 500000000;
    /** Rueckruf stellen: Verzoegerung in ms (0 = naechster Displaytakt), Generation als Rueckruf-Kennung. */
    std::function<void(long delayMs, uint32_t gen)> post;

    /**
     * Termin des naechsten Bilds einer laufenden Bewegung (Bildwunsch nextMs, hoechstens TAKT_MS): gerechnet ab dem Beginn des
     * letzten Bilds, einen halben Displaytakt vor dem Zieltakt, damit der Rueckruf auf diesem Takt kommt. Bis 2.22.0 zaehlte der
     * Wunsch ab dem Ende des Bilds: aus 33 ms wurden auf dem 60-Hz-Raster 50 ms (20 statt 30 Bilder/s). Braucht ein
     * Bild laenger als zwei Displaytakte, sinkt die Bildrate wie bisher. Andere Fristen zaehlen ab dem Ende.
     */
    static constexpr int64_t TAKT_MS = 34;
    /** 2.22.5: Bildwunsch "zu jedem Displaytakt" (Fahrt, bildtakt.h); der Renderer rechnet ihn auf dem Raster des Displays. */
    static constexpr int64_t JEDER_MS = 17;
    static constexpr bool jeder(int64_t nextMs) { return nextMs > 0 && nextMs <= 20; }
    static int64_t naechstes(int64_t beginnNs, int64_t endeNs, int64_t nextMs) {
        if (nextMs <= 0) return endeNs;
        if (nextMs > TAKT_MS || nextMs < 16) return endeNs + nextMs * 1000000;
        return std::max(beginnNs + nextMs * 1000000 - VSYNC_NS / 2, endeNs);
    }

    /** Naechstes Bild spaetestens zu atNs (frueherer Wunsch gewinnt). */
    void want(int64_t atNs) { if (atNs < due) due = atNs; }

    /** Rueckruf stellen, falls noetig. active = sichtbar, Surface da, Renderer gesund. true = neu gestellt. */
    bool arm(int64_t nowNs, bool active) {
        if (!active || due == INT64_MAX || !post) return false;
        int64_t delayMs = std::min<int64_t>(std::max<int64_t>(0, (due - nowNs) / 1000000), MAX_DELAY_MS);
        int64_t fireAt = nowNs + delayMs * 1000000;
        // laufender Rueckruf kommt rechtzeitig (hoechstens einen halben Takt spaeter): stehen lassen
        // 2.22.8: Ist er laengst ueberfaellig, kommt er nicht mehr – neu stellen, sonst stuende das Bild fuer immer
        if (armed && armedAt <= fireAt + VSYNC_NS / 2 && nowNs - armedAt < VERLOREN_NS) return false;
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
