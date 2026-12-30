// v2.15 (Astra Rev. 3, Abschnitt 5): Einstellungen -> Fahrtenbuch. Liste (neueste zuerst, drei sichtbare Fahrten) und
// Fahrt mit fuenf Reitern (Uebersicht, Verlauf, Ereignisse, Messwerte, Sprit) je Familie in Hell und Dunkel.
// Alle Daten kommen fertig formatiert aus Java (TripBridge/TripText, nur lesend); der Renderer zeichnet nur.
// Verspaetete Antworten mit anderer Fahrt-ID/Anfrage-Nr. oder bei geschlossener Seite werden verworfen.
// v2.19 (Astra-Vorgabe "Die Fahrt auf der Karte", Stufe 1): Uebersicht und Grossansicht mit der Streckenkarte (tripmap.cpp),
// Raster in Displaypixeln (1024 × 576, einmal × 1,25), Liste mit metrischen Miniaturen, Korrekturen 9.2–9.4.
// 2.21 (Astra "Streckenkarte v2"): Kopf der Fahrtseite (y 0–62 RP, GPS-Zustand), Karte/Legende/Messwerte je Theme nach §2,
// Reiter unten ab y 502 RP (Maxim rechts), Grossansicht mit Preis und GPS-Tempo im Kopf.
#include <cstdio>
#include <cstdlib>
#include "k706.h"
#include "mapstyle.h"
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
static const float D = 1.25f;                 // Displaypixel -> logische Einheiten

/** v2.19: Text am Wort, bei URLs an Schraegstrichen, zuletzt an Zeichengrenzen umbrechen (echte Fontbreite). */
static std::vector<std::string> wrapText(const std::string& s, float maxW, const std::function<float(const std::string&)>& w) {
    std::vector<std::string> out;
    std::string line;
    auto pushLong = [&](std::string tok) {                      // Token breiter als die Zeile: an '/' bzw. Zeichengrenzen
        while (!tok.empty() && w(tok) > maxW) {
            size_t best = 0;
            for (size_t i = 1; i < tok.size(); i++) {
                if ((tok[i] & 0xC0) == 0x80) continue;
                if (w(tok.substr(0, i)) > maxW) break;
                if (tok[i - 1] == '/') best = i; else if (best == 0 || tok[best - 1] != '/') best = i;
            }
            if (best == 0) { size_t i = 1; while (i < tok.size() && (tok[i] & 0xC0) == 0x80) i++; best = i; }
            out.push_back(tok.substr(0, best)); tok = tok.substr(best);
        }
        return tok;
    };
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find(' ', a);
        std::string word = s.substr(a, b == std::string::npos ? std::string::npos : b - a);
        std::string cand = line.empty() ? word : line + " " + word;
        if (w(cand) <= maxW) line = cand;
        else {
            if (!line.empty()) out.push_back(line);
            line = w(word) > maxW ? pushLong(word) : word;
        }
        if (b == std::string::npos) break;
        a = b + 1;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

/** Schriftgroesse so, dass s in maxW passt (nie unter minSize; kursiver Ueberhang ueber extra). */
static float fitSize(Painter* p, float size, float minSize, float maxW, const std::function<float(float)>& width) {
    (void)p;
    float w = width(size);
    if (w <= maxW) return size;
    float z = size;                                     // Breite skaliert nicht exakt linear (Rundung/Kerning): nachmessen
    for (int i = 0; i < 4 && w > maxW && z > minSize; i++) { z = std::max(minSize, z * maxW / w * 0.995f); w = width(z); }
    return z;
}

static std::string kvOf(const std::vector<Painter::TripKV>& l, const char* k) {
    for (const auto& e : l) if (e.k == k) return e.v.empty() ? std::string(DASH) : e.v;
    return DASH;
}

/** Kurzer Preisstatus fuer Kopf und Kostenfeld: vorlaeufig / Teilwert / Preis offen. */
static std::string priceState(const std::string& amount, const std::string& quality) {
    if (amount.empty() || amount == DASH || amount.find("offen") != std::string::npos) return "Preis offen";
    if (quality.find("orl\xC3\xA4" "ufig") != std::string::npos) return "vorl\xC3\xA4" "ufig";      // "Vorläufig · …" / "vorläufig"
    if (quality.find("Teilwert") != std::string::npos) return "Teilwert";
    return "";
}

// ------------------------------------------------------------------ Navigation
void Painter::openTrips() {
    mode = TRIPS; tripTop = std::max(0, tripTop); tripScroll = 0; dragKind = 0;
    TripLive::get().close();
    if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), "");
}

void Painter::openTrip(const std::string& id) {
    tripId = id; tripReq++; tripTab = 0; tripSheet = 0; tripSeries = 0; tripCursorMs = -1; tripEvScroll = tripMwScroll = tripSheetScroll = 0;
    tripRaw = tripBig = false; trip = TripDetail(); tripWin.clear(); tripWinRel.clear(); tripWinClock.clear(); tripWinAsked = -1;
    tripDelId.clear();
    tmap.reset();
    MapService::get().cancel();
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
        TripDetail d; bool ok = false, liveOnly = false;
        for (const std::string& l : host.tripDetail) {
            auto f = split(l, '\t');
            const std::string& k = f[0];
            auto at = [&f](size_t i) { return i < f.size() ? f[i] : std::string(); };
            if (k == "D") {
                d.req = atoi(at(1).c_str()); d.id = at(2); d.state = at(3);
                if (d.req == tripReq && d.state == "gone") { d.id = tripId; ok = true; break; }      // Fahrt nicht mehr vorhanden
                ok = d.req == tripReq && d.id == tripId; if (!ok) break;
                // v2.19: Zwischenstand der laufenden Fahrt (hoechstens 1 Hz) – nur Kopf, Status, Werte, Strecke und Sprit
                if (d.state == "live") { liveOnly = trip.id == tripId && trip.req == tripReq; if (!liveOnly) { ok = false; break; } d = trip; }
            }
            else if (k == "H") d.head = at(1);
            else if (k == "S") { d.sText = at(1); d.sCaution = at(2) == "1"; d.sDetail = at(3); }
            else if (k == "O") d.O.push_back({at(1), at(2)});
            else if (k == "K") { d.kBig = at(1); d.kSub = at(2); }
            else if (k == "R" && !liveOnly) d.route = at(1);
            else if (k == "RT" && !liveOnly) { d.rFirst = at(1); d.rLast = at(2); }        // v2.19: nur Uhrzeiten, keine Koordinaten
            else if (k == "RN" && !liveOnly) d.rNote = at(1);
            else if (k == "P" && f.size() >= 9 && !liveOnly) {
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
            else if (k == "E" && !liveOnly) d.E.push_back({at(1), at(2), at(3), at(4), at(5)});
            else if (k == "X" && !liveOnly) d.X.push_back({at(1), "", at(2), at(3), ""});
            else if (k == "FB") { d.fbAmount = at(1); d.fbQuality = at(2); }
            else if (k == "FM") d.fm = at(1);
            else if (k == "F") d.F.push_back({at(1), at(2), at(3) == "1"});
            else if (k == "FS") d.FS.push_back(at(1));
            else if (k == "FQ" && !liveOnly) d.FQ.push_back({at(1), at(2)});
            else if (k == "FP" && !liveOnly) d.FP.push_back({at(1), at(2)});
            else if (k == "Q" && !liveOnly) d.Q.push_back({at(1), at(2)});
            if (liveOnly && k == "D") { d.O.clear(); d.F.clear(); d.FS.clear(); d.state = "ok"; }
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
/** v2.19: Der Hintergrund (Verlauf + Apex-Kurven/Nitro-Strahlen/Maxim-Keil) ist statisch, kostete aber jedes Bild
 *  15 bzw. 26 Pfade (Apex: Kurvenstriche ueber Stencil mit eigenem Flush). Seit die Karte live mit 20 Bildern/s laeuft,
 *  wird er wie die Cockpit-Ebenen einmal je Familie/Farben/Aufloesung in eine Ebene gezeichnet und 1:1 kopiert
 *  (gleiches Bild). Waehrend des Seitenwechsels und offscreen direkt wie bisher. */
void Painter::tripBg(Canvas& c) {
    if (tripLayerOk && fx.pageShift() <= 0) {
        int lw = std::max(1, jround(1280 * k)), lh = std::max(1, jround(720 * k));
        uint64_t key = 1469598103934665603ull;                       // FNV-1a ueber alles, was den Hintergrund bestimmt
        for (uint64_t v : {(uint64_t)fam, (uint64_t)(t.night ? 1 : 0), (uint64_t)P3.sky, (uint64_t)P3.bg, (uint64_t)P3.a, (uint64_t)P3.b,
                           (uint64_t)t.bg, (uint64_t)lw, (uint64_t)lh}) { key ^= v; key *= 1099511628211ull; }
        if (key == 0) key = 1;
        if (!tripLayer || tripLayerKey != key) {
            if (!tripLayer || tripLayer->w != lw || tripLayer->h != lh) tripLayer = g.makeTarget(lw, lh, std::min(4, g.maxSamples));
            if (tripLayer) {
                Canvas s(g, lw, lh, tripLayer.get());
                s.begin(); s.clear(t.bg); s.scale(k, k); tripBgDraw(s); s.end();
                tripLayerKey = key;
            } else tripLayerKey = 0;
        }
        if (tripLayer && tripLayerKey == key) { c.drawTexture(tripLayer.get(), 0, 0, 1280, 720, 1, false); return; }
    }
    tripBgDraw(c);
}

void Painter::tripBgDraw(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    Path full; full.addRect(-200, -200, 1480, 920);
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

bool Painter::tripIsLive() const {
    return trip.id == tripId && !tripId.empty() && trip.sText == "L\xC3\xA4uft";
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
        trip = TripDetail(); tripId.clear(); tmap.reset(); MapService::get().cancel();
        mode = TRIPS; tripScroll = tripTop * tripRowH();
        if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), "");
    } else { tripDelId = tripId; tripDelT = now; }
}

void Painter::tripHeader(Canvas& c, const std::string& title, std::function<void()> back, float right, const std::string& sub, bool stacked) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI]; const Face& FI = F.face[F_INTER];
    uint32_t ink = p.ink;
    // 2.21: Fahrtseite nach Astra §2 (Zurueck bei (39,32) RP, Titel ab x 76 RP mit Grundlinie 42 RP); Liste unveraendert
    const bool v2 = mode == TRIP;
    if (pressed == (int)hits.size()) rrect(c, 20, 8, 98, 76, 16, t.pressed);
    if (v2) { ln(c, 63, 40, 35, 40, ink, 3.2f); ln(c, 49, 26, 35, 40, ink, 3.2f); ln(c, 35, 40, 49, 54, ink, 3.2f); }
    else { ln(c, 70, 42, 44, 42, ink, 3.2f); ln(c, 56, 29, 44, 42, ink, 3.2f); ln(c, 44, 42, 56, 55, ink, 3.2f); }
    hit(20, 8, 98, 76, std::move(back));
    const Face& TF = fam == FAM_APEX ? FB : BI;
    float x0 = v2 ? 76 * D : 110.f, ts = v2 ? (fam == FAM_APEX ? 26 * D : 31 * D) : fam == FAM_APEX ? 32.f : fam == FAM_MAXIM ? 34.f : 36.f;
    float maxW = (right > 0 ? right : fam == FAM_MAXIM ? 860.f : 1060.f) - x0;
    uint32_t tc = fam == FAM_NITRO && !light ? 0xFFFFFFFF : ink;
    if (stacked) {                                       // v2.19: "Wirklich löschen?" – Datum und Uhrzeit zweizeilig, nie uebermalt
        text(c, cut(c, title, maxW, TF, ts * 0.78f), x0, 38, TF, ts * 0.78f, tc, AL_LEFT);
        text(c, cut(c, sub, maxW, FI, 21), x0, 70, FI, 21, p.sub, AL_LEFT);
    } else {
        float tw = measure(c, title, TF, ts);
        float ss = fitSize(this, ts, v2 ? 22 * D : 26 * D, maxW, [&](float z) { return measure(c, title, TF, z); });
        text(c, cut(c, title, maxW, TF, ss), x0, v2 ? 42 * D : 54, TF, ss, tc, AL_LEFT);
        if (v2) {                                        // Beginn nach gemessener Titelbreite plus 40 RP, bei Platzbedarf ausgeblendet
            if (!sub.empty() && tw + 40 * D + measure(c, sub, FI, 22) <= maxW) {
                ln(c, x0 + tw + 20 * D, 30, x0 + tw + 20 * D, 58, t.divider, 1.4f, CAP_BUTT);
                text(c, sub, x0 + tw + 40 * D, 51, FI, 22, p.sub, AL_LEFT);
            }
        } else if (!sub.empty() && tw + 30 + measure(c, sub, FI, 22) <= maxW) text(c, sub, x0 + tw + 30, 52, FI, 22, p.sub, AL_LEFT);
    }
    const float mk = v2 ? (fam == FAM_NITRO ? 25.f : 38.f) : 0.f;     // 2.21: Familienzeichen rechts nach Astra, Trennstrich davor
    c.save(); c.translate(mk, 0);
    if (fam == FAM_APEX) {
        for (int i = 0; i < 3; i++) { Path s; float x = 1082 + 10.f * i; s.moveTo(x, 50); s.lineTo(x + 7, 36); s.lineTo(x + 13, 36); s.lineTo(x + 6, 50); s.close(); c.drawPath(s, Paint(light ? 0xFF23813F : p.a)); }
        text(c, "APEX", 1124, 50, FB, 19, ink, AL_LEFT, 2.4f);
        c.restore(); c.save();
        ln(c, v2 ? 27.5f : 40.f, v2 ? 62 * D : 84.f, v2 ? 1252.5f : 1240.f, v2 ? 62 * D : 84.f, t.divider, 1.4f, CAP_BUTT);
    } else if (fam == FAM_MAXIM) {
        for (int i = 0; i < 3; i++) { Path s; float x = 892 + 14.f * i; s.moveTo(x, 52); s.lineTo(x + 11, 25); s.lineTo(x + 20, 25); s.lineTo(x + 9, 52); s.close(); c.drawPath(s, Paint(i == 2 ? ink : 0xFFFF3B5D)); }
        text(c, "MAXIM", 949, 52, BI, 34, ink, AL_LEFT, 4);
        c.restore(); c.save();
        c.save(); c.clipRect(1110, 0, 1280, 50);
        for (int row = 0; row < 6; row++) for (int col = -2; col < 22; col++) if ((row + col) % 2 == 0) {
            float y0 = row * 9.f, xq = 1110 + col * 9.f - y0 * 0.3057f;
            Path q; q.moveTo(xq, y0); q.lineTo(xq + 9, y0); q.lineTo(xq + 9 - 9 * 0.3057f, y0 + 9); q.lineTo(xq - 9 * 0.3057f, y0 + 9); q.close();
            c.drawPath(q, Paint(light ? 0xFF280A30 : 0xFFFFFFFF));
        }
        c.restore();
    } else {
        ico3(c, 1100, 43, 11 /* IC_BOLT */, 28, light ? p.a : p.tip, 1);
        text(c, "NITRO", 1128, 51, BI, 22, ink, AL_LEFT, 2.4f);
    }
    c.restore();
}

