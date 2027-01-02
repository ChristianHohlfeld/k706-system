// 2.22.4: Formen der Nebenseiten je Design (docs/v2.22-dashboard.md §9, Vorbild: Fahrtenbuch in trips3.cpp).
//   Violett-Neon  schraege, umrandete Platten mit gekappten Ecken; Barlow kursiv; die gewaehlte Taste ist golden
//   Vektor        flache Felder mit feiner Linie, kleine Ecken; Inter
//   Flutlicht     schraege Bahnen mit roter Kante; Inter fett
// Bis 2.22.3 trugen Einstellungen, Design, Farben und "Meine Designs" in allen drei Designs dieselben runden Kacheln.
#include "k706.h"
#include "painter.h"

namespace k706 {

static uint32_t deck(uint32_t c, float a) { return (c & 0x00FFFFFFu) | (uint32_t)jround(a * 255) << 24; }

/** Umriss eines Felds: schraeg um s, bei hohen Feldern nur an den Ecken oben links und unten rechts. */
static Path umriss(float l, float tp, float r, float b, float s, float kappe) {
    const float h = b - tp; Path p;
    if (h <= 110) { p.moveTo(l + s, tp); if (kappe > 0) { p.lineTo(r - kappe * 0.8f, tp); p.lineTo(r, tp + kappe); } else p.lineTo(r, tp); p.lineTo(r - s, b); if (kappe > 0) { p.lineTo(l + kappe * 0.8f, b); p.lineTo(l, b - kappe); } else p.lineTo(l, b); }
    else { const float e = s * 3.4f; p.moveTo(l + s, tp); p.lineTo(r, tp); p.lineTo(r, b - e); p.lineTo(r - s, b); p.lineTo(l, b); p.lineTo(l, tp + e); }
    p.close(); return p;
}

const Face& Painter::kopfSchrift() const { return form() == FAM_APEX ? F.face[F_INTER_B] : kantig(); }
/** Beschriftung einer Taste in der Schrift des Designs; die schmale Barlow ist dafuer groesser. */
void Painter::tastenText(Canvas& c, const std::string& s, float x, float tp, float b, float size, uint32_t col, float maxW) {
    const Face& f = form() == FAM_NITRO ? kantig() : form() == FAM_MAXIM ? F.flut : F.regular;
    float z = size * (form() == FAM_NITRO ? 1.18f : form() == FAM_MAXIM ? 0.92f : 1.f);
    while (maxW > 0 && z > size * 0.75f && measure(c, s, f, z) > maxW) z -= 0.5f;
    text(c, maxW > 0 ? cut(c, s, maxW, f, z) : s, x, (tp + b) / 2 + z * 0.36f, f, z, col, AL_CENTER);
}

/** Ein Feld in der Form des Designs; gibt die Farbe fuer Schrift darauf zurueck. */
uint32_t Painter::feld(Canvas& c, float l, float tp, float r, float b, Feld art, bool gedrueckt) {
    const FamPal& p = P3; const float h = b - tp; const bool gross = h > 110, hell = !t.night;
    if (form() == FAM_APEX) {
        const float rad = gross ? 6.f : 4.f;
        if (art == ZEILE) {                                           // nur die feine Linie darunter
            if (gedrueckt) c.drawRect(l, tp, r, b, Paint(t.pressed));
            ln(c, l, b, r, b, t.divider, 1.4f, CAP_BUTT); return t.text;
        }
        rrect(c, l, tp, r, b, rad, art == AKTIV ? (gedrueckt ? blendColor(t.accent, t.bg, 0.25f) : t.accent) : gedrueckt ? t.pressed : art == TASTE ? t.bg : deck(t.tile, 0.55f));
        if (art != AKTIV) srrect(c, l + 0.7f, tp + 0.7f, r - 0.7f, b - 0.7f, rad, art == TASTE ? deck(t.accent, 0.55f) : t.divider, 1.4f);
        return art == AKTIV ? t.bg : t.text;
    }
    if (form() == FAM_NITRO) {
        const float s = gross ? 20.f : std::min(16.f, h * 0.2f), kappe = gross ? 0.f : h * 0.12f; const Path u = umriss(l, tp, r, b, s, kappe);
        if (art != ZEILE) { c.save(); c.translate(0, gross ? 5.f : 4.f); c.drawPath(u, Paint(p.key)); c.restore(); }
        if (art == AKTIV) { Shader g = Shader::linear(0, tp, 0, b, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}); Paint q(0xFF000000); q.shader = &g; c.drawPath(u, q); }
        else if (art == ZEILE) c.drawPath(u, Paint(gedrueckt ? t.pressed : hell ? deck(0xFFFFFFFF, 0.62f) : deck(p.bg, 0.62f)));
        else {
            Shader g = hell ? Shader::linear(0, tp, 0, b, {0xFFFFFFFF, p.panel, art == TASTE ? p.press : p.panel}) : Shader::linear(0, tp, 0, b, {p.press, p.panel, mixColor(p.panel, p.bg, 0.4f) | 0xFF000000u});
            Paint q(0xFF000000); q.shader = &g; c.drawPath(u, q);
        }
        if (gedrueckt && art != ZEILE) c.drawPath(u, Paint(deck(0xFFFFFFFF, 0.18f)));
        c.drawPath(u, Paint::strokeP(art == AKTIV ? p.key : art == ZEILE ? t.divider : p.a, art == ZEILE ? 1.5f : art == AKTIV ? 3.f : 2.2f, CAP_ROUND, JOIN_ROUND));
        return art == AKTIV ? p.key : t.text;
    }
    const float s = gross ? 26.f : std::min(22.f, h * 0.28f); const Path u = umriss(l, tp, r, b, s, 0);
    if (art == AKTIV) c.drawPath(u, Paint(gedrueckt ? blendColor(t.accent, t.bg, 0.25f) : t.accent));
    else if (art == ZEILE) c.drawPath(u, Paint(gedrueckt ? t.pressed : t.bg));
    else { Shader g = Shader::linear(l, 0, r, 0, art == TASTE ? std::initializer_list<uint32_t>{p.press, p.panel} : std::initializer_list<uint32_t>{p.panel, p.panel}); Paint q(0xFF000000); q.shader = &g; c.drawPath(u, q); if (gedrueckt) c.drawPath(u, Paint(t.pressed)); }
    if (gross) { ln(c, l + s, tp, l, tp + s * 3.4f, rot(), 4, CAP_BUTT); ln(c, l + s, tp + 2, l + s + 150, tp + 2, rot(), 4, CAP_BUTT); }
    else if (art != ZEILE) ln(c, l + s, tp, l, b, rot(), 4, CAP_BUTT);
    else ln(c, l + s, tp, l, b, deck(rot(), 0.55f), 2.5f, CAP_BUTT);
    return art == AKTIV ? t.bg : t.text;
}

