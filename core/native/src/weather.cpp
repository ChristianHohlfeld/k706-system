#include "weather.h"
#include <algorithm>
#include "family.h"
#include "k706.h"

namespace k706 {

static const int64_t WX_FRAME_MS = 25, WX_SLOW_MS = 50;   // Niederschlag 30 Bilder/s, Himmel 20 Bilder/s (FramePacer-Raster)
static const float VPX = 640, VPY = 150;                  // Fluchtpunkt (Fahrtwind)

static uint32_t wxA(uint32_t c, float a) { return (c & 0x00FFFFFF) | ((uint32_t)clampv(jround(255 * a), 0, 255) << 24); }
static float hashf(int i, int k) {
    uint32_t x = (uint32_t)i * 2654435761u ^ (uint32_t)(k + 1) * 40503u;
    x ^= x >> 13; x *= 0x5bd1e995u; x ^= x >> 15;
    return (x & 0xFFFFFF) / 16777216.f;
}
static void radialBlob(Canvas& c, float x, float y, float rad, uint32_t col, float a) {
    if (a <= 0.003f || rad < 1) return;
    Shader s = Shader::radial(x, y, rad, wxA(col, a), wxA(col, 0.f));
    Paint q(0xFF000000); q.shader = &s;
    c.drawRect(x - rad, y - rad, x + rad, y + rad, q);
}

/** Duenne Linie als konvexes Viereck (direkt gebatcht; halbtransparente Striche liefen sonst einzeln ueber die Schablone). */
static void seg(Canvas& c, Path& pt, float x0, float y0, float x1, float y1, float w, uint32_t col) {
    float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.01f) { dx = 0; dy = 1; l = 1; }
    float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f, ex = dx / l * w * 0.35f, ey = dy / l * w * 0.35f;
    pt.reset();
    pt.moveTo(x0 + nx - ex, y0 + ny - ey); pt.lineTo(x1 + nx + ex, y1 + ny + ey); pt.lineTo(x1 - nx + ex, y1 - ny + ey); pt.lineTo(x0 - nx - ex, y0 - ny - ey); pt.close();
    c.drawPath(pt, Paint(col), true);
}

// ================================================================== Code -> Effekte
WxMix weatherMix(const WeatherInfo& w, float outTemp) {
    WxMix m;
    if (w.valid && w.code >= 0) {
        float rainAmt = clampv(w.rain / 6.f, 0.f, 1.f), snowAmt = clampv(w.snow / 2.5f, 0.f, 1.f);
        m.cloud = clampv(w.cloud / 100.f, 0.f, 1.f);
        int c = w.code;
        auto rain = [&](float v) { m.flags |= WX_RAIN | WX_CLOUD; m.rain = std::max(v, rainAmt); m.cloud = std::max(m.cloud, 0.7f); };
        auto snow = [&](float v) { m.flags |= WX_SNOW | WX_CLOUD; m.snow = std::max(v, snowAmt); m.cloud = std::max(m.cloud, 0.7f); };
        auto hail = [&](float v) { m.flags |= WX_HAIL; m.hail = std::max(m.hail, v); };
        switch (c) {
            case 0: case 1: m.flags |= w.day ? WX_CLEAR : WX_STARS; if (m.cloud > 0.1f) m.flags |= WX_CLOUD; break;
            case 2: m.flags |= WX_CLOUD | (w.day ? WX_CLEAR : WX_STARS); m.cloud = std::max(m.cloud, 0.45f); break;
            case 3: m.flags |= WX_CLOUD; m.cloud = std::max(m.cloud, 0.85f); break;
            case 45: m.flags |= WX_FOG | WX_CLOUD; m.fog = 0.8f; break;
            case 48: m.flags |= WX_FOG | WX_CLOUD; m.fog = 0.8f; m.frost = 0.5f; break;           // Nebel mit Reif
            case 51: rain(0.15f); break; case 53: rain(0.22f); break; case 55: rain(0.32f); break;   // Niesel
            case 56: rain(0.22f); hail(0.18f); m.frost = 0.45f; break;                              // gefrierender Niesel
            case 57: rain(0.32f); hail(0.25f); m.frost = 0.55f; break;
            case 61: rain(0.35f); break; case 63: rain(0.6f); break; case 65: rain(0.9f); break;
            case 66: rain(0.5f); hail(0.35f); m.frost = 0.55f; break;                               // gefrierender Regen
            case 67: rain(0.8f); hail(0.45f); m.frost = 0.65f; break;
            case 71: snow(0.35f); break; case 73: snow(0.6f); break; case 75: snow(0.9f); break;
            case 77: snow(0.2f); hail(0.55f); break;                                                // Schneegriesel/Graupel
            case 80: rain(0.45f); break; case 81: rain(0.7f); break; case 82: rain(1.f); break;     // Schauer
            case 85: snow(0.6f); break; case 86: snow(0.95f); break;
            case 95: rain(0.8f); m.flags |= WX_THUNDER; break;
            case 96: rain(0.7f); hail(0.6f); m.flags |= WX_THUNDER; break;
            case 99: rain(0.75f); hail(0.9f); m.flags |= WX_THUNDER; break;
            default: if (m.cloud > 0.3f) m.flags |= WX_CLOUD; break;
        }
    }
    // lokal, ohne Netz: Glaette/Frost aus der CAN-Aussentemperatur
    if (!std::isnan(outTemp) && outTemp <= 3.f) m.frost = std::max(m.frost, clampv((3.f - outTemp) / 8.f, 0.3f, 1.f));
    if (m.frost > 0) m.flags |= WX_FROST;
    return m;
}

