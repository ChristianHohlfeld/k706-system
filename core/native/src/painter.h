// Startbildschirm-Painter (Port von DashView.Painter, v2.5.16): HOME Eigen + Cockpit-Designs, Unterseiten, Touch.
// Laeuft ausschliesslich im Render-Thread. Daten kommen aus den nativen Quellen (car(), live(), limitWarn(),
// torque()) bzw. als von Java geschobene Werte (Prefs, HostInfo). Keine Datenlogik ausser der Darstellung.
#pragma once
#include "astra_cockpit.h"
#include "welt3d.h"
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "car.h"
#include "cockpit.h"
#include "gfx.h"
#include "limit.h"
#include "live.h"
#include "pal.h"
#include "flow.h"
#include "door.h"
#include "drive.h"
#include "family.h"
#include "fluid.h"
#include "motion.h"
#include "progress.h"
#include "ui.h"
#include "weather.h"
#include "tripmap.h"
#include "minimap.h"

namespace k706 {

/** FramePacer.delay (v2.5.15): 0 = naechster Displaytakt, sonst Verzoegerung in ms. */
int64_t framePacerDelay(float pxPerMs, float stepsPerMs);
/** Painter.hyst: angezeigte Stufe wechselt erst jenseits Stufengrenze + band. */
int hyst(int shown, float v, float step, float band);
/** 2.22.8 Drehzahlzahl: kleines Schwanken (unter SPRUNG) wird gemittelt, echte Aenderungen gelten sofort. */
struct DrehzahlRuhe {
    static constexpr float SPRUNG = 150, TAU_MS = 600;
    float wert = -1; int64_t at = 0;
    float schritt(float roh, int64_t now) {
        if (roh < 0) { wert = -1; return -1; }
        if (wert < 0 || now < at || now - at > 2000 || std::fabs(roh - wert) >= SPRUNG) wert = roh;
        else wert += (roh - wert) * (1 - std::exp(-float(now - at) / TAU_MS));
        at = now; return wert;
    }
};
/** v2.8 Beifahrer-Zuordnung (wie Car.mapped): 1 = Bit aktiv, 0 = nicht, -1 = unbekannt/keine Zuordnung. */
int mappedBit(int code, int byteVal);
/** v2.15: Kachelflaeche der Familie (Studio-Geometrie). */
void tileRect3(int fam, int i, float& l, float& tp, float& r, float& b);

/**
 * 2.21 "Stand = kein Bild": Schluessel aller Werte, die HOME aus Fahrzeugmeldungen (MCU/CAN-Box) anzeigt – gerundet wie
 * angezeigt, Gueltigkeit zum Zeitpunkt now. Gleiche Meldungen ergeben denselben Schluessel und wecken den Renderer nicht.
 * Fristen (Ablauf von Messwerten, Gang, Tuer) plant HOME selbst; Standort/Tempolimit kommen ueber eigene Wege.
 */
uint64_t astraShownKey(const CarData& c, uint32_t driveKey, int64_t now, int pbelt = 0, int pseat = 0);
struct AstraDataGate {
    std::atomic<int> pbelt{0}, pseat{0};
    std::atomic<uint64_t> last{~0ull}, passed{0}, held{0};
    /** true = angezeigter Zustand hat sich geaendert (Bild anfordern); false = identisch (kein Bild). */
    bool changed(uint64_t key) { if (last.exchange(key) == key) { held++; return false; } passed++; return true; }
    /** Ausserhalb von HOME: naechste Meldung auf HOME fordert wieder ein Bild an. */
    void reset() { last.store(~0ull); }
};
AstraDataGate& astraDataGate();
/** Nur Host-Tests: Attrappe fuer das Weltbild (ersetzt welt3d::bild, solange gesetzt) – unabhaengig davon, welche
 *  welt3d-Umsetzung gebunden ist (schwache Leerdefinition oder die Engine). In der App immer nullptr. */
extern welt3d::Bild (*astraWeltAttrappe)(int look, bool dunkel, int w, int h);

class Painter {
  public:
    enum { HOME = 0, APPS = 1, DIAG = 2, SETTINGS = 3, PICK = 4, THEME = 5, DESIGNS = 6, GARAGE = 7, MYDESIGNS = 8, TRIPS = 9, TRIP = 10, VERSIONS = 11, MAP = 12 };   // 2.21: MAP = Vollbildkarte
    /** v2.9: Durchlaeufe fuer Offscreen-Bilder der Designauswahl (8 echte Miniaturen, je eine pro Bild, + Abschluss). */
    static constexpr int THUMB_PASSES = 4;   // v2.15: drei Familien-Miniaturen + Abschluss
    static constexpr int NONE = (int)0x80000000;
    Painter(Gfx& g, Fonts& f);
    ~Painter();

