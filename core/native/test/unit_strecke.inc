// 2.21 Streckenkarte v2 (Astra 30.12.2026): Pflichtkorrektur der Kantenfarbe, Legende, fehlendes Tempo, echte Luecke,
// Trefferflaechen, Kartennachweis, Richtungswinkel und Akzent. Nur fiktives Bezugssystem (Ursprung 1°/1°) und relative Meter.

namespace strecketest {
// Liegt (px, py) in einem der Dreiecke (x,y-Paare)?
static bool covered(const std::vector<float>& xy, float px, float py) {
    for (size_t i = 0; i + 5 < xy.size(); i += 6) {
        float ax = xy[i], ay = xy[i + 1], bx = xy[i + 2], by = xy[i + 3], cx = xy[i + 4], cy = xy[i + 5];
        float d1 = (px - bx) * (ay - by) - (ax - bx) * (py - by), d2 = (px - cx) * (by - cy) - (bx - cx) * (py - cy), d3 = (px - ax) * (cy - ay) - (cx - ax) * (py - ay);
        bool neg = d1 < 0 || d2 < 0 || d3 < 0, pos = d1 > 0 || d2 > 0 || d3 > 0;
        if (!(neg && pos)) return true;
    }
    return false;
}
static bool hasRgb(const std::vector<uint32_t>& c, uint32_t rgb) { for (uint32_t v : c) if ((v & 0x00FFFFFFu) == (rgb & 0x00FFFFFFu) && (v >> 24) > 0) return true; return false; }
}  // namespace strecketest