const char* weatherLabel(int c) {
    switch (c) {
        case 0: return "Klar"; case 1: return "Überwiegend klar"; case 2: return "Teils bewölkt"; case 3: return "Bedeckt";
        case 45: return "Nebel"; case 48: return "Nebel mit Reif";
        case 51: case 53: case 55: return "Nieselregen"; case 56: case 57: return "Gefrierender Niesel";
        case 61: return "Leichter Regen"; case 63: return "Regen"; case 65: return "Starker Regen";
        case 66: case 67: return "Gefrierender Regen";
        case 71: return "Leichter Schneefall"; case 73: return "Schneefall"; case 75: return "Starker Schneefall";
        case 77: return "Graupel"; case 80: case 81: case 82: return "Regenschauer"; case 85: case 86: return "Schneeschauer";
        case 95: return "Gewitter"; case 96: case 99: return "Gewitter mit Hagel";
        default: return "—";
    }
}

// ================================================================== Zustand
float Weather::rnd() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.f; }

void Weather::reset() {
    for (auto& q : p) q.on = 0;
    last = 0;                             // naechstes Bild: neu verteilen statt nachholen
    thunderNext = 0; flashT = 0;
}

int Weather::active() const { int n = 0; for (const auto& q : p) n += q.on; return n; }

void Weather::spawn(P& q, int type, bool initial) {
    q.on = 1; q.type = (uint8_t)type; q.z = 0.35f + 0.65f * rnd(); q.ph = rnd() * 6.2832f; q.bounced = 0; q.life = 0; q.vx = q.vy = 0;
    if (speedF > 0.3f && rnd() < speedF * 0.7f) {        // mit Tempo: aus dem Fluchtpunkt
        q.x = VPX + (rnd() - 0.5f) * 380.f; q.y = VPY + (rnd() - 0.5f) * 90.f;
    } else {
        q.x = L - 40 + rnd() * (R - L + 80);
        q.y = initial ? T + rnd() * (B - T) : T - rnd() * 50.f;
    }
}

void Weather::target(int type, int n) {
    int have = 0;
    for (const auto& q : p) if (q.on && q.type == type) have++;
    if (have > n) {
        for (auto& q : p) if (q.on && q.type == type && have > n) { q.on = 0; have--; }
        return;
    }
    bool initial = dt <= 0;
    int add = std::min(n - have, initial ? WX_MAX : 10);   // weich einblenden, nicht schlagartig
    for (auto& q : p) {
        if (add <= 0) break;
        if (q.on) continue;
        spawn(q, type, initial); add--;
    }
}

