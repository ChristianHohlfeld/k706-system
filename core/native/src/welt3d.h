// welt3d.h – Naht zwischen Cockpit (Astras drei Cockpits) und 3D-Fahrt (Kern-Engine) in libk706.
// Besitzer der Umsetzung (welt3d.cpp): Strang d. Das Cockpit (Strang e) ruft nur auf.
// Diese Datei ist in beiden Worktrees gleich; Änderungen nur additiv und nur über den Koordinator.
#pragma once
#include <cstdint>
namespace welt3d {

// Ergebnis für die Komposition: GL-Textur mit dem Bild der Fahrt (RGBA8, linear gefiltert,
// Ursprung unten links, Größe w x h in Bildpunkten = FBO-Größe aus Astras Profile.json).
// da == false: es gibt (noch) kein Weltbild (kein Fix, keine Kartendaten, 3D aus, Schutz aktiv, kein GLES3)
//              -> das Cockpit zeigt Astras Zustand ohne Welt (Grundfläche + Text aus grund()), nie ein erfundenes Bild.
struct Bild { unsigned tex = 0; int w = 0, h = 0; bool da = false; bool neu = false; };

// Im GL-Thread, einmal je Cockpit-Bild, VOR der Komposition. look: 0 Violett, 1 Peilstation, 2 Flutlicht.
// fbo_w/fbo_h: 640x360 (Violett, Flutlicht) bzw. 368x260 (Peilstation). Zeichnet nur, wenn sich die Welt
// geändert hat (Stand: nichts). neu == true: Texturinhalt hat sich seit dem letzten Aufruf geändert.
// Danach ist der GL-Zustand (FBO-Bindung, Viewport, Blend, Depth, Scissor, Programm, Texturen) wie vor dem Aufruf.
Bild bild(int look, bool dunkel, int fbo_w, int fbo_h);

// true, solange die Welt sich bewegt oder nachlädt -> das Cockpit soll weiter Bilder anfordern (beim Laden 30 je Sekunde, in Fahrt je Displaytakt: faehrt());
// false: Stand, kein neues Bild nötig (Energie).
bool bewegt();
// 2.22.5: true, solange das Fahrzeug faehrt -> ein Bild zu jedem Displaytakt (bildtakt.h)
bool faehrt();

// 2.22.1 (B6, additiv): Zeit in ms, bis die ruhende Welt fehlende Kacheln noch einmal holen will; INT64_MAX = nichts geplant.
// Das Cockpit braucht dann ein Bild, sonst sieht im Stand niemand nach.
int64_t frist();

// Kurzer deutscher Grund, wenn da == false (z. B. "Kein GPS", "Keine Kartendaten", "3D pausiert: Gerät warm"); sonst "".
const char* grund();

// 2.22 (additiv): true, solange der Waermeschutz die Welt angehalten hat. Das Cockpit meldet das im Meldungsfeld;
// das Fenster selbst zeigt nie einen Hinweistext (grund() ist seit 2.22 nur noch Diagnose).
bool waermepause();

// 2.22.1 (additiv): true, solange es dauerhaft kein Weltbild geben kann – 3D-Fahrt abgeschaltet, Waermepause, kein GLES 3,
// Profil oder Puffer fehlen. Das Cockpit zeigt dann im Fenster die Karte von oben (Gebaeude aus denselben Kacheln) statt
// Himmel und Boden. false in kurzen Uebergaengen (Vorbereitung, Miniaturen) und solange ein Weltbild steht.
bool ersatz();

// 2.22.1 (B5, additiv): das letzte fertige Weltbild, auch wenn die Welt abgeschaltet oder angehalten ist; da == false, wenn es
// keines gibt. Ueberbrueckt im Cockpit die Zeit, bis die erste Kachel der Karte von oben gelesen ist. Aendert nichts.
Bild letztes();

// Quellenzeile(n) der aktiven Datenpakete für Astras Fußzeile, UTF-8, Läufe mit '\n' getrennt (höchstens 2).
const char* quellen();

// Kontextverlust / Cockpit verlassen: GL-Namen verwerfen bzw. Welt anhalten (Speicher frei, kein Netz).
void gl_verloren();
// 2.22.1 (B2, B3): Solange der Kartenwechsel laeuft (150 ms), steht das gehaltene Weltbild, ohne dass die Engine arbeitet.
// Ohne gehaltenes Bild ohne Wirkung. Danach baut die Engine die Welt auf; bis sie steht, bleibt das gehaltene Bild.
void kartenwechsel(bool laeuft);
void pause(bool an);

}  // namespace welt3d
