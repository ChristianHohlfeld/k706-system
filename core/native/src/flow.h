// v2.7 "K706 Flow": gemeinsame Bewegungssprache des Cockpits (Live-Effekte, Seitenwechsel, Tipp-Welle, Lichtlauf)
// mit festen Grenzen. Reine Darstellung: Werte kommen fertig vom Painter, die Beschleunigung ausschliesslich aus
// zeitgestempelten CAN-Geschwindigkeitsproben (nie aus animierten Anzeigewerten, nie aus GPS).
//  - Stufen Aus / Dezent / Lebendig; "Bewegung reduzieren" laesst nur Ueberblendungen.
//  - Hoechstens 24 Lichtsegmente (fester Vorrat), Ringpuffer fuer die Nachlaufspur, keine Reservierung je Bild.
//  - Kosmetische Bewegung hoechstens 30 Bilder/s; Instrumente behalten ihren adaptiven Takt.
//  - Waechter: Android-Thermalstatus und anhaltend lange Bildzeiten senken die Stufe, Anheben erst nach Erholung.
// Farbregel 2.6.4 bleibt unberuehrt: Effekte liegen ausserhalb von Zahl und Schild und nutzen nie Warn-/Okfarben.
#pragma once
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include "gfx.h"
#include "path.h"
#include "style.h"

