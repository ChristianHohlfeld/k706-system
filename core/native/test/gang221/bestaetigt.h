// 2.21.0 R3: Hilfe fuer die Host-Tests. Seit R3 zeigt ein leeres Profil keine Zahl aus einem einzelnen
// Band mehr (das war Astras Gegenbeispiel: fremder 5. Gang auf FXQ-4). Tests, die das Verhalten NACH der
// Bestaetigung pruefen (Schaltimpuls, Veto, IMU, Speichern), starten deshalb mit diesem gelernten Stand:
// 2. bis 5. Gang je zweimal mit steigendem Tempo gefahren, dazwischen Stand. Der 1. Gang bleibt ungelernt.
#pragma once
#include "drive.h"
#include <string>

inline std::string confirmedBlob(float scale = 1) {
    k706::DriveState d;
    d.link(1, true, true);
    int64_t t = 1000;
    for (int visit = 0; visit < 2; ++visit) for (int g = 2; g <= 5; ++g) {
        d.onG2(t += 100, 800, 0, 1, false, 0);
        d.onG2(t += 100, 800, 0, 1, false, 0);
        float v = 11.f + g * 7.f;
        for (int i = 0; i < 18; ++i, v += .24f) d.onG2(t += 100, v * k706::GEAR_MID_DEFAULT[g - 1] * scale, v, 1, false, 0);
    }
    d.link(1, false, true);
    return d.exportModel();
}