void Weather::update() {
    int nR = (mix.flags & WX_RAIN) ? jround(density * (25 + 95 * mix.rain)) : 0;
    int nS = (mix.flags & WX_SNOW) ? jround(density * (18 + 70 * mix.snow)) : 0;
    int nH = (mix.flags & WX_HAIL) ? jround(density * (12 + 36 * mix.hail)) : 0;
    target(PT_RAIN, nR); target(PT_SNOW, nS); target(PT_HAIL, nH);
    if (dt <= 0) return;
    float rad = speedF * 1.5f;                           // Fahrtwind: radial vom Fluchtpunkt weg (je s)
    for (auto& q : p) {
        if (!q.on) continue;
        if (q.type == PT_SPLASH) { q.life -= dt; if (q.life <= 0) q.on = 0; continue; }
        float dx = q.x - VPX, dy = q.y - VPY, vx = 0, vy = 0;
        switch (q.type) {
            case PT_RAIN: vx = windX * 7.f * q.z; vy = (820.f + 380.f * q.z) * (1.f - 0.45f * speedF); break;
            case PT_SNOW:
                vx = windX * 2.6f * q.z + (float)std::sin(q.ph + clock * 1.4f) * 16.f * q.z;
                vy = (38.f + 52.f * q.z) * (1.f - 0.5f * speedF);
                break;
            default: vx = windX * 4.f * q.z; vy = q.bounced ? q.vy + 1500.f * dt : (680.f + 300.f * q.z) * (1.f - 0.4f * speedF); break;
        }
        q.vx = vx + dx * rad;
        q.vy = (q.type == PT_HAIL && q.bounced) ? vy : vy + dy * rad;
        q.x += q.vx * dt; q.y += q.vy * dt;
        if (q.y > B - 2) {
            if (q.type == PT_RAIN && rnd() < 0.4f * density) {           // Spritzer an der Kante
                for (auto& s : p) if (!s.on) { s.on = 1; s.type = PT_SPLASH; s.x = q.x; s.y = B - 3; s.z = q.z; s.life = 0.22f; break; }
            }
            if (q.type == PT_HAIL && !q.bounced) { q.bounced = 1; q.y = B - 3; q.vy = -(150.f + 140.f * rnd()) * q.z; continue; }
            spawn(q, q.type, false);
            continue;
        }
        if (q.x < L - 60 || q.x > R + 60 || q.y < T - 80) spawn(q, q.type, false);
    }
}

void Weather::step(int64_t nowU, const WeatherInfo& w, float dens, float kmh, float heading, float outTemp, bool nt) {
    if (last == 0 || nowU - last > 250 || nowU < last) { dt = 0; reset(); }
    else dt = (nowU - last) / 1000.f;
    last = now = nowU; clock += dt;
    if (clock > 3600.f) clock -= 3600.f;
    density = clampv(dens, 0.f, 1.f); night = nt;
    mix = weatherMix(w, outTemp);
    on = density > 0 && mix.flags != 0;
    if (!on) { reset(); return; }
    speedF = kmh > 0 ? clampv(kmh / 120.f, 0.f, 1.f) : 0.f;
    windX = 0;
    if (w.valid && w.wind > 0) {
        float toward = w.windDir + 180.f, rel = heading >= 0 ? toward - heading : toward;
        windX = clampv(w.wind * (float)std::sin(rel * M_PI / 180.0), -60.f, 60.f);
    }
    update();
    if (mix.flags & WX_THUNDER) {
        if (thunderNext == 0) thunderNext = now + 2500 + (int64_t)(rnd() * 5000);
        if (now >= thunderNext) {
            flashT = std::max<int64_t>(1, now); boltX = 160 + rnd() * 960; boltSeed = seed;
            thunderNext = now + 5000 + (int64_t)(rnd() * 9000);
        }
    } else { thunderNext = 0; flashT = 0; }
}

void Weather::prewarm(float seconds, int64_t nowU) {
    if (!on) return;
    for (float t = 0; t < seconds; t += 0.033f) { dt = 0.033f; clock += dt; update(); }
    dt = 0;
    if (mix.flags & WX_THUNDER) { flashT = std::max<int64_t>(1, nowU - 60); boltX = 380; boltSeed = 12345; }
}

int64_t Weather::nextMs() const {
    if (!on) return 0;
    if (mix.flags & (WX_RAIN | WX_SNOW | WX_HAIL | WX_THUNDER | WX_FROST | WX_STARS)) return WX_FRAME_MS;
    return WX_SLOW_MS;
}

/** v2.19 (9.5): Strich mit runden Enden (Kapsel). Halbkreise aus festen Richtungsanteilen (keine Winkelfunktionen je
 *  Tropfen), als konvexer Faecher direkt in den laufenden Solid-Batch (kein Pfadaufbau, kein Flatten): je Ende 3 Abschnitte
 *  bis Radius 2,5 px (Abweichung <= 0,13 r, unter MSAA unsichtbar), darueber 4. */
