// Spiel-Ebene des Cockpits, siehe flow.h: Herzschlag der Bandspitze im Drehzahltakt und Funken, je Design eigene Formen.
// v2.15 (Designrevision 3, Abschnitt 4a): keine Wert-Deltas, kein Echo, kein Skalenschauer, keine Flow-Kette.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "flow.h"
#include "k706.h"
#include "pal.h"

namespace k706 {

static float easeOut3(float u) { u = clampv(u, 0.f, 1.f); float v = 1.f - u; return 1.f - v * v * v; }

static void segQ(Canvas& c, Path& pt, float x0, float y0, float x1, float y1, float w, uint32_t col) {
    float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.01f) { dx = 0; dy = 1; l = 1; }
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
    pt.reset();
    pt.moveTo(x0 + nx, y0 + ny); pt.lineTo(x1 + nx, y1 + ny); pt.lineTo(x1 - nx, y1 - ny); pt.lineTo(x0 - nx, y0 - ny); pt.close();
    c.drawPath(pt, Paint(col), true);
}

static void glowAt(Canvas& c, float x, float y, float rad, uint32_t col, float a) {
    if (a <= 0.004f || rad < 1) return;
    Shader s = Shader::radial(x, y, rad, flowAlpha(col, a), flowAlpha(col, 0.f));
    Paint q(0xFF000000); q.shader = &s;
    c.drawRect(x - rad, y - rad, x + rad, y + rad, q);
}

// ------------------------------------------------------------------ Anker je Design
FlowAnchors flowAnchors(int style) {
    FlowAnchors a;
    if (style == ST_CUSTOM) {
        //            Tempo   Drehz.  Nm      kW      Aussen  Tank
        const float X[MET_COUNT] = {880, 330, 1030, 1165, 1180, 1135};
        const float Y[MET_COUNT] = {226, 300, 556, 556, 254, 376};
        const float R[MET_COUNT] = {20, 24, 20, 20, 24, 20};
        for (int i = 0; i < MET_COUNT; i++) { a.x[i] = X[i]; a.y[i] = Y[i]; a.rise[i] = R[i]; }
    } else {
        const float X[MET_COUNT] = {900, 300, 350, 912, 1195, 1190};
        const float Y[MET_COUNT] = {222, 262, 534, 534, 242, 352};
        const float R[MET_COUNT] = {24, 24, 18, 18, 24, 20};
        for (int i = 0; i < MET_COUNT; i++) { a.x[i] = X[i]; a.y[i] = Y[i]; a.rise[i] = R[i]; }
    }
    return a;
}

// ------------------------------------------------------------------ Zustand
void Flow::clearGame() {
    for (auto& s : sparks) s.on = 0;
    beatT[0] = beatT[1] = beatT[2] = 0; beatOn = false;
}

int Flow::activeSparks() const { int n = 0; for (const auto& s : sparks) n += s.on; return n; }

void Flow::burst(float x, float y, int n, float dir, float spread, bool alt) {
    if (!caps.particles) return;
    for (int k = 0; k < n; k++) {
        FlowSpark* s = nullptr;
        for (auto& q : sparks) if (!q.on) { s = &q; break; }
        if (!s) return;
        float ang = (float)M_PI * (dir < 0 ? -0.5f : 0.5f) + (rnd() - 0.5f) * spread;
        float sp = 90.f + 150.f * rnd();
        s->x = x + (rnd() - 0.5f) * 16.f; s->y = y + (rnd() - 0.5f) * 8.f;
        s->vx = std::cos(ang) * sp; s->vy = std::sin(ang) * sp;
        s->life = s->max = 0.45f + 0.4f * rnd(); s->size = 0.7f + 0.6f * rnd();
        s->alt = (uint8_t)(alt || rnd() > 0.6f); s->on = 1;
    }
}

void Flow::game(float rpm, bool rpmOk, float kmh, float accel) {
    // Funken: Bewegung mit Schwerkraft, nie in die Zone von Zahl und Schild
    for (auto& s : sparks) {
        if (!s.on) continue;
        s.life -= dt; s.vy += 260.f * dt; s.vx *= 1.f - std::min(1.f, 1.6f * dt);
        s.x += s.vx * dt; s.y += s.vy * dt;
        if (s.life <= 0 || flowInZone(s.x, s.y, 6) || s.y < 0 || s.y > 720) s.on = 0;
    }
    // Herzschlag: Phase im Drehzahltakt (0,55 Hz + U/min / 3200; Leerlauf ~0,8 Hz, 3.000/min ~1,5 Hz)
    beatOn = caps.impulse && rpmOk && uCur >= 0;
    if (beatOn && dt > 0) {
        float f = 0.55f + clampv(rpm, 0.f, 6500.f) / 3200.f;
        beatPhase += dt * f;
        if (beatPhase >= 1.f) { beatPhase -= std::floor(beatPhase); beatT[beatHead] = now; beatHead = (beatHead + 1) % 3; }
    }
    // v2.15 (Abschnitt 4a): kein wiederkehrendes Echo, kein 20er-Skalenschauer, keine Flow-Kette
    (void)kmh; (void)accel;
}