namespace k706 {

enum { FLOW_OFF = 0, FLOW_SUBTLE = 1, FLOW_VIVID = 2 };
static const int FLOW_MAX_PARTICLES = 24;
/** Kosmetische Bewegung: naechstes Bild nach 2 Displaytakten (30 Bilder/s, FramePacer-Raster). */
static const int64_t FLOW_FRAME_MS = 25;
static const int64_t FLOW_PAGE_MS = 180, FLOW_SWEEP_MS = 450, FLOW_RIPPLE_MS = 320, FLOW_TRAIL_MS = 600;

/**
 * v2.10 Signaturen: jedes Design hat eine eigene Bewegungssprache (Racing-Game-UI statt Hersteller-Radio).
 * Eigen "Neon", Amethyst "Prisma", Clubsport "Startampel", Porzellan "Glanz", Maxim "HUD".
 * Startsequenz beim Erscheinen von HOME, Marke an der Bandspitze, Impulsform, Partikelform, Tipp und Seitenwechsel.
 */
static const int FLOW_SIG_COUNT = 5;
/** Dauer der Startsequenz je Design (ms, hoechstens 1200). */
inline int64_t flowIntroMs(int style) { static const int64_t M[FLOW_SIG_COUNT] = {700, 900, 1200, 800, 1000}; return M[style >= 0 && style < FLOW_SIG_COUNT ? style : 0]; }
extern const char* const FLOW_SIG_NAME[FLOW_SIG_COUNT];
extern const char* const FLOW_SIG_DESC[FLOW_SIG_COUNT];
inline uint32_t flowAlpha(uint32_t c, float a) { return (c & 0x00FFFFFF) | ((uint32_t)clampv(jround(255 * a), 0, 255) << 24); }

/** Kosmetische Freischaltungen (Garage), Bit = Meilenstein (progress.h). */
enum { COS_RING = 1, COS_SWEEP2 = 2, COS_TWOTONE = 4, COS_COMET = 8, COS_FLAG = 16, COS_GLOW = 32 };   // v2.8: Zielflagge, Nachtglut

/**
 * Beschleunigung aus CAN-Geschwindigkeitsproben: lineare Regression ueber ~1,2 s, mindestens zwei Proben ueber
 * 300 ms. Luecke > 1,5 s, Zeitsprung rueckwaerts oder neue Sitzung -> Neubeginn. Unplausibel (> 8 m/s²) -> keine
 * Aussage. Qualitativ: die Abtastrate des CAN-Bus begrenzt die Aufloesung. Thread-sicher.
 */
class AccelEstimator {
  public:
    static const int N = 24;
    static constexpr float WINDOW_MS = 1200, MIN_SPAN_MS = 300, GAP_MS = 1500, MAX_MS2 = 8;
    void sample(int64_t t, float kmh, int session);
    /** m/s², NaN = keine Aussage (zu wenige/zu alte Proben). */
    float value(int64_t now);
    void reset() { std::lock_guard<std::mutex> l(mu); n = 0; }
  private:
    std::mutex mu;
    int64_t ts[N] = {}; float vs[N] = {}; int n = 0, head = 0, sess = -1;
};
AccelEstimator& flowAccel();

/** Was in diesem Bild erlaubt ist (Stufe, Bewegung reduzieren, Thermik, Bildzeit). */
struct FlowCaps {
    int level = FLOW_OFF;
    bool fade = false, slide = false, ripple = false, sweep = false, trail = false, impulse = false, edge = false, particles = false;
    bool any() const { return fade || ripple || sweep || trail || impulse || edge || particles; }
};
/** v2.11: Thermikstatus unbekannt (Abfrage fehlgeschlagen oder API fehlt). */
static const int THERMAL_UNKNOWN = -1;
FlowCaps flowCaps(int userLevel, bool calm, int thermal, int perfCap);

/**
 * Waechter fuer Waerme und Bildzeit (Render-Thread). thermal = PowerManager.THERMAL_STATUS_* (0 = NONE, keine Drosselung);
 * v2.11 (Gegencheck 12): THERMAL_UNKNOWN (-1) = Abfrage fehlgeschlagen/nicht verfuegbar -> nicht wie 0 behandeln, sondern
 * konservativ hoechstens "Dezent" (ohne Partikel). Swap-Dauer (eglSwapBuffers) wird getrennt von der Zeichenzeit erfasst.
 * Bildzeit: nur Bilder mit Effekten zaehlen; >= 30 % von 90 Bildern ueber 12 ms -> eine Stufe tiefer. Wieder eine
 * Stufe hoeher erst nach 60 s ohne Absenkung (auch ohne Effektbilder, sonst bliebe "Aus" dauerhaft).
 */
struct FlowGovernor {
    static const int WINDOW = 90, SLOW_PCT = 30; static constexpr float SLOW_MS = 12.f; static const int64_t RECOVER_MS = 60000;
    int thermal = 0, perfCap = FLOW_VIVID, slow = 0, total = 0, drops = 0;
    int64_t lastDrop = 0;
    void frame(float workMs, bool effects, int effectiveLevel, int64_t now);
    /** v2.11: Dauer des Bufferwechsels (nur Statistik): gleitender Mittelwert und Maximum seit Start. */
    float swapAvgMs = 0, swapMaxMs = 0; uint64_t swaps = 0;
    void swap(float ms) { swaps++; swapAvgMs = swaps == 1 ? ms : swapAvgMs + (ms - swapAvgMs) * 0.05f; if (ms > swapMaxMs) swapMaxMs = ms; }
};
/** Waechter des Render-Threads (nur dort benutzen). */
FlowGovernor& flowGovernor();

/** Band-Geometrie: Eigen (bx/by) oder Rail eines Designs. */
struct FlowRail {
    const Rail* rail = nullptr;   // nullptr = Eigen
    float width = 18;
    float x(float u) const;
    float y(float u) const;
};
/** Lastbalken: Anfang, Nullpunkt, Ende, Mitte y, Hoehe. */
struct FlowBar { float x0, xz, x1, y, h; };

/** kind 0 = Band (u = Bandposition, v je s), 1 = Last (u = x in px, v px/s); off = Querversatz. */
struct FlowParticle { float u, v, life, max, len, off; uint8_t kind, on; };

/**
 * v2.13 Spiel-Ebene (Chris: "die Animationen ... werden so Standard ... gamification-maessig, die Deltas zwischen den Changes
 * der Messdaten hervorheben, mit Partikeleffekten"). Laeuft dauerhaft, solange Live-Daten da sind – nicht nur beim Start:
 *  - Wert-Deltas: aendert sich ein Messwert um mindestens einen Schritt, springt ein "+7"/"−300" neben dem Wert auf
 *    (Schadenszahl wie im Spiel), mit Aufleuchten und (Lebendig) einem Partikelschauer in der Form des Designs.
 *  - Herzschlag: die Bandspitze pulsiert im Takt der Drehzahl (0,8 Hz im Leerlauf bis 2,6 Hz), je Design eigene Welle.
 *  - Echo: alle 6–11 s laeuft die Signatur des Designs als Lichtpuls vom Bandanfang bis zur Spitze.
 *  - Skalentreffer: beim Ueberfahren jeder 20-km/h-Marke blitzt die Marke auf.
 *  - Flow-Kette: Combo fuer GLEICHMAESSIGES Fahren (|a| <= 1,4 m/s², je 15 s eine Stufe, hoechstens ×9); hartes Bremsen
 *    oder Beschleunigen (> 3 m/s²) laesst sie zerspringen. Keine Punkte fuer Tempo, Drehmoment oder Strecke.
 * Grenzen wie Flow: fester Vorrat (8 Einblendungen, 48 Funken), nichts in der Zone von Zahl und Schild
 * (FLOW_ZONE), nie Warn-/Okfarben, hoechstens 30 Bilder/s, Waechter/Thermik/Bewegung reduzieren gelten.
 */
enum { MET_SPEED = 0, MET_RPM, MET_NM, MET_KW, MET_TEMP, MET_TANK, MET_COUNT };
static const int FLOW_MAX_POPS = 8, FLOW_MAX_SPARKS = 48;
static const int64_t FLOW_POP_MS = 1150, FLOW_BEAT_MS = 650, FLOW_STREAK_STEP_MS = 15000;
/** Zone von Zahl und Schild (logische px), in der die Spiel-Ebene nie zeichnet (gleich dem Pixeltest in unit.cpp). */
static const float FLOW_ZONE[4] = {470, 250, 1000, 480};
inline bool flowInZone(float x, float y, float m = 0) { return x > FLOW_ZONE[0] - m && x < FLOW_ZONE[2] + m && y > FLOW_ZONE[1] - m && y < FLOW_ZONE[3] + m; }
/** Wo die Deltas eines Designs aufspringen (Mitte der Einblendung, Steighoehe) und wo die Kette sitzt. */
struct FlowAnchors { float x[MET_COUNT], y[MET_COUNT], rise[MET_COUNT]; float chipX = 866, chipY = 42; bool chip = true; };
FlowAnchors flowAnchors(int style);
struct FlowPop { float val; int64_t t0; uint8_t met, on, up, burst; char txt[20]; };
struct FlowSpark { float x, y, vx, vy, life, max, size; uint8_t on, alt; };

/** Effektzustand eines Painters (nur Render-Thread). Zeit in Uptime-ms. */
class Flow {
  public:
    FlowCaps caps;
    int cosmetics = 0;            // aktive kosmetische Bits (freigeschaltet, gesehen, nicht abgewaehlt)
    uint32_t accent = 0xFF4FC3F7, accent2 = 0xFF80DEEA, light = 0xFFFFFFFF, track = 0x33FFFFFF;
    bool night = true;
    int style = 0;                // v2.10: Design (ST_*) bestimmt die Signatur

