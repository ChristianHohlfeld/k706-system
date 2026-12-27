#include "progress.h"

namespace k706 {

const MilestoneInfo MILESTONES[MS_COUNT] = {
    {MS_TARGETS, "Startrampe", "Alle drei Startkacheln belegt", "Tipp-Welle als Ring"},
    {MS_DAYNIGHT, "Tag & Nacht", "Cockpit-Designs übernommen", "Doppelter Lichtlauf"},
    {MS_COLOR, "Eigene Farbe", "Eigene Akzentfarbe gespeichert", "Zweiton-Spur"},
    {MS_DIAG, "Unter der Haube", "Diagnose geöffnet", "Kometen-Funken"},
    {MS_LOGBOOK, "Logbuch", "Erste Fahrt privat aufgezeichnet", "Lichtlauf mit Zielflagge"},
    {MS_NIGHT, "Nachtschicht", "Display folgt dem Kombi-Dimmer", "Nachtglut am Impuls"},
};

uint32_t progressUpdate(uint32_t have, const ProgressInput& in) {
    uint32_t n = have & MS_ALL;
    if (in.targetsSet >= 3) n |= MS_TARGETS;
    if (in.designsApplied) n |= MS_DAYNIGHT;
    if (in.customColor) n |= MS_COLOR;
    if (in.diagOpen) n |= MS_DIAG;
    return n | (have & ~(uint32_t)MS_ALL);
}

int progressCount(uint32_t have) { int n = 0; for (int i = 0; i < MS_COUNT; i++) n += (have >> i) & 1; return n; }

int progressCosmetics(uint32_t have, uint32_t seen, uint32_t off) { return (int)(have & seen & ~off & MS_ALL); }

bool StandstillGate::update(int64_t standSince, int64_t lastSample, bool kombiOff, int sess, int64_t now, int64_t gapMs) {
    bool sessionChanged = session != -1 && sess != session;
    session = sess;
    if (standSince <= 0 || lastSample <= 0 || kombiOff || sessionChanged || lastSample < standSince || now - lastSample > gapMs || now < lastSample) {
        since = 0;
        return false;
    }
    since = standSince;
    return lastSample - standSince >= HOLD_MS;
}

}  // namespace k706
