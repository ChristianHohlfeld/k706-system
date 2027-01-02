#include "ui.h"
#include "k706.h"
#include <cstdio>

namespace k706 {

static FontRef loadFile(const std::string& p) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return nullptr;
    std::vector<uint8_t> b;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 0 && n < 40 * 1024 * 1024) { b.resize((size_t)n); if (fread(b.data(), 1, (size_t)n, f) != (size_t)n) b.clear(); }
    fclose(f);
    if (b.empty()) return nullptr;
    return Font::load(std::move(b), p.c_str());
}

void Fonts::loadSystem(const char* dir) {
    std::string d = dir;
    sysReg = loadFile(d + "/Roboto-Regular.ttf");
    sysBold = loadFile(d + "/Roboto-Bold.ttf");
    sysMed = loadFile(d + "/Roboto-Medium.ttf");
    condB = loadFile(d + "/RobotoCondensed-Bold.ttf");
    condBI = loadFile(d + "/RobotoCondensed-BoldItalic.ttf");
    const char* ex[] = {"NotoSansSymbols-Regular-Subsetted.ttf", "NotoSansSymbols-Regular-Subsetted2.ttf", "DroidSansFallbackFull.ttf", "DroidSansFallback.ttf", "NotoSansSymbols-Regular.ttf", "DejaVuSans.ttf"};
    for (const char* e : ex) { auto f = loadFile(d + "/" + e); if (f) extra.push_back(f); }
    KLOGI("Systemschriften: reg %d bold %d med %d condB %d condBI %d, Ausweich %d", !!sysReg, !!sysBold, !!sysMed, !!condB, !!condBI, (int)extra.size());
    rebuild();
}

void Fonts::setEmbedded(int id, std::vector<uint8_t> bytes) {
    if (id < 0 || id >= F_COUNT) return;
    auto f = Font::load(std::move(bytes), "embedded");
    if (!f) { KLOGW("Schrift %d nicht lesbar", id); return; }
    emb[id] = f;
    rebuild();
}

void Fonts::rebuild() {
    FontRef reg = sysReg ? sysReg : emb[F_ROBOTO], bld = sysBold ? sysBold : (emb[F_ROBOTO_B] ? emb[F_ROBOTO_B] : reg);
    FontRef med = sysMed ? sysMed : bld;
    auto chain = [&](FontRef primary, FontRef fb) {
        Face fc;
        if (primary) fc.chain.push_back(primary);
        if (fb && fb != primary) fc.chain.push_back(fb);
        if (reg && reg != primary && reg != fb) fc.chain.push_back(reg);
        if (emb[F_ROBOTO] && emb[F_ROBOTO] != reg) fc.chain.push_back(emb[F_ROBOTO]);
        for (auto& e : extra) fc.chain.push_back(e);
        return fc;
    };
    regular = chain(reg, nullptr);
    bold = chain(bld, reg);
    medium = chain(med, reg);
    for (int i = 0; i < F_COUNT; i++) {
        FontRef fb;   // Cockpit.Fonts.fallback
        switch (i) {
            case F_BARLOW_BI: fb = condBI ? condBI : bld; break;
            case F_BARLOW_B: fb = condB ? condB : bld; break;
            case F_INTER_B: case F_DM_B: case F_MANROPE_B: case F_ROBOTO_B: fb = bld; break;
            default: fb = reg;
        }
        face[i] = chain(emb[i] ? emb[i] : fb, fb);
    }
    flut = face[F_INTER_B]; flut.zoom = .80f;
    gen++;
}

}  // namespace k706