/** v2.19 Listenminiatur: einfarbige Spur im echten Metermassstab (mindestens 6 m/px, Teilspur 12 m/px und hoechstens 48 %
 *  der Kante), kein Kartenhintergrund, Luecken bleiben Luecken, Anfang Ring / Ende Quadrat, unter 8 px ein Zeichen. */
void Painter::tripThumb(Canvas& c, const std::string& enc, float l, float tp, float w, float h, uint32_t col, uint32_t halo) {
    if (enc.empty()) return;
    std::shared_ptr<TripMapState::Thumb> th;
    for (auto& e : tmap.thumbs) if (e.first == enc) { th = e.second; break; }
    if (!th) {
        th = tripThumbParse(enc);
        tmap.thumbs.push_back({enc, th});
        if (tmap.thumbs.size() > 32) tmap.thumbs.erase(tmap.thumbs.begin());
    }
    if (th->segs.empty()) return;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto& sg : th->segs) for (size_t i = 0; i + 1 < sg.size(); i += 2) { x0 = std::min(x0, sg[i]); x1 = std::max(x1, sg[i]); y0 = std::min(y0, sg[i + 1]); y1 = std::max(y1, sg[i + 1]); }
    float u2m = th->ext > 0 ? th->ext / 10000.f : 0;                     // Meter je Normeinheit
    float sx = (x1 - x0) * u2m, sy = (y1 - y0) * u2m;
    float s;                                                              // logische Einheiten je Normeinheit
    if (u2m > 0) {
        double mpp = geoThumbScale(sx, sy, w / D, h / D, th->partial);     // m je Displaypixel
        s = (float)(u2m / mpp * D);
    } else s = std::min(w, h) / 10000.f;                                  // alte Miniatur ohne Massstab: nur Form
    float cx = l + w / 2 - (x0 + x1) / 2 * s, cy = tp + h / 2 - (y0 + y1) / 2 * s;
    float lw = 3.2f;
    std::vector<Path> segs;
    for (auto& sg : th->segs) {
        Path p;
        for (size_t i = 0; i + 1 < sg.size(); i += 2) { float x = cx + sg[i] * s, y = cy + sg[i + 1] * s; if (i == 0) p.moveTo(x, y); else p.lineTo(x, y); }
        if (sg.size() == 2) p.lineTo(cx + sg[0] * s + 0.01f, cy + sg[1] * s);
        segs.push_back(p);
    }
    for (auto& p : segs) c.drawPath(p, Paint::strokeP(halo, lw + 3.5f, CAP_ROUND, JOIN_ROUND));
    for (auto& p : segs) c.drawPath(p, Paint::strokeP(col, lw, CAP_ROUND, JOIN_ROUND));
    const auto& f = th->segs.front(); const auto& b = th->segs.back();
    float fx = cx + f[0] * s, fy = cy + f[1] * s, bx = cx + b[b.size() - 2] * s, by = cy + b[b.size() - 1] * s;
    if (std::hypot(fx - bx, fy - by) < 8 * D) { c.drawCircle(fx, fy, 8, Paint(halo)); c.drawCircle(fx, fy, 6, Paint::strokeP(col, 2.6f, CAP_BUTT)); return; }
    c.drawCircle(fx, fy, 7, Paint(halo)); c.drawCircle(fx, fy, 5, Paint::strokeP(col, 2.4f, CAP_BUTT));
    c.drawRect(bx - 6, by - 6, bx + 6, by + 6, Paint(halo)); c.drawRect(bx - 4, by - 4, bx + 4, by + 4, Paint(col));
}

void Painter::tripNoGps(Canvas& c, float cx, float cy, float sz, uint32_t col) {
    ico3(c, cx, cy, 16 /* IC_ROUTE */, sz, col, 2.2f);
    c.drawLine(cx - sz * 0.5f, cy - sz * 0.5f, cx + sz * 0.5f, cy + sz * 0.5f, Paint::strokeP(col, 3, CAP_ROUND, JOIN_ROUND));
}

/** v2.19: Seitenbehaelter fuer die Systemleiste (sysTop > 0): ganze Seite in die sichtbare Flaeche einpassen. */
static void tripContainer(Canvas& c, float ly0, float& hs, float& hox, float& hoy) {
    if (ly0 <= 0) { hs = 1; hox = 0; hoy = 0; return; }
    hs = (720 - ly0) / 720.f; hox = (1280 - 1280 * hs) / 2; hoy = ly0;
    c.translate(hox, hoy); c.scale(hs, hs);
}