    /** Ein Bild: Canvas c ist noch nicht begonnen (Ebenen/Miniaturen werden vorher offscreen gebaut).
     *  @return 0 = naechstes Bild am Displaytakt, sonst Verzoegerung in ms. */
    int64_t draw(Canvas& c, int w, int h, bool animate, int sysTop);
    /** GL-Objekte verwerfen (Kontextverlust / Surface weg). */
    void dropGl();
    bool tripLayerReady() const { return tripLayer && tripLayerKey != 0; }   // Tests/Diagnose

    Prefs prefs;          // vom Renderer je Bild aktualisiert
    HostInfo host;
    CommandSink sink;
    bool interactive = false;
    bool hasForced = false; Pal forcedPal{};    // Offscreen-Vorschau theme=day|night
    int previewLimit = 0;                      // Offscreen-Vorschau limit=NN
    int previewFlow = 0;                       // v2.7 Vorschau der Live-Effekte: 1 = Beschleunigen, 2 = Verzoegern
                                               // v2.10: 3 = Zeitverlauf mit previewAccel (m/s²) statt CAN-Schaetzung
    float previewAccel = 0;
    int previewWeather = -1;                   // v2.13 Vorschau: WMO-Code (-1 = echtes Wetter), previewTemp = CAN-Aussentemperatur
    float previewTemp = NAN;
    Weather wx;                                // v2.13 Wetter-Ebene (hinter den Instrumenten)

    int mode = HOME, page = 0, pickSlot = 0, pressed = -1;
    float k = 1, ox = 0, oy = 0, ly0 = 0;
    float toLogicalX(float sx) const { return (sx - ox) / k; }
    float toLogicalY(float sy) const { return (sy - oy) / k + ly0; }
    int hitIndex(float x, float y) const;
    void down(float x, float y);
    bool drag(float x, float y);
    void release(bool fire);
    void clearFade() { fadeTile = -1; }
    void goHome() { mode = HOME; pressed = -1; clearFade(); }
    /** v2.7: Bildzeit (ms, Zeichnen ohne Swap) an den Flow-Waechter. */
    void frameCost(float ms);
    /** v2.7: Cockpit verborgen – laufende Effekte verwerfen (nichts nachholen). */
    // v2.11: beim Verbergen auch Stillstandsfreigabe (Befund 08) und Tuerverlauf/Restwinkel (Befund 13) verwerfen
    void hidden() { welt3d::pause(true); astraHud.hidden(); mini.pinch.on = false; mini.panning = false; mini.top.clear(); mini.topLuecken.clear(); mini.roh.clear(); mini.roh.shrink_to_fit(); mini.verborgen(mode == MAP); fensterBild.sparen(); fensterTop.clear(); fensterLuecken.clear(); if (brueckeBis > uptime()) brueckeBis = 0; TopService::get().ruhen(); multiTouch = true; fx.hidden(); fxMode = -1; stand.reset(); standOk = false; resetDoors(); if (liveOwner) TripLive::get().setShown(false); tmap.mapWas = false; }
    Flow fx;
    bool flowDrew = false;          // letztes Bild hatte Flow-Effekte (Waechter zaehlt nur diese)
    bool back();
    void openDesigns();
    int style = ST_CUSTOM;
    Pal t;
    /** Vollstaendigen Prefs-Satz aus Java uebernehmen (ohne Rueckmeldung). */
    void edit2(const std::string& spec) { applyPrefs(spec); }
    Fonts& fonts() { return F; }

