// v2.15 (Astra Rev. 3, Abschnitt 5): Einstellungen -> Fahrtenbuch. Liste (neueste zuerst, drei sichtbare Fahrten) und
// Fahrt mit fuenf Reitern (Uebersicht, Verlauf, Ereignisse, Messwerte, Sprit) je Familie in Hell und Dunkel.
// Alle Daten kommen fertig formatiert aus Java (TripBridge/TripText, nur lesend); der Renderer zeichnet nur.
// Verspaetete Antworten mit anderer Fahrt-ID/Anfrage-Nr. oder bei geschlossener Seite werden verworfen.
#include <cstdio>
#include <cstdlib>
#include "k706.h"
#include "painter.h"

namespace k706 {

static uint32_t A(uint32_t c, float a) { return (c & 0x00FFFFFFu) | ((uint32_t)clampv(jround(255 * a), 0, 255) << 24); }
static Path svgP(const char* d) { Path p; parseSvg(d, p); return p; }
static std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> f; size_t a = 0;
    for (;;) { size_t b = s.find(sep, a); f.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a)); if (b == std::string::npos) break; a = b + 1; }
    return f;
}
static const char* const TAB_NAME[5] = {"\xC3\x9C" "bersicht", "Verlauf", "Ereignisse", "Messwerte", "Sprit"};
static const char* const DASH = "\xE2\x80\x94";

// ------------------------------------------------------------------ Navigation
void Painter::openTrips() {
    mode = TRIPS; tripTop = std::max(0, tripTop); tripScroll = 0; dragKind = 0;
    if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), "");
}

void Painter::openTrip(const std::string& id) {
    tripId = id; tripReq++; tripTab = 0; tripSheet = 0; tripSeries = 0; tripCursorMs = -1; tripEvScroll = tripMwScroll = 0;
    tripRaw = tripBig = false; trip = TripDetail(); tripWin.clear(); tripWinRel.clear(); tripWinClock.clear(); tripWinAsked = -1;
    tripDelId.clear();
    mode = TRIP;
    if (sink) sink(CMD_TRIP_OPEN, tripReq, id);
}

void Painter::tripAskWindow(int64_t ms) {
    if (ms < 0 || trip.id.empty()) return;
    if (ms == tripWinAsked) return;
    if (nowU - tripWinAt < 60 && tripWinAsked >= 0) return;          // hoechstens ~16 Anfragen/s beim Ziehen
    tripWinAsked = ms; tripWinAt = nowU; tripWinReq++;
    if (sink) sink(CMD_TRIP_WINDOW, (int)std::min<int64_t>(ms, 0x7fffffff), trip.id + "\t" + std::to_string(tripWinReq));
}

/** Uebernimmt neue Lieferungen (genau einmal je Revision); fremde Anfrage-Nr./ID verwerfen. */
void Painter::tripParse() {
    if (host.tripListRev != tripListSeen) {
        tripListSeen = host.tripListRev;
        std::vector<TripRow> rows; bool head = false;
        for (const std::string& l : host.tripList) {
            auto f = split(l, '\t');
            if (f[0] == "L" && f.size() >= 4) {
                head = true; tripOffset = atoi(f[1].c_str()); tripTotal = atoi(f[2].c_str()); tripState = f[3]; tripHint = f.size() > 4 ? f[4] : "";
            } else if (f[0] == "T" && f.size() >= 13) {
                TripRow r; r.id = f[1]; r.date = f[2]; r.span = f[3]; r.route = f[4]; r.km = f[5]; r.dur = f[6]; r.avg = f[7]; r.cost = f[8];
                r.liters = f[9]; r.st = f[10]; r.stText = f[11]; r.thumb = f[12];
                rows.push_back(r);
            }
        }
        if (head) tripRows = rows;
    }
    if (host.tripDetailRev != tripDetailSeen) {
        tripDetailSeen = host.tripDetailRev;
        TripDetail d; bool ok = false;
        for (const std::string& l : host.tripDetail) {
            auto f = split(l, '\t');
            const std::string& k = f[0];
            auto at = [&f](size_t i) { return i < f.size() ? f[i] : std::string(); };
            if (k == "D") {
                d.req = atoi(at(1).c_str()); d.id = at(2); d.state = at(3);
                if (d.req == tripReq && d.state == "gone") { d.id = tripId; ok = true; break; }      // Fahrt nicht mehr vorhanden
                ok = d.req == tripReq && d.id == tripId; if (!ok) break;
            }
            else if (k == "H") d.head = at(1);
            else if (k == "S") { d.sText = at(1); d.sCaution = at(2) == "1"; d.sDetail = at(3); }
            else if (k == "O") d.O.push_back({at(1), at(2)});
            else if (k == "K") { d.kBig = at(1); d.kSub = at(2); }
            else if (k == "R") d.route = at(1);
            else if (k == "RF") { d.rFirst = at(1); d.rLast = at(2); }
            else if (k == "RN") d.rNote = at(1);
            else if (k == "P" && f.size() >= 9) {
                TripSeries s; s.key = f[1]; s.label = f[2]; s.unit = f[3]; s.maxText = f[4]; s.dur = atoll(f[5].c_str());
                s.lo = (float)strtod(f[6].c_str(), nullptr); s.hi = (float)strtod(f[7].c_str(), nullptr);
                auto b = split(f[8], ',');
                s.mn.assign(b.size(), NAN); s.mx.assign(b.size(), NAN);
                for (size_t i = 0; i < b.size(); i++) {
                    size_t c = b[i].find(':');
                    if (c == std::string::npos) continue;
                    s.mn[i] = (float)strtod(b[i].substr(0, c).c_str(), nullptr); s.mx[i] = (float)strtod(b[i].substr(c + 1).c_str(), nullptr);
                }
                d.P.push_back(s);
            }
            else if (k == "E") d.E.push_back({at(1), at(2), at(3), at(4), at(5)});
            else if (k == "X") d.X.push_back({at(1), "", at(2), at(3), ""});
            else if (k == "FB") { d.fbAmount = at(1); d.fbQuality = at(2); }
            else if (k == "FM") d.fm = at(1);
            else if (k == "F") d.F.push_back({at(1), at(2), at(3) == "1"});
            else if (k == "FS") d.FS.push_back(at(1));
            else if (k == "FQ") d.FQ.push_back({at(1), at(2)});
            else if (k == "FP") d.FP.push_back({at(1), at(2)});
            else if (k == "Q") d.Q.push_back({at(1), at(2)});
        }
        if (ok) { trip = d; if (tripSeries >= (int)trip.P.size()) tripSeries = 0; }
    }
    if (host.tripWindowRev != tripWindowSeen) {
        tripWindowSeen = host.tripWindowRev;
        std::vector<TripKV> v; bool ok = false; std::string rel, clk;
        for (const std::string& l : host.tripWindow) {
            auto f = split(l, '\t');
            if (f[0] == "W" && f.size() >= 6) { ok = atoi(f[1].c_str()) == tripWinReq && f[2] == tripId; rel = f[4]; clk = f[5]; if (!ok) break; }
            else if (f[0] == "V" && f.size() >= 3) v.push_back({f[1], f[2]});
        }
        if (ok) { tripWin = v; tripWinRel = rel; tripWinClock = clk; }
    }
}

