#include "emblem.h"
#include "k706.h"
namespace k706 {

const Path& emblemPath() {
    static Path p = [] {
        Path q;
        q.addCircle(50.f, 50.f, 50.f, false);
        q.addCircle(50.f, 50.f, 45.25f, true);
        q.moveTo(27.6f, 8.8f); q.lineTo(34.62f, 5.72f); q.lineTo(49.56f, 39.37f); q.quadTo(50.f, 40.37f, 50.44f, 39.37f);
        q.lineTo(65.38f, 5.72f); q.lineTo(72.4f, 8.8f); q.lineTo(55.35f, 47.19f); q.quadTo(55.025f, 47.916667f, 54.23f, 47.916667f);
        q.lineTo(45.77f, 47.916667f); q.quadTo(44.975f, 47.916667f, 44.65f, 47.19f); q.close();
        q.moveTo(6.74f, 32.1f); q.lineTo(11.2f, 23.55f); q.lineTo(35.2f, 72.02f); q.quadTo(35.68f, 73.f, 36.12f, 72.f);
        q.lineTo(44.65f, 52.81f); q.quadTo(44.975f, 52.083333f, 45.77f, 52.083333f); q.lineTo(54.23f, 52.083333f);
        q.quadTo(55.025f, 52.083333f, 55.35f, 52.81f); q.lineTo(63.88f, 72.f); q.quadTo(64.32f, 73.f, 64.8f, 72.02f);
        q.lineTo(88.8f, 23.55f); q.lineTo(93.26f, 32.1f); q.lineTo(65.77f, 87.7f); q.cubicTo(65.14f, 88.98f, 63.52f, 88.98f, 62.94f, 87.68f);
        q.lineTo(50.44f, 60.08f); q.quadTo(50.f, 59.08f, 49.56f, 60.08f); q.lineTo(37.06f, 87.68f);
        q.cubicTo(36.48f, 88.98f, 34.86f, 88.98f, 34.23f, 87.7f); q.close();
        return q;
    }();
    return p;
}

void drawEmblem(Canvas& c, float cx, float cy, float size, uint32_t rgb, float alpha) {
    if (!(alpha > 0.f)) return;
    Paint p(0xFF000000u | rgb);
    p.alpha(jround(255 * std::min(1.f, alpha)));
    int n = c.save();
    c.translate(cx - size / 2.f, cy - size / 2.f);
    c.scale(size / 100.f, size / 100.f);
    c.drawPath(emblemPath(), p);
    c.restoreToCount(n);
}

void drawEmblemHeader(Canvas& c, bool night, float vis) {
    if (!(vis > 0.f)) return;
    Paint p(night ? 0xFFF6F8F9 : 0xFF142025);
    p.alpha(jround((night ? 204 : 179) * std::min(1.f, vis)));
    int n = c.save();
    c.translate(616.f, 18.f);
    c.scale(0.48f, 0.48f);
    c.drawPath(emblemPath(), p);
    c.restoreToCount(n);
}

}  // namespace k706