// ================================================================== Liste
void Painter::tripsPage(Canvas& c) {
    tripParse();
    c.save();
    tripContainer(c, ly0, hs, hox, hoy);
    tripBg(c);
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    uint32_t acc = fam == FAM_APEX && light ? 0xFF23813F : p.a;
    // Zeilengeometrie je Familie (v2.19 Abschnitt 9.4: Maxim/Nitro ab y 84 mit 146 px, Clip oberhalb y 528, Fuss 48 px)
    float rowY0, rowH = tripRowH();
    if (fam == FAM_APEX) rowY0 = 156;
    else rowY0 = 84 * D;
    float clipT = fam == FAM_APEX ? 157.f : 96.f, clipB = fam == FAM_APEX ? 656.f : 528 * D;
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
    c.clipRect(0, clipT, 1280, clipB);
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
        if (gpsRoute && r.thumb.size() > 3 && r.thumb.find(";p1;") != std::string::npos && r.st == "gps") stLabel = "GPS-Teilspur";
        bool noCost = r.cost.empty() || r.cost == DASH;
        std::string liters = r.liters.empty() ? std::string(DASH) : r.liters;      // enthaelt " · vorläufig" bereits (TripText.listRow)
        auto fitText = [&](const std::string& s, float x, float yb, const Face& f, float size, float minS, float maxW, uint32_t col, Align al) {
            float z = fitSize(this, size, minS, maxW, [&](float q) { return measure(c, s, f, q); });
            text(c, cut(c, s, maxW, f, z), x, yb, f, z, col, al);
        };
        if (fam == FAM_APEX) {
            if (pr) c.drawRect(40, y + 1, 1240, y + rowH - 1, Paint(t.pressed));
            if (gpsRoute) tripThumb(c, r.thumb, 40, y + 22, 150, 118, acc, P3.bg);
            else tripNoGps(c, 112, y + 80, 46, acc);
            text(c, cut(c, r.date, 250, FB, 28), 212, y + 54, FB, 28, p.ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 21), 212, y + 94, FI, 21, p.sub, AL_LEFT);
            text(c, cut(c, stLabel, 250, FB, 18), 212, y + 130, FB, 18, stCol, AL_LEFT);
            text(c, r.km, 487, y + 84, FB, 28, p.ink, AL_LEFT);
            text(c, r.dur, 674, y + 84, FB, 28, p.ink, AL_LEFT);
            std::string avg = r.avg; size_t u = avg.find(" km/h");
            text(c, u == std::string::npos ? avg : avg.substr(0, u), 851, y + 84, FB, 28, p.ink, AL_LEFT);
            if (u != std::string::npos) text(c, "km/h", 851, y + 120, FI, 18, p.sub, AL_LEFT);
            fitText(noCost ? DASH : r.cost, 1042, y + 84, FB, 26, 20, 158, acc, AL_LEFT);
            size_t dot = liters.find(" \xC2\xB7 ");
            if (dot != std::string::npos && measure(c, liters, FI, 15) > 164) {     // "ca. 2,78 L · vorläufig": zweizeilig statt gekappt
                fitText(liters.substr(0, dot), 1042, y + 118, FI, 19, 15, 166, p.sub, AL_LEFT);
                fitText(liters.substr(dot + 4), 1042, y + 142, FI, 17, 14, 166, p.sub, AL_LEFT);
            } else fitText(liters, 1042, y + 120, FI, 19, 15, 166, p.sub, AL_LEFT);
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
            if (gpsRoute) tripThumb(c, r.thumb, x0 + 60, y + 22, 230, 126, 0xFFFF7F72, 0xFF2A0A1E);
            else tripNoGps(c, x0 + 175, y + 85, 46, 0xFFFF7F72);
            uint32_t ink = light ? 0xFF430E26 : 0xFFFFFFFF;
            text(c, cut(c, r.date, 250, BI, 40), 424, y + 72, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 22), 424, y + 118, FI, 22, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            text(c, r.km, 695, y + 72, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.dur + " / " + stLabel, 250, FI, 21), 695, y + 118, FI, 21, caution ? p.caution : light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            fitText(noCost ? DASH : r.cost, 960, y + 76, BI, 44, 30, 205, p.a, AL_LEFT);
            fitText(liters, 960, y + 118, FI, 21, 15, 205, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
            ln(c, 1173, y + 74, 1181, y + 82, p.a, 2.4f); ln(c, 1181, y + 82, 1173, y + 90, p.a, 2.4f);
            hit(x0, std::max(clipT, y), x0 + w, std::min(clipB, y + h), [this, id = r.id] { openTrip(id); });
        } else {
            float x0 = 26, w = 1228, h = 163;
            Path sh; sh.moveTo(x0 + 22, y); sh.lineTo(x0 + w - 10, y); sh.lineTo(x0 + w, y + 13); sh.lineTo(x0 + w - 22, y + h - 10);
            sh.lineTo(x0 + w - 35, y + h); sh.lineTo(x0 + 12, y + h); sh.lineTo(x0, y + h - 14); sh.close();
            c.save(); c.translate(0, 6); c.drawPath(sh, Paint(p.key)); c.restore();
            Shader bs = light ? Shader::linear(0, y, 0, y + h, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : Shader::linear(0, y, 0, y + h, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
            Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp);
            if (pr) c.drawPath(sh, Paint(A(0xFFFFFFFF, 0.18f)));
            c.drawPath(sh, Paint::strokeP(p.key, 6, CAP_ROUND, JOIN_ROUND));
            // goldene Kostenlasche (Abschnitt 9.3): sicherer Textbereich x 710–955, Betrag mittig um x 832
            Path tab; tab.moveTo(870, y + 14); tab.lineTo(x0 + w - 14, y + 14); tab.lineTo(x0 + w - 34, y + h - 16); tab.lineTo(850, y + h - 16); tab.close();
            Shader ts2 = Shader::linear(0, y, 0, y + h, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
            Paint tp(0xFF000000); tp.shader = &ts2; c.drawPath(tab, tp);
            c.drawPath(tab, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
            if (gpsRoute) tripThumb(c, r.thumb, x0 + 34, y + 20, 230, 122, p.a, p.key);
            else tripNoGps(c, x0 + 150, y + 82, 46, p.a);
            uint32_t ink = light ? p.ink : 0xFFFFFFFF;
            text(c, cut(c, r.date, 250, BI, 40), 305, y + 70, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.span, 250, FI, 22), 305, y + 112, FI, 22, p.sub, AL_LEFT);
            text(c, cut(c, stLabel, 250, BI, 20), 305, y + 140, BI, 20, caution ? p.caution : light ? p.a : p.tip, AL_LEFT);
            text(c, r.km, 574, y + 70, BI, 40, ink, AL_LEFT);
            text(c, cut(c, r.dur + " \xC2\xB7 " + r.avg, 270, FI, 22), 574, y + 112, FI, 22, p.sub, AL_LEFT);
            const float safeL = 710 * D, safeR = 955 * D, cxm = 832 * D, safeW = safeR - safeL - 8;
            std::string amt = noCost ? std::string(DASH) : r.cost;
            float az = fitSize(this, 34 * D, 28 * D, safeW, [&](float q) { return measure(c, amt, BI, q) + q * 0.12f; });
            const uint32_t navy = 0xFF0A0C35;
            if (measure(c, amt, BI, az) + az * 0.12f <= safeW) {
                text(c, amt, cxm, y + 60 * D, BI, az, navy, AL_CENTER);
                fitText(liters, cxm, y + 92 * D, FB, 16 * D, 13 * D, safeW, navy, AL_CENTER);
            } else {                                                        // ueberlang: drei Grundlinien y + 48, +76, +99
                size_t dsh = amt.find("\xE2\x80\x93");
                std::string a1 = dsh == std::string::npos ? amt : amt.substr(0, dsh + 3), a2 = dsh == std::string::npos ? "" : amt.substr(dsh + 3);
                fitText(a1, cxm, y + 48 * D, BI, 28 * D, 20 * D, safeW, navy, AL_CENTER);
                fitText(a2, cxm, y + 76 * D, BI, 28 * D, 20 * D, safeW, navy, AL_CENTER);
                fitText(liters, cxm, y + 99 * D, FB, 14 * D, 12 * D, safeW, navy, AL_CENTER);
            }
            hit(x0, std::max(clipT, y), x0 + w, std::min(clipB, y + h), [this, id = r.id] { openTrip(id); });
        }
    }
    c.restore();
    tripHeader(c, "Fahrtenbuch", [this] { mode = SETTINGS; });
    std::string foot;
    if (tripState == "loading" || (tripRows.empty() && tripState.empty())) foot = "Fahrten werden geladen \xE2\x80\xA6";
    else if (!tripHint.empty()) foot = tripHint;
    else foot = std::to_string(tripTotal) + (tripTotal == 1 ? " Fahrt" : " Fahrten") + " \xC2\xB7 Lokal gespeichert";
    if (tripRows.empty() && !tripHint.empty()) text(c, cut(c, tripHint, 1100, FB, 26), 640, 380, FB, 26, p.ink, AL_CENTER);
    if (fam == FAM_APEX) text(c, cut(c, foot, 900, FI, 18), 1230, 700, FI, 18, p.sub, AL_RIGHT);
    else {                                                                  // Fuss: Inter 15, rechtsbuendig, 32 px Rand, kein Lauftext
        auto lines = wrapText(foot, 900 * D, [&](const std::string& s) { return measure(c, s, FI, 15 * D); });
        if (lines.size() <= 1) text(c, foot, 992 * D, 558 * D, FI, 15 * D, p.sub, AL_RIGHT);
        else { text(c, lines[0], 992 * D, 545 * D, FI, 15 * D, p.sub, AL_RIGHT); text(c, cut(c, lines[1], 900 * D, FI, 15 * D), 992 * D, 565 * D, FI, 15 * D, p.sub, AL_RIGHT); }
    }
    c.restore();
    // nachladen, wenn die sichtbaren Zeilen ausserhalb der gelieferten Seite liegen
    if (dragKind == 0 && sink && !tripRows.empty() && (first < tripOffset || first + 3 > tripOffset + (int)tripRows.size()) && first < total) {
        if (tripTop != first) { tripTop = first; sink(CMD_TRIP_LIST, std::max(0, first - 1), ""); }
    } else if (dragKind == 0) tripTop = first;
}

// ================================================================== Fahrt
void Painter::tripTabs(Canvas& c) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& BI = F.face[F_BARLOW_BI];
    // 2.21: Reiter mit Zeichen aus dem Vektorbestand; Apex/Nitro unten ab y 502 RP, Maxim rechte Schraegleiste
    static Path ICO[5]; static bool init = false;
    if (!init) {
        const char* d[5] = {"M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z", "M2 12h4l3-7 5 14 3-7h5", "M5 22V3M5 4h12l-2.5 4 2.5 4H5",
                            "M5 20v-6M10 20V8M15 20v-9M20 20V4", "M2 21H14M4 20V3H14V20M4 10H14M14 13Q17 12 17 16V18Q17 22 21 19V9L17 5M21 11L18 9V7"};
        for (int i = 0; i < 5; i++) parseSvg(d[i], ICO[i]);
        init = true;
    }
    auto icon = [&](int i, float x, float y, float sz, uint32_t col) {
        c.save(); c.translate(x - sz / 2, y - sz / 2); c.scale(sz / 24, sz / 24);
        c.drawPath(ICO[i], Paint::strokeP(col, 2.0f, CAP_ROUND, JOIN_ROUND)); c.restore();
    };
    for (int i = 0; i < 5; i++) {
        bool on = i == tripTab, pr = pressed == (int)hits.size();
        float l, tp, r, b;
        if (fam == FAM_APEX) {
            l = 27.5f + 245.f * i; tp = 627.5f; r = l + 245; b = 720;
            uint32_t col = on ? (light ? 0xFF23813F : p.a) : p.sub;
            if (on) { Shader g = Shader::linear(0, tp, 0, b, {A(light ? 0xFF23813F : p.a, 0.10f), A(light ? 0xFF23813F : p.a, 0.0f)}); Paint q(0xFF000000); q.shader = &g; c.drawRect(l, tp, r, b, q); }
            if (pr) c.drawRect(l, tp, r, b, Paint(t.pressed));
            ln(c, l + 2, tp, r - 2, tp, on ? col : t.divider, on ? 4.f : 1.2f, CAP_BUTT);
            float tw = measure(c, TAB_NAME[i], FB, 24), x = (l + r) / 2 - (tw + 36) / 2;
            icon(i, x + 13, 671, 26, col);
            text(c, TAB_NAME[i], x + 36, 680, FB, 24, on ? col : p.ink, AL_LEFT);
        } else if (fam == FAM_MAXIM) {
            l = 1110; tp = 53 + 132.f * i; r = 1280; b = tp + 132;
            Path k2; k2.moveTo(l, tp + 21); k2.lineTo(r, tp); k2.lineTo(r, b - 4); k2.lineTo(l, b + 17 - 4); k2.close();
            c.drawPath(k2, Paint(on ? 0xFFD61C43 : pr ? 0xFF6A2032 : 0xFF4D1821));
            if (on) { Path f; f.moveTo(l, b + 13); f.lineTo(r, b - 8); f.lineTo(r, b - 4); f.lineTo(l, b + 17); f.close(); c.drawPath(f, Paint(0xFFFFD84E)); }
            icon(i, (l + r) / 2, tp + 52, 30, 0xFFFFF5EC);
            text(c, TAB_NAME[i], (l + r) / 2, tp + 100, BI, 26, 0xFFFFF5EC, AL_CENTER, 0.4f);
        } else {
            l = 27.5f + 245.f * i; tp = 627.5f; r = l + 237; b = tp + 70;
            Path s2; s2.moveTo(l + 20, tp); s2.lineTo(r - 8, tp); s2.lineTo(r, tp + 11); s2.lineTo(r - 20, b - 8); s2.lineTo(r - 30, b); s2.lineTo(l + 10, b); s2.lineTo(l, b - 12); s2.close();
            c.save(); c.translate(0, 6); c.drawPath(s2, Paint(p.key)); c.restore();
            if (on) { Shader g = Shader::linear(0, tp, 0, b, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}); Paint q(0xFF000000); q.shader = &g; c.drawPath(s2, q); }
            else if (light) { Shader g = Shader::linear(0, tp, 0, b, {0xFFFFFFFF, 0xFFE9E6FF, 0xFFD2CCFA}); Paint q(0xFF000000); q.shader = &g; c.drawPath(s2, q); }
            else { Shader g = Shader::linear(0, tp, 0, b, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D}); Paint q(0xFF000000); q.shader = &g; c.drawPath(s2, q); }
            if (pr) c.drawPath(s2, Paint(A(0xFFFFFFFF, 0.2f)));
            c.drawPath(s2, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
            uint32_t col = on || light ? p.key : 0xFFFFFFFF;
            float tw = measure(c, TAB_NAME[i], BI, 28), x = (l + r) / 2 - (tw + 36) / 2 - 4;
            icon(i, x + 13, tp + 35, 26, col);
            text(c, TAB_NAME[i], x + 36, tp + 45, BI, 28, col, AL_LEFT);
        }
        hit(l, tp, r, b, [this, i] { tripTab = i; tripSheet = 0; tripBig = false; tmap.sources = false; tripSheetScroll = 0; });
    }
}