      /** Tests: Standort, Kurs und Kartenkamera zu einer vorgegebenen Zeit rechnen, ohne zu zeichnen. */
    void testSchritt(int64_t jetzt) { nowE = nowU = jetzt; miniStep(true); }
private:
    struct Hit { float l, t, r, b; std::function<void()> a; };
    Gfx& g; Fonts& F;
    std::vector<Hit> hits;
    int64_t nowU = 0, nowE = 0;
    CarData cd;
    // ---- Hilfen
    TextStyle ts(const Face& f, float size, Align a, float spacing = 0) const { TextStyle s; s.face = &f; s.size = size * f.zoom; s.align = a; s.spacing = spacing; return s; }
    void text(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t col, Align a, float spacing = 0);
    float measure(Canvas& c, const std::string& s, const Face& f, float size, float spacing = 0);
    std::string cut(Canvas& c, const std::string& s, float max, const Face& f, float size);
    void rrect(Canvas& c, float l, float tp, float r, float b, float rad, uint32_t col);
    void srrect(Canvas& c, float l, float tp, float r, float b, float rad, uint32_t col, float w);
    void ln(Canvas& c, float x0, float y0, float x1, float y1, uint32_t col, float w, Cap cap = CAP_ROUND);
    void circle(Canvas& c, float x, float y, float r, uint32_t col);
    void ring(Canvas& c, float x, float y, float r, uint32_t col, float w);
    void hit(float l, float tp, float r, float b, std::function<void()> a);
    void edit(const std::string& spec);
    void applyPrefs(const std::string& spec);
    void openTile(int i);
    void loadApps();
    // ---- Eigen
    Path band;
    void buildBand();
    static float bx(float t) { return 52.f + 1176.f * t; }
    static float by(float t) { return 152.f + 146.f * (float)std::pow(std::max(0.f, 1.f - t / 0.52f), 2.8); }
    static float unit(float kmh) { return std::max(0.f, std::min(1.f, kmh / 180.f)); }
    bool header(Canvas& c);
    bool slot(Canvas& c, bool driveShown = false);
    bool logo(Canvas& c, float target);
    void pill(Canvas& c, const std::vector<std::string>& s, uint32_t col);
    void toast(Canvas& c, float a);
    void bonus(Canvas& c);
    float toastAlpha() const;
    bool toastAllowed() const;
    void separators(Canvas& c);
    void drawStatic(Canvas& c);
    void tile(Canvas& c, int i, uint32_t bgc, uint32_t ic);
    void ensureLayers(int w, int h);
    bool rpmBand(Canvas& c, bool animate, const LimitState& ls);
    bool speed(Canvas& c, bool animate, const LimitState& ls);
    void sign(Canvas& c, int L, int overBy, uint32_t warn, bool strong, bool held, bool zone, uint32_t ok);
    bool history(Canvas& c);
    bool load(Canvas& c, bool animate);
    bool loadStep(bool animate);
    bool right(Canvas& c, bool animate);
    float tankStep(float fuel, float cap, bool animate);
    void tank(Canvas& c, float frac, bool animate);
    void slosh(bool animate);   // v2.14: Schwapp-Physik (Eigen-Tank und Maxim-Behaelter)
    void liquidFill(Canvas& c, float frac, float l, float tp, float rr, float b, const Path& clip, const Shader& liq, uint32_t surf, bool rectSurface);
    bool tiles(Canvas& c);
    LimitState limitState();
    int histCopy();
    // ---- Designs
    std::unique_ptr<Cockpit> ck;
    TexRef psStatic, psAccent; int psKey = -1;
    void ensurePresetLayers(int w, int h);
    bool presetHome(Canvas& c, bool animate, bool headless);
    bool presetHeader(Canvas& c);
    bool presetTiles(Canvas& c);
    int64_t presetNext = 0;
    // ---- Seiten
    void appGrid(Canvas& c);
    void navBtn(Canvas& c, float x, bool left, bool on, std::function<void()> a);
    void subHeader(Canvas& c, const std::string& title, std::function<void()> back);
    // 2.22.4 Formen der Nebenseiten je Design (formen.cpp): Flaeche = grosse Gruppe, Zeile = Feld darin
    enum Feld { FLAECHE, TASTE, ZEILE, AKTIV };
    uint32_t feld(Canvas& c, float l, float tp, float r, float b, Feld art, bool gedrueckt = false);
    void farbFeld(Canvas& c, float l, float tp, float r, float b, uint32_t col);
    void feldRand(Canvas& c, float l, float tp, float r, float b, uint32_t col, float w);
    void schalter(Canvas& c, float x0, float x1, float cy, float hh, bool an, bool aktiv = true);
    void tastenText(Canvas& c, const std::string& s, float x, float tp, float b, float size, uint32_t col, float maxW = 0);
    const Face& kopfSchrift() const;
    void settings(Canvas& c);
    void themeEditor(Canvas& c);
    void designs(Canvas& c, bool headless);
    void myDesigns(Canvas& c, bool headless);
    /** v2.15: Familienmuster (Grund, Akzent, Spitze) eines gespeicherten Designs. */
    void famSwatch(Canvas& c, float x, float y, int fam, bool night, bool colorOn, uint32_t color);
    int draftFam = 0, draftTheme = 0;                 // Entwurf der Designseite (erst "Übernehmen" speichert)
    TexRef thumbs3[3]; uint64_t thumb3Key = 0; int64_t effectStart = 0;
    void cardButton(Canvas& c, float l, float tp, float r, float b, const std::string& label, bool primary, bool enabled, std::function<void()> a);
    // ---- v2.15 Fahrtenbuch (Abschnitt 5): Liste und Fahrt mit fuenf Reitern, Daten nur lesend aus Java (setLines 5/6/7)
  public:
    struct TripRow { std::string id, date, span, route, km, dur, avg, cost, liters, st, stText, thumb; };
    struct TripSeries { std::string key, label, unit, maxText; int64_t dur = 0; float lo = 0, hi = 1; std::vector<float> mn, mx; };
    struct TripEv { std::string rel, clock, text, origin, kind; };
    struct TripKV { std::string k, v; bool accent = false; };
    struct TripDetail {
        int req = -1; std::string id, state, head, sText, sDetail; bool sCaution = false;
        std::vector<TripKV> O, FQ, FP, Q, F; std::string kBig, kSub, route, rFirst, rLast, rNote, fbAmount, fbQuality, fm;
        std::vector<TripSeries> P; std::vector<TripEv> E; std::vector<TripEv> X; std::vector<std::string> FS;
    };
    int tripOffset = 0, tripTotal = 0, tripTop = 0, tripReq = 0, tripTab = 0, tripSeries = 0, tripSheet = 0;
    std::string tripState, tripHint, tripId;
    std::vector<TripRow> tripRows;
    TripDetail trip;
    int64_t tripCursorMs = -1, tripWinAsked = -1, tripWinAt = 0; int tripWinReq = 0;
    std::string tripWinRel, tripWinClock; std::vector<TripKV> tripWin;
    float tripScroll = 0, tripEvScroll = 0, tripMwScroll = 0, tripSheetScroll = 0, tripSheetMax = 0;
    bool tripRaw = false, tripBig = false;
    /** v2.16 Fahrt loeschen in zwei Schritten (an die Fahrt-ID gebunden, beim Loslassen verbraucht, 4 s). */
    std::string tripDelId; int64_t tripDelT = 0;
    void tripDeleteTap();
    bool tripDeletable() const;
    uint64_t tripListSeen = 0, tripDetailSeen = 0, tripWindowSeen = 0;
    int dragKind = 0; float dragY0 = 0, dragS0 = 0;
    void openTrips();
    void openTrip(const std::string& id);
  private:
    void tripsPage(Canvas& c);
    void tripPage(Canvas& c);
    void tripParse();
    void tripBg(Canvas& c);
    void tripBgDraw(Canvas& c);         // v2.19: Inhalt des Fahrtenbuch-Hintergrunds (direkt oder in die Ebene)
    void tripHeader(Canvas& c, const std::string& title, std::function<void()> back, float right = -1, const std::string& sub = "", bool stacked = false);
    void tripNoGps(Canvas& c, float cx, float cy, float s, uint32_t col);
    void tripTabs(Canvas& c);
    void tripOverview(Canvas& c);
    void tripPlot(Canvas& c);
    void tripEvents(Canvas& c);
    void tripValues(Canvas& c);
    void tripFuel(Canvas& c);
    void tripAskWindow(int64_t ms);
    float tripB() const { return form() == FAM_MAXIM ? 1005.f : 1160.f; }
    // ---- v2.19 Streckenkarte (Astra-Vorgabe Stufe 1): gemeinsamer Kartenrenderer in Displaypixeln (tripmap.cpp)
  public:
    /** Geometriepaket (JNI tripGeo / Live-Ring); fremde Fahrt oder Anfrage wird verworfen. */
    void tripGeoIn(std::shared_ptr<const TripGeo> g);
    TripMapState tmap;
  private:
    struct MapBox { float x, y, w, h, legend; bool big; };
    bool tripMap(Canvas& c, const MapBox& b);
    void tripMapSources(Canvas& c);
    void tripData(Canvas& c, bool live);
    void tripBigHead(Canvas& c, float l, float tp, float w, float h);
    void tripThumb(Canvas& c, const std::string& enc, float l, float tp, float w, float h, uint32_t col, uint32_t halo);
    float tripRowH() const { return form() == FAM_APEX ? 166.f : 182.5f; }
    bool tripIsLive() const;
    int64_t tripNext = 1000, tripLiveAsk = 0;
    // Trefferflaechen in einem verkleinerten Seitenbehaelter (Systemleiste) und in Displaypixeln
    float hs = 1, hox = 0, hoy = 0;
    void hitD(float l, float tp, float r, float b, std::function<void()> a) { hit(l * 1.25f, tp * 1.25f, r * 1.25f, b * 1.25f, std::move(a)); }
    std::string styleName(int i) const;
  public:
    /** v2.11 (Gegencheck 10): Loeschbestaetigung an Zeile + Listenrevision gebunden, beim Loslassen sofort verbraucht. */
    static constexpr int64_t DEL_ARM_MS = 4000;
    int delArm = -1; int64_t delArmT = 0; std::string delArmRev;
    void deleteTap(int row, const std::string& rev);
  private:
    void diag(Canvas& c);
    bool garage(Canvas& c);
    // ---- v2.18 Was ist neu: Aenderungsprotokoll je Version (Java Changelog, setLines 8), nur lesend, scrollbar
  public:
    struct VerCard { std::string name, code, date, title; std::vector<std::string> raw; std::vector<std::vector<std::string>> items; float h = 0; };
    std::vector<VerCard> verCards; std::string verInstalled, verInstalledCode;
    float verScroll = 0, verContentH = 0;
    uint64_t verKey = ~0ull;
    static std::vector<VerCard> verParse(const std::vector<std::string>& l, std::string& installed, std::string& code);
  private:
    void versionsPage(Canvas& c);
    std::vector<std::string> wrap(Canvas& c, const std::string& s, float maxW, const Face& f, float size);
    void badge(Canvas& c, float cx, float cy, float r, int i, bool have, float reveal);
    void segmented(Canvas& c, float l, float tp, float r, float b, const char* const* labels, int n, int sel, bool on, std::function<void(int)> a);
    void toggle(Canvas& c, float l, float tp, float r, float b, const std::string& label, bool v, bool on, std::function<void()> a);
    void unseenDot(Canvas& c, float x, float y);
    // ---- v2.9 Tuerstatus (Astra Rev. 2): Symbol links vom VW-Zeichen, einmalige Bewegung neu geoeffneter Seitentueren
    DoorGlyph doorGlyph;
    DoorSignal doorPrev; bool doorLive = false;
    int64_t doorStart[4] = {}; float doorAmp[4] = {}, doorDur[4] = {};
    /** pal/ox/oy: 2.21-Cockpits zeichnen das Symbol in den Farben des Themes auf ihrer Traegerflaeche (sonst Kopfzeile 530/11). */
    bool doorStatus(Canvas& c, bool animate, int64_t& next, const Pal* pal = nullptr, float ox = 530, float oy = 11);
    /** 2.21: Meldung fuer HOME wie das Meldungsfeld von 2.20 (slot): 1 kritisch, 2 Hinweis, 3 Toast, 0 nichts. */
    int homeNotice(std::string& out, float& alpha);
    uint64_t noticeKey = ~0ull;
    int doorSession = -1, doorStyle = -1; bool doorNight = false;
    void resetDoors() { doorLive = false; doorPrev = DoorSignal(); for (int i = 0; i < 4; i++) { doorAmp[i] = 0; doorStart[i] = 0; } }
    // ---- v2.15 Familien (Astra Rev. 3): HOME Apex/Maxim/Nitro, Fahrfluss, 2D-Tank
  public:
    int fam = FAM_APEX;
    /** 2.22.3: Form der Seiten (Karten, Reiter, Schrift) passend zum Cockpit-Theme: Violett-Neon kantige Platten, Vektor flache Linien, Flutlicht Schraegen. */
    int form() const { return kartenStil(fam); }
    uint32_t rot() const { return t.night ? 0xFFF74151 : 0xFFBA1638; }   // Flutlicht: rote Kante des Cockpits
    const Face& kantig() const { return form() == FAM_MAXIM ? F.flut : F.face[F_BARLOW_BI]; }
    FamResolved fr3; FamPal P3{};
    FlowMotion motion;
    FluidState fluid; FluidMask fmask; FluidView fview;
  private:
    struct H3;
    TexRef famLayer; uint64_t famKey = 0; int64_t famNext = INT64_MAX, fluidAt = -1;
    TexRef tripLayer; uint64_t tripLayerKey = 0; bool tripLayerOk = false;   // v2.19: Fahrtenbuch-Hintergrund als Ebene
    bool liveOwner = false;           // K2: Bildschirm-Painter (animate), nicht die Offscreen-Bilder
    float hcRect = -1;
    void famStatic(Canvas& c, bool headless);
    void ensureFamLayer(int w, int h, bool headless);
    bool famHome(Canvas& c, bool animate, bool headless);
    bool astraHome(Canvas& c, bool animate, bool headless);
  public:
    AstraCockpit astraHud;
  private:
    bool header3(Canvas& c, const H3& d);
    bool tiles3(Canvas& c);
    void chart3(Canvas& c, bool demo, float x, float y, float w, float h, float lw);
    void fluidDraw(Canvas& c, const H3& d, bool animate, int level);
    bool demoRender = false, demoEffect = false;   // Miniaturen der Designseite
    FlowMotion demoMotion; FluidMask demoMask[3];
    void sign3(Canvas& c, float cx, float cy, const H3& d);
    void fluidStep(bool animate, int level);
    static std::string clockNow3();
  public:
    void setPreviewClock(const std::string& value) { clockMin=INT64_MAX;clockText=value; } // deterministic host captures
    bool hasPreviewDrive = false; DriveView previewDrive;   // Offscreen-Vorschau/Host-Bilder: fester Zustand statt drive()
  private:
  public:
    void ico3(Canvas& c, float x, float y, int id, float w, uint32_t col, float sw);
    void vw3(Canvas& c, float x, float y, uint32_t col, float alpha);
    void textSX(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t col, Align a, float spacing, float sx);
    void textOutline(Canvas& c, const std::string& s, float x, float y, const Face& f, float size, uint32_t fill, uint32_t line, float r, Align a, float spacing);
  private:
    // ---- v2.7 Flow
    void flowFrame(bool animate);
    /** v2.13: Wetter-Ebene nach der statischen Ebene zeichnen. @return bewegt sich (wxNext gesetzt). */
    bool weatherBack(Canvas& c, bool animate);
    bool wxAnim = false;
    bool flowHome(Canvas& c, const FlowRail& r, const FlowBar& b, float u);
    float fxU = -1;
    bool fxHeadless = false;             // v2.13: Flow-Kette nur mit eigener Kopfzeile
    void progressStep();
    int fxMode = -1;
    bool fxDesignsApplied = false, standOk = false;
    StandstillGate stand;
    /** v2.11 (Befund 08): Stillstand aus Empfangszeiten; standEdit prueft beim Ausloesen erneut mit frischem Snapshot. */
    bool standNow(const CarData& c, int64_t now) { return stand.update(c.standSince, c.lastGroup2, c.kombiOff, c.session, now, STAND_GAP_MS); }
    void standEdit(const std::string& spec);
    int64_t garageOpen = 0; uint32_t garageReveal = 0;
    void group(Canvas& c, float l, float tp, float r, float b, const std::string& title);
    void line(Canvas& c, float x, float y, const std::string& k, const std::string& v);
    void button(Canvas& c, float l, float tp, float r, float b, const std::string& label, float size, std::function<void()> a);
    int sliderAt(float x, float y) const;
    void setSlider(int i, float x);
    bool ensureThumbs();
    TexRef thumbs[10]; size_t thumbFor = 0;   // Index Design * 2 + Nacht; 0/1 Eigen (Platzhalter), 8/9 Maxim
    int draftDay = 0, draftNight = 0;
    // ---- Symbole (Eigen)
    void tileIcon(Canvas& c, int i, float cx, float cy, uint32_t col);
    void battery(Canvas& c, float cx, float cy, uint32_t col);
    void wifi(Canvas& c, float cx, float cy, uint32_t col);
    void lock(Canvas& c, float cx, float cy, uint32_t col);
    void gnss(Canvas& c, float cx, float cy, uint32_t col);
    void modeIcon(Canvas& c, float cx, float cy, uint32_t col);
    void thermo(Canvas& c, float cx, float cy, uint32_t col);
    void pump(Canvas& c, float cx, float cy, uint32_t col);
    void torqueIcon(Canvas& c, float cx, float cy, uint32_t col);
    // ---- Zustand
    TexRef staticLayer, accentLayer; Pal layerPal{}; bool layerValid = false; int layerW = 0, layerH = 0, layerGen = -1;
    int gestureKey = NONE, reportedMode = -1;
    bool paceMoving = false; float pacePx = 0, paceSteps = 0;
    void pace(float pxPerMs, float stepsPerMs);
    void paceLive(Track& tr, float pxPerUnit, float stepsPerUnit);
    float rpmVis = -1; DrehzahlRuhe rpmRuhe;
    int spHyst = NONE, rpmHyst = NONE, nmHyst = NONE, kwHyst = NONE;
    int rpmKey = NONE, tempKey = NONE, fuelKey = NONE, voltKey = NONE;
    std::string rpmStr, tempStr, fuelStr, voltStr;
    float tankFrom = -1, tankTo = -1, tankVis = -1; int64_t tankAnim = 0; bool tankMoving = false;
    float tqVis = 0, kwVis = 0, maxTq = 160.f; int64_t tqT = 0; bool loadOk = false;
    int fadeTile = -1; int64_t fadeStart = 0;
    float logoVis = -1; int64_t logoT = 0;
    int64_t clockMin = -1; std::string clockText;
    // Verlauf (inkrementell, Astra-Fix 2)
    int64_t hT[Samples::CAP]; float hV[Samples::CAP]; int hN = 0; uint64_t hVer = ~0ull;
    int64_t gapStatsFor = -1, gapStatsAt = 0; float gapMaxCached = 1500.f;
    int64_t hcNow = INT64_MIN, hcFirst = 0, hcLast = 0; int hcN = -1, hcSeg = 0; float hcGap = -1;
    std::vector<Path> hcLine, hcArea; std::vector<float> hcDot;
    // Tank-Physik
    float slTheta = 0, slThetaV = 0, slWave = 0, slWaveV = 0, slPhase = 0, slLastAcc = 0, slLastLat = 0; int64_t slLastT = 0;
    Path liquid, surface, tankClip;
    // Touch
    float tapX = 0, tapY = 0; int dragSlider = -1; bool dragNight = false;
    std::vector<std::shared_ptr<Texture>> appIcons; uint64_t appIconsGen = ~0ull;
    // ---- 2.21 Minimap (HOME) und Vollbildkarte (MAP), minimap.cpp
  public:
    MiniState mini;
    bool miniSync = false;                 // Tests/Host-Bilder: Strassen synchron bauen, Standort auch offscreen lesen
    bool multiTouch = false;               // zweiter Finger seit dem letzten DOWN: kein Tipp
    int64_t touchDownAt = 0; float touchDownX = 0, touchDownY = 0, touchUpX = 0, touchUpY = 0;
    bool mapSources = false;               // Quellen-/Lizenzblatt der Vollbildkarte
    void touch2(int action, float x0, float y0, float x1, float y1);
    bool mapPan(int phase, float x, float y);
    void openMap();
    /** 2.21: Dauer des Wechsels Minimap <-> Vollbildkarte und Kartenflaeche bei Fortschritt e (0 = Minimap, 1 = Vollbild). */
    static constexpr int64_t MAP_SWITCH_MS = 150;
    bool mapSwitching = false;
    int64_t bildzeit() const { return nowU; }                // Tests: uptime des letzten Bilds
    static void mapSwitchRect(int fam, float e, float out[4]);
    void mapSwitch(Canvas& c, float e);
    void closeMap();
    void miniRecenter();
    void miniZoom(double factor);
    bool miniHome(Canvas& c, bool animate, bool demo);
    void miniMotionCut(FlowMotion& m) const;
    int64_t mapNext = INT64_MAX;
    std::string miniStatus(bool demo);     // leer = Strassen sichtbar; sonst ehrlicher Grund (Tests, Bericht)
    // ---- 2.22.1 (H1, H2): Draufsicht im 3D-Fenster, solange es kein Weltbild geben kann (3D abgeschaltet, Waermepause,
    // kein GLES 3). Gleiche Kacheln und Farben wie die kleine Karte, Fahrtrichtung oben, das Auto steht in der Mitte und die Karte
    // faehrt mit. Nie ein Text. @return true, wenn Kacheln gezeichnet wurden (sonst zeichnet der Aufrufer Himmel und Boden).
    static constexpr double FENSTER_K = 1.0;              // m je Rasterpunkt
    static constexpr float FENSTER_RAND = 96;
    KartenBild fensterBild; std::vector<TopService::Tile> fensterTop; std::vector<TopRect> fensterLuecken;
    bool fensterDa = false; float fensterX = 0, fensterY = 0;   // Draufsicht steht im Fenster; Lage des Autos darin (RP)
    bool fensterKarte(Canvas& c, float l, float t, float r, float b, bool animate, int64_t& next);
    int64_t brueckeBis = 0;                               // bis dahin steht ohne Kartenbild hoechstens das letzte Weltbild (B5)
    void fensterFrei() { fensterBild.resetGl(); fensterTop.clear(); fensterLuecken.clear(); fensterDa = false; }
  private:
    void mapPage(Canvas& c);
    void miniStep(bool live);
    void miniRoads(const MiniFrame& f, bool live);
    void miniRoadsDraw(Canvas& c, const MiniFrame& f);
    void miniTop(const MiniFrame& f, bool live);          // 2.22 Draufsicht aus den Kacheln der 3D-Fahrt
    void miniTopDraw(Canvas& c, const MiniFrame& f);
    void miniAuftrag(TopAuftrag& a, bool big) const;
    // 2.22.1: Kartenbild in Streifen (kleine Karte, Vollbild, 3D-Fenster ohne Weltbild), siehe KartenBild in minimap.h
    void miniSicht(KartenSicht& s, const MiniFrame& f);
    static constexpr float KARTE_GENUG = 0.25f;           // ab diesem Anteil am Kartenfenster gilt ein vorhandenes Bild als brauchbar
    static constexpr float KARTE_VERTRETEN = 0.6f;        // darunter springt das Bild der anderen Ansicht ein, wenn es deutlich mehr deckt
    static constexpr float KARTE_FAST = 0.98f;            // darunter fuellt das Bild der anderen Ansicht den offenen Rand
    void miniRuhe(Canvas& c);                             // kleine Karte waehrend des Kartenwechsels: fertiges Bild ohne Kartenarbeit
    static bool kartenRechteck(const KartenBild& B, const KartenSicht& s, float ks, float out[4]);
    float kartenDeckt(const KartenBild* B, const KartenSicht& s) const;   // Anteil des Kartenfensters unter dem sichtbaren Bild
    static constexpr int64_t KARTE_HALT_MS = 3000;        // so lange steht nach einem Sprung hoechstens das alte Kartenbild
    bool kartenHalt(KartenBild& B, KartenSicht& s, int64_t& next);
    int64_t kartenSchritt(KartenBild& B, const KartenSicht& s, const KartenBild* ersatz = nullptr);
    void kartenZeichne(Canvas& c, KartenBild& B, const KartenSicht& s, const KartenBild* ersatz = nullptr);
    const KartenSicht* miniKs = nullptr;                  // gesetzt, solange miniPaint das Kartenbild statt der Ecken zeichnet
    int mapLoadLevel() const;
    void miniPaint(Canvas& c, const MiniFrame& f, bool demo);
    void miniEcken(Canvas& c, const MiniFrame& f);        // 2.22.1: Vollbildkarte – Ecken, Rahmen mit Bedienung, drehende Windrose
    void miniRahmen(Canvas& c, const MiniFrame& f, bool demo);
    void miniRose(Canvas& c, const MiniFrame& f);
    void miniToggleIcon(Canvas& c, float x, float y, float w, bool inward);
    bool miniTex(const MiniFrame& f, uint64_t key, bool demo);
    static MiniFrame miniWeit(const MiniFrame& f);        // 2.22: Kartenfenster samt Verschieberand
    void miniGrid();
    int64_t miniMarker(Canvas& c, const MiniFrame& f, bool demo);
    int64_t miniView(Canvas& c, const MiniFrame& f, bool animate, bool demo);
    bool miniTapOk() const;
};

}  // namespace k706
