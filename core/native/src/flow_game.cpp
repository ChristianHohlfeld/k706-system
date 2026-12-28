// v2.13 Spiel-Ebene des Cockpits (Racing-Game-UI statt Hersteller-Radio), siehe flow.h:
//  Wert-Deltas als aufspringende Zahlen + Partikelschauer, Herzschlag der Bandspitze im Drehzahltakt, Signatur-Echo entlang
//  des Bandes, Skalentreffer, Flow-Kette fuer gleichmaessiges Fahren. Je Design eigene Formen (Neon, Prisma, Startampel,
//  Glanz, HUD). Fester Vorrat, keine Reservierung je Bild, nichts in der Zone von Zahl und Schild, nie Warn-/Okfarben.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "flow.h"
#include "k706.h"
#include "pal.h"

namespace k706 {

static float easeOut3(float u) { u = clampv(u, 0.f, 1.f); float v = 1.f - u; return 1.f - v * v * v; }
static float easeIO(float u) { u = clampv(u, 0.f, 1.f); return u * u * (3.f - 2.f * u); }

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
    for (auto& b : mBase) b = NAN;
    for (auto& p : pops) p.on = 0;
    for (auto& s : sparks) s.on = 0;
    beatT[0] = beatT[1] = beatT[2] = 0; beatOn = false;
    echoStart = 0; echoNext = 0; echoBurst = false;
    lastTick = -1; tickT = 0; tickBurst = false;
    stUpT = stBreakT = 0; stUpBurst = stBreakBurst = false;
}

int Flow::activePops() const { int n = 0; for (const auto& p : pops) n += p.on; return n; }
int Flow::activeSparks() const { int n = 0; for (const auto& s : sparks) n += s.on; return n; }

// Schritt und Mindestabstand je Messwert: Tempo 3 km/h, Drehzahl 300/min, Nm 12, kW 4, Aussen 1,0 °C, Tank 2 L
static const float MET_STEP[MET_COUNT] = {3.f, 300.f, 12.f, 4.f, 1.0f, 1.5f};
static const int64_t MET_GAP[MET_COUNT] = {650, 800, 800, 800, 2500, 3000};

void Flow::metric(int m, float v, bool valid) {
    if (m < 0 || m >= MET_COUNT) return;
    if (!valid || std::isnan(v)) { mBase[m] = NAN; return; }
    if (std::isnan(mBase[m])) { mBase[m] = v; mLast[m] = now; return; }
    float d = v - mBase[m];
    if (std::fabs(d) >= MET_STEP[m] && now - mLast[m] >= MET_GAP[m]) {
        if (caps.impulse) pop(m, d);
        mBase[m] = v; mLast[m] = now;
    }
}

static void signed0(char* b, size_t n, int v) {
    // U+2212 als Minus (wie Cockpit.num), Plus ausgeschrieben
    if (v < 0) snprintf(b, n, "\xE2\x88\x92%d", -v); else snprintf(b, n, "+%d", v);
}