// ------------------------------------------------------------------ Grund, Kopf, Spur
void Painter::tripBg(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    Path full; full.addRect(0, 0, 1280, 720);
    if (fam == FAM_MAXIM && !light) {
        Shader s = Shader::linear(0, 0, 0, 720, {0xFF2A0A1E, 0xFF1A0816, 0xFF11081B});
        Paint q(0xFF000000); q.shader = &s; c.drawPath(full, q);
    } else {
        Shader s = Shader::linear(0, 0, 0, 720, {p.sky, p.bg, p.bg});
        Paint q(0xFF000000); q.shader = &s; c.drawPath(full, q);
    }
    if (fam == FAM_APEX) {
        for (int i = 0; i < 15; i++) {
            Path w; w.moveTo(-140, 230 + i * 18.f); w.quadTo(310, 50 + i * 15.f, 625, 340 + i * 17.f); w.quadTo(940, 630 + i * 19.f, 1450, 198 + i * 12.f);
            c.drawPath(w, Paint::strokeP(A(p.a, light ? 0.035f : 0.05f), 1, CAP_BUTT, JOIN_ROUND));
        }
    } else if (fam == FAM_NITRO) {
        for (int i = 0; i < 26; i++) {
            float ang = (float)(i * M_PI / 13), X = std::cos(ang), Y = std::sin(ang);
            Path w; w.moveTo(640 + X * 185, 370 + Y * 160); w.lineTo(640 + X * 1200, 370 + Y * 1100);
            w.lineTo(640 + std::cos(ang + 0.11f) * 1200, 370 + std::sin(ang + 0.11f) * 1100); w.close();
            c.drawPath(w, Paint(A(i % 2 ? p.b : p.a, 0.05f)));
        }
    } else {
        Path r = svgP("M875 0H1160L740 720H461Z");
        c.drawPath(r, Paint(A(p.a, 0.035f)));
    }
}

/** v2.16: geladene, abgeschlossene Fahrt (laufende/pausierte Fahrt nie; Java prueft zusaetzlich). */
bool Painter::tripDeletable() const {
    return trip.id == tripId && !tripId.empty() && trip.state == "ok" && trip.sText != "L\xC3\xA4uft" && trip.sText != "Pausiert";
}

/** v2.16 (wie Meine Designs, Gegencheck 10): erster Tipp schaltet scharf, zweiter innerhalb 4 s loescht – genau ein Befehl. */
void Painter::tripDeleteTap() {
    int64_t now = uptime();
    if (!tripDeletable()) { tripDelId.clear(); return; }
    if (tripDelId == tripId && now - tripDelT <= DEL_ARM_MS) {
        std::string id = tripId;
        tripDelId.clear();
        if (sink) sink(CMD_TRIP_DELETE, 0, id);
        for (size_t i = 0; i < tripRows.size(); i++) if (tripRows[i].id == id) { tripRows.erase(tripRows.begin() + (long)i); break; }
        if (tripTotal > 0) tripTotal--;
        trip = TripDetail(); tripId.clear();
        mode = TRIPS; tripScroll = tripTop * (fam == FAM_APEX ? 166.f : 189.f);
        if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), "");
    } else { tripDelId = tripId; tripDelT = now; }
}

void Painter::tripHeader(Canvas& c, const std::string& title, std::function<void()> back, float right) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    uint32_t ink = p.ink;
    if (pressed == (int)hits.size()) rrect(c, 20, 8, 98, 76, 16, t.pressed);
    ln(c, 70, 42, 44, 42, ink, 3.2f); ln(c, 56, 29, 44, 42, ink, 3.2f); ln(c, 44, 42, 56, 55, ink, 3.2f);
    hit(20, 8, 98, 76, std::move(back));
    if (fam == FAM_APEX) {
        text(c, cut(c, title, right > 0 ? right - 118 : 900, FB, 32), 118, 54, FB, 32, ink, AL_LEFT);
        for (int i = 0; i < 3; i++) { Path s; float x = 1082 + 10.f * i; s.moveTo(x, 50); s.lineTo(x + 7, 36); s.lineTo(x + 13, 36); s.lineTo(x + 6, 50); s.close(); c.drawPath(s, Paint(light ? 0xFF23813F : p.a)); }
        text(c, "APEX", 1124, 50, FB, 19, ink, AL_LEFT, 2.4f);
        ln(c, 40, 84, 1240, 84, t.divider, 1.4f, CAP_BUTT);
    } else if (fam == FAM_MAXIM) {
        text(c, cut(c, title, right > 0 ? right - 112 : 720, BI, 34), 112, 54, BI, 34, ink, AL_LEFT);
        for (int i = 0; i < 3; i++) { Path s; float x = 872 + 14.f * i; s.moveTo(x, 52); s.lineTo(x + 11, 25); s.lineTo(x + 20, 25); s.lineTo(x + 9, 52); s.close(); c.drawPath(s, Paint(i == 2 ? ink : 0xFFFF3B5D)); }
        text(c, "MAXIM", 929, 52, BI, 34, ink, AL_LEFT, 4);
        c.save(); c.clipRect(1110, 0, 1280, 50);
        for (int row = 0; row < 6; row++) for (int col = -2; col < 22; col++) if ((row + col) % 2 == 0) {
            float y0 = row * 9.f, x0 = 1110 + col * 9.f - y0 * 0.3057f;
            Path q; q.moveTo(x0, y0); q.lineTo(x0 + 9, y0); q.lineTo(x0 + 9 - 9 * 0.3057f, y0 + 9); q.lineTo(x0 - 9 * 0.3057f, y0 + 9); q.close();
            c.drawPath(q, Paint(light ? 0xFF280A30 : 0xFFFFFFFF));
        }
        c.restore();
    } else {
        text(c, cut(c, title, right > 0 ? right - 112 : 900, BI, 36), 112, 56, BI, 36, light ? ink : 0xFFFFFFFF, AL_LEFT);
        ico3(c, 1088, 43, 11 /* IC_BOLT */, 28, light ? p.a : p.tip, 1);
        text(c, "NITRO", 1116, 51, BI, 22, ink, AL_LEFT, 2.4f);
    }
}

void Painter::tripRoute(Canvas& c, const std::string& enc, float l, float tp, float w, float h, float lw, uint32_t col, uint32_t halo) {
    if (enc.empty()) return;
    float s = std::min(w, h) / 10000.f, ox = l + (w - 10000 * s) / 2, oy = tp + (h - 10000 * s) / 2;
    float fx = NAN, fy = NAN, lx = NAN, ly = NAN;
    std::vector<Path> segs;
    for (const std::string& seg : split(enc, '|')) {
        Path p; bool first = true;
        for (const std::string& pt : split(seg, ' ')) {
            size_t k = pt.find(',');
            if (k == std::string::npos) continue;
            float x = ox + (float)atof(pt.substr(0, k).c_str()) * s, y = oy + (float)atof(pt.substr(k + 1).c_str()) * s;
            if (first) { p.moveTo(x, y); first = false; } else p.lineTo(x, y);
            if (std::isnan(fx)) { fx = x; fy = y; }
            lx = x; ly = y;
        }
        if (!first) segs.push_back(p);
    }
    for (auto& p : segs) c.drawPath(p, Paint::strokeP(halo, lw + 3.5f, CAP_ROUND, JOIN_ROUND));
    for (auto& p : segs) c.drawPath(p, Paint::strokeP(col, lw, CAP_ROUND, JOIN_ROUND));
    if (std::isnan(fx)) return;
    float r = lw > 5 ? 10.f : 7.f, q = lw > 5 ? 10.f : 6.f;
    bool same = std::fabs(fx - lx) < 2 && std::fabs(fy - ly) < 2;
    c.drawCircle(fx, fy, r + (same ? 5 : 0), Paint(halo));
    c.drawCircle(fx, fy, r + (same ? 5 : 0), Paint::strokeP(col, lw * 0.6f + 1, CAP_BUTT));
    c.drawRect(lx - q, ly - q, lx + q, ly + q, Paint(col));
}

void Painter::tripNoGps(Canvas& c, float cx, float cy, float sz, uint32_t col) {
    ico3(c, cx, cy, 16 /* IC_ROUTE */, sz, col, 2.2f);
    c.drawLine(cx - sz * 0.5f, cy - sz * 0.5f, cx + sz * 0.5f, cy + sz * 0.5f, Paint::strokeP(col, 3, CAP_ROUND, JOIN_ROUND));
}

