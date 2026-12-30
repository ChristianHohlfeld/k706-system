// v2.19 Streckenkarte: Fahrtgeometrie (Archiv + Live-Ring) und Zustand der Kartendarstellung im Painter.
//  - TripGeo: unveraenderliches, fertig berechnetes Paket (Spur in lokalen Metern, Befund) – gebaut auf dem JNI-/Fahrdaten-
//    Thread, nie im Zeichenpfad. Anfrage-Nr. und Fahrt-ID wie bei setLines 6; fremde Pakete verwirft der Painter.
//  - TripLive: RAM-Ring (hoechstens 180 Messungen) der laufenden Fahrt, 1 Hz aus Fahrdaten (nur bei Aufzeichnung mit GPS);
//    beim Oeffnen der laufenden Fahrt mit dem bestaetigten Archiv nach monotoner Zeit zusammengefuehrt (jeder Punkt einmal).
//    GPS aus -> Ring sofort verworfen. Keine Dateien, kein Log mit Positionen.
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "osmmap.h"
#include "tripgeo.h"

namespace k706 {

enum { TG_LIVE = 1, TG_PAUSED = 2, TG_DAMAGED = 4, TG_GPSOFF = 8, TG_ENDPOINTS = 16, TG_NOREC = 32 };

struct TripGeo {
    int req = 0; std::string id; int flags = 0;
    int64_t durMs = -1; double totalKm = -1;
    LocalPlane plane;
    GeoTrack track;
    GeoInfo info;
    // Live (nur TG_LIVE)
    int64_t fixAt = 0;              // uptime des juengsten frischen Fixes (0 = noch keiner)
    float gpsKmh = NAN;             // juengstes GPS-Tempo (NaN = keins)
    uint64_t seq = 0;               // monotone Folge je Fahrt
};

/** Archivpaket bauen (JNI-Thread). keepPlane: Ursprung beibehalten (Live), sonst Mitte der Huelle. */
std::shared_ptr<TripGeo> tripGeoMake(int req, const std::string& id, int flags, int64_t durMs, double totalKm,
                                     const std::vector<GeoIn>& in, const LocalPlane* keepPlane = nullptr);

class TripLive {
  public:
    static TripLive& get();
    /** Geoeffnete Fahrt (JNI tripGeo): Archivteil merken; laufende Fahrt mit dem Ring zusammenfuehren. */
    std::shared_ptr<TripGeo> open(int req, const std::string& id, int flags, int64_t durMs, double totalKm, std::vector<GeoIn> in);
    /** 1 Hz: Messsatz (lat NaN = kein frischer Fix); fixAt = uptime der Messung (0 = keine). Neues Paket nur bei offener Fahrt
     *  und build (Karte sichtbar, K2); sonst nur geordnet anhaengen – das naechste sichtbare Paket enthaelt alles. */
    std::shared_ptr<TripGeo> fix(const std::string& id, const GeoIn& f, int64_t fixAt, bool gpsOn, bool build = true);
    /** Fahrtenbuch verlassen: kein Zusammenfuehren mehr (Ring laeuft weiter). */
    void close();
    int ringSize();
    int openSize();
    /** Karte der laufenden Fahrt ist gerade sichtbar (Render-Thread setzt, JNI liest; K2). */
    void setShown(bool v) { shown.store(v, std::memory_order_relaxed); }
    bool isShown() const { return shown.load(std::memory_order_relaxed); }
  private:
    std::shared_ptr<TripGeo> rebuild();
    std::mutex mu;
    std::string ringId; std::deque<GeoIn> ring;
    std::string openId; int openReq = 0, openFlags = 0; int64_t openDur = -1;
    std::vector<GeoIn> all; LocalPlane plane; int64_t lastFixAt = 0; float lastKmh = NAN; uint64_t seq = 0;
    std::atomic<bool> shown{false};
};

/** Painter-Zustand der Karte (nur Render-Thread). */
struct TripMapState {
    std::shared_ptr<const TripGeo> geo;
    uint64_t geoSeq = 0;
    // Live-Kamera
    LiveCam cam; std::string camId; int32_t camLastMs = -1; double camLat0 = NAN, camLon0 = NAN;
    int64_t moveFixAt = 0;            // Familiengeste bei neuem bewegten Fix
    int64_t reacquireAt = 0; bool wasLost = true;
    MapLoad load;                     // Notstufe nur aus dem Android-Thermalstatus (Geraetezustand)
    bool mapWas = false; int64_t shownAt = 0;   // K2: Karte wieder sichtbar seit (Pakete waren verdeckt ausgesetzt)
    bool cacheHeld = false;           // Kachel-Cache seit dem letzten Verlassen des Fahrtenbuchs benutzt (K4: trim)
    bool fast = false;                // im letzten Bild lief ein kurzer Uebergang (Geste/Blende) -> 30 Bilder/s
    // Strassen
    std::shared_ptr<const MapMesh> mesh; const MapMesh* argbFor = nullptr; uint32_t argbKey = 0; int64_t meshShownAt = 0;
    std::vector<uint32_t> roadArgb;
    MapReq req; bool reqValid = false; uint64_t reqIndexGen = 0;
    // Spur (Weltmeter), Kontur und Tempofarbe getrennt
    std::vector<float> olXY, trXY; std::vector<uint32_t> olC, trC; std::vector<uint8_t> trB;
    const TripGeo* trackFor = nullptr; double trackS = 0, trackCE = 0, trackCN = 0, trackHalf = 0; bool trackNight = true; float trackW = 0;
    std::vector<float> tipXY, tipOl; std::vector<uint32_t> tipC, tipOC;   // beweglicher Endabschnitt (live)
    // Archivansicht
    GeoView view; const TripGeo* viewFor = nullptr; float viewW = 0, viewH = 0;
    // Groessenwechsel
    bool bigShown = false; int64_t bigT0 = 0; float bigFrom = 0;
    // Quellenansicht der Karte (Tipp auf den Nachweis)
    bool sources = false;
    // Messung (Host/Diagnose): Zeichenzeit der Karte in µs, Ring der letzten 512 Bilder
    std::vector<float> costUs; size_t costI = 0;
    uint32_t trackBuilds = 0;         // Diagnose: Anzahl Spur-Triangulierungen (K3: hoechstens eine je neuem Paket/Ausschnitt)
    // Listenminiaturen: geparste Spuren je Text (kein split/atof pro Bild)
    struct Thumb { float ext = 0; bool partial = false; std::vector<std::vector<float>> segs; };
    std::vector<std::pair<std::string, std::shared_ptr<Thumb>>> thumbs;
    void reset() {
        geo.reset(); geoSeq = 0; cam = LiveCam(); camId.clear(); camLastMs = -1; camLat0 = camLon0 = NAN;
        moveFixAt = reacquireAt = 0; wasLost = true; fast = false; mapWas = false; shownAt = 0;
        mesh.reset(); argbFor = nullptr; reqValid = false; trackFor = nullptr; viewFor = nullptr; bigShown = false; bigT0 = 0; sources = false;
        // K4: grosse Puffer (lange Fahrt: einige MB) nicht ueber die Anzeige hinaus halten
        std::vector<float>().swap(olXY); std::vector<float>().swap(trXY); std::vector<uint32_t>().swap(olC); std::vector<uint32_t>().swap(trC);
        std::vector<uint8_t>().swap(trB); std::vector<uint32_t>().swap(roadArgb);
        std::vector<float>().swap(tipXY); std::vector<float>().swap(tipOl); std::vector<uint32_t>().swap(tipC); std::vector<uint32_t>().swap(tipOC);
    }
};

/** Liste: Miniatur "m<Ausdehnung m>;p<0|1>;<x,y x,y|...>" (0..10000 normiert, Nord oben) parsen. */
std::shared_ptr<TripMapState::Thumb> tripThumbParse(const std::string& s);

}  // namespace k706
