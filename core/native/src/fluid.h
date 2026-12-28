// v2.15 (Astra Rev. 3, Abschnitt 4b): 2D-schwappender Fluessigkeitstank fuer Apex, Maxim und Nitro.
// Ein einziger FluidState speist alle drei Masken (GL; der Canvas-Rueckfall zeigt einen statischen Pegel).
//
// Fahrzeugachsen R rechts, F vorwaerts, U oben (rechtshaendig). Eingang ist die spezifische Kraft in m/s² (inkl.
// Schwerkraftanteil, im Stand ~ +9,81 auf U). Freie Oberflaeche im quasistatischen Modell: sR·R + sF·F + sU·H = konst.
//   targetR = clamp(sR/sU, ±0,45), targetF = clamp(sF/sU, ±0,45)
//   y(x,d) = c + qR·x + qF·d + ripple      (x rechts positiv ab Maskenmitte, y nach unten,
//                                            d = −D/2 nahe Heckkante, +D/2 ferne Frontkante, D = 0,42·W)
//   => Rechtskurve: links hoeher; Linkskurve: rechts hoeher; Gas/bergauf: Heck (nah) steigt; Bremse/bergab: Front (fern) steigt.
// Literzahl/Volumen bleiben konstant: c wird je Bild per Bisektion so gewaehlt, dass V/Vvoll = gueltige Liter / Kapazitaet.
//
// Quellen (Prioritaet): 1 kalibrierter 3-Achsen-Beschleunigungssensor, 2 kalibrierter Gravity-Sensor (nur Neigung),
// 3 "Fahrmodell" (sU = 9,81, sF = CAN-dv/dt, sR = v · GPS-Kursrate, im Uhrzeigersinn positiv), sonst ruhige Ebene.
// Der Sensor kommt kalibriert aus Java (TiltSensor/TiltCalib) ueber JNI onTilt; hier: Tiefpass 80 ms je Probe.
#pragma once
#include <cstdint>
#include <mutex>
#include "gfx.h"
#include "family.h"

namespace k706 {

enum { FLUID_NONE = 0, FLUID_SENSOR = 1, FLUID_GRAVITY = 2, FLUID_MODEL = 3 };

/** Kalibrierte Sensorproben (JNI-Thread schreibt, Render-Thread liest einen Schnappschuss). */
class TiltInput {
  public:
    static constexpr float LP_S = 0.080f, G = 9.81f, MAX_G = 2.f;
    /** src 1 Beschleunigungssensor, 2 Gravity, 0 = Quelle weg (Rueckfall). recvMs = elapsed() beim Empfang. */
    void push(int64_t tNs, float r, float f, float u, int src, int64_t recvMs);
    struct Snap { bool valid = false; int src = 0; int64_t recvMs = 0; float r = 0, f = 0, u = 0; uint64_t count = 0; };
    Snap snap();
    void reset();
  private:
    std::mutex mu;
    Snap s;
    int64_t lastNs = 0; bool init = false;
};
TiltInput& tiltInput();

/** Eingang eines Bildes (Render-Thread). */
struct FluidIn {
    int64_t now = 0;                 // elapsed ms
    TiltInput::Snap sensor;
    bool longOk = false; float aLong = 0;   // Fahrmodell: CAN-dv/dt (m/s²)
    bool latOk = false; float aLat = 0;     // Fahrmodell: v · Kursrate (m/s², rechts positiv)
    int level = 1;                   // Flow 0 Aus (Tiefpass ohne Nachschwingen), 1 Dezent (halbe Welle), 2 Lebendig
    bool animate = true;
};

/** Zwei gedaempfte Oszillatoren (quer 1,05 Hz ζ 0,52, laengs 1,35 Hz ζ 0,46) + symmetrische Laengswelle. */
class FluidState {
  public:
    static constexpr float CLAMP = 0.45f, DEAD = 0.006f, ACT = 0.010f;
    static constexpr int64_t HOLD_MS = 200, FADE_MS = 400, GAP_MS = 250;
    void step(const FluidIn& in);
    void reset();
    float qR = 0, qF = 0;            // aktuelle Neigungen (dimensionslos)
    float tR = 0, tF = 0;            // Ziele nach Totzone
    float amp = 0, ph = 0;           // Welle (Anteil der Maskenhoehe), Phase rad
    int source = FLUID_NONE;
    bool moving() const;
    /** Rohziel aus spezifischer Kraft (fuer Tests): sR/sU, sF/sU begrenzt. */
    static float target(float s, float sU) { return sU > 4.9f ? std::fmax(-CLAMP, std::fmin(CLAMP, s / sU)) : 0.f; }
  private:
    float vR = 0, vF = 0;
    int64_t last = 0, lostAt = 0, fadeStart = 0;
    float fadeR = 0, fadeF = 0;      // Ausgangslage des Uebergangs
    float prevTF = 0; bool actR = false, actF = false, waveOn = false;
    int lastSrc = -1;
};

/** Tankmaske einer Familie: Ursprung, Groesse, Spaltengrenzen (48), Volumenloeser (8 Tiefen), Polylinien (49 Punkte). */
struct FluidMask {
    static const int COLS = 48, DEPTH = 8, PTS = 49;
    int fam = -1;
    float ox = 0, oy = 0, W = 0, H = 0, D = 0;
    float top[COLS], bot[COLS]; float full = 0;
    Path clip;                       // absolute Koordinaten
    void build(int family);
    float surfaceY(float xLocal, float d, float c, float qR, float qF, float ampPx, float ph) const;
    /** Fuellanteil 0..1 fuer gegebenes c (diskretes Modell). */
    float volume(float c, float qR, float qF, float ampPx, float ph) const;
    /** c mit 16 Bisektionen in [−W, H+W] so, dass volume = k. */
    float solve(float k, float qR, float qF, float ampPx, float ph) const;
};

/** Zeichnet Glas, Fluessigkeit (nahe Flaeche opak mit Verlauf, ferne Flaeche 27 % Toenung), beide Kanten und Dekor.
 *  frac < 0: ungueltiger Fuellstand (nur Glas); capOk = false: Kapazitaet fehlt -> unbefuellte Schraffur. */
class FluidView {
  public:
    void draw(Canvas& c, const FluidMask& m, const FluidState& s, float frac, bool capOk, int fam, bool night, const FamPal& p, int level);
    float lastC = 0, lastK = -1;     // Cache des Loesers
    float edgeNear[FluidMask::PTS], edgeFar[FluidMask::PTS];
    /** Kantenaenderung gegenueber dem zuletzt gezeichneten Zustand (px) – Bereitschaftsgrenze 0,25 px. */
    float changePx(const FluidMask& m, const FluidState& s, float frac) const;
  private:
    float cK = -2, cR = 9, cF = 9, cA = 9, cP = 9, cC = 0;
    float dK = -1, dW = 0, dR = 0, dF = 0, dA = 0, dP = 0, dC = 0;   // v2.15: zuletzt gezeichneter Zustand (0,25-px-Grenze)
    Path nearP, farP, nearL, farL;
};

}  // namespace k706