// ================================================================== Liste
void Painter::tripsPage(Canvas& c) {
    tripParse();
    tripBg(c);
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    // Zeilengeometrie je Familie
    float rowY0, rowH;
    if (fam == FAM_APEX) { rowY0 = 156; rowH = 166; }
    else if (fam == FAM_MAXIM) { rowY0 = 107; rowH = 189; }
    else { rowY0 = 104; rowH = 189; }
    int total = std::max(tripTotal, (int)tripRows.size() + tripOffset);
    float maxScroll = std::max(0.f, (total - 3) * rowH);
    tripScroll = std::max(0.f, std::min(maxScroll, tripScroll));
    int first = (int)(tripScroll / rowH);
    float sub = tripScroll - first * rowH;
    if (fam == FAM_APEX) {
        static const char* const H[5] = {"FAHRT", "STRECKE", "DAUER", "\xC3\x98 FAHRT", "SPRIT"};
        static const float HX[5] = {54, 487, 674, 851, 1042};
        for (int i = 0; i < 5; i++) text(c, H[i], HX[i], 137, FB, 16, p.sub, AL_LEFT, 1.9f);
        ln(c, 40, 156, 1240, 156, t.divider, 1.2f, CAP_BUTT);
    }
    c.save();
    c.clipRect(0, fam == FAM_APEX ? 157.f : 96.f, 1280, fam == FAM_APEX ? 656.f : 676.f);
    for (int vi = 0; vi < 4; vi++) {
        int idx = first + vi;
        int li = idx - tripOffset;
        float y = rowY0 + vi * rowH - sub;
        if (idx >= total) break;
        if (li < 0 || li >= (int)tripRows.size()) {
            text(c, "\xE2\x80\xA6", 640, y + rowH / 2, FI, 26, p.sub, AL_CENTER);
            continue;
        }
        const TripRow& r = tripRows[li];
        bool pr = pressed == (int)hits.size();
        bool caution = r.st == "gap" || r.st == "part" || r.st == "pause";
        uint32_t stCol = caution ? p.caution : r.st == "run" ? p.danger : acc;
        std::string stLabel = r.st == "gps" ? "GPS-Spur" : r.st == "nogps" ? "Ohne GPS" : r.st == "run" ? "L\xC3\xA4uft" : r.st == "pause" ? "Pausiert"
                            : r.st == "part" ? "Teilweise" : r.stText.empty() ? r.route : r.stText;
        bool gpsRoute = !r.thumb.empty();
        bool noCost = r.cost.empty() || r.cost == DASH;
        if (fam == FAM_APEX) {
            if (pr) c.drawRect(40, y + 1, 1240, y + rowH - 1, Paint(t.pressed));
            if (gpsRoute) tripRoute(c, r.thumb, 40, y + 22, 150, 118, 3.5f, acc, P3.bg);
            else tripNoGps(c, 112, y + 80, 46, acc);
            text(c, cut(c, r.date, 250, FB, 28), 212, y + 54, FB, 28, p.ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 21), 212, y + 94, FI, 21, p.sub, AL_LEFT);
            text(c, cut(c, stLabel, 250, FB, 18), 212, y + 130, FB, 18, stCol, AL_LEFT);
            text(c, r.km, 487, y + 84, FB, 28, p.ink, AL_LEFT);
            text(c, r.dur, 674, y + 84, FB, 28, p.ink, AL_LEFT);
            std::string avg = r.avg; size_t u = avg.find(" km/h");
            text(c, u == std::string::npos ? avg : avg.substr(0, u), 851, y + 84, FB, 28, p.ink, AL_LEFT);
            if (u != std::string::npos) text(c, "km/h", 851, y + 120, FI, 18, p.sub, AL_LEFT);
            text(c, noCost ? DASH : r.cost, 1042, y + 84, FB, 26, noCost ? acc : acc, AL_LEFT);
            text(c, r.liters.empty() ? DASH : r.liters, 1042, y + 120, FI, 19, p.sub, AL_LEFT);
            ln(c, 1213, y + 72, 1221, y + 80, acc, 2.4f); ln(c, 1221, y + 80, 1213, y + 88, acc, 2.4f);
            ln(c, 40, y + rowH, 1240, y + rowH, t.divider, 1.2f, CAP_BUTT);
            hit(40, std::max(157.f, y), 1240, std::min(656.f, y + rowH), [this, id = r.id] { openTrip(id); });
        } else if (fam == FAM_MAXIM) {
            float x0 = 31, w = 1219, h = 170;
            Path card; card.moveTo(x0 + 48, y); card.lineTo(x0 + w, y); card.lineTo(x0 + w - 48, y + h); card.lineTo(x0, y + h); card.close();
            c.drawPath(card, Paint(pr ? t.pressed : light ? 0xFFFFFDF7 : 0xFF3A1428));
            Path wedge; wedge.moveTo(x0 + 48, y); wedge.lineTo(x0 + 350, y); wedge.lineTo(x0 + 302, y + h); wedge.lineTo(x0, y + h); wedge.close();
            Shader ws = Shader::linear(0, y, 0, y + h, {0xFF5A0C2A, 0xFF1A0718});
            Paint wp(0xFF000000); wp.shader = &ws; c.drawPath(wedge, wp);
            Path cut1; cut1.moveTo(x0 + 350, y); cut1.lineTo(x0 + 378, y); cut1.lineTo(x0 + 330, y + h); cut1.lineTo(x0 + 302, y + h); cut1.close();
            Shader cs = Shader::linear(0, y, 0, y + h, {0xFFFFAA74, 0xFFDD0F43});
            Paint cp(0xFF000000); cp.shader = &cs; c.drawPath(cut1, cp);
            if (gpsRoute) tripRoute(c, r.thumb, x0 + 60, y + 22, 230, 126, 3, 0xFFFF7F72, 0xFF2A0A1E);
            else tripNoGps(c, x0 + 175, y + 85, 46, 0xFFFF7F72);
            uint32_t ink = light ? 0xFF430E26 : 0xFFFFFFFF;
            text(c, cut(c, r.date, 250, BI, 40), 424, y + 72, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 22), 424, y + 118, FI, 22, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            text(c, r.km, 695, y + 72, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.dur + " / " + stLabel, 270, FI, 21), 695, y + 118, FI, 21, caution ? p.caution : light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            text(c, cut(c, noCost ? DASH : r.cost, 190, BI, 44), 979, y + 76, BI, 44, p.a, AL_LEFT);
            text(c, r.liters.empty() ? DASH : r.liters, 979, y + 118, FI, 21, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            ln(c, 1173, y + 74, 1181, y + 82, p.a, 2.4f); ln(c, 1181, y + 82, 1173, y + 90, p.a, 2.4f);
            hit(x0, std::max(96.f, y), x0 + w, std::min(676.f, y + h), [this, id = r.id] { openTrip(id); });
        } else {
            float x0 = 26, w = 1228, h = 163;
            Path sh; sh.moveTo(x0 + 22, y); sh.lineTo(x0 + w - 10, y); sh.lineTo(x0 + w, y + 13); sh.lineTo(x0 + w - 22, y + h - 10);
            sh.lineTo(x0 + w - 35, y + h); sh.lineTo(x0 + 12, y + h); sh.lineTo(x0, y + h - 14); sh.close();
            c.save(); c.translate(0, 6); c.drawPath(sh, Paint(p.key)); c.restore();
            Shader bs = light ? Shader::linear(0, y, 0, y + h, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : Shader::linear(0, y, 0, y + h, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
            Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp);
            if (pr) c.drawPath(sh, Paint(A(0xFFFFFFFF, 0.18f)));
            c.drawPath(sh, Paint::strokeP(p.key, 6, CAP_ROUND, JOIN_ROUND));
            // goldene Kostenlasche ab x870
            Path tab; tab.moveTo(870, y + 14); tab.lineTo(x0 + w - 14, y + 14); tab.lineTo(x0 + w - 34, y + h - 16); tab.lineTo(850, y + h - 16); tab.close();
            Shader ts = Shader::linear(0, y, 0, y + h, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
            Paint tp(0xFF000000); tp.shader = &ts; c.drawPath(tab, tp);
            c.drawPath(tab, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
            if (gpsRoute) tripRoute(c, r.thumb, x0 + 34, y + 20, 230, 122, 3.5f, p.a, p.key);
            else tripNoGps(c, x0 + 150, y + 82, 46, p.a);
            uint32_t ink = light ? p.ink : 0xFFFFFFFF;
            text(c, cut(c, r.date, 250, BI, 40), 305, y + 70, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 22), 305, y + 112, FI, 22, p.sub, AL_LEFT);
            text(c, cut(c, stLabel, 250, BI, 20), 305, y + 140, BI, 20, caution ? p.caution : light ? p.a : p.tip, AL_LEFT);
            text(c, r.km, 574, y + 70, BI, 40, ink, AL_LEFT);
            text(c, r.dur + " \xC2\xB7 " + r.avg, 574, y + 112, FI, 22, p.sub, AL_LEFT);
            text(c, cut(c, noCost ? DASH : r.cost, 300, BI, 44), 1030, y + 98, BI, 44, p.key, AL_CENTER);
            hit(x0, std::max(96.f, y), x0 + w, std::min(676.f, y + h), [this, id = r.id] { openTrip(id); });
        }
    }
    c.restore();
    tripHeader(c, "Fahrtenbuch", [this] { mode = SETTINGS; });
    std::string foot;
    if (tripState == "loading" || (tripRows.empty() && tripState.empty())) foot = "Fahrten werden geladen \xE2\x80\xA6";
    else if (!tripHint.empty()) foot = tripHint;
    else foot = std::to_string(tripTotal) + (tripTotal == 1 ? " Fahrt" : " Fahrten") + " / Lokal gespeichert";
    if (tripRows.empty() && !tripHint.empty()) text(c, cut(c, tripHint, 1100, FB, 26), 640, 380, FB, 26, p.ink, AL_CENTER);
    text(c, cut(c, foot, 900, FI, 18), 1230, 700, FI, 18, p.sub, AL_RIGHT);
    // nachladen, wenn die sichtbaren Zeilen ausserhalb der gelieferten Seite liegen
    if (dragKind == 0 && sink && !tripRows.empty() && (first < tripOffset || first + 3 > tripOffset + (int)tripRows.size()) && first < total) {
        if (tripTop != first) { tripTop = first; sink(CMD_TRIP_LIST, std::max(0, first - 1), ""); }
    } else if (dragKind == 0) tripTop = first;
}

// ================================================================== Fahrt
void Painter::tripTabs(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    for (int i = 0; i < 5; i++) {
        bool on = i == tripTab, pr = pressed == (int)hits.size();
        float l, tp, r, b;
        if (fam == FAM_APEX) {
            l = 40 + 240.f * i; tp = 613; r = l + 240; b = 705;
            if (pr) c.drawRect(l, tp, r, b, Paint(t.pressed));
            ln(c, l + 2, 611, r - 2, 611, on ? (light ? 0xFF23813F : p.a) : t.divider, on ? 4.f : 1.2f, CAP_BUTT);
            text(c, TAB_NAME[i], (l + r) / 2, 667, FB, 24, on ? (light ? 0xFF23813F : p.a) : p.sub, AL_CENTER);
        } else if (fam == FAM_MAXIM) {
            l = 1110; tp = 53 + 132.f * i; r = 1280; b = tp + 132;
            Path k; k.moveTo(l, tp + 21); k.lineTo(r, tp); k.lineTo(r, b - 4); k.lineTo(l, b + 17 - 4); k.close();
            c.drawPath(k, Paint(on ? 0xFFD61C43 : pr ? 0xFF6A2032 : 0xFF4D1821));
            if (on) { Path f; f.moveTo(l, b + 13); f.lineTo(r, b - 8); f.lineTo(r, b - 4); f.lineTo(l, b + 17); f.close(); c.drawPath(f, Paint(0xFFFFD84E)); }
            text(c, TAB_NAME[i], (l + r) / 2, tp + 80, BI, 26, 0xFFFFF5EC, AL_CENTER, 0.4f);
        } else {
            l = 27 + 245.f * i; tp = 604; r = l + 239; b = tp + 82;
            Path s; s.moveTo(l + 20, tp); s.lineTo(r - 8, tp); s.lineTo(r, tp + 11); s.lineTo(r - 20, b - 8); s.lineTo(r - 30, b); s.lineTo(l + 10, b); s.lineTo(l, b - 12); s.close();
            c.save(); c.translate(0, 6); c.drawPath(s, Paint(p.key)); c.restore();
            if (on) { Shader g = Shader::linear(0, tp, 0, b, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}); Paint q(0xFF000000); q.shader = &g; c.drawPath(s, q); }
            else { Shader g = Shader::linear(0, tp, 0, b, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D}); Paint q(0xFF000000); q.shader = &g; c.drawPath(s, q); }
            if (pr) c.drawPath(s, Paint(A(0xFFFFFFFF, 0.2f)));
            c.drawPath(s, Paint::strokeP(p.key, 5, CAP_ROUND, JOIN_ROUND));
            text(c, TAB_NAME[i], (l + r) / 2, tp + 51, BI, 30, on ? p.key : 0xFFFFFFFF, AL_CENTER);
        }
        hit(l, tp, r, b, [this, i] { tripTab = i; tripSheet = 0; tripBig = false; });
    }
}