/** Grosser Kopf (Abschnitt 3): Betrag und Preisstatus, nie gekuerzt; bei Platzmangel Status in die zweite Zeile. */
void Painter::tripBigHead(Canvas& c, float l, float tp, float w, float h) {
    const FamPal& p = P3; bool light = !t.night;
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    std::string amt = trip.fbAmount.empty() ? std::string(DASH) : trip.fbAmount, st = priceState(trip.fbAmount, trip.fbQuality);
    bool pr = pressed == (int)hits.size();
    uint32_t ink, subc;
    const Face& AF = fam == FAM_APEX ? FB : BI;
    if (fam == FAM_NITRO) {
        Path pl; pl.moveTo(l + 10, tp); pl.lineTo(l + w, tp); pl.lineTo(l + w - 10, tp + h); pl.lineTo(l, tp + h); pl.close();
        c.save(); c.translate(0, 4); c.drawPath(pl, Paint(0xFF0A0C35)); c.restore();
        Shader g = Shader::linear(0, tp, 0, tp + h, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}); Paint q(0xFF000000); q.shader = &g; c.drawPath(pl, q);
        c.drawPath(pl, Paint::strokeP(0xFF0A0C35, 3, CAP_ROUND, JOIN_ROUND));
        ink = subc = 0xFF0A0C35;
    } else if (fam == FAM_MAXIM) {
        Path pl; pl.moveTo(l + 14, tp); pl.lineTo(l + w, tp); pl.lineTo(l + w - 14, tp + h); pl.lineTo(l, tp + h); pl.close();
        Shader g = Shader::linear(l, 0, l + w, 0, {0xFF5E1431, 0xFFA71A3C}); Paint q(0xFF000000); q.shader = &g; c.drawPath(pl, q);
        ln(c, l + 14, tp, l, tp + h, 0xFFFF7F72, 3, CAP_BUTT);
        ink = 0xFFFFFFF9; subc = 0xFFFFD7DF;
    } else {
        rrect(c, l, tp, l + w, tp + h, 14, pr ? t.pressed : t.tile);
        ink = light ? 0xFF136736 : p.a; subc = p.sub;
    }
    if (pr && fam != FAM_APEX) c.drawRect(l, tp, l + w, tp + h, Paint(A(0xFFFFFFFF, 0.15f)));
    float pad = 16 * D;
    ico3(c, l + pad + 4, tp + h / 2, 7 /* IC_TANK */, 22 * D, ink, 1.8f);
    float x = l + pad + 34, avail = w - (x - l) - pad;
    float stW = st.empty() ? 0 : measure(c, st, fam == FAM_APEX ? FI : FB, 15 * D) + 14;
    float az = fitSize(this, 28 * D, 23 * D, avail - stW, [&](float z) { return measure(c, amt, AF, z) + (fam == FAM_APEX ? 0 : z * 0.12f); });
    bool two = !st.empty() && measure(c, amt, AF, az) + stW > avail;
    if (two) {
        az = fitSize(this, 24 * D, 23 * D, avail, [&](float z) { return measure(c, amt, AF, z) + (fam == FAM_APEX ? 0 : z * 0.12f); });
        text(c, amt, x, tp + h * 0.52f, AF, az, ink, AL_LEFT);
        text(c, st, x, tp + h * 0.52f + 16 * D, FI, 13 * D, subc, AL_LEFT);
    } else {
        text(c, amt, x, tp + h / 2 + az * 0.36f, AF, az, ink, AL_LEFT);
        if (!st.empty()) text(c, st, l + w - pad, tp + h / 2 + 6 * D, fam == FAM_APEX ? FI : FB, 15 * D, subc, AL_RIGHT);
    }
    hit(l, tp, l + w, tp + h, [this] { tripTab = 4; tripBig = false; });
}

void Painter::tripPage(Canvas& c) {
    tripParse();
    c.save();
    tripContainer(c, ly0, hs, hox, hoy);
    tripBg(c);
    const FamPal& p = P3;
    bool loaded = trip.id == tripId && !tripId.empty();
    bool live = loaded && tripIsLive();
    tripNext = 1000;
    // K2: Karte der laufenden Fahrt sichtbar? (Reiter Uebersicht, keine Quellenansicht). Verdeckt baut TripLive keine Pakete.
    const bool mapNow = live && tripTab == 0 && !tmap.sources;
    if (liveOwner) {
        if (mapNow && !tmap.mapWas) tmap.shownAt = nowU;
        tmap.mapWas = mapNow;
        TripLive::get().setShown(mapNow);
    }
    if (mapNow && sink && nowU - tripLiveAsk >= 1000) {                  // Zwischenstand hoechstens 1 Hz (ohne Archivlesen)
        tripLiveAsk = nowU; sink(CMD_TRIP_LIVE, tripReq, tripId);
    }
    if (loaded && trip.state == "gone") {
        text(c, "Diese Fahrt ist nicht mehr gespeichert.", fam == FAM_MAXIM ? 560.f : 640.f, 360, F.face[F_INTER_B], 28, p.sub, AL_CENTER);
    } else if (!loaded) {
        text(c, "Fahrt wird gelesen \xE2\x80\xA6", fam == FAM_MAXIM ? 560.f : 640.f, 360, F.face[F_INTER_B], 28, p.sub, AL_CENTER);
    } else if (tripTab == 0 && tmap.sources) tripMapSources(c);
    else if (tripTab == 0) tripOverview(c);
    else if (tripTab == 1) tripPlot(c);
    else if (tripTab == 2) tripEvents(c);
    else if (tripTab == 3) tripValues(c);
    else tripFuel(c);
    tripTabs(c);
    // v2.16: Loeschen rechts im Kopf, links neben dem Familienzeichen; scharf = rot "Wirklich loeschen?" (4 s)
    // v2.19: Grossansicht ersetzt die Loeschflaeche durch die Kosten; laufende/pausierte Fahrt ohne Loeschen
    bool big = loaded && tripTab == 0 && tripBig && !tmap.sources;
    bool del = tripDeletable() && !big;
    if (!tripDelId.empty() && (tripDelId != tripId || nowU - tripDelT > DEL_ARM_MS || !del)) tripDelId.clear();
    bool armed = del && tripDelId == tripId;
    float dr = fam == FAM_APEX ? 1060.f : fam == FAM_MAXIM ? 860.f : 1070.f, dl = dr - 260;
    // 2.21 Kopf (Astra §2): GPS-Zustand bei x 765 RP (Maxim 627) vor dem Familienzeichen; Grossansicht mit Preis und GPS-Tempo
    const bool liveMap = live && tripTab == 0 && !tmap.sources;
    const float statusX = (fam == FAM_MAXIM ? 627 : 765) * D, divX = (fam == FAM_MAXIM ? 707 : 845) * D;
    const float bigR = liveMap ? statusX - 14 * D : (fam == FAM_MAXIM ? 700 : 850) * D, bigW = (fam == FAM_MAXIM ? 252 : 290) * D, bigL = bigR - bigW;
    const Face& SF = fam == FAM_APEX ? F.face[F_INTER_B] : F.face[F_BARLOW_BI];
    const float sz = (fam == FAM_APEX ? 24 : 28) * D;
    std::string spd;
    float spL = bigL;
    if (big && live) {
        spd = (std::isnan(tmap.hdrKmh) ? std::string(DASH) : std::to_string((int)std::lround(tmap.hdrKmh))) + " km/h";
        spL = bigL - 16 * D - measure(c, spd, SF, sz);
    }
    float right = big ? spL - 16 * D : liveMap ? statusX - 24 : del ? (armed ? dl : dr - 150) - 16 : -1;
    std::string title = loaded && !trip.head.empty() ? trip.head : "Fahrt", sub;
    bool stacked = false;
    if (live) {
        title = "Laufende Fahrt";
        // Beginn aus der ersten Uhrzeit (RT) oder der Zeitspanne; ohne gueltige Uhrzeit keine Unterzeile
        std::string span = trip.rFirst.size() >= 5 ? trip.rFirst.substr(0, 5) : kvOf(trip.O, "Zeitspanne").substr(0, 5);
        if (span.size() == 5 && isdigit((unsigned char)span[0]) && span[2] == ':') sub = "seit " + span;
    }
    else if (armed) { size_t q = title.find(" / "); if (q != std::string::npos) { sub = title.substr(q + 3); title = title.substr(0, q); stacked = true; } }
    if (big && fam == FAM_MAXIM) sub.clear();                            // enger Maxim-Kopf: "seit …" ausblenden
    tripHeader(c, title, [this] {
        tripDelId.clear();
        if (tmap.sources) tmap.sources = false;
        else if (tripSheet) { tripSheet = 0; tripSheetScroll = 0; }
        else if (tripBig) { tripBig = false; tmap.bigT0 = uptime(); }
        else { mode = TRIPS; tripScroll = tripTop * tripRowH(); TripLive::get().close(); MapService::get().cancel(); if (sink) sink(CMD_TRIP_LIST, std::max(0, tripTop - 1), ""); }
    }, right, sub, stacked);
    if (liveMap) {
        const MapLook ML = mapLook(fam, t.night);
        ln(c, divX, 30, divX, 58, t.divider, 1.4f, CAP_BUTT);
        if (tmap.hdrLost) {                                              // GPS-Verlust ersetzt die Statusanzeige
            int64_t sec = std::max<int64_t>(0, tmap.hdrLostMs / 1000);
            char b[64];
            if (sec < 60) snprintf(b, sizeof b, "GPS-Signal fehlt \xC2\xB7 %lld s", (long long)sec);
            else snprintf(b, sizeof b, "GPS-Signal fehlt \xC2\xB7 %lld min", (long long)(sec / 60));
            text(c, b, divX - 20, 50, F.face[F_INTER_B], 21, t.night ? 0xFFFFD467 : 0xFF8A4600, AL_RIGHT);
        } else {
            const TripGeo* G = tmap.geo && tmap.geo->id == tripId ? tmap.geo.get() : nullptr;
            bool fix = G && !G->track.pts.empty() && G->fixAt > 0;
            uint32_t ic = fix ? ML.ac : p.sub;
            float cx = statusX + 14, cy = 40;
            ring(c, cx, cy, 10, ic, 2.4f); circle(c, cx, cy, 3, ic);
            for (int q = 0; q < 4; q++) { float an = (float)(q * M_PI / 2), co = std::cos(an), si = std::sin(an); ln(c, cx + co * 7, cy + si * 7, cx + co * 15, cy + si * 15, ic, 2.4f, CAP_BUTT); }
            text(c, "GPS", statusX + 38, 48, F.face[F_INTER_B], 21, fix ? p.ink : p.sub, AL_LEFT);
        }
    }
    if (big) {
        if (!spd.empty()) text(c, spd, bigL - 16 * D, 42 * D, SF, sz, p.ink, AL_RIGHT);
        tripBigHead(c, bigL, 7 * D, bigW, 48 * D);
    } else if (del) {
        const Face& FB = F.face[F_INTER_B];
        float l = armed ? dl : dr - 150, tp = 16, r = dr, b = 70;
        bool pr = pressed == (int)hits.size();
        rrect(c, l, tp, r, b, 14, armed ? (pr ? 0xFFA81C30 : 0xFFD7263D) : pr ? t.pressed : t.tile);
        text(c, armed ? "Wirklich l\xC3\xB6schen?" : "L\xC3\xB6schen", (l + r) / 2, 52, FB, 22, armed ? 0xFFFFFFFF : p.ink, AL_CENTER);
        hit(l, tp, r, b, [this] { tripDeleteTap(); });
    }
    c.restore();
}