// ------------------------------------------------------------------ Formen je Design
void Flow::sparkShape(Canvas& c, const FlowSpark& s, float a) {
    uint32_t col = s.alt ? accent2 : (night ? light : accent);
    float z = s.size;
    switch (style) {
        case 1: diamond(c, s.x, s.y, 2.6f * z, 4.6f * z, flowAlpha(col, a)); break;              // Kristalle
        case 2: c.drawRect(s.x - 2.4f * z, s.y - 2.4f * z, s.x + 2.4f * z, s.y + 2.4f * z, Paint(flowAlpha(col, a))); break;  // LEDs
        case 3: c.drawCircle(s.x, s.y, 1.4f + 2.2f * z * (s.life / s.max), Paint(flowAlpha(col, a))); break;              // Perlen
        case 4: {                                                                                    // Datenbits mit Spur
            c.drawRect(s.x - 2.2f * z, s.y - 2.2f * z, s.x + 2.2f * z, s.y + 2.2f * z, Paint(flowAlpha(col, a)));
            segQ(c, pth, s.x, s.y, s.x - s.vx * 0.05f, s.y - s.vy * 0.05f, 1.4f, flowAlpha(col, a * 0.5f));
            break;
        }
        default: {                                                                                   // Neon-Streifen
            float l = 0.045f;
            segQ(c, pth, s.x, s.y, s.x - s.vx * l, s.y - s.vy * l, 2.4f * z, flowAlpha(col, a));
            break;
        }
    }
}

void Flow::beatShape(Canvas& c, float x, float y, float e) {
    float a = 0.55f * (1.f - e) * (1.f - e), rad = 9.f + 30.f * easeOut3(e);
    uint32_t col = night ? light : accent;
    switch (style) {
        case 1: {                                   // Prisma: Kristall-Raute weitet sich
            sig.reset();
            sig.moveTo(x, y - rad * 1.15f); sig.lineTo(x + rad * 0.7f, y); sig.lineTo(x, y + rad * 1.15f); sig.lineTo(x - rad * 0.7f, y); sig.close();
            c.drawPath(sig, Paint::strokeP(flowAlpha(e < 0.5f ? accent2 : col, a), 2.f, CAP_ROUND, JOIN_MITER));
            break;
        }
        case 2:                                     // Startampel: Chevrons schieben nach vorn
            chevron(c, x + 10 + 26 * e, y, 8, 1, flowAlpha(accent, a * 1.2f), 3.f);
            chevron(c, x + 2 + 26 * e, y, 6, 1, flowAlpha(col, a * 0.7f), 2.4f);
            break;
        case 3:                                     // Glanz: doppelter Perlmuttring
            c.drawCircle(x, y, rad, Paint::strokeP(flowAlpha(accent, a), 1.8f));
            c.drawCircle(x, y, rad * 0.62f, Paint::strokeP(flowAlpha(col, a * 0.6f), 1.2f));
            break;
        case 4:                                     // HUD: Zielklammern oeffnen sich
            brackets(c, x - rad * 0.8f, y - rad * 0.8f, x + rad * 0.8f, y + rad * 0.8f, 5, flowAlpha(col, a * 1.2f), 2.f);
            break;
        default:                                    // Neon: Leuchtring
            c.drawCircle(x, y, rad, Paint::strokeP(flowAlpha(accent, a), 2.6f));
            glowAt(c, x, y, rad, accent, a * 0.35f);
            break;
    }
}

// ------------------------------------------------------------------ Zeichnen
bool Flow::drawGame(Canvas& c, const FlowRail& r, const FlowAnchors& an) {
    if (!caps.impulse) return false;
    bool anim = false;
    // Herzschlag an der Bandspitze
    if (uCur >= 0) {
        float x = r.x(uCur), y = r.y(uCur);
        for (int k = 0; k < 3; k++) {
            if (!beatT[k]) continue;
            float e = (now - beatT[k]) / (float)FLOW_BEAT_MS;
            if (e >= 1 || e < 0) { beatT[k] = 0; continue; }
            beatShape(c, x, y, e);
        }
        if (beatOn) {
            float b = 0.5f + 0.5f * (float)std::cos(beatPhase * 2 * M_PI);
            glowAt(c, x, y, 20.f + 8.f * b, night ? accent2 : accent, (night ? 0.22f : 0.16f) * b);
            anim = true;                    // laeuft im Drehzahltakt weiter, solange Live-Daten da sind
        }
    }
    // Funken (hinter den Einblendungen, damit die Zahlen lesbar bleiben)
    for (const auto& s : sparks) {
        if (!s.on) continue;
        float a = std::min(1.f, s.life / s.max * 1.7f) * 0.85f;
        sparkShape(c, s, a);
        anim = true;
    }
    return anim;
}

void Flow::previewGame(const FlowAnchors& an) {
    clearGame();
    if (!caps.impulse) return;
    (void)an;
    beatOn = uCur >= 0; beatPhase = 0.2f; beatT[0] = now - 260;
}

}  // namespace k706