/** Rahmen um ein gewaehltes Feld derselben Form. */
void Painter::feldRand(Canvas& c, float l, float tp, float r, float b, uint32_t col, float w) {
    const float h = b - tp;
    if (form() == FAM_APEX) { srrect(c, l + w / 2, tp + w / 2, r - w / 2, b - w / 2, h > 110 ? 6.f : 4.f, col, w); return; }
    const bool gross = h > 110, n = form() == FAM_NITRO; const float s = gross ? (n ? 20.f : 26.f) : n ? std::min(16.f, h * 0.2f) : std::min(22.f, h * 0.28f);
    c.drawPath(umriss(l, tp, r, b, s, n && !gross ? h * 0.12f : 0.f), Paint::strokeP(col, w, CAP_ROUND, JOIN_ROUND));
}

/** Schalter: links aus, rechts an. aktiv: bedienbar. */
void Painter::schalter(Canvas& c, float x0, float x1, float cy, float hh, bool an, bool aktiv) {
    const uint32_t bahn = an ? (aktiv ? t.accent : t.text2) : t.track, knopf = an ? t.bg : t.text2;
    if (form() == FAM_APEX) {
        rrect(c, x0, cy - hh, x1, cy + hh, 4, an ? bahn : t.bg); if (!an) srrect(c, x0 + 0.7f, cy - hh + 0.7f, x1 - 0.7f, cy + hh - 0.7f, 4, t.text2, 1.4f);
        const float w = hh * 1.5f, x = an ? x1 - w - 5 : x0 + 5; rrect(c, x, cy - hh + 5, x + w, cy + hh - 5, 2, knopf); return;
    }
    const float s = hh * 0.55f; c.drawPath(umriss(x0, cy - hh, x1, cy + hh, s, 0), Paint(an && form() == FAM_NITRO && aktiv ? 0xFFFFC52A : bahn));
    const float w = hh * 1.7f, x = an ? x1 - w - 4 : x0 + 4; c.drawPath(umriss(x, cy - hh + 5, x + w, cy + hh - 5, s * 0.75f, 0), Paint(an && form() == FAM_NITRO && aktiv ? P3.key : knopf));
}

}  // namespace k706