void Flow::pop(int m, float d) {
    FlowPop* slot = nullptr;
    for (auto& p : pops) if (!p.on) { slot = &p; break; }
    if (!slot) { slot = &pops[0]; for (auto& p : pops) if (p.t0 < slot->t0) slot = &p; }   // aeltestes ersetzen
    // gleiche Groesse: laufende Einblendung desselben Werts ersetzen (keine Stapel an einem Anker)
    for (auto& p : pops) if (p.on && p.met == m) { slot = &p; break; }
    FlowPop& p = *slot;
    p.on = 1; p.met = (uint8_t)m; p.t0 = std::max<int64_t>(1, now); p.val = d; p.up = d > 0; p.burst = 1;
    char* b = p.txt; size_t n = sizeof p.txt;
    switch (m) {
        case MET_RPM: signed0(b, n, 50 * jround(d / 50.f)); break;
        case MET_TEMP: {
            int t = jround(std::fabs(d) * 10);
            snprintf(b, n, "%s%d,%d\xC2\xB0", d < 0 ? "\xE2\x88\x92" : "+", t / 10, t % 10);
            break;
        }
        case MET_TANK:
            if (d >= 5) snprintf(b, n, "TANKSTOPP +%d L", jround(d));   // Nachtanken: grosser Moment
            else { signed0(b, n, jround(d)); size_t l = strlen(b); snprintf(b + l, n - l, " L"); }
            break;
        case MET_NM: case MET_KW: { signed0(b, n, jround(d)); size_t l = strlen(b); snprintf(b + l, n - l, m == MET_NM ? " Nm" : " kW"); break; }
        default: signed0(b, n, jround(d)); break;
    }
}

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
    for (auto& p : pops) if (p.on && now - p.t0 >= FLOW_POP_MS) p.on = 0;
    // Herzschlag: Phase im Drehzahltakt (0,55 Hz + U/min / 3200; Leerlauf ~0,8 Hz, 3.000/min ~1,5 Hz)
    beatOn = caps.impulse && rpmOk && uCur >= 0;
    if (beatOn && dt > 0) {
        float f = 0.55f + clampv(rpm, 0.f, 6500.f) / 3200.f;
        beatPhase += dt * f;
        if (beatPhase >= 1.f) { beatPhase -= std::floor(beatPhase); beatT[beatHead] = now; beatHead = (beatHead + 1) % 3; }
    }
    // Echo: Signatur laeuft alle 6–11 s vom Bandanfang zur Spitze
    if (caps.impulse && uCur > 0.02f && !introRunning()) {
        if (echoNext == 0) echoNext = now + 2500 + (int64_t)(rnd() * 2500);
        if (echoStart == 0 && now >= echoNext) { echoStart = std::max<int64_t>(1, now); echoBurst = true; echoNext = now + 6000 + (int64_t)(rnd() * 5000); }
    } else if (!caps.impulse || uCur < 0) { echoStart = 0; }
    // Skalentreffer: jede 20-km/h-Marke
    if (uCur >= 0 && caps.impulse && kmh >= 0) {
        int tick = (int)std::floor(std::min(kmh, 179.f) / 20.f);
        if (lastTick >= 0 && tick != lastTick) { tickT = std::max<int64_t>(1, now); tickU = std::max(tick, lastTick) * 20.f / 180.f; tickBurst = true; }
        lastTick = tick;
    } else lastTick = -1;
    // Flow-Kette: nur gleichmaessiges Fahren zaehlt; Stillstand pausiert, unbekannte Beschleunigung aendert nichts
    stShow = caps.impulse && kmh >= 8.f;
    if (stShow && dt > 0 && !std::isnan(accel)) {
        float aa = std::fabs(accel);
        if (aa > 3.0f) {
            if (stLevel > 0 || stSmooth > 4.f) { stBreakT = std::max<int64_t>(1, now); stBreakBurst = true; }
            stSmooth = 0; stLevel = 0;
        } else if (aa <= 1.4f) {
            stSmooth += dt;
            if (stSmooth * 1000.f >= FLOW_STREAK_STEP_MS) {
                stSmooth -= FLOW_STREAK_STEP_MS / 1000.f;
                if (stLevel < 9) { stLevel++; stUpT = std::max<int64_t>(1, now); stUpBurst = true; }
                else stSmooth = FLOW_STREAK_STEP_MS / 1000.f;   // voll: Ring bleibt geschlossen
            }
        }
    }
    if (!caps.impulse) { stSmooth = 0; stLevel = 0; }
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

void Flow::echoShape(Canvas& c, const FlowRail& r, float e) {
    float tip = uCur, fade = std::min(1.f, (1.f - e) * 6.f) * std::min(1.f, e * 8.f);
    uint32_t head = night ? light : accent;
    switch (style) {
        case 1: {                                   // Prisma: zwei Pulse treffen sich in der Mitte
            float m = tip * 0.5f, s1 = m * easeIO(e), s2 = tip - m * easeIO(e);
            gradStroke(c, r, s1 - 0.05f, s1, flowAlpha(accent2, 0.f), flowAlpha(accent2, 0.6f * fade), r.width * 0.7f);
            gradStroke(c, r, s2 + 0.05f, s2, flowAlpha(accent, 0.f), flowAlpha(accent, 0.6f * fade), r.width * 0.7f);
            if (e > 0.85f) {
                float x = r.x(m), y = r.y(m), q = (e - 0.85f) / 0.15f;
                glowAt(c, x, y, 30, head, 0.5f * (1 - q));
                diamond(c, x, y, 3 + 5 * q, 6 + 10 * q, flowAlpha(head, 0.8f * (1 - q)));
            }
            break;
        }
        case 2: {                                   // Startampel: drei Chevrons jagen zur Spitze
            float s = tip * easeIO(e);
            for (int k = 0; k < 3; k++) {
                float u = s - 0.022f * k;
                if (u < 0 || u > tip) continue;
                chevron(c, r.x(u), r.y(u), r.width * 0.34f + 2, 1, flowAlpha(k == 0 ? head : accent, (0.8f - 0.2f * k) * fade), 2.8f);
            }
            break;
        }
        case 3: {                                   // Glanz: breiter, weicher Lackglanz
            float s = tip * easeIO(e);
            gradStroke(c, r, s - 0.14f, s, flowAlpha(light, 0.f), flowAlpha(light, (night ? 0.28f : 0.42f) * fade), r.width * 0.9f);
            gradStroke(c, r, s, std::min(tip, s + 0.05f), flowAlpha(light, (night ? 0.28f : 0.42f) * fade), flowAlpha(light, 0.f), r.width * 0.9f);
            break;
        }
        case 4: {                                   // HUD: Datenpaket aus vier Segmenten
            float s = tip * easeIO(e);
            for (int k = 0; k < 4; k++) {
                float u1 = s - 0.016f * k, u0 = u1 - 0.009f;
                if (u0 < 0) continue;
                gradStroke(c, r, u0, std::min(u1, tip), flowAlpha(head, (0.85f - 0.18f * k) * fade), flowAlpha(head, (0.85f - 0.18f * k) * fade), r.width * 0.55f);
            }
            break;
        }
        default: {                                  // Neon: Komet mit weissem Kopf
            float s = tip * easeIO(e);
            gradStroke(c, r, s - 0.1f, s, flowAlpha(accent, 0.f), flowAlpha(accent, 0.75f * fade), r.width * 1.1f);
            gradStroke(c, r, s - 0.04f, s, flowAlpha(head, 0.f), flowAlpha(head, 0.9f * fade), r.width * 0.45f);
            break;
        }
    }
}

