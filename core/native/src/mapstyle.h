// 2.21 Kartengestaltung (Astra „Streckenkarte v2“ und „Minimap“, 30.12.2026): gemeinsame Farben, Strassengewichte,
// Grund mit Raster, Randabblendung und Fahrzeugmarke fuer Streckenkarte, Minimap und Vollbildkarte.
//  - Alle Masse in Rasterpunkten (RP, Entwurf 1024 × 576); der Aufrufer skaliert einmal (× 1,25 bzw. Seitenmassstab).
//  - Die Marke ist ein Vektor-Nachbau des Atlas K706-Marker.png (feste Basis + drehbarer Pfeil); das Repo enthaelt keine PNGs.
#pragma once
#include <cstdint>
#include "gfx.h"
#include "osmmap.h"

namespace k706 {

/** Farben eines Modus (Theme × Dunkel/Hell) nach K706-Stile.json und Minimap-Tabelle (sRGB, ARGB deckend). */
struct MapLook {
    uint32_t land, land2;                 // Grund -> Mitte (ruhiges radiales Licht)
    uint32_t fine, mid, main, sep, rim;   // Strassen fein / normal / kraeftig, Trennkante, Spursaum
    uint32_t ac, hi;                      // Akzent, Hervorhebung
    uint32_t bg, plate, ink, sub, line, control;
    uint32_t route;                       // Navigationslinie (Minimap, nur bei bestaetigter Route – derzeit nie)
    bool night;
};
MapLook mapLook(int fam, bool night);

/** Deckende Mischung a -> b mit Anteil t (0..1), Alpha von a. */
uint32_t mapMix(uint32_t a, uint32_t b, float t);
/** Farbe mit Deckkraft a (0..1). */
uint32_t mapAlpha(uint32_t c, float a);

/** Strassenfarben je Klasse (MC_*): Schatten und Lichtlinie als deckende Vormischung (keine Ueberlagerung an Knoten). */
void mapRoadColors(const MapLook& L, uint32_t out[MC_N]);

/**
 * Rastertextur (eine Kachel = 80 RP Teilung: Punkte alle 20 RP mit 12 %, Passkreuze alle 80 RP mit 18 %) in Tinte des
 * Modus auf transparentem Grund; als Muster (REPEAT) mit Weltbezug gezeichnet. px = Texel je Kachelkante.
 */
void mapGridPixels(const MapLook& L, int px, std::vector<uint32_t>& out);

/** Radiales Grundlicht (land2 in der Mitte -> land bei 0,61 × W) auf die aktuelle Clipflaeche. */
void mapGround(Canvas& c, const MapLook& L, float l, float tp, float r, float b, float cx, float cy);
/** Raster als Muster: Teilung step (RP je 80er Kachel), Weltursprung bei (ox, oy) im Bild. */
void mapGrid(Canvas& c, const Texture* tile, float l, float tp, float r, float b, float step, float ox, float oy, float alpha = 1);
/** Randabblendung des Untergrunds (seitlich 10 %/max 35 %, oben/unten 18 %/max 54 %) in die Grundfarbe. */
void mapEdgeFade(Canvas& c, const MapLook& L, float l, float tp, float r, float b);

/**
 * Fahrzeugmarke im Ursprung (Aufrufer verschiebt): feste Basis (Halo, Scheibe, Theme-Zierde, nie gedreht) und Pfeil
 * (M0 −24 L17 17 L0 9 L−17 17 Z, dunkle Einfassung, weisser Rand 2 RP, facettiert) mit Kurs deg (Nord = 0, im Uhrzeigersinn).
 * sc = Massstab (Streckenkarte 1, Minimap 0,68 bzw. 0,635 Nitro, Navi 0,94). arrow = false: nur ein Punkt (Kurs unbekannt).
 * halo = Glimmen der Basis (Deko; bei „Bewegung reduzieren“ unveraendert, es ist ein Ruhebild).
 */
void mapMarkerBase(Canvas& c, int fam, bool night, float sc, bool halo = true);
void mapMarkerArrow(Canvas& c, int fam, bool night, float sc, bool arrow, float deg);
/** GPS-Verlust: offener grauer Standortring statt Basis und Pfeil. */
void mapMarkerLost(Canvas& c, const MapLook& L, float sc);

/** Pfeilfarben (hell / dunkel / Kontur) je Theme – auch fuer Randmarken. */
void mapArrowColors(int fam, uint32_t& lite, uint32_t& dark, uint32_t& edge);

}  // namespace k706