    /** Bildbeginn: Zeitschritt begrenzen; nach einer Pause (> 250 ms) nichts nachholen, Spur/Partikel verwerfen. */
    void begin(int64_t nowU);
    // ---- Live (HOME)
    /** u = Bandposition 0..1 (< 0 ungueltig), accel m/s² (NaN = keine), Drehmoment (Nm) und Gueltigkeit. */
    void live(float u, float accel, float tq, float maxTq, bool loadOk);
    bool drawBand(Canvas& c, const FlowRail& r);
    bool drawImpulse(Canvas& c, float cx, float y, float half);
    bool drawLoad(Canvas& c, const FlowBar& b);
    // ---- Bedienung
    void pageChanged(int to, bool home);
    /** Seitenwechsel: 0..1 (1 = fertig). */
    float pageEase() const;
    bool pageRunning() const { return pageStart != 0 && now - pageStart < FLOW_PAGE_MS; }
    bool drawPageFade(Canvas& c, uint32_t bg);
    float pageShift() const;      // logische px (hoechstens 12)
    bool drawSweep(Canvas& c, const FlowRail& r);
    /** v2.10: Startsequenz der Signatur (Erscheinen von HOME, auch nach Rueckkehr aus einer App). */
    void intro() { sweepStart = caps.sweep ? std::max<int64_t>(1, now) : 0; }
    bool introRunning() const { return sweepStart != 0; }
    /** v2.10: Signaturmarke an der Bandspitze (statisch, folgt nur dem Band). */
    void drawTip(Canvas& c, const FlowRail& r);
    void press(float l, float t, float r, float b, float x, float y, int64_t at);
    bool drawRipple(Canvas& c);
    void cancelRipple() { ripStart = 0; }
    void hidden() { pageStart = 0; sweepStart = 0; ripStart = 0; clearLive(); }
    // ---- v2.13 Spiel-Ebene (flow_game.cpp)
    const Face* face = nullptr;   // Schrift der Einblendungen (vom Painter je Bild gesetzt)
    uint32_t bg = 0xFF000000;
    /** Messwert eines Bildes (angezeigter Wert); valid = false setzt die Basis zurueck (kein Delta nach Luecken). */
    void metric(int met, float v, bool valid);
    /** Bildschritt der Spiel-Ebene: Herzschlag (Drehzahl), Echo, Skalentreffer, Kette (CAN-Beschleunigung, Tempo). */
    void game(float rpm, bool rpmOk, float kmh, float accel);
    /** Zeichnet Herzschlag, Echo, Skalentreffer, Deltas, Funken (und die Kette, wenn a.chip). @return laeuft weiter. */
    bool drawGame(Canvas& c, const FlowRail& r, const FlowAnchors& a);
    int activePops() const; int activeSparks() const;
    int streakLevel() const { return stLevel; }
    float streakProgress() const { return stSmooth * 1000.f / FLOW_STREAK_STEP_MS; }
    /** Nur Vorschaubilder: eingefrorene Spielszene (Deltas, Funken, Echo, Kette x3). */
    void previewGame(const FlowAnchors& a);
    int activeParticles() const;
    /** Nur Vorschaubilder (Offscreen/Host): eingefrorener Zustand einer Fahrsituation statt Zeitverlauf. */
    void preview(float u, float accel, float tqRate, const FlowBar& b);
    float impulseShown() const { return impVis; }
    int64_t now = 0;