static void streckeTests(const std::string& tmp) {
    using namespace maptest;
    using namespace strecketest;
    const LocalPlane P = plane();
    // ---------------------------------------------------------------- Farben (K706-Stile.json) und Pflichtkorrektur 25/40/25
    {
        const uint32_t D[5] = {0xFF52DBFF, 0xFF98F745, 0xFFFFCF4C, 0xFFFF7166, 0xFFB6BDCB}, L[5] = {0xFF006CA6, 0xFF057537, 0xFFA05A00, 0xFFC51B3B, 0xFF606573};
        bool ok = true;
        for (int i = 0; i < 5; i++) ok = ok && geoSpeedColor(i, true) == D[i] && geoSpeedColor(i, false) == L[i];
        check(ok, "Strecke v2: Tempofarben Dunkel/Hell nach Astra (alle Themes gleich)");
        std::vector<GeoPt> pts = {{0, 0, 25, -1, 0}, {50, 0, 40, -1, 1000}, {100, 0, 25, -1, 2000}};
        std::vector<int> keep, cls;
        geoSimplify(pts, 0, 3, 1.f, keep);
        geoKeptClasses(pts, keep, cls);
        check(keep.size() == 2 && cls.size() == 1 && cls[0] == 1,
              "Strecke v2: 25/40/25 kollinear -> eine Kante, Klasse der ersten Originalkante (gruen 30–59, nie blau)");
        // Uebersprungene Kanten mit anderer Klasse (kuenstlich verkuerzt): Teilung an der Wechselstelle
        std::vector<GeoPt> q = {{0, 0, 25, -1, 0}, {50, 0, 40, -1, 1000}, {100, 0, 90, -1, 2000}, {150, 0, 90, -1, 3000}};
        std::vector<int> k2 = {0, 3}, c2;
        geoKeptClasses(q, k2, c2);
        check(k2 == std::vector<int>({0, 1, 3}) && c2 == std::vector<int>({1, 2}), "Strecke v2: Pruefung der uebersprungenen Kanten teilt am Klassenwechsel");
        std::vector<GeoPt> nn = {{0, 0, NAN, -1, 0}, {50, 0, 40, -1, 1000}, {100, 0, -1, -1, 2000}};
        check(geoEdgeClass(nn, 0) == 4 && geoEdgeClass(nn, 1) == 4, "Strecke v2: fehlendes oder negatives Tempo -> Kante ohne Wert");
    }
    // ---------------------------------------------------------------- aktive Legendenzelle (ganzzahliges GPS-Tempo)
    {
        const float v[] = {0, 29, 29.4f, 29.6f, 30, 59, 60, 99, 100, 187};
        const int want[] = {0, 0, 0, 1, 1, 1, 2, 2, 3, 3};
        bool ok = true; std::string bad;
        for (int i = 0; i < 10; i++) if (geoLegendActive(v[i]) != want[i]) { ok = false; bad += " " + std::to_string(v[i]); }
        check(ok, "Strecke v2: aktive Legendenzelle bei 0/29/30/59/60/99/100/187 km/h" + bad);
        check(geoLegendActive(NAN) == -1 && geoLegendActive(-3) == -1 && geoLegendActive(INFINITY) == -1, "Strecke v2: ohne gueltiges Tempo keine aktive Zahlenzelle");
    }
    if (!flowGl()) { check(false, "Strecke v2: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "Strecke v2: Gfx init"); return; }
    Fonts F; F.loadSystem("/usr/share/fonts/truetype/dejavu");             // Breitenpruefungen mit echter Schrift, falls vorhanden
    TexRef tex = g.makeTarget(1280, 720, 0);
    MapService::get().setIndex("", 0, "");
    TripLive& TL = TripLive::get();
    auto frame = [&](Painter& p) { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); };
    auto openArchive = [&](Painter& p, const std::string& id, const std::vector<GeoIn>& in, double km) {
        p.openTrip(id);
        p.host.tripDetail = {"D\t" + std::to_string(p.tripReq) + "\t" + id + "\tok", "H\t28.12.2026 / 16:12 \xE2\x80\x93 16:31", "S\tGPS-Spur\t0\t", "O\tDauer\t9 min"};
        p.host.tripDetailRev++;
        p.tripTab = 0; p.tripBig = false;
        frame(p);
        p.tripGeoIn(tripGeoMake(p.tripReq, id, 0, in.empty() ? 1000 : in.back().ms + 1000, km, in));
        frame(p);
    };
    // ---------------------------------------------------------------- Leistung: bildfeste Stuecke aus einer Ebene (MapSprites)
    {
        const int SW = 320, SH = 240, ms = std::min(4, g.maxSamples);
        int paints = 0;
        auto piece = [&](Canvas& q) {
            paints++;
            q.drawCircle(50, 50, 29, Paint(0xE6F4F6F8));                   // halbtransparente Platte, Ring, Striche, Text
            q.drawCircle(50, 50, 29, Paint::strokeP(0xE68899AA, 1.2f, CAP_BUTT));
            for (int i = 0; i < 8; i++) { float an = (float)(i * M_PI / 4); q.drawLine(50 + std::cos(an) * 22, 50 + std::sin(an) * 22, 50 + std::cos(an) * 27, 50 + std::sin(an) * 27, Paint::strokeP(0x80303A44, 1.1f, CAP_BUTT)); }
            TextStyle ts; ts.face = &F.face[F_INTER_B]; ts.size = 13; ts.align = AL_CENTER;
            q.drawText("N", 50, 39, ts, 0xFF101418);
        };
        auto scene = [&](Texture* t, MapSprites& S, bool on, float rot) {
            Canvas c(g, SW, SH, t);
            c.begin(); c.clear(0xFF1E2A33);
            c.translate(27.5f, 17.5f); c.scale(1.25f, 1.25f);              // Kartenrand 27,5 px: halbe Pixel wie im Fahrtenbuch
            for (int i = 0; i < 12; i++) c.drawLine(-20, i * 13.f, 260, i * 13.f + 40, Paint::strokeP(0xFF5A6B78, 2.2f, CAP_BUTT));   // unruhiger Grund
            if (rot != 0) c.rotate(rot);
            S.begin(on);
            int i = S.add(c, 16, 16, 84, 84, "nord", piece);
            S.ready(g); S.draw(c, i);
            c.end();
        };
        TexRef A = g.makeTarget(SW, SH, ms), Bt = g.makeTarget(SW, SH, ms);
        MapSprites S1, S2;
        scene(A.get(), S1, true, 0);
        scene(Bt.get(), S2, false, 0);
        std::vector<uint8_t> a = readTarget(A.get()), b = readTarget(Bt.get());
        int mx = 0, big = 0;
        for (size_t i = 0; i < a.size(); i++) { int d = std::abs((int)a[i] - (int)b[i]); mx = std::max(mx, d); if (d > 8) big++; }
        check(S1.ok && !S1.P[0].direct && S2.P[0].direct, "Strecke v2: bildfestes Stueck aus der Ebene (an) bzw. direkt (aus)");
        // Abweichung nur an Kantenpixeln ueber unruhigem Grund (MSAA je Abtastpunkt direkt vs. aufgeloeste Ebene): hoechstens
        // 1 % der Stueckflaeche ueber 8 Stufen, keine ueber 32 (falsche Lage oder Farbe ergaebe Hunderte Pixel und volle Ausschlaege)
        const int area = (int)(68 * 1.25f * 68 * 1.25f);
        check(big * 100 <= area && mx <= 32, "Strecke v2: Ebene = direkt gezeichnet (Halbpixel-Lage; >8 Stufen: " + std::to_string(big) + " von " + std::to_string(area) + ", max " + std::to_string(mx) + ")");
        const Texture* t0 = S1.tex.get(); uint32_t gen0 = t0 ? t0->gen : 0;
        int p0 = paints;
        scene(A.get(), S1, true, 0);
        check(paints == p0 && S1.tex.get() == t0 && t0 && t0->gen == gen0, "Strecke v2: gleicher Schluessel -> Ebene nicht neu gezeichnet");
        scene(A.get(), S1, true, 12);
        check(S1.P[0].direct && paints == p0 + 1, "Strecke v2: gedrehte Matrix -> direkt (keine schiefe Ebene)");
        // Kontextverlust: abgelaufener Atlas-Verweis -> alte GL-Namen vergessen (nicht im neuen Kontext loeschen), neu anlegen
        GLuint oldId = S1.tex ? S1.tex->id : 0;
        { auto dead = std::make_shared<Texture>(); S1.ctx = dead; }
        scene(A.get(), S1, true, 0);
        check(oldId && glIsTexture(oldId) && S1.tex && S1.tex->id != oldId && S1.ok, "Strecke v2: Kontextverlust – alter Ebenenname bleibt unangetastet, Ebene neu");
        if (oldId) glDeleteTextures(1, &oldId);
        S1.drop(); S2.drop();
    }
    for (int night = 0; night < 2; night++) {
        Painter p(g, F);
        p.interactive = true;
        p.prefs.theme = night ? 2 : 1; p.prefs.flow = FLOW_OFF; p.prefs.family = FAM_MAXIM;   // Vektor: Kartenfeld 664 breit
        const std::string nm = night ? " (dunkel)" : " (hell)";
        // ------------------------------------------------------------ Spur 25/40/25 im Zeichenpuffer: gruen, kein blau
        {
            std::vector<GeoIn> in = {at(P, 0, 0, 0, 25), at(P, 1000, 10, 0, 40), at(P, 2000, 20, 0, 25)};
            openArchive(p, "S1", in, 0.02);
            bool green = hasRgb(p.tmap.trC, geoSpeedColor(1, night)), blue = hasRgb(p.tmap.trC, geoSpeedColor(0, night));
            check(!p.tmap.trC.empty() && green && !blue, "Strecke v2: Zeichenpuffer 25/40/25 nur gruen, nie blau" + nm);
        }
        // ------------------------------------------------------------ ohne Tempo: neutrale Kurzstriche, keine Tempofarbe
        {
            std::vector<GeoIn> in;
            for (int i = 0; i < 40; i++) in.push_back(at(P, i * 1000, i * 14.0, i * 2.0, NAN));
            openArchive(p, "S2", in, 0.7);
            bool any = false;
            for (int b = 0; b < 4; b++) any = any || hasRgb(p.tmap.trC, geoSpeedColor(b, night));
            check(!any && hasRgb(p.tmap.trC, geoSpeedColor(4, night)) && p.tmap.legendActive == -1,
                  "Strecke v2: fehlendes Tempo -> neutrale Kurzstriche, keine Tempofarbe, keine aktive Zelle" + nm);
            check(p.tmap.chv.empty(), "Strecke v2: keine Richtungswinkel auf Abschnitten ohne Tempo" + nm);
        }
        // ------------------------------------------------------------ echte Luecke bleibt vollstaendig offen
        {
            std::vector<GeoIn> in;
            for (int i = 0; i <= 20; i++) in.push_back(at(P, i * 1000, i * 14.0, 0, 50));
            in.push_back(gap(21000));
            for (int i = 0; i <= 20; i++) in.push_back(at(P, 60000 + i * 1000, 600 + i * 14.0, 0, 50));
            openArchive(p, "S3", in, 0.9);
            const TripGeo* G = p.tmap.geo.get();
            bool two = G && G->track.segments() == 2;
            bool open = two, drawn = two;
            if (two) {                                                  // Ebene des Pakets (Mitte der Huelle), y = −N
                const GeoPt& a0 = G->track.pts[G->track.segStart[1] - 1]; const GeoPt& b0 = G->track.pts[G->track.segStart[1]];
                const float m = (float)(16.5 * p.tmap.trackS);           // runde Kappe (Aussenlicht 32 RP) am echten Segmentende
                for (float x = a0.e + m; x <= b0.e - m; x += 2) if (covered(p.tmap.trXY, x, -a0.n)) { open = false; break; }
                drawn = covered(p.tmap.trXY, a0.e - 60, -a0.n) && covered(p.tmap.trXY, b0.e + 60, -b0.n);
            }
            check(two && open && drawn, "Strecke v2: echte Aufzeichnungsluecke bleibt offen (auch Licht und Schatten)" + nm);
        }
        // ------------------------------------------------------------ Gross/Klein-Taste: Trefferflaeche 56 × 56 bei (W−39, 39)
        {
            float w = p.tmap.togR - p.tmap.togL, h = p.tmap.togB - p.tmap.togT, cx = (p.tmap.togL + p.tmap.togR) / 2, cy = (p.tmap.togT + p.tmap.togB) / 2;
            check(w >= 56 && h >= 56 && std::fabs(cx - (22 + 664 - 39)) < 0.01f && std::fabs(cy - (70 + 39)) < 0.01f,
                  "Strecke v2: Gross/Klein bei (W−39, 39), Trefferflaeche 56 × 56 (" + std::to_string((int)w) + " × " + std::to_string((int)h) + ")" + nm);
            int inner = p.hitIndex((p.tmap.togL + 1) * 1.25f, (p.tmap.togB - 1) * 1.25f), mapHit = p.hitIndex((p.tmap.togL - 3) * 1.25f, (p.tmap.togB + 3) * 1.25f);
            check(inner >= 0 && mapHit >= 0 && inner != mapHit, "Strecke v2: Ecke der 56er-Flaeche trifft die Taste, ausserhalb die Karte" + nm);
            bool was = p.tripBig;
            p.down(cx * 1.25f + 27 * 1.25f, cy * 1.25f + 27 * 1.25f); p.release(true);
            check(p.tripBig != was, "Strecke v2: Tipp in die Ecke der Trefferflaeche schaltet die Ansicht" + nm);
            frame(p);
            check(p.tmap.legendFits, "Strecke v2: Legende in der Grossansicht ohne Kuerzung" + nm);
            p.tripBig = false; frame(p);
        }
        // ------------------------------------------------------------ Legende: fuenf Zellen ohne Kuerzung in allen Themes
        for (int fam = 0; fam < 3; fam++) {
            p.prefs.family = fam; frame(p);
            check(p.tmap.legendFits && p.tmap.legendCellMin > 0, "Strecke v2: Legende ohne Kuerzung (" + std::string(FAM_NAME[fam]) + ")" + nm);
        }
        p.prefs.family = FAM_MAXIM;
    }
    // ---------------------------------------------------------------- Live: aktive Zelle, Richtungswinkel >= 32 RP vom Fahrzeug,
    // Akzent beim ersten Fix (30 Bilder/s nur waehrend des Akzents), Kartennachweis ohne Kuerzung
    {
        std::string root = tmp + "/k706-unit-strecke";
        std::string cmd = "rm -rf '" + root + "' && mkdir -p '" + root + "/tiles'";
        check(system(cmd.c_str()) == 0, "Strecke v2: Testordner");
        double la, lo; P.toGeo(0, 0, la, lo);
        int iy = mapTileIdx(la), ix = mapTileIdx(lo);
        TileW A;
        float e0, n0; P.toLocal(iy * MAP_TILE_DEG, ix * MAP_TILE_DEG, e0, n0);
        for (int k = 0; k < 12; k++) { A.way(P, 300 + k, {{e0 + 50, n0 + 100 + k * 150.0}, {e0 + 2150, n0 + 100 + k * 150.0}}); A.way(P, 400 + k, {{e0 + 100 + k * 170.0, n0 + 50}, {e0 + 100 + k * 170.0, n0 + 1900}}); }
        A.save(root, iy, ix);
        MapService::get().setIndex(root, 1, "2026-01-01");
        Painter p(g, F);
        p.interactive = true;
        p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.family = FAM_MAXIM;
        p.openTrip("S4");
        p.host.tripDetail = {"D\t" + std::to_string(p.tripReq) + "\tS4\tok", "H\t29.12.2026 / seit 16:12", "S\tL\xC3\xA4uft\t0\t", "O\tDauer\t2 min",
                             "FB\t12.345,15\xE2\x80\x93" "12.399,32 \xE2\x82\xAC\tVorl\xC3\xA4ufig", "O\tLiter\tca. 2,78 L"};
        p.host.tripDetailRev++;
        p.tripTab = 0; p.tripBig = false;
        frame(p);
        const double E0 = e0 + 120, N0 = n0 + 330;                       // Fahrt ostwaerts zwischen den Testwegen
        std::vector<GeoIn> in;
        for (int i = 0; i < 80; i++) in.push_back(at(P, i * 1000, E0 + i * 14.0, N0 + i * 2.0, 50));
        const int64_t previousFrame=uptime();
        std::this_thread::sleep_for(std::chrono::milliseconds(1000)); // previous frame deliberately stale
        p.tripGeoIn(TL.open(p.tripReq, "S4", TG_LIVE, 79000, 1.1, in));
        check(p.tmap.accentAt>previousFrame+900,"Live-Geometrie: Akzent startet beim Datenereignis, nicht im alten Bild");
        int sec = 80;
        auto feed = [&](float kmh) { auto g2 = TL.fix("S4", at(P, sec * 1000, E0 + sec * 14.0, N0 + sec * 2.0, kmh), uptime(), true, true); sec++; if (g2) p.tripGeoIn(g2); };
        feed(59);
        int64_t acc0 = p.tmap.accentAt;
        frame(p);
        check(acc0 > 0 && p.tmap.fast, "Strecke v2: Akzent beim ersten Fix, 30 Bilder/s nur waehrend des Impulses");
        check(p.tmap.legendActive == 1, "Strecke v2: aktive Zelle 30–59 bei 59 km/h (" + std::to_string(p.tmap.legendActive) + ")");
        float minD = 1e9f; int drawn = 0; bool roads = false, osmOk = false;
        int64_t lastFeed=uptime();
        for (int i = 0; i < 90; i++) {
            if (i % 25 == 0 || uptime()-lastFeed>=400) {feed(i < 50 ? 60 : 100);lastFeed=uptime();} // host rendering may be slower than 30 Hz
            frame(p);
            if (p.tmap.chvDrawn > 0) { drawn++; minD = std::min(minD, p.tmap.chvMinDist); }
            if (!p.tmap.osmText.empty()) {
                roads = true;
                osmOk = p.tmap.osmText == "\xC2\xA9 OpenStreetMap contributors" && p.tmap.osmTextW + 16 <= p.tmap.osmPlateW + 0.01f && p.tmap.osmPlateW >= 237;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        check(drawn > 0 && minD >= 32, "Strecke v2: Richtungswinkel nie naeher als 32 RP am Fahrzeug (min " + std::to_string((int)minD) + " RP, " + std::to_string(drawn) + " Bilder)");
        check(roads && osmOk, "Strecke v2: Kartennachweis vollstaendig, Flaeche passt zum gemessenen Text (Inter 14,1, nie gekuerzt)");
        check(p.tmap.legendActive == 3, "Strecke v2: aktive Zelle 100+ nach Wechsel auf 100 km/h (" + std::to_string(p.tmap.legendActive) + ")");
        check(!p.tmap.fast, "Strecke v2: nach dem Akzent wieder 20 Bilder/s (kein Dauertakt 30 Hz)");
        // Messwerte aus der Ebene: Preisfeld bleibt antippbar (Trefferflaeche aus dem letzten Zeichnen)
        {
            const float* h4 = p.tmap.dataSp.hit;
            bool layer = p.tmap.dataSp.ok && !p.tmap.dataSp.P.empty() && !p.tmap.dataSp.P[0].direct && p.tmap.dataSp.built == p.tmap.dataSp.key;
            check(layer && h4[2] > h4[0] && h4[3] > h4[1], "Strecke v2: Messwerte rechts als Ebene (nur bei geaenderten Werten neu)");
            p.down((h4[0] + h4[2]) / 2 * 1.25f, (h4[1] + h4[3]) / 2 * 1.25f); p.release(true);
            check(p.tripTab == 4, "Strecke v2: Preisfeld aus der Ebene oeffnet Sprit");
            p.tripTab = 0; frame(p); frame(p);
            check(p.tmap.chromeSp.ok && p.tmap.chromeSp.P.size() >= 4, "Strecke v2: Fahrzeugbasis, Nordzeichen, Nachweis, Umschalter, Legende aus einer Ebene");
        }
        // Bewegung reduzieren: Endbild, kein Impuls
        p.prefs.flowCalm = 1; p.tmap.accentAt = uptime(); frame(p);
        check(!p.tmap.fast, "Strecke v2: 'Bewegung reduzieren' setzt das Endbild (kein Impuls)");
        p.prefs.flowCalm = 0;
        // Signalverlust: Kopf meldet den Verlust, keine aktive Zelle
        std::this_thread::sleep_for(std::chrono::milliseconds(2100));
        frame(p);
        check(p.tmap.hdrLost && p.tmap.legendActive == -1, "Strecke v2: Signalverlust im Kopf, keine aktive Legendenzelle");
        TL.close();
        MapService::get().setIndex("", 0, "");
        check(system(("rm -rf '" + root + "'").c_str()) == 0, "Strecke v2: Testordner aufgeraeumt");
    }
}
