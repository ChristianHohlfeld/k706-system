#include "font.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace k706 {

std::shared_ptr<Font> Font::load(std::vector<uint8_t> bytes, const char* name) {
    auto f = std::make_shared<Font>();
    f->data = std::move(bytes);
    f->name = name ? name : "";
    if (!f->parse()) return nullptr;
    return f;
}

bool Font::parse() {
    if (data.size() < 12) return false;
    uint32_t tag0 = u32(0);
    if (tag0 != 0x00010000 && tag0 != 0x74727565 /*true*/) return false;   // nur TrueType-Konturen
    int nt = u16(4);
    size_t head = 0, maxp = 0, hhea = 0, cmap = 0;
    for (int i = 0; i < nt; i++) {
        size_t r = 12 + 16 * (size_t)i;
        uint32_t tag = u32(r), off = u32(r + 8);
        if (off >= data.size()) continue;
        switch (tag) {
            case 0x68656164: head = off; break;   // head
            case 0x6d617870: maxp = off; break;   // maxp
            case 0x68686561: hhea = off; break;   // hhea
            case 0x686d7478: hmtx = off; break;   // hmtx
            case 0x6c6f6361: loca = off; break;   // loca
            case 0x676c7966: glyf = off; break;   // glyf
            case 0x636d6170: cmap = off; break;   // cmap
        }
    }
    if (!head || !maxp || !hhea || !hmtx || !loca || !glyf || !cmap) return false;
    upem = u16(head + 18); if (upem <= 0) upem = 1000;
    longLoca = s16(head + 50) != 0;
    numGlyphs = u16(maxp + 4);
    numHM = u16(hhea + 34);
    int ns = u16(cmap + 2);
    for (int i = 0; i < ns; i++) {
        size_t r = cmap + 4 + 8 * (size_t)i;
        int pid = u16(r), eid = u16(r + 2); size_t off = cmap + u32(r + 4);
        int fmt = u16(off);
        bool uni = pid == 0 || (pid == 3 && (eid == 1 || eid == 10));
        if (!uni) continue;
        if (fmt == 4 && !cmap4) cmap4 = off;
        if (fmt == 12 && !cmap12) cmap12 = off;
    }
    return cmap4 || cmap12;
}

int Font::glyph(uint32_t cp) const {
    if (cmap12) {
        uint32_t n = u32(cmap12 + 12);
        size_t lo = 0, hi = n;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2, r = cmap12 + 16 + 12 * mid;
            uint32_t s = u32(r), e = u32(r + 4);
            if (cp < s) hi = mid; else if (cp > e) lo = mid + 1;
            else { uint32_t g = u32(r + 8) + (cp - s); return g < (uint32_t)numGlyphs ? (int)g : 0; }
        }
        if (!cmap4) return 0;
    }
    if (!cmap4 || cp > 0xFFFF) return 0;
    int segX2 = u16(cmap4 + 6), seg = segX2 / 2;
    size_t ends = cmap4 + 14, starts = ends + segX2 + 2, deltas = starts + segX2, ranges = deltas + segX2;
    int lo = 0, hi = seg;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        uint16_t e = u16(ends + 2 * mid);
        if (cp > e) lo = mid + 1; else hi = mid;
    }
    if (lo >= seg) return 0;
    uint16_t s = u16(starts + 2 * lo), e = u16(ends + 2 * lo);
    if (cp < s || cp > e) return 0;
    uint16_t delta = u16(deltas + 2 * lo), ro = u16(ranges + 2 * lo);
    int g;
    if (ro == 0) g = (cp + delta) & 0xFFFF;
    else {
        size_t a = ranges + 2 * lo + ro + 2 * (cp - s);
        g = u16(a); if (g) g = (g + delta) & 0xFFFF;
    }
    return g < numGlyphs ? g : 0;
}

float Font::advance(int gid) const {
    if (numHM <= 0) return 0;
    int i = gid < numHM ? gid : numHM - 1;
    return (float)u16(hmtx + 4 * (size_t)i);
}

