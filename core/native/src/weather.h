// v2.13 Wetter-Ebene des Cockpits (Chris: "Echtzeit-Wettereffekte an Geopositionen ... Schneefall, Graupel, Regen ...,
// am besten mit Wettereffekte an/aus im Einstellungsmenue").
//  Quelle: aktuelles Wetter an der (gerundeten) GPS-Position, von der Java-Huelle bei Open-Meteo abgefragt (Weather.java)
//  und als Zeilen geschoben (setLines 4). Dazu lokal und ohne Netz: Frost/Glaette aus der CAN-Aussentemperatur (<= 3 °C).
//  Effekte: Regen (Schlieren + Spritzer), Schnee (Flocken), Graupel/Hagel (springende Koerner), Nebel, Wolken, Sonne (Tag),
//  Sterne (Nacht), Gewitter (Blitz), Frost (Eisraender + Glitzern). Gekoppelt ans Auto: mit dem Tempo laufen Regen und
//  Schnee aus dem Fluchtpunkt auf den Fahrer zu (Fahrtwind), der Wind treibt quer zur Fahrtrichtung (GPS-Kurs).
// Liegt HINTER den Instrumenten (nach der statischen Ebene gezeichnet), nur im Cockpit-Bereich (unter der Kopfzeile, ueber den
// Kacheln). Fester Vorrat (WX_MAX Teilchen), keine Reservierung je Bild. Aus bei "Bewegung reduzieren" oder Thermik SEVERE;
// halbe Dichte bei Waerme/unbekannter Thermik/Bildzeit-Drosselung.
#pragma once
#include <cmath>
#include <cstdint>
#include "gfx.h"
#include "path.h"

namespace k706 {

/** Von Java geschobenes aktuelles Wetter (WMO-Code wie Open-Meteo "weather_code"). */
struct WeatherInfo {
    bool valid = false;
    int code = -1;                 // WMO 4677 (Open-Meteo)
    float rain = 0, snow = 0;      // mm/h Regen+Schauer, cm/h Schnee
    float cloud = 0;               // 0..100 %
    float wind = 0, windDir = 0;   // km/h, Herkunft in Grad (meteorologisch)
    float temp = NAN;              // °C (nur Anzeige)
    bool day = true;
    int ageMin = 0;
};

enum { WX_CLEAR = 1, WX_CLOUD = 2, WX_FOG = 4, WX_RAIN = 8, WX_SNOW = 16, WX_HAIL = 32, WX_THUNDER = 64, WX_FROST = 128, WX_STARS = 256 };
/** Mischung der Effekte aus dem Wetter (0..1 je Staerke). */
struct WxMix { int flags = 0; float rain = 0, snow = 0, hail = 0, cloud = 0, fog = 0, frost = 0; };
/** WMO-Code + Mengen -> Effekte (rein, Host-Test). outTemp = CAN-Aussentemperatur (NAN unbekannt). */
WxMix weatherMix(const WeatherInfo& w, float outTemp);
/** Kurzname des WMO-Codes (deutsch). */
const char* weatherLabel(int code);

class Weather {
  public:
    static const int WX_MAX = 160;
    /** Cockpit-Bereich (logische px): unter der Kopfzeile, ueber den Kacheln. */
    static constexpr float L = 0, T = 78, R = 1280, B = 566;
    /** density 0 = aus, 0,5 = gedrosselt, 1 = voll. kmh < 0 unbekannt, heading < 0 unbekannt. */
    void step(int64_t nowU, const WeatherInfo& w, float density, float kmh, float heading, float outTemp, bool night);
    /** @return true = bewegt sich (naechstes Bild nach nextMs()). fam = aktive Familie (v2.19 Abschnitt 9.5: Partikelstil),
     *  -1 = bisheriger Stil. */
    bool draw(Canvas& c, int fam = -1);
    int64_t nextMs() const;
    int flags() const { return mix.flags; }
    int active() const;
    void reset();
    /** Nur Vorschau/Host: Zeit vorspulen (Teilchen verteilt, Blitz sichtbar), keine Echtzeit. */
    void prewarm(float seconds, int64_t nowU);
    WxMix mix;

  private:
    struct P { float x, y, z, vx, vy, ph; float life; uint8_t type, on, bounced; };
    enum { PT_RAIN = 0, PT_SNOW = 1, PT_HAIL = 2, PT_SPLASH = 3 };
    P p[WX_MAX] = {};
    int64_t now = 0, last = 0; float dt = 0, clock = 0;
    float density = 0, speedF = 0, windX = 0;
    bool night = true, on = false;
    uint32_t seed = 0x2545F491u;
    int64_t thunderNext = 0, flashT = 0; float boltX = 0; uint32_t boltSeed = 0;
    Path bolt, tmp;
    float rnd();
    void spawn(P& q, int type, bool initial);
    void target(int type, int n);
    void update();
};

}  // namespace k706
