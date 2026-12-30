// v2.15 (Astra Rev. 3, Abschnitt 4a): Geschwindigkeitsgefuehl je Familie – ohne numerische Einblendungen.
// Ein Framezustand (Tempo vor der Ganzzahlrundung, gefilterte Laengsbeschleunigung, Gueltigkeit, Zeit) wird genau einmal je
// Bild fortgeschrieben. Die Phase ist ein Integral der Umlaufrate (nie absolute Zeit x Tempo -> keine Spruenge beim
// Tempowechsel). Stillstand, Rueckwaerts, ungueltige Quelle (> 150 ms), Pause beenden den Fluss.
//   s = smooth((|v|-8)/122), vis = smooth((|v|-3)/15), g = smooth((a-0.18)/2.62), h = smooth((-a-0.22)/3.18)
//   I = min(1, s + 0.40 g), origin = (640, 302 - 10 g + 5 h), spread = 1 + 0.09 g - 0.045 h
//   cyclesPerSec = (0.13 + 0.44 s + 0.15 g) * vis,  phase += dt * cyclesPerSec
// Apex: gruene Spuren aus den Fluegeln; Maxim: Asphaltkanten aus der Tiefe; Nitro: Dreiecke in drei Tiefen aus origin.
// Dazu je Instrument ein an der Kante befestigter Nachlauf (Tempo 340 ms, Drehzahl, Last). Alles in einem Draw-Call je Ebene.
// v2.16 (Fahrgefuehl, Wunsch Chris): Maxims Fahrbahn (Randsteine, Mittellinie) laeuft streng proportional zum echten Tempo
// (eigenes Integral roadPhase, |v| / 400 Umlaeufe je Sekunde, ohne Sockel) – 30 km/h kriecht, 120 km/h rauscht.
// Gas (Drehzahlanstieg oder Last) ergibt einen Schub boost 0..1 (Anstieg 70 ms, Abklingen 420 ms): die Fahrspuren laufen bis
// 60 % schneller, werden heller/laenger, und aus dem Fluchtpunkt der Familie gluet ein Schub-Licht – im selben Clip wie der
// Fluss (Zifferblatt, Zahl, Blitz bleiben frei). Die Drehzahl hebt Helligkeit/Laenge sanft an. Ohne Drehzahl/Last: wie bisher.
#pragma once
#include <cstdint>
#include <vector>
#include "family.h"
#include "flow.h"
#include "gfx.h"

namespace k706 {

/** Kontrollwert (Test): Umlaeufe je Sekunde ohne Gas/Bremse. */
float motionCycles(float kmh, float g);
float motionSmooth(float x);
/** v2.16: Umlaeufe der Fahrbahn je Sekunde (streng proportional, 0 im Stand). */
float motionRoadRate(float kmh);
/** v2.16: Schub-Ziel 0..1 aus Drehzahlanstieg (U/min je s) und Lastanteil (0..1, NaN = unbekannt). */
float motionBoostTarget(float rpmRate, float loadFrac);

struct MotionIn {
    int64_t now = 0;           // uptime ms
    bool valid = false;        // gueltige Geschwindigkeitsquelle
    float kmh = 0;             // vor der Ganzzahlrundung
    float accel = NAN;         // m/s² (NaN = keine Aussage -> nur Konstantfahrt)
    bool reverse = false, paused = false;
    int level = FLOW_OFF;      // wirksame Stufe (flowCaps)
    bool calm = false;         // Bewegung reduzieren
    int thermal = 0;           // PowerManager-Status, -1 unbekannt
    bool precip = false;       // Niederschlag aktiv -> Linien halbieren, keine Sterne
    float rpm = NAN;           // v2.16: Drehzahl (NaN = keine Quelle)
    float load = NAN;          // v2.16: Lastanteil Drehmoment/Maximum 0..1 (NaN = keine Quelle)
};

class FlowMotion {
  public:
    // gefilterte Signale
    float phase = 0, g = 0, h = 0, s = 0, vis = 0, I = 0, cps = 0;
    float ox = 640, oy = 302, spread = 1;
    int lines = 0;             // Linien je Seite (0 = keine kontinuierlichen Fahrspuren)
    bool stars = false, vivid = false;
    float intensity = 0;
    // v2.16: Fahrbahn-Integral (0..1) und Schub
    float roadPhase = 0, roadKmh = 0, boost = 0, energy = 0, rpmRate = 0;
    /** Genau einmal je Bild. */
    void step(const MotionIn& in, int fam);
    void reset();
    /** Kosmetische Bewegung laeuft (Takt anfordern, hoechstens 20/30 Hz). */
    bool running() const { return lines > 0 && vis > 0.002f; }
    int64_t frameMs() const { return vivid ? 33 : 50; }
    /** v2.16: Schub-Licht noch sichtbar (Takt anfordern, auch im Stand beim Gasstoss). */
    bool boosting() const { return boost > 0.01f; }
    // ---- Zeichnen (Hintergrundfluss vor den Instrumenten)
    /** 2.21: Minimap-Rechteck (l, t, r, b; l < 0 = keine Karte) – Spuren bleiben ausserhalb der Kartenflaeche. */
    float mapCut[4] = {-1, 0, 0, 0};
    void drawApex(Canvas& c, const FamPal& p, bool night);
    void drawMaxim(Canvas& c, const FamPal& p, bool night);
    void drawNitro(Canvas& c, const FamPal& p, bool night);
    // ---- Nachlauf am Instrument
    /** Tempo-Bandposition u (0..1, < 0 ungueltig) in den Ringpuffer (340 ms). */
    void band(float u, int64_t now);
    /** Alte Bandposition vor 340 ms (bzw. aeltester Eintrag); < 0 = keiner. */
    float bandOld(int64_t now) const;
    void rpm(float r, bool ok, int64_t now);
    void load(float nm, bool ok, int64_t now);
    float rpmOld(int64_t now, int64_t ms) const;   // Drehzahl vor ms (Nachlauf), NaN = keiner
    float loadOld(int64_t now, int64_t ms) const;
    /** Nitro: Stauchung des Kurvenendpunkts (sx, sy), 1/1 = Ruhe. */
    void squash(int64_t now, float& sx, float& sy) const;
    int64_t rpmSegDropT[8] = {}; int rpmSegLast = -1;   // Maxim: verlassene Segmente glimmen 210 ms nach
  private:
    int64_t last = 0, invalidSince = 0;
    bool lastValid = false;
    static const int RB = 32;
    int64_t bT[RB] = {}; float bU[RB] = {}; int bN = 0, bHead = 0;
    int64_t rT[RB] = {}; float rV[RB] = {}; int rN = 0, rHead = 0;
    int64_t lT[RB] = {}; float lV[RB] = {}; int lN = 0, lHead = 0;
    float rpmPrev = NAN;
    float rpmDirRef = NAN; int rpmDir = 0; int64_t squashT = 0, squashLock = 0;
    std::vector<float> xy; std::vector<uint32_t> col;
    void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c0, uint32_t c1, uint32_t c2);
    void quad(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, uint32_t ca, uint32_t cb);
    void segment(float x0, float y0, float x1, float y1, float w, uint32_t c0, uint32_t c1);
    void flushTo(Canvas& c);
    void glow(float cx, float cy, float r, uint32_t c, float a);   // v2.16: radialer Verlauf (Faecher, zwei Ringe)
};

}  // namespace k706
