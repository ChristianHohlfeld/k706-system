// v2.9 Tuerstatus (Astra, K706-Tuerstatus Revision 2): kleines Draufsicht-Symbol links vom VW-Zeichen (Zelle (368,10), 64 x 64).
// DoorSignal: UI-Projektion fertiger Car-Snapshots ohne I/O (je Quelle eigener Zeitstempel, Frist 10 s).
// DoorGlyph: reine Vektorzeichnung in logischen Pixeln, Farben aus der aufgeloesten Palette (text, text2, bg, hint).
// Uebernommen aus DoorSignal.h / DoorGlyph.h des Entwurfs; nur zusammengefuehrt. Keine Detailansicht (Chris).
#pragma once
#include "gfx.h"
#include "pal.h"
#include <cstdint>
namespace k706 {
struct DoorSignal {
    unsigned known = 0, open = 0, unresolved = 0;
    int64_t nextMs = 0;  // 0 = kein Ablauf für ein offenes Teil einzuplanen
    bool stale() const { return unresolved != 0; }
    static DoorSignal read(int raw, int64_t seenLow, int64_t seenHood, int64_t now) {
        DoorSignal s;
        if (raw < 0 || raw > 63 || now < 0) return s;
        auto inspect = [&](unsigned group, int64_t when) {
            if (when <= 0 || when > now) return;
            auto bits = static_cast<unsigned>(raw) & group;
            auto age = now-when;
            if (age >= 10000) {
                s.unresolved |= bits;
                return;
            }
            s.known |= group;
            s.open |= bits;
            if (bits && (!s.nextMs || s.nextMs > 10000-age)) s.nextMs = 10000-age;
        };
        inspect(31u, seenLow);
        inspect(32u, seenHood);
        return s;
    }
    // Nur für kontinuierliche Live-Frames derselben Sitzung. Keine Wiederholung beim Aufwachen.
    unsigned addedSince(const DoorSignal& prior) const {
        return open & prior.known & ~prior.open;
    }
};
struct DoorGlyph {
    Path car, glass[6], mark[2], blade[6], hoodSeam, hatchSeam, rearGlass;
    DoorGlyph() {
        car.moveTo(32, 3);
        car.quadTo(42, 3, 44, 8);
        car.quadTo(46, 12, 46, 20);
        car.lineTo(46, 52);
        car.quadTo(46, 61, 39, 61);
        car.lineTo(25, 61);
        car.quadTo(18, 61, 18, 52);
        car.lineTo(18, 20);
        car.quadTo(18, 12, 20, 8);
        car.quadTo(22, 3, 32, 3);
        car.close();
        glass[0].moveTo(20.5f, 19);
        glass[0].quadTo(32, 15, 43.5f, 19);
        glass[0].lineTo(40, 27);
        glass[0].quadTo(32, 25, 24, 27);
        glass[0].close();
        glass[1].moveTo(24, 49);
        glass[1].quadTo(32, 50.5f, 40, 49);
        glass[1].lineTo(42, 55);
        glass[1].quadTo(32, 57, 22, 55);
        glass[1].close();
        glass[2].moveTo(20, 24);
        glass[2].lineTo(23.5f, 29);
        glass[2].lineTo(23.5f, 36);
        glass[2].lineTo(20, 36);
        glass[2].close();
        glass[3].moveTo(44, 24);
        glass[3].lineTo(40.5f, 29);
        glass[3].lineTo(40.5f, 36);
        glass[3].lineTo(44, 36);
        glass[3].close();
        glass[4].moveTo(20, 38);
        glass[4].lineTo(23.5f, 38);
        glass[4].lineTo(23.5f, 46);
        glass[4].lineTo(20, 50);
        glass[4].close();
        glass[5].moveTo(44, 38);
        glass[5].lineTo(40.5f, 38);
        glass[5].lineTo(40.5f, 46);
        glass[5].lineTo(44, 50);
        glass[5].close();
        mark[0].moveTo(27.5f, 35);
        mark[0].quadTo(27.5f, 31, 32, 31);
        mark[0].quadTo(36.5f, 31, 36.5f, 34.5f);
        mark[0].quadTo(36.5f, 36.5f, 34, 38);
        mark[0].quadTo(33.25f, 38.5f, 33.25f, 40);
        mark[0].lineTo(30.5f, 40);
        mark[0].quadTo(30.5f, 37.5f, 32, 36.5f);
        mark[0].quadTo(33.5f, 35.5f, 33.5f, 34.5f);
        mark[0].quadTo(33.5f, 33.5f, 32, 33.5f);
        mark[0].quadTo(30.5f, 33.5f, 30.5f, 35);
        mark[0].close();
        mark[1].moveTo(30.5f, 41.5f);
        mark[1].lineTo(33.5f, 41.5f);
        mark[1].lineTo(33.5f, 44.5f);
        mark[1].lineTo(30.5f, 44.5f);
        mark[1].close();
        blade[0].moveTo(19, 25);
        blade[0].lineTo(19, 30);
        blade[0].lineTo(5.5f, 38);
        blade[0].quadTo(4, 39, 3.5f, 37);
        blade[0].lineTo(3, 33);
        blade[0].quadTo(3, 31, 5, 30);
        blade[0].close();
        blade[1].moveTo(45, 25);
        blade[1].lineTo(45, 30);
        blade[1].lineTo(58.5f, 38);
        blade[1].quadTo(60, 39, 60.5f, 37);
        blade[1].lineTo(61, 33);
        blade[1].quadTo(61, 31, 59, 30);
        blade[1].close();
        blade[2].moveTo(19, 38);
        blade[2].lineTo(19, 43);
        blade[2].lineTo(9, 51);
        blade[2].quadTo(7, 52, 6, 50);
        blade[2].lineTo(4, 46);
        blade[2].quadTo(4, 45, 6, 44);
        blade[2].close();
        blade[3].moveTo(45, 38);
        blade[3].lineTo(45, 43);
        blade[3].lineTo(55, 51);
        blade[3].quadTo(57, 52, 58, 50);
        blade[3].lineTo(60, 46);
        blade[3].quadTo(60, 45, 58, 44);
        blade[3].close();
        blade[4].moveTo(18, 48);
        blade[4].lineTo(46, 48);
        blade[4].lineTo(46, 52);
        blade[4].quadTo(46, 61, 39, 61);
        blade[4].lineTo(25, 61);
        blade[4].quadTo(18, 61, 18, 52);
        blade[4].close();
        blade[5].moveTo(32, 3);
        blade[5].quadTo(42, 3, 44, 8);
        blade[5].quadTo(45, 11, 45.75f, 16);
        blade[5].lineTo(40, 14.5f);
        blade[5].quadTo(32, 13, 24, 14.5f);
        blade[5].lineTo(18.25f, 16);
        blade[5].quadTo(19, 11, 20, 8);
        blade[5].quadTo(22, 3, 32, 3);
        blade[5].close();
        hoodSeam.moveTo(18, 14);
        hoodSeam.quadTo(32, 10, 46, 14);
        hoodSeam.lineTo(46, 18);
        hoodSeam.quadTo(32, 13, 18, 18);
        hoodSeam.close();
        hatchSeam.moveTo(18, 46);
        hatchSeam.lineTo(46, 46);
        hatchSeam.lineTo(46, 49);
        hatchSeam.lineTo(18, 49);
        hatchSeam.close();
        rearGlass.moveTo(22, 51);
        rearGlass.lineTo(42, 51);
        rearGlass.lineTo(40, 56);
        rearGlass.quadTo(32, 57, 24, 56);
        rearGlass.close();
    }
    // open = validierte Bits. stale = zuvor offen und inzwischen unklar.
    // angle[4] optional, positiver Restwinkel je Seitentür 0..8 Grad, sonst Endlage.
    // v2.15 (Designrevision 3, Abschnitt 3): freier Kopfbereich links vom Emblem, 60 x 54 ab (530,11)
    void draw(Canvas& c, const Pal& t, unsigned open, bool stale, const float* angle = nullptr, float ox = 530, float oy = 11) const {
        open &= 63u;
        if (!open && !stale) return;
        c.save(); c.translate(ox, oy);
        c.drawPath(car, Paint::fill(open ? t.text : t.text2));
        for (const auto& g : glass) c.drawPath(g, Paint::fill(t.bg));
        if (stale) for (const auto& q : mark) c.drawPath(q, Paint::fill(t.bg));
        for (unsigned i=0; i<4; ++i) if (open & (1u<<i)) {
            const bool moving = angle && angle[i] > 0;
            if (moving) {
                const float x = (i&1) ? 46.f : 18.f, y = (i<2) ? 27.5f : 40.5f;
                c.save(); c.translate(x,y); c.rotate((i&1) ? angle[i] : -angle[i]); c.translate(-x,-y);
            }
            c.drawPath(blade[i], Paint::fill(t.hint));
            if (moving) c.restore();
        }
        if (open & 16u) {
            c.drawPath(hatchSeam, Paint::fill(t.bg));
            c.drawPath(blade[4], Paint::fill(t.hint));
            c.drawPath(rearGlass, Paint::fill(t.bg));
        }
        if (open & 32u) {
            c.drawPath(hoodSeam, Paint::fill(t.bg));
            c.drawPath(blade[5], Paint::fill(t.hint));
        }
        c.restore();
    }
};
} // namespace k706