  private:
    void clearLive();
    void spawn(int kind, float u, float v, float life, float len);
    float rnd();
    void gradStroke(Canvas& c, const FlowRail& r, float u0, float u1, uint32_t c0, uint32_t c1, float w);
    // v2.10 Signaturen (flow_sig.cpp)
    bool classicSweep(Canvas& c, const FlowRail& r, float e, bool firstPass);
    void introNeon(Canvas& c, const FlowRail& r, float e);
    void introPrisma(Canvas& c, const FlowRail& r, float e);
    void introLights(Canvas& c, const FlowRail& r, float e);
    void introGloss(Canvas& c, const FlowRail& r, float e);
    void introHud(Canvas& c, const FlowRail& r, float e);
    void particle(Canvas& c, const FlowRail& r, const FlowParticle& p, uint32_t pc, float a);
    void impulseShape(Canvas& c, float cx, float y, float half, float x);
    void rippleShape(Canvas& c, float u, float rad);
    void pageShape(Canvas& c, uint32_t bg, float e);
    void diamond(Canvas& c, float x, float y, float rx, float ry, uint32_t col);
    void chevron(Canvas& c, float x, float y, float h, float dir, uint32_t col, float w);
    void brackets(Canvas& c, float l, float t, float r, float b, float arm, uint32_t col, float w);
    int64_t last = 0; float dt = 0;
    // Spur (Ringpuffer)
    static const int TN = 48;
    int64_t tT[TN] = {}; float tU[TN] = {}; int tN = 0, tHead = 0;
    float uCur = -1;
    // Impuls
    float impTarget = 0, impVis = 0; bool impValid = false;
    // Last
    float tqPrev = NAN, tqRate = 0, tqNow = 0, tqMax = 160; bool tqOk = false; float edgeVis = 0;
    // Partikel
    FlowParticle pool[FLOW_MAX_PARTICLES] = {};
    float bandAcc = 0, loadAcc = 0; uint32_t seed = 0x9E3779B9u;
    // Bedienung
    int64_t pageStart = 0, sweepStart = 0, ripStart = 0;
    float ripL = 0, ripT = 0, ripR = 0, ripB = 0, ripX = 0, ripY = 0;
    Path pth, clip, sig;
    // v2.13 Spiel-Ebene
    float mBase[MET_COUNT] = {NAN, NAN, NAN, NAN, NAN, NAN}; int64_t mLast[MET_COUNT] = {};
    FlowPop pops[FLOW_MAX_POPS] = {};
    FlowSpark sparks[FLOW_MAX_SPARKS] = {};
    float beatPhase = 0; int64_t beatT[3] = {}; int beatHead = 0; bool beatOn = false;
    int64_t echoStart = 0, echoNext = 0; bool echoBurst = false;
    int lastTick = -1; int64_t tickT = 0; float tickU = 0; bool tickBurst = false;
    float stSmooth = 0; int stLevel = 0; int64_t stUpT = 0, stBreakT = 0; bool stUpBurst = false, stBreakBurst = false, stShow = false;
    void clearGame();
    void pop(int met, float d);
    void burst(float x, float y, int n, float dir, float spread, bool alt);
    void sparkShape(Canvas& c, const FlowSpark& s, float a);
    void beatShape(Canvas& c, float x, float y, float e);
    void echoShape(Canvas& c, const FlowRail& r, float e);
    void popDraw(Canvas& c, const FlowPop& p, float x, float y, float rise);
    bool chipDraw(Canvas& c, float x, float y);
};

/** Text fuer Diagnose/Http: eingestellte und wirksame Stufe, Thermik, Bildzeit-Absenkungen. */
std::string flowDescribe(int userLevel, bool calm, const FlowGovernor& g);

}  // namespace k706
