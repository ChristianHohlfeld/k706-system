// v2.19 Streckenkarte: Fahrtgeometrie (Archiv + Live-Ring) und Zustand der Kartendarstellung im Painter.
//  - TripGeo: unveraenderliches, fertig berechnetes Paket (Spur in lokalen Metern, Befund) – gebaut auf dem JNI-/Fahrdaten-
//    Thread, nie im Zeichenpfad. Anfrage-Nr. und Fahrt-ID wie bei setLines 6; fremde Pakete verwirft der Painter.
//  - TripLive: RAM-Ring (hoechstens 180 Messungen) der laufenden Fahrt, 1 Hz aus Fahrdaten (nur bei Aufzeichnung mit GPS);
//    beim Oeffnen der laufenden Fahrt mit dem bestaetigten Archiv nach monotoner Zeit zusammengefuehrt (jeder Punkt einmal).
//    GPS aus -> Ring sofort verworfen. Keine Dateien, kein Log mit Positionen.
#pragma once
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
    /** 1 Hz: Messsatz (lat NaN = kein frischer Fix); fixAt = uptime der Messung (0 = keine). Neues Paket nur bei offener Fahrt. */
    std::shared_ptr<TripGeo> fix(const std::string& id, const GeoIn& f, int64_t fixAt, bool gpsOn);
    /** Fahrtenbuch verlassen: kein Zusammenfuehren mehr (Ring laeuft weiter). */
    void close();
    int ringSize();
  private:
    std::shared_ptr<TripGeo> rebuild();
    std::mutex mu;
    std::string ringId; std::deque<GeoIn> ring;
    std::string openId; int openReq = 0, openFlags = 0; int64_t openDur = -1;
    std::vector<GeoIn> all; LocalPlane plane; int64_t lastFixAt = 0; float lastKmh = NAN; uint64_t seq = 0;
};

/** Painter-Zustand der Karte (nur Render-Thread). */
struct TripMapState {
    std::shared_ptr<const TripGeo> geo;
    uint64_t geoSeq = 0;
    // Live-Kamera
    LiveCam cam; std::string camId; int32_t camLastMs = -1; double camLat0 = NAN, camLon0 = NAN;
    int64_t moveFixAt = 0;            // Familiengeste bei neuem bewegten Fix
    int64_t reacquireAt = 0; bool wasLost = true;
    double dispTheta = 0; int64_t thAt = 0; bool thInit = false;     // angezeigter Kartenwinkel (Nordauslauf ab Laststufe 2)
    MapLoad load;                     // Abstieg bei Last (bleibt ueber Fahrten hinweg: Geraetezustand)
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
    // Listenminiaturen: geparste Spuren je Text (kein split/atof pro Bild)
    struct Thumb { float ext = 0; bool partial = false; std::vector<std::vector<float>> segs; };
    std::vector<std::pair<std::string, std::shared_ptr<Thumb>>> thumbs;
    void reset() {
        geo.reset(); geoSeq = 0; cam = LiveCam(); camId.clear(); camLastMs = -1; camLat0 = camLon0 = NAN;
        moveFixAt = reacquireAt = 0; wasLost = true; thInit = false;
        mesh.reset(); argbFor = nullptr; reqValid = false; trackFor = nullptr; viewFor = nullptr; bigShown = false; bigT0 = 0; sources = false;
    }
};

/** Liste: Miniatur "m<Ausdehnung m>;p<0|1>;<x,y x,y|...>" (0..10000 normiert, Nord oben) parsen. */
std::shared_ptr<TripMapState::Thumb> tripThumbParse(const std::string& s);

}  // namespace k706