void Flow::popDraw(Canvas& c, const FlowPop& p, float x, float y, float rise) {
    if (!face) return;
    float e = clampv((now - p.t0) / (float)FLOW_POP_MS, 0.f, 1.f);
    float lift = rise * easeOut3(e);
    float punch = e < 0.14f ? 1.38f - 0.38f * (e / 0.14f) : 1.f;
    float a = e < 0.62f ? 1.f : 1.f - (e - 0.62f) / 0.38f;
    bool big = p.met == MET_TANK && p.val >= 5;
    TextStyle ts; ts.face = face; ts.size = big ? 22.f : 24.f; ts.align = AL_CENTER;
    float w = c.measureText(p.txt, ts);
    float cy = y - lift;
    // Aufleuchten am Wert (kurz), danach die Zahl mit Hinterlegung
    if (e < 0.3f) glowAt(c, x, y - 8, 30, p.up ? accent : accent2, 0.42f * (1.f - e / 0.3f));
    c.save();
    c.scale(punch, punch, x, cy - 8);
    uint32_t pill = (bg & 0x00FFFFFF) | 0xFF000000;
    c.drawRoundRect(x - w / 2 - 10, cy - 24, x + w / 2 + 10, cy + 5, 14, 14, Paint(flowAlpha(pill, 0.62f * a)));
    uint32_t col = p.up ? accent : accent2;
    c.drawRoundRect(x - w / 2 - 10, cy - 24, x + w / 2 + 10, cy + 5, 14, 14, Paint::strokeP(flowAlpha(col, 0.55f * a), 1.5f));
    c.drawText(p.txt, x, cy - 2, ts, flowAlpha(night ? blendColor(col, light, 0.25f) : col, a));
    c.restore();
}