bool Font::glyfRange(int gid, size_t& off, size_t& len) const {
    if (gid < 0 || gid >= numGlyphs) return false;
    size_t a, b;
    if (longLoca) { a = u32(loca + 4 * (size_t)gid); b = u32(loca + 4 * (size_t)gid + 4); }
    else { a = (size_t)u16(loca + 2 * (size_t)gid) * 2; b = (size_t)u16(loca + 2 * (size_t)gid + 2) * 2; }
    if (b <= a) return false;
    off = glyf + a; len = b - a;
    return off + len <= data.size();
}

bool Font::box(int gid, float& x0, float& y0, float& x1, float& y1) const {
    size_t off, len;
    if (!glyfRange(gid, off, len) || len < 10) return false;
    x0 = s16(off + 2); y0 = s16(off + 4); x1 = s16(off + 6); y1 = s16(off + 8);
    return true;
}

void Font::outline(int gid, Path& out, float scaleX, float scaleY, float ox, float oy) const {
    float m[6] = {scaleX, 0, 0, -scaleY, ox, oy};   // Font-Einheiten (y oben) -> Pixel (y unten)
    outlineRec(gid, out, m, 0);
}

void Font::outlineRec(int gid, Path& out, const float m[6], int depth) const {
    size_t off, len;
    if (depth > 6 || !glyfRange(gid, off, len) || len < 10) return;
    int nc = s16(off);
    auto X = [&](float x, float y) { return m[0] * x + m[2] * y + m[4]; };
    auto Y = [&](float x, float y) { return m[1] * x + m[3] * y + m[5]; };
    if (nc >= 0) {
        size_t p = off + 10;
        std::vector<int> ends(nc);
        int npts = 0;
        for (int i = 0; i < nc; i++) { ends[i] = u16(p + 2 * i); npts = ends[i] + 1; }
        p += 2 * nc;
        int il = u16(p); p += 2 + il;
        std::vector<uint8_t> fl(npts);
        for (int i = 0; i < npts;) {
            if (p >= data.size()) return;
            uint8_t f = data[p++]; fl[i++] = f;
            if (f & 8) { if (p >= data.size()) return; int r = data[p++]; while (r-- > 0 && i < npts) fl[i++] = f; }
        }
        std::vector<float> xs(npts), ys(npts);
        int v = 0;
        for (int i = 0; i < npts; i++) {
            uint8_t f = fl[i];
            if (f & 2) { int d = p < data.size() ? data[p] : 0; p++; v += (f & 16) ? d : -d; }
            else if (!(f & 16)) { v += s16(p); p += 2; }
            xs[i] = (float)v;
        }
        v = 0;
        for (int i = 0; i < npts; i++) {
            uint8_t f = fl[i];
            if (f & 4) { int d = p < data.size() ? data[p] : 0; p++; v += (f & 32) ? d : -d; }
            else if (!(f & 32)) { v += s16(p); p += 2; }
            ys[i] = (float)v;
        }
        int st = 0;
        for (int c = 0; c < nc; c++) {
            int en = ends[c];
            if (en < st || en >= npts) break;
            int n = en - st + 1;
            auto on = [&](int k) { return (fl[st + (k % n)] & 1) != 0; };
            auto px = [&](int k) { return xs[st + (k % n)]; };
            auto py = [&](int k) { return ys[st + (k % n)]; };
            // Startpunkt: erster Punkt auf der Kurve, sonst Mitte zwischen zwei Kontrollpunkten
            int s0 = -1;
            for (int k = 0; k < n; k++) if (on(k)) { s0 = k; break; }
            float sx, sy;
            if (s0 < 0) { sx = (px(0) + px(1)) / 2; sy = (py(0) + py(1)) / 2; s0 = 0; }
            else { sx = px(s0); sy = py(s0); }
            out.moveTo(X(sx, sy), Y(sx, sy));
            bool hasCtl = false; float cx = 0, cy = 0;
            for (int k = 1; k <= n; k++) {
                int idx = s0 + k;
                float x = px(idx), y = py(idx);
                if (on(idx)) {
                    if (hasCtl) out.quadTo(X(cx, cy), Y(cx, cy), X(x, y), Y(x, y));
                    else out.lineTo(X(x, y), Y(x, y));
                    hasCtl = false;
                } else {
                    if (hasCtl) {
                        float mx = (cx + x) / 2, my = (cy + y) / 2;
                        out.quadTo(X(cx, cy), Y(cx, cy), X(mx, my), Y(mx, my));
                    }
                    cx = x; cy = y; hasCtl = true;
                }
            }
            if (hasCtl) out.quadTo(X(cx, cy), Y(cx, cy), X(sx, sy), Y(sx, sy));
            out.close();
            st = en + 1;
        }
    } else {
        size_t p = off + 10;
        for (int guard = 0; guard < 64; guard++) {
            uint16_t flags = u16(p), cg = u16(p + 2); p += 4;
            float dx, dy;
            if (flags & 1) { dx = s16(p); dy = s16(p + 2); p += 4; }
            else { dx = (int8_t)data[p]; dy = (int8_t)data[p + 1]; p += 2; }
            float a = 1, b = 0, c = 0, d = 1;
            if (flags & 8) { a = d = s16(p) / 16384.f; p += 2; }
            else if (flags & 0x40) { a = s16(p) / 16384.f; d = s16(p + 2) / 16384.f; p += 4; }
            else if (flags & 0x80) { a = s16(p) / 16384.f; b = s16(p + 2) / 16384.f; c = s16(p + 4) / 16384.f; d = s16(p + 6) / 16384.f; p += 8; }
            if (!(flags & 2)) { dx = 0; dy = 0; }   // Punktanker nicht unterstuetzt (in den Teilmengen nicht benutzt)
            // m' = m * [a c dx; b d dy]
            float n[6] = {m[0] * a + m[2] * b, m[1] * a + m[3] * b, m[0] * c + m[2] * d, m[1] * c + m[3] * d,
                          m[0] * dx + m[2] * dy + m[4], m[1] * dx + m[3] * dy + m[5]};
            outlineRec(cg, out, n, depth + 1);
            if (!(flags & 0x20)) break;
        }
    }
}