/**
 * 2.21 Streckenkarte v2 (Astra §2/§5): Messwerte samt Sprit rechts der Karte, in Rasterpunkten. Laufende Fahrt: Instrument
 * mit GPS-Tempo (Apex 206°-Bogen, Maxim 30 Schraegsegmente, Nitro goldener Blitz), Zeilen Strecke / Dauer / Ø in Bewegung /
 * Spitze, Preisfeld (Betrag gemessen und eingepasst, nie gekuerzt; fehlende Kosten als Strich). Archiv: Gesamtstrecke statt
 * Tempo, Zeilen Dauer / Fahrzeit / Ø in Bewegung / Spitze.
 */
void Painter::tripData(Canvas& cv, bool live) {
    const bool night = t.night;
    const MapLook ML = mapLook(fam, night);
    const Face& FB = F.face[F_INTER_B]; const Face& FI = F.face[F_INTER]; const Face& BI = F.face[F_BARLOW_BI];
    const TripGeo* G = tmap.geo && tmap.geo->id == tripId ? tmap.geo.get() : nullptr;
    std::string km = trip.kBig.empty() ? std::string(DASH) : trip.kBig;
    std::string dauer = kvOf(trip.O, "Dauer"), fahr = kvOf(trip.O, "Fahrzeit"), avg = kvOf(trip.O, "\xC3\x98 in Bewegung"), vmax = kvOf(trip.O, "Spitze");
    std::string amount = trip.fbAmount.empty() ? std::string(DASH) : trip.fbAmount;
    std::string liters = kvOf(trip.O, "Liter"), st = priceState(trip.fbAmount, trip.fbQuality);
    std::string litLine = liters == DASH ? st : liters + (st.empty() ? "" : " \xC2\xB7 " + st);
    const bool lost = !G || G->fixAt == 0 || nowU - G->fixAt >= 2000;
    const float kmh = live && !lost && G && std::isfinite(G->gpsKmh) && G->gpsKmh >= 0 ? G->gpsKmh : NAN;
    const int ik = std::isnan(kmh) ? -1 : (int)std::lround(kmh);
    std::string mainV = live ? (ik < 0 ? std::string(DASH) : std::to_string(ik)) : km, mainU = live ? "km/h" : "";
    if (!live) { size_t sp = km.rfind(' '); if (sp != std::string::npos && km.find("km") != std::string::npos) { mainV = km.substr(0, sp); mainU = km.substr(sp + 1); } }
    const bool none = mainV == DASH;
    struct Row { std::string k, v; int icon; };
    std::vector<Row> rows;
    if (live) rows = {{"Strecke", km, 0}, {"Dauer", dauer, 1}, {"\xC3\x98 in Bewegung", avg, 2}, {"Spitze", vmax, 3}};
    else rows = {{"Dauer", dauer, 1}, {"Fahrzeit", fahr, 1}, {"\xC3\x98 in Bewegung", avg, 2}, {"Spitze", vmax, 3}};
    // Akzent am Instrument (gleiche Uhr wie die Fahrzeugmarke)
    const float accDur = fam == FAM_MAXIM ? 180.f : fam == FAM_NITRO ? 200.f : 220.f;
    const float au = prefs.flowCalm || tmap.accentAt == 0 ? 1.f : std::min(1.f, (nowU - tmap.accentAt) / accDur);
    const bool accent = live && ik >= 0 && au < 1;
    const float frac = ik < 0 ? 0.f : std::min(1.f, ik / 160.f);       // ueber 160 nur die Skala am Anschlag, Ziffern vollstaendig
    // Geometrie je Theme (Astra §2): Infofeld, Zeilenbeginn, Zeilenhoehe, Preisflaeche
    float X, Y, Wd, Hd, rowY, rowH, priceY;
    if (fam == FAM_MAXIM) { X = 644; Y = 70; Wd = 242; Hd = 484; rowY = 182; rowH = 47; priceY = 387; }
    else if (fam == FAM_NITRO) { X = 702; Y = 70; Wd = 300; Hd = 414; rowY = 152; rowH = 41; priceY = 328; }
    else { X = 708; Y = 70; Wd = 294; Hd = 414; rowY = 175; rowH = 39; priceY = 341; }
    // 2.21: Inhalt ohne Akzent; zeichnet in die Ebene (Rasterpunkte) oder direkt, liefert die Trefferflaeche des Preisfelds
    auto draw = [&](Canvas& c, bool pr, float& hl, float& ht, float& hr, float& hb) {
        // Preis: Betrag vor dem Zeichnen messen, zuerst auf 22/26/24 reduzieren, sonst kompakt zweizeilig (Flaeche waechst nach oben)
        const Face& AF = fam == FAM_APEX ? FB : BI;
        const float aBig = fam == FAM_MAXIM ? 37.f : fam == FAM_NITRO ? 31.f : 29.f, aMin = fam == FAM_MAXIM ? 26.f : fam == FAM_NITRO ? 24.f : 22.f;
        const float slantA = fam == FAM_APEX ? 0.f : 0.12f;
        const float amtX = fam == FAM_MAXIM ? 30.f : fam == FAM_NITRO ? 68.f : 52.f, amtR = fam == FAM_MAXIM ? 40.f : fam == FAM_NITRO ? 44.f : 36.f;
        const float amtAvail = Wd - amtX - amtR;
        auto amtW = [&](const std::string& s, float z) { return measure(c, s, AF, z) + z * slantA; };
        float az = fitSize(this, aBig, aMin, amtAvail, [&](float z) { return amtW(amount, z); });
        std::string a1 = amount, a2;
        float ext = 0;
        if (amtW(amount, az) > amtAvail + 0.5f) {
            size_t q = amount.find("\xE2\x80\x93");
            if (q != std::string::npos) { a1 = amount.substr(0, q + 3); a2 = amount.substr(q + 3); }
            else { size_t sp = amount.rfind(' '); if (sp != std::string::npos) { a1 = amount.substr(0, sp); a2 = amount.substr(sp + 1); } }
            az = fitSize(this, aMin, 12, amtAvail, [&](float z) { return std::max(amtW(a1, z), amtW(a2, z)); });
            ext = az + 4;
            rowH -= ext / 4;                                                // dafuer Instrument/Zeilen etwas enger
        }
        const float pTop = Y + priceY - ext, pBot = Y + Hd;
        auto rowIcon = [&](int id, float x, float y, float sz, uint32_t col) {
            float h = sz / 2;
            if (id == 0) { ln(c, x - h * 0.9f, y + h, x - h * 0.35f, y - h, col, 1.6f); ln(c, x + h * 0.9f, y + h, x + h * 0.35f, y - h, col, 1.6f);
                           ln(c, x, y - h, x, y - h * 0.4f, col, 1.6f); ln(c, x, y + h * 0.1f, x, y + h * 0.6f, col, 1.6f); }
            else if (id == 1) ico3(c, x, y, 14 /* IC_CLOCK */, sz, col, 1.7f);
            else if (id == 2) { ring(c, x, y, h * 0.78f, col, 1.6f); ln(c, x - h * 0.85f, y + h * 0.85f, x + h * 0.85f, y - h * 0.85f, col, 1.6f); }
            else ico3(c, x, y, 9 /* IC_RPM */, sz, col, 1.7f);
        };
        auto chevron = [&](float x, float y, uint32_t col) { ln(c, x - 3.5f, y - 7, x + 3.5f, y, col, 2.2f); ln(c, x + 3.5f, y, x - 3.5f, y + 7, col, 2.2f); };

        if (fam == FAM_APEX) {
            const uint32_t acc = ML.ac, ink = ML.ink, sub = ML.sub;
            const float cx = X + Wd / 2, cy = Y + 111, R = 101;
            if (live) {
                Path track; track.arcTo(cx - R, cy - R, cx + R, cy + R, 167, 206, true);
                c.drawPath(track, Paint::strokeP(mapAlpha(ML.line, night ? 0.9f : 1.f), 7, CAP_ROUND, JOIN_ROUND));
                for (int i = 0; i <= 32; i++) {                              // 32 Teilungen 0–160 km/h
                    float an = (float)((167 + 206.0 * i / 32) * M_PI / 180), co = std::cos(an), si = std::sin(an);
                    bool major = i % 4 == 0;
                    ln(c, cx + co * (major ? 80.f : 85.f), cy + si * (major ? 80.f : 85.f), cx + co * 91, cy + si * 91, mapAlpha(sub, major ? 0.85f : 0.5f), major ? 1.8f : 1.2f, CAP_BUTT);
                }
                if (frac > 0) {
                    Path fill; fill.arcTo(cx - R, cy - R, cx + R, cy + R, 167, 206 * frac, true);
                    c.drawPath(fill, Paint::strokeP(mapAlpha(acc, night ? 0.18f : 0.14f), 15, CAP_ROUND, JOIN_ROUND));
                    c.drawPath(fill, Paint::strokeP(acc, 7, CAP_ROUND, JOIN_ROUND));
                    float an = (float)((167 + 206 * frac) * M_PI / 180);
                    circle(c, cx + std::cos(an) * R, cy + std::sin(an) * R, 6, night ? 0xFFE4FFB8 : 0xFFFFFFFF);         // hellgruene Spitze
                    ring(c, cx + std::cos(an) * R, cy + std::sin(an) * R, 6, acc, 2);
                }
                text(c, "0", cx + std::cos(167 * M_PI / 180) * R + 4, cy + std::sin(167 * M_PI / 180) * R + 24, FB, 13, sub, AL_CENTER);
                text(c, "160", cx + std::cos(373 * M_PI / 180) * R - 4, cy + std::sin(373 * M_PI / 180) * R + 24, FB, 13, sub, AL_CENTER);
            }
            text(c, live ? "GPS-TEMPO" : "GESAMTSTRECKE", cx, Y + 66, FB, 12, sub, AL_CENTER, 1.6f);
            float vz = fitSize(this, 77, 40, 146, [&](float z) { return measure(c, mainV, FB, z, -1.5f); });
            if (none) vz = 44;
            text(c, mainV, cx, Y + 134, FB, vz, none ? sub : ink, AL_CENTER, -1.5f);
            if (!mainU.empty()) text(c, mainU, cx, Y + 157, FB, 16, acc, AL_CENTER);
            for (size_t i = 0; i < rows.size(); i++) {
                float y = Y + rowY + rowH * i;
                ln(c, X, y, X + Wd, y, mapAlpha(ML.line, 0.8f), 1, CAP_BUTT);
                rowIcon(rows[i].icon, X + 12, y + rowH / 2, 18, sub);
                text(c, rows[i].k, X + 34, y + rowH / 2 + 5.5f, FI, 15.5f, sub, AL_LEFT);
                float vw = Wd - 34 - measure(c, rows[i].k, FI, 15.5f) - 12;
                float z = fitSize(this, 19, 11, vw, [&](float q) { return measure(c, rows[i].v, FB, q); });
                text(c, rows[i].v, X + Wd, y + rowH / 2 + 6.5f, FB, z, ink, AL_RIGHT);
            }
            uint32_t fillC = night ? mapMix(ML.bg, acc, 0.10f) : mapMix(0xFFFFFFFFu, acc, 0.12f);
            rrect(c, X, pTop, X + Wd, pBot, 12, pr ? mapMix(fillC, acc, 0.15f) : fillC);
            { Path p; p.addRoundRect(X, pTop, X + Wd, pBot, 12, 12); c.drawPath(p, Paint::strokeP(mapAlpha(acc, night ? 0.75f : 0.55f), 1.4f, CAP_BUTT)); }
            ico3(c, X + 26, pTop + (pBot - pTop) * 0.42f, 7 /* IC_TANK */, 26, acc, 1.8f);
            float by = pTop + 38 + (a2.empty() ? 0 : 0);
            text(c, a1, X + amtX, by, AF, az, acc, AL_LEFT);
            if (!a2.empty()) { by += az + 2; text(c, a2, X + amtX, by, AF, az, acc, AL_LEFT); }
            float lz = fitSize(this, 15.5f, 9, Wd - amtX - 12, [&](float z) { return measure(c, litLine, FI, z); });
            text(c, litLine, X + amtX, by + 23, FI, lz, sub, AL_LEFT);
            chevron(X + Wd - 20, (pTop + pBot) / 2, acc);
            hl = X; ht = pTop; hr = X + Wd; hb = pBot;
        } else if (fam == FAM_MAXIM) {
            const uint32_t ink = ML.ink, sub = ML.sub, acc = night ? 0xFFFF5267 : 0xFFB00035, warm = night ? 0xFFFFB347 : 0xFFC2560E;
            const float ph = 130;
            { Shader g2 = night ? Shader::linear(0, Y, 0, Y + ph, {0xFF33101F, 0xFF230B18}) : Shader::linear(0, Y, 0, Y + ph, {0xFFFCEFF0, 0xFFF6E1E3});
              Paint q(0xFF000000); q.shader = &g2; c.drawRect(X, Y, X + Wd, Y + ph, q); }
            for (int i = 0; i < 6; i++) {                                    // statische Schraegstreifen oben rechts
                float x0 = X + 150 + 15.f * i; Path p; p.moveTo(x0 + 26, Y); p.lineTo(x0 + 34, Y); p.lineTo(x0 + 8, Y + 62); p.lineTo(x0, Y + 62); p.close();
                c.drawPath(p, Paint(mapAlpha(acc, night ? 0.10f : 0.07f)));
            }
            ln(c, X, Y + 1.5f, X + 56, Y + 1.5f, acc, 3, CAP_BUTT);
            text(c, live ? "GPS-TEMPO" : "GESAMTSTRECKE", X + 12, Y + 24, BI, 15, sub, AL_LEFT, 1);
            float vz = fitSize(this, 100, 48, 149, [&](float z) { return measure(c, mainV, BI, z) + z * 0.12f; });
            if (none) vz = 52;
            text(c, mainV, X + 8, Y + 112, BI, vz, none ? sub : ink, AL_LEFT);
            if (!mainU.empty()) text(c, mainU, X + Wd - 8, Y + 112, BI, 23, acc, AL_RIGHT);
            if (live) {
                const int N = 30; const float sx0 = X + 2, sw = (Wd - 4 - 29 * 1.6f) / N, y0 = Y + 136, y1 = Y + 148;
                int on = (int)std::lround(frac * N);
                for (int i = 0; i < N; i++) {
                    float x = sx0 + i * (sw + 1.6f);
                    Path p; p.moveTo(x + 3, y0); p.lineTo(x + sw + 3, y0); p.lineTo(x + sw, y1); p.lineTo(x, y1); p.close();
                    uint32_t col = i < on ? (i >= on - 2 ? warm : acc) : mapAlpha(ML.line, night ? 0.6f : 0.75f);
                    c.drawPath(p, Paint(col));
                }
                text(c, "0", X + 2, Y + 166, FB, 13, sub, AL_LEFT);
                text(c, "80", X + Wd / 2, Y + 166, FB, 13, sub, AL_CENTER);
                text(c, "160", X + Wd - 2, Y + 166, FB, 13, sub, AL_RIGHT);
            }
            for (size_t i = 0; i < rows.size(); i++) {
                float y = Y + rowY + rowH * i;
                ln(c, X, y, X + Wd, y, mapAlpha(ML.line, 0.7f), 1, CAP_BUTT);
                text(c, rows[i].k, X + 4, y + rowH / 2 + 6, FI, 15.5f, sub, AL_LEFT);
                float vw = Wd - 8 - measure(c, rows[i].k, FI, 15.5f) - 12;
                float z = fitSize(this, 23, 12, vw, [&](float q) { return measure(c, rows[i].v, BI, q) + q * 0.12f; });
                text(c, rows[i].v, X + Wd - 2, y + rowH / 2 + 8, BI, z, ink, AL_RIGHT);
            }
            Path pl; pl.moveTo(X + 16, pTop); pl.lineTo(X + Wd + 4, pTop); pl.lineTo(X + Wd - 12, pBot); pl.lineTo(X, pBot); pl.close();
            { Shader g2 = night ? Shader::linear(X, 0, X + Wd, 0, {0xFF5E1431, 0xFFC4153E}) : Shader::linear(X, 0, X + Wd, 0, {0xFFA0002F, 0xFFD81B45});
              Paint q(0xFF000000); q.shader = &g2; c.drawPath(pl, q); }
            Path edge; edge.moveTo(X + 16, pTop); edge.lineTo(X + 22, pTop); edge.lineTo(X + 6, pBot); edge.lineTo(X, pBot); edge.close();
            { Shader eg = Shader::linear(0, pTop, 0, pBot, {0xFFFFAA74, 0xFFDD0F43}); Paint ep(0xFF000000); ep.shader = &eg; c.drawPath(edge, ep); }
            if (pr) c.drawPath(pl, Paint(mapAlpha(0xFFFFFFFFu, 0.14f)));
            ico3(c, X + 38, pTop + 20, 7 /* IC_TANK */, 17, 0xFFFFFFF9, 1.6f);
            text(c, "SPRITKOSTEN", X + 54, pTop + 26, BI, 15, 0xFFFFFFF9, AL_LEFT, 1.2f);
            float by = pTop + 64;
            text(c, a1, X + amtX, by, BI, az, 0xFFFFFFF9, AL_LEFT);
            if (!a2.empty()) { by += az + 2; text(c, a2, X + amtX, by, BI, az, 0xFFFFFFF9, AL_LEFT); }
            float lz = fitSize(this, 15.5f, 9, Wd - amtX - 26, [&](float z) { return measure(c, litLine, FI, z); });
            text(c, litLine, X + amtX, by + 22, FI, lz, 0xFFFFD7DF, AL_LEFT);
            chevron(X + Wd - 30, (pTop + pBot) / 2 + 4, 0xFFFFFFF9);
            hl = X; ht = pTop; hr = X + Wd + 4; hb = pBot;
        } else {
            const uint32_t ink = night ? 0xFFFFFFFF : 0xFF161048, sub = ML.sub, dark = 0xFF120F3E;
            const uint32_t cyan = night ? 0xFF52F6FF : 0xFF154AB5;
            Path sh; const float k2 = 14;
            sh.moveTo(X + k2, Y); sh.lineTo(X + Wd - k2, Y); sh.lineTo(X + Wd, Y + k2); sh.lineTo(X + Wd, Y + Hd - k2); sh.lineTo(X + Wd - k2, Y + Hd);
            sh.lineTo(X + k2, Y + Hd); sh.lineTo(X, Y + Hd - k2); sh.lineTo(X, Y + k2); sh.close();
            { Shader bs = night ? Shader::linear(0, Y, 0, Y + Hd, {0xFF3C2FA3, 0xFF2A2080, 0xFF1D175C}) : Shader::linear(0, Y, 0, Y + Hd, {0xFFFFFFFF, 0xFFF1F3FF, 0xFFE2E6FF});
              Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp); }
            { Path beam; beam.moveTo(X + Wd - 110, Y); beam.lineTo(X + Wd - k2, Y); beam.lineTo(X + Wd, Y + k2); beam.lineTo(X + Wd, Y + 120); beam.lineTo(X + 150, Y + 210); beam.close();
              c.drawPath(beam, Paint(night ? mapAlpha(0xFFFFFFFFu, 0.06f) : mapAlpha(0xFF7B5CFFu, 0.07f))); }
            for (int r = 0; r < 4; r++) for (int q = 0; q < 6; q++) {           // statisches Halbtonmuster
                float s2 = 2.6f - 0.45f * r, x = X + Wd - 70 + q * 9.f, y = Y + 12 + r * 9.f;
                c.drawRect(x - s2 / 2, y - s2 / 2, x + s2 / 2, y + s2 / 2, Paint(mapAlpha(night ? 0xFFFFFFFFu : 0xFF5523B8u, 0.22f)));
            }
            c.drawPath(sh, Paint::strokeP(dark, 3, CAP_ROUND, JOIN_MITER));
            Path tab; tab.moveTo(X + 16, Y + 14); tab.lineTo(X + 182, Y + 14); tab.lineTo(X + 172, Y + 46); tab.lineTo(X + 6, Y + 46); tab.close();
            c.drawPath(tab, Paint(night ? 0xFF15103F : 0xFF5523B8));
            ico3(c, X + 28, Y + 30, 11 /* IC_BOLT */, 17, 0xFFFFD43A, 1);
            text(c, live ? "GPS-TEMPO" : "GESAMTSTRECKE", X + 44, Y + 37, BI, 17, 0xFFFFFFFF, AL_LEFT, 0.6f);
            // grosser goldener Blitz rechts (statisch), zwei kleine Lichtkanten als Akzent
            {
                static Path bolt; static bool init = false;
                if (!init) { parseSvg("M11 1L3 14h7l-2 9L22 9h-8l3-8Z", bolt); init = true; }
                const float bs = 4.5f;
                c.save(); c.translate(X + Wd - 56 - 12.5f * bs, Y + 92 - 12 * bs); c.scale(bs, bs);
                Shader gs = Shader::linear(0, 1, 0, 23, {0xFFFFF3A6, 0xFFFFC52A, 0xFFFF9A06}); Paint gp(0xFF000000); gp.shader = &gs;
                c.drawPath(bolt, Paint::strokeP(dark, 5 / bs, CAP_ROUND, JOIN_ROUND));
                c.drawPath(bolt, gp);
                c.restore();
            }
            float vz = fitSize(this, 98, 48, 132, [&](float z) { return measure(c, mainV, BI, z) + z * 0.12f; });
            if (none) { vz = 50; text(c, mainV, X + 22, Y + 132, BI, vz, mapAlpha(ink, 0.6f), AL_LEFT); }
            else textOutline(c, mainV, X + 22, Y + 132, BI, vz, 0xFFFFFFFF, dark, 3.5f, AL_LEFT, 0);   // weisse Zahl, dunkle 7-RP-Kontur
            if (!mainU.empty()) text(c, mainU, X + 22 + measure(c, mainV, BI, vz) + vz * 0.12f + 6, Y + 132, BI, 20, cyan, AL_LEFT);
            for (size_t i = 0; i < rows.size(); i++) {
                float y = Y + rowY + rowH * i;
                ln(c, X + 18, y, X + Wd - 16, y, mapAlpha(ML.line, 0.55f), 1, CAP_BUTT);
                rowIcon(rows[i].icon, X + 30, y + rowH / 2, 18, sub);
                text(c, rows[i].k, X + 50, y + rowH / 2 + 5.5f, FI, 15.5f, sub, AL_LEFT);
                float vw = Wd - 66 - measure(c, rows[i].k, FI, 15.5f) - 12;
                float z = fitSize(this, 22, 12, vw, [&](float q) { return measure(c, rows[i].v, BI, q) + q * 0.12f; });
                text(c, rows[i].v, X + Wd - 16, y + rowH / 2 + 7.5f, BI, z, ink, AL_RIGHT);
            }
            Path cf; const float pt = pTop, pb = Y + 398 + 0 * ext;
            cf.moveTo(X + 8 + 14, pt); cf.lineTo(X + Wd - 8, pt); cf.lineTo(X + Wd - 8 - 14, pb); cf.lineTo(X + 8, pb); cf.close();
            c.save(); c.translate(0, 4); c.drawPath(cf, Paint(dark)); c.restore();
            { Shader cs = Shader::linear(0, pt, 0, pb, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06}); Paint cp(0xFF000000); cp.shader = &cs; c.drawPath(cf, cp); }
            c.drawPath(cf, Paint::strokeP(dark, 3, CAP_ROUND, JOIN_ROUND));
            if (pr) c.drawPath(cf, Paint(mapAlpha(0xFFFFFFFFu, 0.2f)));
            ico3(c, X + 42, (pt + pb) / 2, 7 /* IC_TANK */, 26, dark, 1.9f);
            float by = pt + 32;
            text(c, a1, X + amtX, by, BI, az, dark, AL_LEFT);
            if (!a2.empty()) { by += az + 1; text(c, a2, X + amtX, by, BI, az, dark, AL_LEFT); }
            float lz = fitSize(this, 14, 9, Wd - amtX - 34, [&](float z) { return measure(c, litLine, FB, z); });
            text(c, litLine, X + amtX, by + 22, FB, lz, dark, AL_LEFT);
            chevron(X + Wd - 36, (pt + pb) / 2, dark);
            hl = X + 8; ht = pt; hr = X + Wd - 8; hb = pb + 4;
        }
    };
    // Akzent zuoberst (liegt in keinem Theme ueber anderem Inhalt; dieselben Pixel wie vorher an seiner Stelle)
    auto accentDraw = [&](Canvas& c) {
        if (!accent) return;
        if (fam == FAM_APEX) {                                           // 28°-Lichtbogen oben an der Skala
            const float cx = X + Wd / 2, cy = Y + 111, R = 101;
            float a = (float)std::sin(M_PI * au);
            Path la; la.arcTo(cx - R, cy - R, cx + R, cy + R, 256, 28, true);
            c.drawPath(la, Paint::strokeP(mapAlpha(night ? 0xFFF2FFE0u : ML.ac, 0.6f * a), 9, CAP_ROUND, JOIN_ROUND));
        } else if (fam == FAM_MAXIM) {                                   // schmaler diagonaler Reflex, hoechstens 24 % Weiss
            const float ph = 130;
            float a = (float)std::sin(M_PI * au), x0 = X - 40 + (Wd + 80) * au;
            c.save(); c.clipRect(X, Y, X + Wd, Y + ph);
            Path p; p.moveTo(x0 + 30, Y); p.lineTo(x0 + 52, Y); p.lineTo(x0 + 22, Y + ph); p.lineTo(x0, Y + ph); p.close();
            c.drawPath(p, Paint(mapAlpha(0xFFFFFFFFu, 0.24f * a)));
            c.restore();
        } else {                                                         // zwei Lichtkanten am Blitz
            const float bs = 4.5f;
            c.save(); c.translate(X + Wd - 56 - 12.5f * bs, Y + 92 - 12 * bs); c.scale(bs, bs);
            float a = 1 - au * au * (3 - 2 * au);
            c.drawLine(10.2f, 3, 5, 11.6f, Paint::strokeP(mapAlpha(0xFFFFFFFFu, 0.9f * a), 0.9f, CAP_ROUND));
            c.drawLine(9.6f, 15.6f, 8.7f, 20, Paint::strokeP(mapAlpha(0xFFFFFFFFu, 0.9f * a), 0.9f, CAP_ROUND));
            c.restore();
        }
    };
    const bool pr = pressed == (int)hits.size();
    // Leistung: Instrument, Zeilen und Preisfeld aendern sich hoechstens je GPS-Fix/Sekunde, die Karte laeuft mit 20 Bildern/s.
    // Wie der Fahrtenbuch-Hintergrund als Ebene (MapSprites): nur bei geaenderten Werten neu gezeichnet, sonst ein Rechteck.
    // Ausschnitt mit Rand fuer Nitro-Schatten und Maxim-Plattenkante; ohne Ebene direkt (gleiches Bild).
    std::string key;
    key.reserve(200);
    char nb[96];
    snprintf(nb, sizeof nb, "%d|%d|%d|%d|%d|%d|", (int)fam, night ? 1 : 0, live ? 1 : 0, ik, pr ? 1 : 0, (int)F.gen);
    key += nb;
    for (const std::string* q : {&mainV, &mainU, &amount, &litLine}) { key += *q; key += '\x1f'; }
    for (const Row& r : rows) { key += r.k; key += '\x1e'; key += r.v; key += '\x1f'; }
    MapSprites& SP = tmap.dataSp;
    float* H4 = SP.hit;
    SP.begin(tripLayerOk && fx.pageShift() <= 0);
    int pi = SP.add(cv, X - 8, Y - 8, X + Wd + 12, Y + Hd + 12, key, [&, pr, H4](Canvas& c) { draw(c, pr, H4[0], H4[1], H4[2], H4[3]); });
    SP.ready(g);
    SP.draw(cv, pi);
    accentDraw(cv);
    hitD(H4[0], H4[1], H4[2], H4[3], [this] { tripTab = 4; });
}