static void capsule(Canvas& c, Path& pt, float x0, float y0, float x1, float y1, float w, uint32_t col) {
    (void)pt;
    static const float CS4[5] = {0.f, 0.70710678f, 1.f, 0.70710678f, 0.f}, SN4[5] = {1.f, 0.70710678f, 0.f, -0.70710678f, -1.f};
    static const float CS3[4] = {0.f, 0.8660254f, 0.8660254f, 0.f}, SN3[4] = {1.f, 0.5f, -0.5f, -1.f};
    float dx = x1 - x0, dy = y1 - y0, l = std::sqrt(dx * dx + dy * dy);
    if (l < 0.01f) { dx = 0; dy = 1; l = 1; }
    float r = w * 0.5f, ux = dx / l * r, uy = dy / l * r;                       // Richtung (x0 -> x1) mal Radius
    const bool fine = r > 2.5f;
    const int K = fine ? 5 : 4;
    const float* CS = fine ? CS4 : CS3; const float* SN = fine ? SN4 : SN3;
    float q[20];                                                                // Umriss: Ende x1, dann Ende x0 (gespiegelt)
    int n = 0;
    for (int i = 0; i < K; i++) { q[n++] = x1 + ux * CS[i] - uy * SN[i]; q[n++] = y1 + uy * CS[i] + ux * SN[i]; }
    for (int i = 0; i < K; i++) { q[n++] = x0 - ux * CS[i] + uy * SN[i]; q[n++] = y0 - uy * CS[i] - ux * SN[i]; }
    const int m = n / 2;                                                        // Ecken; Faecher um Ecke 0
    float xy[(10 - 2) * 6]; uint32_t cc[(10 - 2) * 3];
    int t = 0;
    for (int i = 1; i + 1 < m; i++) {
        xy[t * 2] = q[0]; xy[t * 2 + 1] = q[1]; cc[t++] = col;
        xy[t * 2] = q[i * 2]; xy[t * 2 + 1] = q[i * 2 + 1]; cc[t++] = col;
        xy[t * 2] = q[i * 2 + 2]; xy[t * 2 + 1] = q[i * 2 + 3]; cc[t++] = col;
    }
    c.drawTriangles(xy, cc, t);
}

namespace {
/** Tabellenwerte 9.5 in Displaypixeln bei 1024 × 576 (hinten -> vorne ueber u). */
struct RainStyle { bool on; uint32_t col; float w0, w1, l0, l1, a0, a1; };
RainStyle rainStyle(int fam, bool night) {
    if (night) {
        if (fam == FAM_APEX) return {true, 0xFFB8E4FF, 1.8f, 2.5f, 10, 17, 0.54f, 0.72f};
        if (fam == FAM_MAXIM) return {true, 0xFFFFD7DF, 1.9f, 2.6f, 10, 17, 0.56f, 0.74f};
        if (fam == FAM_NITRO) return {true, 0xFFC4F6FF, 2.2f, 3.0f, 11, 18, 0.66f, 0.86f};
    } else {
        if (fam == FAM_APEX) return {true, 0xFF173E56, 1.6f, 2.2f, 9, 16, 0.58f, 0.78f};
        if (fam == FAM_NITRO) return {true, 0xFF253471, 1.6f, 2.2f, 9, 16, 0.58f, 0.78f};
    }
    return {false, 0, 0, 0, 0, 0, 0, 0};                     // Maxim hell: unveraendert
}
constexpr float DISP = 1.25f;                                  // Displaypixel -> logische Einheiten (Abschnitt 3)
}