void Face::lookup(uint32_t cp, const Font*& f, int& gid) const {
    for (auto& c : chain) {
        if (!c) continue;
        int g = c->glyph(cp);
        if (g) { f = c.get(); gid = g; return; }
    }
    f = chain.empty() ? nullptr : chain[0].get(); gid = 0;
}

void utf8Decode(const char* s, std::vector<uint32_t>& out) {
    out.clear();
    const uint8_t* p = (const uint8_t*)s;
    while (*p) {
        uint32_t c = *p++;
        if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
        else if (c >= 0xE0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
        out.push_back(c);
    }
}

std::string utf8Encode(uint32_t c) {
    std::string s;
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) { s += (char)(0xC0 | c >> 6); s += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += (char)(0xE0 | c >> 12); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
    else { s += (char)(0xF0 | c >> 18); s += (char)(0x80 | (c >> 12 & 63)); s += (char)(0x80 | (c >> 6 & 63)); s += (char)(0x80 | (c & 63)); }
    return s;
}

// ------------------------------------------------------------------ Rasterizer (Flaechenakkumulation)
static void accLine(float* acc, int w, int h, Pt p0, Pt p1) {
    if (p0.y == p1.y) return;
    float dir;
    if (p0.y < p1.y) dir = 1; else { dir = -1; std::swap(p0, p1); }
    float dxdy = (p1.x - p0.x) / (p1.y - p0.y);
    float x = p0.x;
    if (p0.y < 0) { x -= p0.y * dxdy; }
    int ystart = std::max(0, (int)std::floor(p0.y)), yend = std::min(h, (int)std::ceil(p1.y));
    for (int y = ystart; y < yend; y++) {
        float* row = acc + (size_t)y * (w + 2);
        float dy = std::min((float)(y + 1), p1.y) - std::max((float)y, p0.y);
        float xnext = x + dxdy * dy;
        float d = dy * dir;
        float x0 = x, x1 = xnext;
        if (x0 > x1) std::swap(x0, x1);
        x0 = std::max(0.f, std::min((float)w, x0)); x1 = std::max(0.f, std::min((float)w, x1));
        float x0floor = std::floor(x0); int x0i = (int)x0floor;
        float x1ceil = std::ceil(x1); int x1i = (int)x1ceil;
        if (x1i <= x0i + 1) {
            float xmf = 0.5f * (x0 + x1) - x0floor;
            row[x0i] += d - d * xmf;
            row[x0i + 1] += d * xmf;
        } else {
            float s = 1.f / (x1 - x0);
            float x0f = x0 - x0floor;
            float a0 = 0.5f * s * (1 - x0f) * (1 - x0f);
            float x1f = x1 - x1ceil + 1;
            float am = 0.5f * s * x1f * x1f;
            row[x0i] += d * a0;
            if (x1i == x0i + 2) row[x0i + 1] += d * (1 - a0 - am);
            else {
                float a1 = s * (1.5f - x0f);
                row[x0i + 1] += d * (a1 - a0);
                for (int xi = x0i + 2; xi < x1i - 1; xi++) row[xi] += d * s;
                float a2 = a1 + (x1i - x0i - 3) * s;
                row[x1i - 1] += d * (1 - a2 - am);
            }
            row[x1i] += d * am;
        }
        x = xnext;
    }
}

void rasterizeCoverage(const std::vector<std::vector<Pt>>& contours, int w, int h, std::vector<float>& acc, uint8_t* out, int stride) {
    acc.assign((size_t)(w + 2) * h, 0.f);
    for (const auto& c : contours) {
        size_t n = c.size();
        if (n < 2) continue;
        for (size_t i = 0; i < n; i++) accLine(acc.data(), w, h, c[i], c[(i + 1) % n]);
    }
    for (int y = 0; y < h; y++) {
        float s = 0; const float* row = acc.data() + (size_t)y * (w + 2);
        for (int x = 0; x < w; x++) {
            s += row[x];
            float a = std::fabs(s); if (a > 1) a = 1;
            out[(size_t)y * stride + x] = (uint8_t)(a * 255.f + 0.5f);
        }
    }
}

// ------------------------------------------------------------------ Atlas
void GlyphAtlas::clear() {
    map.clear(); shelfX = shelfY = shelfH = 0;
    std::fill(pix.begin(), pix.end(), 0);
    dirtyY0 = 0; dirtyY1 = SIZE; generation++;
}

const GlyphSlot* GlyphAtlas::get(const Font* f, int gid, float sx, float sy, int subX) {
    if (!f) return nullptr;
    Key k{f, gid, (int)std::lround(sx * 16), (int)std::lround(sy * 16), subX};
    auto it = map.find(k);
    if (it != map.end()) return &it->second;
    GlyphSlot gs{0, 0, 0, 0, 0, 0, true};
    float x0, y0, x1, y1;
    float qx = k.sx / 16.f, qy = k.sy / 16.f;
    float scx = qx / f->upem, scy = qy / f->upem;
    if (gid > 0 && f->box(gid, x0, y0, x1, y1) && x1 > x0 && y1 > y0) {
        float off = subX / 4.f;
        int L = (int)std::floor(x0 * scx + off) - 1, R = (int)std::ceil(x1 * scx + off) + 1;
        int T = (int)std::floor(-y1 * scy) - 1, B = (int)std::ceil(-y0 * scy) + 1;
        int w = R - L, h = B - T;
        if (w > 0 && h > 0 && w < SIZE && h < SIZE / 2) {
            if (shelfX + w + 1 > SIZE) { shelfY += shelfH + 1; shelfX = 0; shelfH = 0; }
            if (shelfY + h + 1 > SIZE) return nullptr;     // voll
            Path p;
            f->outline(gid, p, scx, scy, off - L, -T);
            std::vector<std::vector<Pt>> cs; std::vector<bool> cl;
            p.flatten(Mat(), 0.12f, cs, cl);
            static thread_local std::vector<float> acc;
            rasterizeCoverage(cs, w, h, acc, pix.data() + (size_t)shelfY * SIZE + shelfX, SIZE);
            gs = {shelfX, shelfY, w, h, (float)L, (float)T, false};
            dirtyY0 = std::min(dirtyY0, shelfY); dirtyY1 = std::max(dirtyY1, shelfY + h);
            shelfX += w + 1; shelfH = std::max(shelfH, h);
        }
    }
    auto r = map.emplace(k, gs);
    return &r.first->second;
}

}  // namespace k706