bool Flow::chipDraw(Canvas& c, float x, float y) {
    if (!face) return false;
    bool anim = false;
    float shake = 0;
    if (stBreakT) {
        float q = (now - stBreakT) / 420.f;
        if (q >= 1) stBreakT = 0; else { shake = 4.f * (1 - q) * (float)std::sin(q * 40.f); anim = true; }
    }
    float pulse = 1.f;
    if (stUpT) {
        float q = (now - stUpT) / 600.f;
        if (q >= 1) stUpT = 0;
        else { pulse = 1.f + 0.28f * (float)std::sin(q * M_PI); glowAt(c, x, y, 44, accent, 0.6f * (1 - q)); anim = true; }
    }
    float rad = 17.f * pulse, cx = x + shake;
    c.drawCircle(cx, y, rad, Paint(flowAlpha((bg & 0x00FFFFFF) | 0xFF000000, 0.7f)));
    c.drawCircle(cx, y, rad, Paint::strokeP(track, 3.f));
    float pr = clampv(streakProgress(), 0.f, 1.f);
    if (pr > 0.005f) c.drawArc(cx - rad, y - rad, cx + rad, y + rad, -90.f, 360.f * pr, false, Paint::strokeP(accent, 3.4f, CAP_ROUND));
    char b[16]; snprintf(b, sizeof b, "\xC3\x97%d", std::max(1, stLevel));
    TextStyle ts; ts.face = face; ts.size = 16.f * pulse; ts.align = AL_CENTER;
    c.drawText(b, cx, y + 6 * pulse, ts, stLevel > 0 ? (night ? light : accent) : flowAlpha(night ? light : accent, 0.55f));
    return anim;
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
    // Echo
    if (echoStart) {
        float dur = 650.f + 500.f * std::max(0.f, uCur);
        float e = (now - echoStart) / dur;
        if (e >= 1 || uCur < 0) {
            if (echoBurst && uCur >= 0) burst(r.x(uCur), r.y(uCur), 7, -1, 2.4f, false);
            echoStart = 0; echoBurst = false;
        } else { echoShape(c, r, e); }
        anim = true;
    }
    // Skalentreffer
    if (tickT) {
        float e = (now - tickT) / 520.f;
        if (e >= 1) tickT = 0;
        else {
            float x = r.x(tickU), y = r.y(tickU);
            if (tickBurst) { burst(x, y - 6, 6, -1, 1.6f, true); tickBurst = false; }
            glowAt(c, x, y, 34.f, night ? light : accent, 0.55f * (1 - e));
            c.drawLine(x, y - r.width * (0.9f + 0.6f * e), x, y + r.width * (0.9f + 0.6f * e), Paint::strokeP(flowAlpha(night ? light : accent, 0.9f * (1 - e)), 3.f, CAP_ROUND));
            anim = true;
        }
    }
    // Funken (hinter den Einblendungen, damit die Zahlen lesbar bleiben)
    for (const auto& s : sparks) {
        if (!s.on) continue;
        float a = std::min(1.f, s.life / s.max * 1.7f) * 0.85f;
        sparkShape(c, s, a);
        anim = true;
    }
    // Deltas
    for (auto& p : pops) {
        if (!p.on) continue;
        float x = an.x[p.met], y = an.y[p.met];
        if (p.burst) {
            p.burst = 0;
            float mag = std::fabs(p.val) / MET_STEP[p.met];
            int n = clampv((int)(2 + mag * 2), 3, p.met == MET_TANK && p.val >= 5 ? 18 : 10);
            burst(x, y - 10, n, p.up ? -1.f : 1.f, 1.9f, !p.up);
        }
        popDraw(c, p, x, y, an.rise[p.met]);
        anim = true;
    }
    // Flow-Kette (Kopfzeile)
    if (an.chip && (stShow || stLevel > 0 || stBreakT)) {
        if (stUpBurst) { burst(an.chipX, an.chipY + 10, 12, 1, 3.f, false); stUpBurst = false; }
        if (stBreakBurst) { burst(an.chipX, an.chipY + 10, 10, 1, 1.2f, true); stBreakBurst = false; }
        anim |= chipDraw(c, an.chipX, an.chipY);
        if (stShow) anim = true;
    }
    return anim;
}

void Flow::previewGame(const FlowAnchors& an) {
    clearGame();
    if (!caps.impulse) return;
    const int mets[4] = {MET_SPEED, MET_RPM, MET_NM, MET_TEMP};
    const float vals[4] = {7, 350, 18, -1.5f};
    const int64_t ages[4] = {180, 320, 90, 520};
    for (int i = 0; i < 4; i++) {
        int64_t t = now; now = now - ages[i]; pop(mets[i], vals[i]); now = t;
        pops[i].burst = 0;
    }
    pop(MET_KW, -6); pops[4].t0 = now - 60; pops[4].burst = 0;
    if (caps.particles) {
        for (int i = 0; i < 5; i++) {
            int m = pops[i].met;
            burst(an.x[m], an.y[m] - 10, 6, pops[i].up ? -1.f : 1.f, 1.9f, !pops[i].up);
        }
        for (auto& s : sparks) if (s.on) { float q = rnd() * 0.18f; s.x += s.vx * q; s.y += s.vy * q; s.life -= q; if (flowInZone(s.x, s.y, 6)) s.on = 0; }
    }
    beatOn = uCur >= 0; beatPhase = 0.2f; beatT[0] = now - 260;
    if (uCur > 0.02f) { echoStart = now - (int64_t)((650.f + 500.f * uCur) * 0.55f); echoBurst = false; }
    stShow = true; stLevel = 3; stSmooth = 0.62f * FLOW_STREAK_STEP_MS / 1000.f;
}

}  // namespace k706