void Painter::tripPage(Canvas& c) {
    tripParse();
    tripBg(c);
    const FamPal& p = P3;
    bool loaded = trip.id == tripId && !tripId.empty();
    if (loaded && trip.state == "gone") {
        text(c, "Diese Fahrt ist nicht mehr gespeichert.", fam == FAM_MAXIM ? 560.f : 640.f, 360, F.face[F_INTER_B], 28, p.sub, AL_CENTER);
    } else if (!loaded) {
        text(c, "Fahrt wird gelesen \xE2\x80\xA6", fam == FAM_MAXIM ? 560.f : 640.f, 360, F.face[F_INTER_B], 28, p.sub, AL_CENTER);
    } else if (tripTab == 0) tripOverview(c);
    else if (tripTab == 1) tripPlot(c);
    else if (tripTab == 2) tripEvents(c);
    else if (tripTab == 3) tripValues(c);
    else tripFuel(c);
    tripTabs(c);
    // v2.16: Loeschen rechts im Kopf, links neben dem Familienzeichen; scharf = rot "Wirklich loeschen?" (4 s)
    bool del = tripDeletable();
    if (!tripDelId.empty() && (tripDelId != tripId || nowU - tripDelT > DEL_ARM_MS || !del)) tripDelId.clear();
    float dr = fam == FAM_APEX ? 1060.f : fam == FAM_MAXIM ? 860.f : 1070.f, dl = dr - 260;
    tripHeader(c, loaded && !trip.head.empty() ? trip.head : "Fahrt", [this] {
        tripDelId.clear();
        if (tripSheet) tripSheet = 0; else if (tripBig) tripBig = false; else { mode = TRIPS; tripScroll = tripTop * (fam == FAM_APEX ? 166.f : 189.f); if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), ""); }
    }, del ? dl - 16 : -1);
    if (del) {
        bool armed = tripDelId == tripId;
        const Face& FB = F.face[F_INTER_B];
        float l = armed ? dl : dr - 150, tp = 16, r = dr, b = 70;
        bool pr = pressed == (int)hits.size();
        rrect(c, l, tp, r, b, 14, armed ? (pr ? 0xFFA81C30 : 0xFFD7263D) : pr ? t.pressed : t.tile);
        text(c, armed ? "Wirklich l\xC3\xB6schen?" : "L\xC3\xB6schen", (l + r) / 2, 52, FB, 22, armed ? 0xFFFFFFFF : p.ink, AL_CENTER);
        hit(l, tp, r, b, [this] { tripDeleteTap(); });
    }
}

/** Wert einer Uebersichtszeile (O) nach Label; fehlend -> Gedankenstrich. */
static std::string kv(const std::vector<Painter::TripKV>& l, const char* k) {
    for (const auto& e : l) if (e.k == k) return e.v.empty() ? std::string(DASH) : e.v;
    return DASH;
}

