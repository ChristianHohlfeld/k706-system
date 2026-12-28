// v2.15 (Astra Rev. 3): genau drei Design-Familien Apex, Maxim, Nitro – jede in Hell UND Dunkel.
// Persistiert in Java als String cockpit_family_v1 (apex|maxim|nitro), an den Renderer als dichtes int 0/1/2 (prefsSpec
// "i:family="). Die alten Slot-IDs (ST_*, cockpit_day/night) bleiben nur fuer die Migration in Java; sie adressieren nie
// ein Dreier-Array. Helligkeit kommt ausschliesslich aus "theme" (0 Auto/systemNight, 1 Hell, 2 Dunkel).
#pragma once
#include <cstdint>
#include <string>
#include "pal.h"

namespace k706 {

enum { FAM_APEX = 0, FAM_MAXIM = 1, FAM_NITRO = 2, FAM_COUNT = 3 };

/** Rollen der Palette (Spezifikation Abschnitt 2, Reihenfolge wie die Tabelle). */
struct FamPal {
    uint32_t bg, panel, press, edge, ink, sub, a, b, tip, rail, key, sky, caution, danger, trail;
    bool operator==(const FamPal& o) const;
    bool operator!=(const FamPal& o) const { return !(*this == o); }
};

/** Sechs Basispaletten [Familie][0 Dunkel, 1 Hell] – exakt K706-Tokens.json. */
extern const FamPal FAM_BASE[FAM_COUNT][2];
extern const char* const FAM_NAME[FAM_COUNT];
extern const char* const FAM_ID[FAM_COUNT];
extern const char* const FAM_SIGNATURE[FAM_COUNT];

/** Dichter Wert 0..2; alles andere -> Apex (keine Alt-ID darf ein Dreier-Array adressieren). */
inline int famSanitize(int v) { return v >= 0 && v < FAM_COUNT ? v : FAM_APEX; }
int famParse(const std::string& s);      // "apex"/"maxim"/"nitro" -> 0..2, sonst -1

/** Ergebnis von resolveFamily: Familie, Helligkeit, vollstaendige Palette und Farbrevision (Cache-/Flow-/Gesten-Schluessel). */
struct FamResolved {
    int fam = FAM_APEX; bool night = true; FamPal p{}; uint32_t rev = 0;
};
/** theme 0 Auto (systemNight), 1 Hell, 2 Dunkel; colorOn/color = eigener Akzent dieser Familie. */
FamResolved resolveFamily(int fam, int theme, bool systemNight, bool colorOn, uint32_t color);
/** Palette mit eigenem Akzent: a ersetzt, b zu 25 % mit dem Akzent gemischt, Kontrast in linearem sRGB auf bg
 *  mindestens 3:1 (grafische Hinweise) – sonst ink. Nitro behaelt goldenen tip/dunklen key, Maxim den Burgundgrund. */
FamPal famPal(int fam, bool night, bool colorOn, uint32_t color);
/** Relative Leuchtdichte (WCAG, lineares sRGB) und Kontrastverhaeltnis. */
float famLuma(uint32_t c);
float famContrast(uint32_t a, uint32_t b);
/** Abbildung auf die bestehende Seitenpalette (Einstellungen, Logbuch, Garage, Apps, Diagnose, Farbwaehler, Toasts). */
Pal famToPal(const FamPal& p, bool night);
uint32_t famRev(int fam, bool night, bool colorOn, uint32_t color);

}  // namespace k706