void Painter::tripOverview(Canvas& c) {
    // Raster in Displaypixeln (Abschnitt 3): Kartenblock, Legende unten im Block, Daten rechts, Kostenfeld
    struct Lay { float x, y, w, h, leg, bw, dur; };
    // 2.21 (Astra §2): Hoehe einschliesslich Legende 54; Kartenbreite gross 980 / 866 / 980
    static const Lay LAY[3] = {{22, 70, 664, 414, 54, 980, 220}, {18, 70, 608, 484, 54, 866, 180}, {22, 70, 660, 414, 54, 980, 200}};
    const Lay& L = LAY[fam];
    bool live = tripIsLive();
    // Groessenwechsel: Apex 220 ms weich auslaufend, Maxim 180 ms geradlinig abbremsend, Nitro 200 ms
    float u = prefs.flowCalm || tmap.bigT0 == 0 ? 1.f : std::min(1.f, (nowU - tmap.bigT0) / L.dur);
    float e = fam == FAM_MAXIM ? 1 - (1 - u) * (1 - u) : 1 - (1 - u) * (1 - u) * (1 - u);
    float w0 = tripBig ? L.w : L.bw, w1 = tripBig ? L.bw : L.w;
    float w = w0 + (w1 - w0) * e;
    float leg = L.leg;
    bool anim = u < 1;
    c.save();
    c.scale(D, D);
    if (!tripBig && u >= 1) tripData(c, live);
    anim |= tripMap(c, MapBox{L.x, L.y, w, L.h, leg, tripBig});
    c.restore();
    // Groessenwechsel und kurze Gesten mit 30 Bilder/s (wie alle Kosmetik der App), Mitfahren der Karte 20 Bilder/s
    // (Nordkarte: hoechstens ~1 px Verschiebung je Bild), Stillstand/Archiv ohne Dauertakt
    if (anim) tripNext = std::min<int64_t>(tripNext, prefs.flowCalm ? 1000 : (u < 1 || tmap.fast) ? 33 : 50);
    else if (live) {
        const TripGeo* G = tmap.geo.get();
        if (G && G->fixAt > 0) { int64_t age = nowU - G->fixAt; if (age < 2000) tripNext = std::min<int64_t>(tripNext, 2000 - age + 5); }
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
    // v2.19 (9.4): Quellenfuss je Familie – volle Breite, Inter 14–15 px, Zeilenabstand 18–20 px, nie abgeschnitten.
    // Passt der Rechenweg nicht mehr, steht er als ganze Zeile in der Preisquelle.
    float fl, fr, ft, fbm;
    if (fam == FAM_MAXIM) { fl = 32 * D; fr = 864 * D; ft = 426 * D; fbm = 556 * D; }
    else if (fam == FAM_NITRO) { fl = 32 * D; fr = 992 * D; ft = 386 * D; fbm = 466 * D; }
    else { fl = 48; fr = 1240; ft = 470; fbm = 598; }
    const float fz = 14.5f * D, lh = 19 * D;
    auto measureF = [&](const std::string& s) { return measure(c, s, FI, fz); };
    std::vector<std::string> foot; bool wayMoved = false; std::string way;
    {
        auto build = [&](bool withWay) {
            std::vector<std::string> o;
            for (const auto& s : trip.FS) {
                if (!withWay && s.rfind("Rechenweg:", 0) == 0) continue;
                for (auto& l : wrapText(s, fr - fl, measureF)) o.push_back(l);
            }
            return o;
        };
        foot = build(true);
        int maxLines = (int)((fbm - ft) / lh);
        if ((int)foot.size() > maxLines) {
            for (const auto& s : trip.FS) if (s.rfind("Rechenweg:", 0) == 0) { way = s.substr(10); while (!way.empty() && way[0] == ' ') way.erase(0, 1); }
            if (!way.empty()) { foot = build(false); wayMoved = true; }
        }
        if ((int)foot.size() > maxLines) ft = fbm - lh * foot.size();         // Fuss nach oben erweitern, nie kuerzen
    }
    if (tripSheet) {   // Verbrauchsquelle / Preisquelle: feste Kopfzeile, dynamische Zeilenhoehen, vertikal scrollbar
        std::vector<TripKV> L = tripSheet == 1 ? trip.FQ : trip.FP;
        if (tripSheet == 2 && wayMoved) L.push_back({"Rechenweg", way});
        float l = 60, tp = 110, r = 80 + B - 20, b = 590;
        rrect(c, l, tp, r, b, 18, A(p.panel, 0.97f));
        hit(l, tp, r, b, [] {});                                            // Blatt schluckt Tipps (schliesst nie durch Scrollen)
        bool pr = pressed == (int)hits.size();
        if (pr) rrect(c, l + 6, tp + 6, l + 330, tp + 76, 12, t.pressed);
        ln(c, l + 48, tp + 41, l + 34, tp + 27, p.ink, 3); ln(c, l + 34, tp + 27, l + 48, tp + 13, p.ink, 3);
        text(c, tripSheet == 1 ? "Verbrauchsquelle" : "Preisquelle", l + 66, tp + 50, FB, 28, p.ink, AL_LEFT);
        hit(l + 6, tp + 6, l + 330, tp + 76, [this] { tripSheet = 0; tripSheetScroll = 0; });
        ln(c, l + 20, tp + 80, r - 20, tp + 80, t.divider, 1.2f, CAP_BUTT);
        const float kx = l + 30, kw = 300, vx = l + 350, vw = r - 30 - vx, rz = 20, rl = 26;
        std::vector<std::vector<std::string>> kl, vl; std::vector<float> rh; float totalH = 0;
        for (const auto& e : L) {
            kl.push_back(wrapText(e.k, kw, [&](const std::string& s) { return measure(c, s, FI, rz); }));
            vl.push_back(wrapText(e.v, vw, [&](const std::string& s) { return measure(c, s, FB, rz); }));
            float h = std::max(kl.back().size(), vl.back().size()) * rl + 22;
            rh.push_back(h); totalH += h;
        }
        float top = tp + 88, bottom = b - 14;
        tripSheetMax = std::max(0.f, totalH - (bottom - top));
        tripSheetScroll = std::max(0.f, std::min(tripSheetMax, tripSheetScroll));
        c.save(); c.clipRect(l, top, r, bottom);
        float y = top - tripSheetScroll;
        for (size_t i = 0; i < L.size(); i++) {
            float h = rh[i];
            if (y + h >= top && y <= bottom) {
                bool key = tripSheet == 2 && L[i].k == "Tankerk\xC3\xB6nig-Schl\xC3\xBC" "ssel";   // v2.17: Tippen = Import von USB
                if (key && pressed == (int)hits.size()) rrect(c, l + 16, y + 2, r - 16, y + h - 2, 8, t.pressed);
                for (size_t q = 0; q < kl[i].size(); q++) text(c, kl[i][q], kx, y + 30 + rl * q, FI, rz, p.sub, AL_LEFT);
                for (size_t q = 0; q < vl[i].size(); q++) text(c, vl[i][q], vx, y + 30 + rl * q, FB, rz, key ? acc : p.ink, AL_LEFT);
                if (key) hit(l + 16, std::max(top, y), r - 16, std::min(bottom, y + h), [this] { if (sink) sink(CMD_SPRIT_KEY, 0, ""); });
            }
            y += h;
            if (i + 1 < L.size() && y > top && y < bottom) ln(c, l + 24, y, r - 24, y, A(p.edge, 0.5f), 1, CAP_BUTT);
        }
        c.restore();
        if (tripSheetMax > 0) {                                             // Scrollanzeige
            float th = (bottom - top) * (bottom - top) / (totalH + 1), ty = top + (bottom - top - th) * (tripSheetScroll / tripSheetMax);
            rrect(c, r - 10, ty, r - 5, ty + th, 2.5f, A(p.sub, 0.6f));
        }
        return;
    }
    std::string amount = trip.fbAmount.empty() ? DASH : trip.fbAmount;
    float lx = fam == FAM_MAXIM ? 40 * D : 60.f, rx = fam == FAM_MAXIM ? 480 * D : 640.f, rw = 80 + B - rx;
    if (fam == FAM_NITRO) {
        // Stern und Verbrauchsquelle oberhalb des Fusses (Abschnitt 9.4)
        float lim = ft - 12;
        Path star = svgP("M40 120L240 160L300 90L400 160L570 120L520 260L640 290L520 350L590 470L400 440L370 555L250 450L95 500L150 380L10 330L140 260Z");
        c.save(); c.translate(0, 90); c.scale(1, (lim - 90) / (555 - 90)); c.translate(0, -90);
        Shader vs = Shader::linear(0, 90, 0, 560, {0xFF995CFF, 0xFF5A2BD9, 0xFF2F218D});
        Paint vp(0xFF000000); vp.shader = &vs; c.drawPath(star, vp); c.drawPath(star, Paint::strokeP(p.key, 8, CAP_ROUND, JOIN_ROUND));
        c.restore();
        Path band; band.moveTo(110, 186); band.lineTo(530, 160); band.lineTo(512, 222); band.lineTo(100, 246); band.close();
        Shader gs = Shader::linear(0, 160, 0, 246, {0xFFFFF9C5, 0xFFFFC52A, 0xFFFF7A06});
        Paint gp(0xFF000000); gp.shader = &gs; c.drawPath(band, gp); c.drawPath(band, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        c.save(); c.translate(316, 214); c.rotate(-3.6f); text(c, "SPRITKOSTEN", 0, 0, BI, 36, p.key, AL_CENTER, 1.5f); c.restore();
        float tw = measure(c, amount, BI, 90);
        float sc = tw > 470 ? 470 / tw : 1.f;
        c.save(); c.translate(316, 326); c.scale(sc, sc);
        textOutline(c, amount, 0, 0, BI, 90, 0xFFFFFFFF, p.key, 6.5f, AL_CENTER, -2);
        c.restore();
        text(c, cut(c, trip.fbQuality, 420, BI, 22), 316, 364, BI, 22, 0xFFFFFFFF, AL_CENTER);
    } else if (fam == FAM_MAXIM) {
        // 9.2: durchlaufende Linie entfernt; 6 px schraeger roter Akzent links (x 12–24, y 112–246), Text ab x 40,
        // Betrag hoechstens 398 px sichtbar, 12 px Abstand zu jeder Dekoration, bis 36 px einpassen, dann zweizeilig
        uint32_t ink = light ? 0xFF430E26 : 0xFFFFFFFF;
        Path accent; accent.moveTo(18 * D, 112 * D); accent.lineTo(24 * D, 112 * D); accent.lineTo(18 * D, 246 * D); accent.lineTo(12 * D, 246 * D); accent.close();
        c.drawPath(accent, Paint(0xFFF44064));
        text(c, "SPRITKOSTEN", lx, 170, BI, 24, light ? p.sub : 0xFFEBCEDC, AL_LEFT, 1.6f);
        const float maxW = std::min(398 * D, rx - 12 * D - lx);
        auto wid = [&](const std::string& s, float z) { return measure(c, s, BI, z, -2) + z * 0.14f; };
        float z = fitSize(this, 100 * D, 36 * D, maxW, [&](float q) { return wid(amount, q); });
        if (wid(amount, z) <= maxW) text(c, amount, lx, 296, BI, z, ink, AL_LEFT, -2);
        else {
            size_t dsh = amount.find("\xE2\x80\x93");
            std::string a1 = dsh == std::string::npos ? amount : amount.substr(0, dsh + 3), a2 = dsh == std::string::npos ? "" : amount.substr(dsh + 3);
            float z2 = fitSize(this, 60 * D, 28 * D, maxW, [&](float q) { return std::max(wid(a1, q), wid(a2, q)); });
            text(c, a1, lx, 296 - z2 * 0.95f, BI, z2, ink, AL_LEFT, -2);
            text(c, a2, lx, 296, BI, z2, ink, AL_LEFT, -2);
        }
        auto ql = wrapText(trip.fbQuality, rx - 12 * D - lx, [&](const std::string& s) { return measure(c, s, FI, 22); });
        for (size_t i = 0; i < ql.size() && i < 2; i++) text(c, ql[i], lx, 340 + 26.f * i, FI, 22, light ? p.sub : 0xFFEBCEDC, AL_LEFT);
    } else {
        text(c, "SPRITKOSTEN", lx, 160, FB, 16, acc, AL_LEFT, 1.9f);
        float tw = measure(c, amount, FB, 82), sc = tw > 500 ? 500 / tw : 1.f;
        c.save(); c.translate(lx - 4, 252); c.scale(sc, sc); text(c, amount, 0, 0, FB, 82, p.ink, AL_LEFT, -2); c.restore();
        text(c, cut(c, trip.fbQuality, 500, FI, 22), lx, 292, FI, 22, p.sub, AL_LEFT);
        ln(c, 600, 126, 600, ft - 14, t.divider, 1.4f, CAP_BUTT);
    }
    // v2.16 Verbrauchsquelle (automatisch aus den Motordaten, am Tank abgeglichen) – keine Eingabe; Tippen -> Details
    {
        float y = fam == FAM_NITRO ? std::min(420.f, ft - 74) : fam == FAM_MAXIM ? 430.f : 400.f, x = lx + (fam == FAM_NITRO ? 60.f : 0.f);
        std::string v = trip.fm.empty() ? std::string(DASH) : trip.fm;
        if (fam == FAM_NITRO) {   // eigene Platte, damit die Schrift nicht halb auf dem Stern steht
            Path pl; float x0 = x - 18, y0 = y - 34, x1 = x + 450, y1 = y + 58;
            pl.moveTo(x0 + 12, y0); pl.lineTo(x1, y0); pl.lineTo(x1 - 12, y1); pl.lineTo(x0, y1); pl.close();
            c.drawPath(pl, Paint(0xFF231A6E)); c.drawPath(pl, Paint::strokeP(p.key, 4, CAP_ROUND, JOIN_ROUND));
        }
        bool pr = pressed == (int)hits.size();
        if (pr) rrect(c, x - 12, y - 30, x + 440, y + 52, 10, t.pressed);
        text(c, "Verbrauchsquelle", x, y, FI, 20, fam == FAM_NITRO ? 0xFFFFFFFF : p.sub, AL_LEFT);
        text(c, cut(c, v, 430, FB, 22), x, y + 34, FB, 22, fam == FAM_NITRO ? 0xFFFFFFFF : p.ink, AL_LEFT);
        hit(x - 12, y - 30, x + 440, y + 52, [this] { tripSheet = 1; tripSheetScroll = 0; });
    }
    // rechte Seite: F-Zeilen (Tippen auf Verbrauch -> Verbrauchsquelle, auf Preis -> Preisquelle); Abstand >= 48 px, ueber dem Fuss
    float ry = 190, step = 75;
    if (fam == FAM_NITRO) {
        Path sh; float x = 640, y = 110, w = 610, h = std::max(300.f, ft - 12 - 110);
        sh.moveTo(x + 24, y); sh.lineTo(x + w - 10, y); sh.lineTo(x + w, y + 13); sh.lineTo(x + w - 24, y + h - 10); sh.lineTo(x + w - 37, y + h); sh.lineTo(x + 12, y + h); sh.lineTo(x, y + h - 14); sh.close();
        c.save(); c.translate(0, 7); c.drawPath(sh, Paint(p.key)); c.restore();
        Shader bs = light ? Shader::linear(0, y, 0, y + h, {0xFFFFFFFF, 0xFFF0F6FF, 0xFFCDDFFF}) : Shader::linear(0, y, 0, y + h, {0xFF5045B6, 0xFF292575, 0xFF1A1952});
        Paint bp(0xFF000000); bp.shader = &bs; c.drawPath(sh, bp); c.drawPath(sh, Paint::strokeP(p.key, 6, CAP_ROUND, JOIN_ROUND));
        rx = 698; rw = 1180 - rx; ry = 180; step = std::min(70.f, (h - 90) / 4);
    } else if (fam == FAM_MAXIM) { rw = 80 + B - rx - 10; step = 75; }
    const Face& VF = fam == FAM_APEX ? FB : BI;
    int shown = 0;
    for (const auto& f : trip.F) {
        if (shown >= 4) break;
        float y = ry + step * shown;
        if (y + 30 > ft - 8) break;
        bool pr = pressed == (int)hits.size();
        if (pr) rrect(c, rx - 10, y - 46, rx + rw + 10, y + 20, 10, t.pressed);
        text(c, cut(c, f.k, rw * 0.45f, FI, 22), rx, y, FI, 22, p.sub, AL_LEFT);
        float vs = fam == FAM_APEX ? 28.f : 34.f;
        std::string v = f.v;
        float maxW = rw * 0.62f, w2 = measure(c, v, VF, vs);
        if (w2 > maxW) vs *= maxW / w2;                                  // Preis/Einheit nie abschneiden: einpassen
        text(c, v, rx + rw, y, VF, vs, f.accent ? (fam == FAM_NITRO && !light ? p.a : acc) : p.ink, AL_RIGHT);
        ln(c, rx, y + 22, rx + rw, y + 22, A(p.edge, 0.7f), 1.2f, CAP_BUTT);
        int sheet = f.k == "Verbrauch" ? 1 : f.accent ? 2 : 0;
        if (sheet) hit(rx - 10, y - 46, rx + rw + 10, y + 24, [this, sheet] { tripSheet = sheet; tripSheetScroll = 0; });
        else hit(rx - 10, y - 46, rx + rw + 10, y + 24, [] {});
        shown++;
    }
    // Quellenfuss
    if (fam == FAM_NITRO) {
        Path pl; pl.moveTo(fl - 8, ft - 6); pl.lineTo(fr + 8, ft - 6); pl.lineTo(fr + 8, fbm + 6); pl.lineTo(fl - 8, fbm + 6); pl.close();
        c.drawPath(pl, Paint(light ? A(0xFFFFFFFF, 0.92f) : A(0xFF0A0C35, 0.88f)));
    }
    uint32_t fc = fam == FAM_NITRO ? (light ? 0xFF35497B : 0xFFD8DEFF) : fam == FAM_MAXIM && !light ? 0xFFEBCEDC : p.sub;
    for (size_t i = 0; i < foot.size(); i++) text(c, foot[i], fl, ft + lh * (i + 1) - 5 * D, FI, fz, fc, AL_LEFT);
}

}  // namespace k706
