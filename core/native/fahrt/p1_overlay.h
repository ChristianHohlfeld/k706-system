// Text-Overlay in reinem GLES 3 (eigenes Programm, ein Draw Call), für die sichtbare Quellenangabe und die
// Messanzeige. Wird nach Kerns Bild auf Framebuffer 0 gezeichnet und stellt danach Kerns Annahmen wieder her.
#pragma once

namespace p1 {

bool overlay_init();
void overlay_stop();
void overlay_begin(int width, int height);
// x, y in Pixeln von oben links; px = Zeichenhöhe in Pixeln. Text in UTF-8. Hintergrund: dunkles Feld dahinter.
void overlay_text(float x, float y, float px, const char* utf8, const float rgba[4], bool hintergrund);
float overlay_breite(const char* utf8, float px);
void overlay_end();
// Farbe des Felds hinter dem Text (Standard: dunkel, 62 % deckend). Für P2-Themes.
void overlay_feld(const float rgba[4]);

// Feste Quellenangabe (unten links), muss in jedem Bild sichtbar sein.
void overlay_quellen(int width, int height);

}  // namespace p1