// ================================================================== Zeichnen
bool Weather::draw(Canvas& c, int fam) {
    if (!on) return false;
    const int f = mix.flags;
    c.save();
    c.clipRect(L, T, R, B);
    // ---- Himmel
    if (f & WX_CLEAR) {
        float a = (night ? 0.06f : 0.24f) * (0.85f + 0.15f * (float)std::sin(clock * 0.6f));
        uint32_t sun = night ? 0xFFFFE6A0 : 0xFFFFC24A;
        radialBlob(c, 1160, 70, 380, sun, a);
        for (int i = 0; i < 6; i++) {                     // langsam drehende Sonnenstrahlen
            float ang = (float)((112 + i * 13 + 6 * std::sin(clock * 0.15 + i)) * M_PI / 180.0);
            float x1 = 1160 + std::cos(ang) * 560, y1 = 70 + std::sin(ang) * 560;
            seg(c, tmp, 1160, 70, x1, y1, 22.f + 10.f * (i % 3), wxA(sun, a * 0.32f));
        }
    }
    if (f & WX_STARS) {
        for (int i = 0; i < 30; i++) {
            float x = hashf(i, 1) * 1280, y = T + 6 + hashf(i, 2) * 210;
            float tw = 0.5f + 0.5f * (float)std::sin(clock * (0.6f + hashf(i, 3) * 1.8f) + hashf(i, 4) * 6.28f);
            float a = 0.10f + 0.6f * tw * tw * tw;
            c.drawCircle(x, y, 0.9f + hashf(i, 5) * 1.3f, Paint(wxA(night ? 0xFFFFFFFF : 0xFF90A4AE, a)));
        }
    }
    if ((f & WX_CLOUD) && mix.cloud > 0.05f) {
        uint32_t col = night ? 0xFFA8B8C4 : 0xFF56626E;
        for (int i = 0; i < 4; i++) {
            float span = 1280 + 640, x = std::fmod(i * 470.f + clock * (7.f + 4.f * i) + windX * clock * 0.4f + 4 * span, span) - 320;
            float y = 100 + 46 * (i % 2), rr = 250 + 50 * (i % 3);
            radialBlob(c, x, y, rr, col, (night ? 0.06f : 0.07f) + 0.08f * mix.cloud);
        }
    }
    if (f & WX_FOG) {
        uint32_t col = night ? 0xFFCFD8DC : 0xFF8C979E;
        for (int i = 0; i < 5; i++) {
            float span = 1280 + 760, x = std::fmod(i * 410.f + clock * (9.f + 5.f * i) + 4 * span, span) - 380;
            float y = 250 + 62 * i;
            radialBlob(c, x, y, 320, col, (night ? 0.13f : 0.17f) * mix.fog);
        }
    }
    // ---- Frost: Eisraender in den Ecken + Glitzern
    if (f & WX_FROST) {
        float fr = mix.frost;
        uint32_t ice = night ? 0xFFDDF3FF : 0xFF7FC8EE;
        const float cx[4] = {L, R, L, R}, cy[4] = {T, T, B, B};
        for (int k = 0; k < 4; k++) radialBlob(c, cx[k], cy[k], 150 + 120 * fr, ice, (night ? 0.20f : 0.36f) * fr);
        for (int i = 0; i < 18; i++) {
            int k = i % 4;
            float d = 30 + hashf(i, 7) * (90 + 90 * fr), ang = hashf(i, 8) * 1.5708f;
            float x = cx[k] + (k % 2 ? -1 : 1) * std::cos(ang) * d, y = cy[k] + (k < 2 ? 1 : -1) * std::sin(ang) * d;
            float tw = 0.5f + 0.5f * (float)std::sin(clock * (1.1f + hashf(i, 9) * 2.f) + hashf(i, 10) * 6.28f);
            float a = (0.15f + 0.7f * tw * tw) * fr, s = 2.5f + 3.5f * hashf(i, 11);
            uint32_t pc = wxA(night ? 0xFFFFFFFF : 0xFF2E86BD, a);
            seg(c, tmp, x - s, y, x + s, y, 1.4f, pc); seg(c, tmp, x, y - s, x, y + s, 1.4f, pc);
            seg(c, tmp, x - s * 0.5f, y - s * 0.5f, x + s * 0.5f, y + s * 0.5f, 1.2f, pc);
        }
    }
    // ---- Niederschlag
    uint32_t rainC = night ? 0xFFB8E4FF : 0xFF4E6C80, snowC = night ? 0xFFFFFFFF : 0xFF8FA3B0, hailC = night ? 0xFFF4FAFF : 0xFF7E929E;
    const RainStyle rs = rainStyle(fam, night);
    // v2.19 (9.5): Schnee bei Tag in Apex und Nitro mit dunkler Kante und hellem Kern, zwei gebuendelte Lagen
    const bool snowEdge = !night && (fam == FAM_APEX || fam == FAM_NITRO);
    const uint32_t snowEdgeC = fam == FAM_NITRO ? 0xFF45428C : 0xFF31536A;
    auto snowShape = [&](const P& q, float r, uint32_t col) {
        if (speedF > 0.25f) capsule(c, tmp, q.x, q.y, q.x - q.vx * 0.028f, q.y - q.vy * 0.028f, r * 2, col);   // kurze Kapsel
        else c.drawCircle(q.x, q.y, r, Paint(col));
    };
    if (snowEdge) {
        for (const auto& q : p) if (q.on && q.type == PT_SNOW) {
            float u = clampv((q.z - 0.35f) / 0.65f, 0.f, 1.f);
            snowShape(q, (2.5f + 1.5f * u) * DISP, wxA(snowEdgeC, 0.82f));
        }
        for (const auto& q : p) if (q.on && q.type == PT_SNOW) {
            float u = clampv((q.z - 0.35f) / 0.65f, 0.f, 1.f);
            float R = 2.5f + 1.5f * u, e = 1.3f + 0.5f * u;
            snowShape(q, std::max(0.6f, R - e) * DISP, wxA(0xFFFFFFFF, 0.95f));
        }
    }
    for (const auto& q : p) {
        if (!q.on) continue;
        switch (q.type) {
            case PT_RAIN: {
                if (rs.on) {                                              // Tabellenwerte ersetzen Breite, Laenge und alte Tiefendaempfung
                    float u = clampv((q.z - 0.35f) / 0.65f, 0.f, 1.f);
                    float w = (rs.w0 + (rs.w1 - rs.w0) * u) * DISP, len = (rs.l0 + (rs.l1 - rs.l0) * u) * DISP, a = rs.a0 + (rs.a1 - rs.a0) * u;
                    float v = std::sqrt(q.vx * q.vx + q.vy * q.vy);
                    float dx = v > 1 ? q.vx / v : 0, dy = v > 1 ? q.vy / v : 1;
                    float core = std::max(0.f, len - w);                  // Gesamtlaenge einschliesslich runder Enden
                    capsule(c, tmp, q.x, q.y, q.x - dx * core, q.y - dy * core, w, wxA(rs.col, a));
                    break;
                }
                float l = 0.020f + 0.012f * speedF;
                seg(c, tmp, q.x, q.y, q.x - q.vx * l, q.y - q.vy * l, 1.1f + 0.7f * q.z, wxA(rainC, (night ? 0.30f : 0.38f) * (0.4f + 0.6f * q.z)));
                break;
            }
            case PT_SNOW: {
                if (snowEdge) break;                                      // oben in zwei Lagen gezeichnet
                float r = 1.6f + 3.0f * q.z, a = (night ? 0.8f : 0.85f) * (0.4f + 0.6f * q.z);
                if (speedF > 0.25f) seg(c, tmp, q.x, q.y, q.x - q.vx * 0.028f, q.y - q.vy * 0.028f, r * 1.2f, wxA(snowC, a));
                else c.drawCircle(q.x, q.y, r, Paint(wxA(snowC, a)));
                break;
            }
            case PT_HAIL: {
                float r = 1.5f + 1.4f * q.z;
                c.drawCircle(q.x, q.y, r, Paint(wxA(hailC, 0.85f)));
                if (!q.bounced) seg(c, tmp, q.x, q.y, q.x - q.vx * 0.012f, q.y - q.vy * 0.012f, r, wxA(hailC, 0.35f));
                break;
            }
            default: {                                                    // Spritzer
                float e = 1.f - q.life / 0.22f, w = 3 + 9 * e * q.z;
                uint32_t sc = wxA(rainC, 0.45f * (1 - e));
                seg(c, tmp, q.x - w, q.y, q.x - w * 0.4f, q.y - w * 0.5f, 1.2f, sc);
                seg(c, tmp, q.x + w, q.y, q.x + w * 0.4f, q.y - w * 0.5f, 1.2f, sc);
                break;
            }
        }
    }
    // ---- Gewitter: Doppelblitz + Blitzstrahl
    if (flashT) {
        int64_t e = now - flashT;
        float a = e < 90 ? 1.f - e / 90.f : (e > 140 && e < 300) ? 0.6f * (1.f - (e - 140) / 160.f) : 0.f;
        if (a > 0) c.drawRect(L, T, R, B, Paint(wxA(0xFFFFFFFF, a * (night ? 0.07f : 0.11f))));
        if (e < 220) {
            uint32_t s = boltSeed ? boltSeed : 1u;
            auto br = [&s]() { s = s * 1664525u + 1013904223u; return (s >> 8) / 16777216.f; };
            bolt.reset();
            float x = boltX, y = T;
            bolt.moveTo(x, y);
            for (int i = 0; i < 9; i++) { x += (br() - 0.5f) * 60.f; y += 18.f + br() * 14.f; bolt.lineTo(x, y); }
            float ba = 1.f - e / 220.f;
            c.drawPath(bolt, Paint::strokeP(wxA(night ? 0xFFE8F4FF : 0xFFFFFFFF, 0.25f * ba), 9.f, CAP_ROUND, JOIN_ROUND));
            c.drawPath(bolt, Paint::strokeP(wxA(0xFFFFFFFF, 0.8f * ba), 2.4f, CAP_ROUND, JOIN_ROUND));
        }
        if (e > 400) flashT = 0;
    }
    c.restore();
    return true;
}

}  // namespace k706