void Painter::tripOverview(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    std::string dauer = kv(trip.O, "Dauer"), fahr = kv(trip.O, "Fahrzeit"), avg = kv(trip.O, "\xC3\x98 in Bewegung"), vmax = kv(trip.O, "Spitze"), cost = kv(trip.O, "Kosten");
    std::string status = trip.sText.empty() ? kv(trip.O, "Zeitspanne") : trip.sText;
    if (tripBig) {   // grosse Offline-Spur im Inhaltsbereich
        float l = 60, tp = 110, w = fam == FAM_MAXIM ? 1020.f : 1160.f, h = 480;
        rrect(c, l, tp, l + w, tp + h, 18, A(p.panel, 0.92f));
        if (!trip.route.empty()) tripRoute(c, trip.route, l + 22, tp + 22, w - 44, h - 84, 6, acc, p.panel);
        else text(c, trip.rNote.empty() ? "Keine Positionen erfasst" : trip.rNote, l + w / 2, tp + h / 2, FB, 26, p.sub, AL_CENTER);
        if (!trip.rFirst.empty()) text(c, cut(c, "Start " + trip.rFirst, w / 2 - 30, FI, 18), l + 22, tp + h - 22, FI, 18, p.sub, AL_LEFT);
        if (!trip.rLast.empty()) text(c, cut(c, "Ziel " + trip.rLast, w / 2 - 30, FI, 18), l + w - 22, tp + h - 22, FI, 18, p.sub, AL_RIGHT);
        hit(l, tp, l + w, tp + h, [this] { tripBig = false; });
        return;
    }
    if (fam == FAM_APEX) {
        float cx = 300, cy = 342, r = 224;
        c.drawCircle(cx, cy, r, Paint(light ? 0xFFF4F6F6 : 0xFF0A1014));
        c.save(); Path cl; cl.addCircle(cx, cy, r - 18); c.clipPath(cl);
        for (float g = cx - r; g <= cx + r; g += 20) ln(c, g, cy - r, g, cy + r, A(p.edge, 0.35f), 1, CAP_BUTT);
        for (float g = cy - r; g <= cy + r; g += 20) ln(c, cx - r, g, cx + r, g, A(p.edge, 0.35f), 1, CAP_BUTT);
        c.restore();
        c.drawCircle(cx, cy, r, Paint::strokeP(p.edge, 2, CAP_BUTT));
        for (int i = 0; i < 60; i++) {
            float an = (float)(i * M_PI / 30), co = std::cos(an), si = std::sin(an); bool big = i % 5 == 0;
            ln(c, cx + co * (r - (big ? 24 : 16)), cy + si * (r - (big ? 24 : 16)), cx + co * (r - 8), cy + si * (r - 8), big ? acc : A(p.sub, 0.6f), big ? 2.4f : 1.2f, CAP_BUTT);
        }
        if (!trip.route.empty()) tripRoute(c, trip.route, cx - 160, cy - 150, 320, 230, 4, acc, light ? 0xFFF4F6F6 : 0xFF0A1014);
        else tripNoGps(c, cx, cy - 30, 70, acc);
        text(c, trip.kBig.empty() ? DASH : trip.kBig, cx, cy + 140, FB, 30, p.ink, AL_CENTER);
        text(c, cut(c, trip.route.empty() ? (trip.rNote.empty() ? status : trip.rNote) : status, 300, FI, 18), cx, cy + 170, FI, 18, p.sub, AL_CENTER);
        hit(cx - r, cy - r, cx + r, cy + r, [this] { tripBig = true; });
        ln(c, 559, 126, 559, 562, t.divider, 1.4f, CAP_BUTT);
        text(c, "FAHRTZEITEN", 606, 152, FB, 16, acc, AL_LEFT, 1.9f);
        text(c, dauer, 600, 249, FB, 82, p.ink, AL_LEFT, -2);
        text(c, cut(c, trip.sDetail.empty() ? status : status + " \xC2\xB7 " + trip.sDetail, 620, FI, 21), 606, 289, FI, 21, trip.sCaution ? p.caution : p.sub, AL_LEFT);
        const char* L[3] = {"Fahrzeit", "\xC3\x98 in Bewegung", "Spitze"}; std::string V[3] = {fahr, avg, vmax};
        for (int i = 0; i < 3; i++) {
            float y = 370 + 67.f * i;
            ln(c, 606, y - 43, 1232, y - 43, t.divider, 1.2f, CAP_BUTT);
            text(c, L[i], 606, y, FI, 22, p.sub, AL_LEFT);
            text(c, V[i], 1232, y, FB, 28, i == 2 ? acc : p.ink, AL_RIGHT);
        }
        ln(c, 606, 527, 1232, 527, t.divider, 1.2f, CAP_BUTT);
        if (pressed == (int)hits.size()) rrect(c, 602, 532, 1238, 604, 12, t.pressed);
        text(c, cut(c, "Sprit " + cost, 560, FB, 24), 606, 578, FB, 24, acc, AL_LEFT);
        ln(c, 1210, 562, 1218, 570, acc, 2.4f); ln(c, 1218, 570, 1210, 578, acc, 2.4f);
        hit(602, 527, 1238, 604, [this] { tripTab = 4; });
    } else if (fam == FAM_MAXIM) {
        uint32_t ink = light ? 0xFF430E26 : 0xFFFFFFFF, sub = light ? p.sub : 0xFFEBCEDC;
        Path cutp; cutp.moveTo(615, 84); cutp.lineTo(365, 720);
        c.drawPath(cutp, Paint::strokeP(0xFFF44064, 4, CAP_BUTT, JOIN_ROUND));
        text(c, "STRECKE", 42, 170, BI, 24, sub, AL_LEFT, 1.6f);
        text(c, cut(c, trip.kBig.empty() ? DASH : trip.kBig, 520, BI, 125), 39, 296, BI, 125, ink, AL_LEFT, -2);
        text(c, cut(c, status, 420, FI, 22), 42, 340, FI, 22, trip.sCaution ? p.caution : sub, AL_LEFT);
        text(c, "DAUER", 42, 440, BI, 22, sub, AL_LEFT, 1.6f); text(c, dauer, 39, 492, BI, 54, ink, AL_LEFT);
        text(c, "\xC3\x98 IN BEWEGUNG", 42, 591, BI, 22, sub, AL_LEFT, 1.6f); text(c, avg, 39, 643, BI, 54, ink, AL_LEFT);
        Path win; win.moveTo(686 + 30, 121); win.lineTo(686 + 370, 121); win.lineTo(686 + 340, 329); win.lineTo(686, 329); win.close();
        c.drawPath(win, Paint(0xFF1A0718));
        c.drawPath(win, Paint::strokeP(0xFFFF9691, 2, CAP_BUTT, JOIN_ROUND));
        if (!trip.route.empty()) tripRoute(c, trip.route, 716, 136, 310, 178, 3.5f, 0xFFFF7F72, 0xFF1A0718);
        else { tripNoGps(c, 871, 210, 60, 0xFFFF7F72); text(c, trip.rNote.empty() ? "Keine Positionen erfasst" : trip.rNote, 871, 300, FI, 18, 0xFFEBCEDC, AL_CENTER); }
        hit(686, 121, 1056, 329, [this] { tripBig = true; });
        text(c, "SPITZE", 1060, 390, BI, 22, sub, AL_RIGHT, 1.6f);
        text(c, vmax, 1060, 462, BI, 77, p.a, AL_RIGHT);
        Path sp; sp.moveTo(550 + 24, 593); sp.lineTo(550 + 531, 593); sp.lineTo(550 + 507, 679); sp.lineTo(550, 679); sp.close();
        c.drawPath(sp, Paint(pressed == (int)hits.size() ? 0xFF8C1A3A : 0xFF6A143B));
        text(c, "SPRIT", 590, 646, BI, 26, 0xFFFFC1C0, AL_LEFT, 1.6f);
        text(c, cut(c, cost, 330, BI, 44), 1040, 652, BI, 44, 0xFFFFFFFF, AL_RIGHT);
        hit(550, 593, 1081, 679, [this] { tripTab = 4; });
    } else {
        uint32_t ink = light ? p.ink : 0xFFFFFFFF;
        // Stern mit goldener Banderole links
        Path star = svgP("M60 160L230 200L300 90L390 175L560 120L520 260L620 300L520 360L580 500L400 470L360 560L250 470L90 520L150 380L30 300L150 250Z");
        Shader vs = Shader::linear(0, 90, 0, 560, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D});
        Paint vp(0xFF000000); vp.shader = &vs; c.drawPath(star, vp);
        c.drawPath(star, Paint::strokeP(p.key, 8, CAP_ROUND, JOIN_ROUND));
        Path band; band.moveTo(110, 186); band.lineTo(520, 160); band.lineTo(500, 222); band.lineTo(100, 246); band.close();
        Shader gs = Shader::linear(0, 160, 0, 246, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
        Paint gp(0xFF000000); gp.shader = &gs; c.drawPath(band, gp); c.drawPath(band, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        c.save(); c.translate(310, 214); c.rotate(-3.6f); text(c, "STRECKE", 0, 0, BI, 34, p.key, AL_CENTER, 1.5f); c.restore();
        textOutline(c, trip.kBig.empty() ? DASH : trip.kBig, 316, 362, BI, 114, 0xFFFFFFFF, p.key, 6.5f, AL_CENTER, -2);
        text(c, cut(c, status, 380, BI, 24), 316, 410, BI, 24, trip.sCaution ? p.caution : 0xFFFFFFFF, AL_CENTER);
        // Schild rechts mit Spur, Dauer, Ø und Kostenflaeche
        Path sh; float x = 624, y = 110, w = 626, h = 447;
        sh.moveTo(x + 24, y); sh.lineTo(x + w - 10, y); sh.lineTo(x + w, y + 13); sh.lineTo(x + w - 24, y + h - 10); sh.lineTo(x + w - 37, y + h); sh.lineTo(x + 12, y + h); sh.lineTo(x, y + h - 14); sh.close();
        c.save(); c.translate(0, 7); c.drawPath(sh, Paint(p.key)); c.restore();
        Shader bs = light ? Shader::linear(0, y, 0, y + h, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : Shader::linear(0, y, 0, y + h, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
        Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp); c.drawPath(sh, Paint::strokeP(p.key, 6, CAP_ROUND, JOIN_ROUND));
        if (!trip.route.empty()) tripRoute(c, trip.route, 660, 130, 250, 160, 4, p.a, p.key);
        else tripNoGps(c, 785, 210, 60, p.a);
        hit(660, 130, 910, 290, [this] { tripBig = true; });
        text(c, "DAUER", 940, 170, BI, 22, p.sub, AL_LEFT, 1); text(c, dauer, 940, 222, BI, 46, ink, AL_LEFT);
        text(c, "\xC3\x98 IN BEWEGUNG", 940, 280, BI, 22, p.sub, AL_LEFT, 1); text(c, avg, 940, 330, BI, 46, ink, AL_LEFT);
        text(c, "Spitze " + vmax + " \xC2\xB7 Fahrzeit " + fahr, 672, 388, FI, 20, p.sub, AL_LEFT);
        Path cf; cf.moveTo(672 + 20, 416); cf.lineTo(672 + 516, 416); cf.lineTo(672 + 496, 508); cf.lineTo(672, 508); cf.close();
        Shader cs = Shader::linear(0, 416, 0, 508, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
        Paint cp2(0xFF000000); cp2.shader = &cs; c.drawPath(cf, cp2); c.drawPath(cf, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        if (pressed == (int)hits.size()) c.drawPath(cf, Paint(A(0xFFFFFFFF, 0.2f)));
        text(c, "SPRIT", 702, 474, BI, 28, p.key, AL_LEFT, 1);
        text(c, cut(c, cost, 330, BI, 46), 1168, 478, BI, 46, p.key, AL_RIGHT);
        hit(672, 416, 1188, 508, [this] { tripTab = 4; });
    }
}

void Painter::tripPlot(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    float B = tripB(), px = 82, py = 211, pw = B - 52, ph = 213;
    if (trip.P.empty()) { text(c, "Keine Messreihen in dieser Fahrt", 80 + B / 2, 330, FB, 26, p.sub, AL_CENTER); return; }
    const TripSeries& s = trip.P[clampv(tripSeries, 0, (int)trip.P.size() - 1)];
    bool pr = pressed == (int)hits.size();
    if (pr) rrect(c, 70, 140, 80 + B * 0.55f, 186, 12, t.pressed);
    text(c, s.label + " \xE2\x96\xBE", 80, 173, FB, 26, p.ink, AL_LEFT);
    int ns = (int)trip.P.size();
    hit(70, 132, 80 + B * 0.55f, 196, [this, ns] { tripSeries = (tripSeries + 1) % std::max(1, ns); });
    text(c, s.maxText, 80 + B, 173, FI, 20, p.sub, AL_RIGHT);
    rrect(c, px - 10, py - 10, px + pw + 10, py + ph + 10, 12, A(p.panel, 0.85f));
    for (int i = 0; i <= 4; i++) ln(c, px, py + ph * i / 4.f, px + pw, py + ph * i / 4.f, A(p.edge, i == 0 || i == 4 ? 0.8f : 0.35f), 1, CAP_BUTT);
    char b[32];
    snprintf(b, sizeof b, "%g", (double)s.hi); text(c, b, px - 14, py + 6, FI, 16, p.sub, AL_RIGHT);
    snprintf(b, sizeof b, "%g", (double)s.lo); text(c, b, px - 14, py + ph + 6, FI, 16, p.sub, AL_RIGHT);
    int n = (int)s.mn.size();
    if (n > 0 && s.hi > s.lo) {
        auto Y = [&](float v) { return py + ph * (1 - std::max(0.f, std::min(1.f, (v - s.lo) / (s.hi - s.lo)))); };
        Path area; bool open = false; float lastX = 0;
        std::vector<Path> lines; Path cur; bool curOpen = false;
        for (int i = 0; i < n; i++) {
            float x = px + pw * (i + 0.5f) / n;
            if (std::isnan(s.mn[i])) { if (curOpen) { lines.push_back(cur); cur.reset(); curOpen = false; } if (open) { area.lineTo(lastX, py + ph); area.close(); open = false; } continue; }
            float y0 = Y(s.mx[i]), y1 = Y(s.mn[i]);
            c.drawRect(x - pw / n * 0.5f, y0, x + pw / n * 0.5f + 0.3f, std::max(y1, y0 + 1.5f), Paint(acc));
            float ym = (y0 + y1) / 2;
            if (!curOpen) { cur.moveTo(x, ym); curOpen = true; } else cur.lineTo(x, ym);
            if (!open) { area.moveTo(x, py + ph); area.lineTo(x, ym); open = true; } else area.lineTo(x, ym);
            lastX = x;
        }
        if (open) { area.lineTo(lastX, py + ph); area.close(); }
        Shader hf = Shader::linear(0, py, 0, py + ph, {A(acc, 0.30f), A(acc, 0.02f)});
        Paint fp(0xFF000000); fp.shader = &hf; c.drawPath(area, fp);
    }
    // Zeitachse
    auto fmtRel = [](int64_t ms) { char t2[24]; int64_t m = ms / 60000; snprintf(t2, sizeof t2, "%lld:%02lld", (long long)(m / 60), (long long)(m % 60)); return std::string(t2); };
    for (int i = 0; i <= 4; i++) {
        float x = px + pw * i / 4.f;
        ln(c, x, py + ph, x, py + ph + 8, p.sub, 1.4f, CAP_BUTT);
        text(c, fmtRel(s.dur * i / 4), x, 464, FI, 18, p.sub, i == 0 ? AL_LEFT : i == 4 ? AL_RIGHT : AL_CENTER);
    }
    // Cursor (Beruehrung setzt ihn, Ziehen verschiebt ihn)
    if (tripCursorMs >= 0 && s.dur > 0) {
        float x = px + pw * std::min(1.f, tripCursorMs / (float)s.dur);
        ln(c, x, py - 6, x, py + ph + 6, p.ink, 2.5f, CAP_BUTT);
        c.drawCircle(x, py - 8, 6, Paint(p.tip));
        std::string head = tripWinRel.empty() ? "" : tripWinRel + " \xC2\xB7 " + tripWinClock;
        text(c, head, 82, 518, FB, 22, p.ink, AL_LEFT);
        float xx = 82 + measure(c, head, FB, 22) + 30;
        for (const auto& kv2 : tripWin) {
            if (kv2.k != s.label && kv2.k != "Tempo" && kv2.k != "Drehzahl") continue;
            std::string t2 = kv2.k + " " + kv2.v;
            if (xx + measure(c, t2, FI, 20) > 80 + B) break;
            text(c, t2, xx, 518, FI, 20, p.sub, AL_LEFT);
            xx += measure(c, t2, FI, 20) + 28;
        }
    } else text(c, "Ber\xC3\xBC" "hren setzt den Cursor, Ziehen verschiebt ihn.", 82, 518, FI, 20, p.sub, AL_LEFT);
    hit(px - 10, py - 20, px + pw + 10, py + ph + 20, [] {});
}

void Painter::tripEvents(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    float B = tripB();
    bool raw = tripRaw;
    const std::vector<TripEv>& L = raw ? trip.X : trip.E;
    bool pr = pressed == (int)hits.size();
    rrect(c, 80 + B - 180, 112, 80 + B, 152, 14, pr ? t.pressed : t.tile);
    text(c, raw ? "Rohdaten" : "Lesemodus", 80 + B - 90, 140, FB, 18, p.ink, AL_CENTER);
    hit(80 + B - 180, 104, 80 + B, 160, [this] { tripRaw = !tripRaw; tripEvScroll = 0; });
    if (L.empty()) { text(c, raw ? "Keine Rohzeilen" : "Keine Ereignisse", 80 + B / 2, 330, FB, 26, p.sub, AL_CENTER); return; }
    float maxS = std::max(0.f, (L.size() - 5) * 85.f);
    tripEvScroll = std::max(0.f, std::min(maxS, tripEvScroll));
    int first = (int)(tripEvScroll / 85.f);
    float sub = tripEvScroll - first * 85.f;
    c.save(); c.clipRect(0, 160, 1280, 600);
    ln(c, 261, 160, 261, 600, A(p.edge, 0.7f), 2, CAP_BUTT);
    for (int i = 0; i < 7; i++) {
        int k = first + i;
        if (k >= (int)L.size()) break;
        const TripEv& e = L[k];
        float y = 173 + 85.f * i - sub + 30;
        if (raw) {
            text(c, e.rel + " ms", 87, y, FI, 18, p.sub, AL_LEFT);
            c.drawCircle(261, y - 7, 6, Paint(p.sub));
            text(c, cut(c, e.text, 300, FB, 20), 301, y, FB, 20, p.ink, AL_LEFT);
            text(c, cut(c, e.origin, B - 360, FI, 18), 80 + B, y, FI, 18, p.sub, AL_RIGHT);
        } else {
            text(c, e.rel, 87, y - 10, FB, 20, p.ink, AL_LEFT);
            text(c, e.clock, 87, y + 16, FI, 16, p.sub, AL_LEFT);
            bool warnE = e.kind == "caution" || e.kind == "danger";
            c.drawCircle(261, y - 7, 9, Paint(warnE ? p.caution : acc));
            text(c, cut(c, e.text, B - 420, FB, 22), 301, y, FB, 22, p.ink, AL_LEFT);
            text(c, cut(c, e.origin, 180, FI, 16), 80 + B, y, FI, 16, p.sub, AL_RIGHT);
        }
    }
    c.restore();
    char b[48]; snprintf(b, sizeof b, "%d / %d", std::min((int)L.size(), first + 5), (int)L.size());
    text(c, b, 80 + B, 596, FI, 16, p.sub, AL_RIGHT);
}

void Painter::tripValues(Canvas& c) {
    const FamPal& p = P3;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER];
    float B = tripB();
    int64_t dur = trip.P.empty() ? 0 : trip.P[0].dur;
    if (tripCursorMs < 0) { tripCursorMs = 0; }
    tripAskWindow(tripCursorMs);
    // Zeitwahl ab (78,176): vorige/naechste Probe (1 s), Tippen auf die Zeit springt um 10 %
    bool pr = pressed == (int)hits.size();
    rrect(c, 78, 128, 150, 192, 14, pr ? t.pressed : t.tile);
    ln(c, 120, 146, 108, 160, p.ink, 3); ln(c, 108, 160, 120, 174, p.ink, 3);
    hit(78, 128, 150, 192, [this] { tripCursorMs = std::max<int64_t>(0, tripCursorMs - 1000); });
    pr = pressed == (int)hits.size();
    rrect(c, 160, 128, 232, 192, 14, pr ? t.pressed : t.tile);
    ln(c, 190, 146, 202, 160, p.ink, 3); ln(c, 202, 160, 190, 174, p.ink, 3);
    hit(160, 128, 232, 192, [this, dur] { tripCursorMs = std::min<int64_t>(std::max<int64_t>(0, dur), tripCursorMs + 1000); });
    text(c, tripWinRel.empty() ? "\xE2\x80\xA6" : tripWinRel + " \xC2\xB7 " + tripWinClock, 252, 172, FB, 26, p.ink, AL_LEFT);
    if (dur > 0) {
        float x0 = 640, x1 = 80 + B;
        rrect(c, x0, 156, x1, 164, 4, p.rail);
        float kx = x0 + (x1 - x0) * std::min(1.f, tripCursorMs / (float)dur);
        rrect(c, x0, 156, kx, 164, 4, p.a);
        c.drawCircle(kx, 160, 12, Paint(p.tip));
        hit(x0 - 10, 130, x1 + 10, 190, [] {});
    }
    // zwei Spalten, vier sichtbare Reihen (y251 + 81i), danach Datei & Qualitaet
    std::vector<TripKV> all = tripWin;
    all.push_back({"\xE2\x80\x94 Datei & Qualit\xC3\xA4t \xE2\x80\x94", ""});
    for (const auto& q : trip.Q) all.push_back(q);
    int rows = ((int)all.size() + 1) / 2;
    float maxS = std::max(0.f, (rows - 4) * 81.f);
    tripMwScroll = std::max(0.f, std::min(maxS, tripMwScroll));
    c.save(); c.clipRect(0, 200, 1280, 600);
    for (int i = 0; i < (int)all.size(); i++) {
        int row = i / 2, col = i % 2;
        float x = 79 + col * B / 2, y = 251 + 81.f * row - tripMwScroll;
        if (y < 180 || y > 660) continue;
        text(c, cut(c, all[i].k, B / 2 - 30, FI, 20), x, y - 26, FI, 20, p.sub, AL_LEFT);
        text(c, cut(c, all[i].v, B / 2 - 30, FB, 24), x, y + 4, FB, 24, p.ink, AL_LEFT);
    }
    c.restore();
}

void Painter::tripFuel(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    float B = tripB();
    if (tripSheet) {   // Verbrauchsquelle / Preisquelle
        const std::vector<TripKV>& L = tripSheet == 1 ? trip.FQ : trip.FP;
        rrect(c, 60, 110, 80 + B - 20, 590, 18, A(p.panel, 0.96f));
        text(c, tripSheet == 1 ? "Verbrauchsquelle" : "Preisquelle", 90, 160, FB, 28, p.ink, AL_LEFT);
        hit(60, 110, 80 + B - 20, 590, [this] { tripSheet = 0; });
        for (size_t i = 0; i < L.size() && i < 8; i++) {
            float y = 214 + 46.f * i;
            bool key = tripSheet == 2 && L[i].k == "Tankerk\xC3\xB6nig-Schl\xC3\xBCssel";   // v2.17: Tippen = Import von USB
            if (key && pressed == (int)hits.size()) rrect(c, 80, y - 30, 80 + B - 40, y + 14, 8, t.pressed);
            text(c, cut(c, L[i].k, 330, FI, 20), 90, y, FI, 20, p.sub, AL_LEFT);
            text(c, cut(c, L[i].v, B - 420, FB, 21), 430, y, FB, 21, key ? acc : p.ink, AL_LEFT);
            if (key) hit(80, y - 30, 80 + B - 40, y + 14, [this] { if (sink) sink(CMD_SPRIT_KEY, 0, ""); });
        }
        return;
    }
    std::string amount = trip.fbAmount.empty() ? DASH : trip.fbAmount;
    float lx = fam == FAM_MAXIM ? 40.f : 60.f, rx = fam == FAM_MAXIM ? 600.f : 640.f, rw = 80 + B - rx;
    if (fam == FAM_NITRO) {
        Path star = svgP("M40 120L240 160L300 90L400 160L570 120L520 260L640 290L520 350L590 470L400 440L370 555L250 450L95 500L150 380L10 330L140 260Z");
        Shader vs = Shader::linear(0, 90, 0, 560, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D});
        Paint vp(0xFF000000); vp.shader = &vs; c.drawPath(star, vp); c.drawPath(star, Paint::strokeP(p.key, 8, CAP_ROUND, JOIN_ROUND));
        Path band; band.moveTo(110, 186); band.lineTo(530, 160); band.lineTo(512, 222); band.lineTo(100, 246); band.close();
        Shader gs = Shader::linear(0, 160, 0, 246, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
        Paint gp(0xFF000000); gp.shader = &gs; c.drawPath(band, gp); c.drawPath(band, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        c.save(); c.translate(316, 214); c.rotate(-3.6f); text(c, "SPRITKOSTEN", 0, 0, BI, 36, p.key, AL_CENTER, 1.5f); c.restore();
        float tw = measure(c, amount, BI, 100);
        float sc = tw > 470 ? 470 / tw : 1.f;
        c.save(); c.translate(316, 362); c.scale(sc, sc);
        textOutline(c, amount, 0, 0, BI, 100, 0xFFFFFFFF, p.key, 6.5f, AL_CENTER, -2);
        c.restore();
        text(c, cut(c, trip.fbQuality, 420, BI, 22), 316, 405, BI, 22, 0xFFFFFFFF, AL_CENTER);
    } else if (fam == FAM_MAXIM) {
        uint32_t ink = light ? 0xFF430E26 : 0xFFFFFFFF;
        text(c, "SPRITKOSTEN", 42, 170, BI, 24, light ? p.sub : 0xFFEBCEDC, AL_LEFT, 1.6f);
        float tw = measure(c, amount, BI, 125), sc = tw > 500 ? 500 / tw : 1.f;
        c.save(); c.translate(39, 296); c.scale(sc, sc); text(c, amount, 0, 0, BI, 125, ink, AL_LEFT, -2); c.restore();
        text(c, cut(c, trip.fbQuality, 460, FI, 22), 42, 340, FI, 22, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
        Path cutp; cutp.moveTo(575, 84); cutp.lineTo(325, 720);
        c.drawPath(cutp, Paint::strokeP(0xFFF44064, 4, CAP_BUTT, JOIN_ROUND));
    } else {
        text(c, "SPRITKOSTEN", lx, 160, FB, 16, acc, AL_LEFT, 1.9f);
        float tw = measure(c, amount, FB, 82), sc = tw > 500 ? 500 / tw : 1.f;
        c.save(); c.translate(lx - 4, 252); c.scale(sc, sc); text(c, amount, 0, 0, FB, 82, p.ink, AL_LEFT, -2); c.restore();
        text(c, cut(c, trip.fbQuality, 500, FI, 22), lx, 292, FI, 22, p.sub, AL_LEFT);
        ln(c, 600, 126, 600, 562, t.divider, 1.4f, CAP_BUTT);
    }
    // v2.16 Verbrauchsquelle (automatisch aus den Motordaten, am Tank abgeglichen) – keine Eingabe; Tippen -> Details
    {
        float y = fam == FAM_NITRO ? 470.f : 420.f, x = lx + (fam == FAM_NITRO ? 60.f : 0.f);
        std::string v = trip.fm.empty() ? std::string(DASH) : trip.fm;
        if (fam == FAM_NITRO) {   // eigene Platte, damit die Schrift nicht halb auf dem Stern steht
            Path pl; float x0 = x - 18, y0 = y - 34, x1 = x + 450, y1 = y + 62;
            pl.moveTo(x0 + 12, y0); pl.lineTo(x1, y0); pl.lineTo(x1 - 12, y1); pl.lineTo(x0, y1); pl.close();
            c.drawPath(pl, Paint(0xFF231A6E)); c.drawPath(pl, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        }
        bool pr = pressed == (int)hits.size();
        if (pr) rrect(c, x - 12, y - 30, x + 440, y + 52, 10, t.pressed);
        text(c, "Verbrauchsquelle", x, y, FI, 20, fam == FAM_NITRO ? 0xFFFFFFFF : p.sub, AL_LEFT);
        text(c, cut(c, v, 430, FB, 22), x, y + 34, FB, 22, fam == FAM_NITRO ? 0xFFFFFFFF : p.ink, AL_LEFT);
        hit(x - 12, y - 30, x + 440, y + 52, [this] { tripSheet = 1; });
    }
    // rechte Seite: F-Zeilen (Tippen auf Verbrauch -> Verbrauchsquelle, auf Preis -> Preisquelle)
    float ry = 190;
    if (fam == FAM_NITRO) {
        Path sh; float x = 640, y = 110, w = 610, h = 450;
        sh.moveTo(x + 24, y); sh.lineTo(x + w - 10, y); sh.lineTo(x + w, y + 13); sh.lineTo(x + w - 24, y + h - 10); sh.lineTo(x + w - 37, y + h); sh.lineTo(x + 12, y + h); sh.lineTo(x, y + h - 14); sh.close();
        c.save(); c.translate(0, 7); c.drawPath(sh, Paint(p.key)); c.restore();
        Shader bs = light ? Shader::linear(0, y, 0, y + h, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : Shader::linear(0, y, 0, y + h, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
        Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp); c.drawPath(sh, Paint::strokeP(p.key, 6, CAP_ROUND, JOIN_ROUND));
        rx = 698; rw = 1180 - rx; ry = 198;
    }
    const Face& VF = fam == FAM_APEX ? FB : BI;
    int shown = 0;
    for (const auto& f : trip.F) {
        if (shown >= 4) break;
        float y = ry + 85.f * shown;
        bool pr = pressed == (int)hits.size();
        if (pr) rrect(c, rx - 10, y - 46, rx + rw + 10, y + 20, 10, t.pressed);
        text(c, cut(c, f.k, rw * 0.45f, FI, 22), rx, y, FI, 22, p.sub, AL_LEFT);
        float vs = fam == FAM_APEX ? 28.f : 36.f;
        std::string v = f.v;
        float maxW = rw * 0.62f, w2 = measure(c, v, VF, vs);
        if (w2 > maxW) vs *= maxW / w2;                                  // Preis/Einheit nie abschneiden: einpassen
        text(c, v, rx + rw, y, VF, vs, f.accent ? (fam == FAM_NITRO && !light ? p.a : acc) : p.ink, AL_RIGHT);
        ln(c, rx, y + 34, rx + rw, y + 34, A(p.edge, 0.7f), 1.2f, CAP_BUTT);
        int sheet = f.k == "Verbrauch" ? 1 : f.accent ? 2 : 0;
        if (sheet) hit(rx - 10, y - 50, rx + rw + 10, y + 30, [this, sheet] { tripSheet = sheet; });
        else hit(rx - 10, y - 50, rx + rw + 10, y + 30, [] {});
        shown++;
    }
    float fy = ry + 85.f * shown + 10;
    for (size_t i = 0; i < trip.FS.size() && fy < 560; i++, fy += 30) text(c, cut(c, trip.FS[i], rw, FI, 17), rx, fy, FI, 17, p.sub, AL_LEFT);
}

}  // namespace k706
