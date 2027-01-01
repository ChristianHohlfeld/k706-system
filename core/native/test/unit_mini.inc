// 2.21 Minimap im Fahr-Dashboard und Vollbildkarte (Astra „K706-Minimap-Claude.md“): Kamera, Gesten, Zustaende, Aufwand.
// Nur fiktives Bezugssystem (Ursprung 1°/1° auf offener See) und relative Meterwerte – keine echten Positionen.

#include <chrono>
#include <thread>
namespace minitest {
static void fixAt(const LocalPlane& P, int64_t at, double e, double n, float kmh = 50, float course = 90, float acc = 5) {
    double la, lo; P.toGeo(e, n, la, lo);
    homePosSet(at, la, lo, kmh, course, acc);
}
}  // namespace minitest

static void miniCamTests() {
    // Pinch-Formel §3: der Weltpunkt unter dem Fingermittelpunkt bleibt unter den Fingern (Toleranz 1 RP)
    MiniCam cam; cam.cE = 120; cam.cN = -340; cam.k = 1.5; cam.set = true;
    const double px = 868, py = 281;
    MiniPinch pin; pin.start(cam, 800, 300, 100, px, py);
    double aE, aN; cam.toWorld(800, 300, px, py, aE, aN);
    struct Mv { double x, y, d; } mv[] = {{820, 310, 150}, {760, 250, 60}, {905, 330, 260}, {700, 200, 7}, {800, 300, 2000}};
    bool under = true, clamp = true;
    for (const Mv& m : mv) {
        check(pin.move(cam, m.x, m.y, m.d, px, py), "Minimap Pinch: gueltiger Abstand angenommen");
        double x, y; cam.toView(aE, aN, px, py, x, y);
        under &= std::hypot(x - m.x, y - m.y) <= 1.0;
        clamp &= cam.k >= MiniCam::KMIN - 1e-9 && cam.k <= MiniCam::KMAX + 1e-9;
    }
    check(under, "Minimap Pinch: Weltpunkt bleibt unter dem Fingermittelpunkt (<= 1 RP, auch an den Massstabsgrenzen)");
    check(clamp, "Minimap Pinch: Massstab zwischen 0,6 und 6 m je RP begrenzt");
    MiniCam before = cam;
    check(!pin.move(cam, 810, 305, 5.5, px, py) && cam.k == before.k && cam.cE == before.cE, "Minimap Pinch: Fingerabstand unter 6 RP verworfen");
    check(!pin.move(cam, NAN, 305, 80, px, py) && cam.cN == before.cN, "Minimap Pinch: ungueltige Koordinaten verworfen");
    // Projektion Bild(F) = P + (F − C) / k, Norden oben
    MiniCam c2; c2.cE = 0; c2.cN = 0; c2.k = 2;
    double x, y; c2.toView(200, 100, px, py, x, y);
    check(std::fabs(x - (px + 100)) < 1e-9 && std::fabs(y - (py - 50)) < 1e-9, "Minimap: Projektion Norden oben (Osten rechts, Norden hoch)");
    // P3.2 replaces all three HOME masks; the same camera and gestures remain.
    for(int f=0;f<3;++f){MiniFrame m=miniFrame(f,false);const auto& a=astraLayout(f);
        check(std::abs(m.l-a.map.x*1.25f)<.01f&&std::abs(m.b-(a.map.y+a.map.h)*1.25f)<.01f,"P3.2 map rectangle");
        check(miniInside(m,m.px,m.py)&&!miniInside(m,m.l-1,m.py),"P3.2 map interior/exterior");
    }
    // 2.22: rechteckiges Kartenfenster rechts neben dem 3D-Fenster, in allen drei Themes
    for(int f=0;f<3;++f){MiniFrame m=miniFrame(f,false);
        check(miniInside(m,m.l+1,m.t+1)&&miniInside(m,m.r-1,m.b-1)&&!miniInside(m,m.r+1,m.py)&&!miniInside(m,m.px,m.b+1),"2.22 Kartenfenster ist ein Rechteck");
        check(m.l>=(astraLayout(f).view.x+astraLayout(f).view.w)*1.25f,"2.22 Kartenfenster liegt rechts neben dem 3D-Fenster");
    }

}

static void miniPainterTests(const std::string& tmp) {
    using namespace minitest;
    if (!flowGl()) { check(false, "2.21 Minimap: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.21 Minimap: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef tex = g.makeTarget(1280, 720, 0);
    LocalPlane P = maptest::plane();
    auto frame = [&](Painter& p, bool animate = true) { Canvas c(g, 1280, 720, tex.get()); return p.draw(c, 1280, 720, animate, 0); };
    auto mk = [&](int fam, bool night) {
        std::unique_ptr<Painter> p(new Painter(g, F));
        p->prefs.family = fam; p->prefs.theme = night ? 2 : 1; p->prefs.flow = FLOW_OFF;
        p->prefs.garage = p->prefs.garageSeen = MS_ALL;
        p->interactive = true;
        return p;
    };
    // Kleiner Strassenindex um den Ursprung (fiktiv)
    std::string root = tmp + "/k706-unit-mini";
    std::string cmd = "rm -rf '" + root + "' && mkdir -p '" + root + "/tiles'";
    check(system(cmd.c_str()) == 0, "Minimap: Testordner");
    {
        double la, lo; P.toGeo(0, 0, la, lo);
        int iy = mapTileIdx(la), ix = mapTileIdx(lo);
        maptest::TileW T;
        for (int i = -6; i <= 6; i++) {
            T.way(P, 10 + i, {{-1500, i * 120.0}, {1500, i * 120.0}});           // Ost-West-Zuege
            T.way(P, 40 + i, {{i * 140.0, -1500}, {i * 140.0, 1500}});           // Nord-Sued-Zuege
        }
        T.save(root, iy, ix);
        double la2, lo2; P.toGeo(-1500, -1500, la2, lo2);
        if (mapTileIdx(la2) != iy || mapTileIdx(lo2) != ix) T.save(root, mapTileIdx(la2), mapTileIdx(lo2));
        double la3, lo3; P.toGeo(1500, 1500, la3, lo3);
        if (mapTileIdx(la3) != iy || mapTileIdx(lo3) != ix) T.save(root, mapTileIdx(la3), mapTileIdx(lo3));
    }
    MapService::get().setIndex(root, 7, "2026-01-01");

    // ---- Kein Fix: ehrlicher Status, keine Kartenarbeit offscreen
    homePosReset();
    {
        auto p = mk(FAM_APEX, true);
        frame(*p, false);
        check(p->miniStatus(false) == "GPS fehlt" && p->mini.meshReqs == 0, "Minimap: ohne Fix 'GPS fehlt', keine Strassenauftraege");
        fixAt(P, elapsed(), 0, 0);
        frame(*p, false);
        check(!p->mini.cam.set && p->mini.meshReqs == 0, "Minimap: Offscreen-Bild liest keinen Standort und baut keine Strassen");
    }
    // ---- 2.21.1 (Chris, 31.12.: "kein GPS", "Bild bewegt sich nicht"): Der erste Standort setzt C, auch wenn er alt oder
    // ungenau ist (letzter bekannter Standort, andere Quelle); genaue Fixe fuehren, die Karte faehrt mit dem Fahrzeug.
    homePosReset();
    {
        auto p = mk(FAM_APEX, true);
        p->miniSync = true;
        int64_t t0 = elapsed() - 70000;
        fixAt(P, t0, 30, 40, 50, 90, 80);                                 // 70 s alt und ungenau (80 m): der einzige bekannte Standort
        frame(*p);
        check(p->mini.cam.set && p->mini.hasPos && p->miniStatus(false) != "GPS fehlt",
              "Minimap 2.21.1: letzter bekannter Standort (alt, 80 m) zeigt die Karte, kein 'GPS fehlt' (" + p->miniStatus(false) + ")");
        fixAt(P, t0 + 500, 200, 300, 50, 90, -1);                         // ohne Genauigkeitsangabe, noch kein genauer Fix: zaehlt
        frame(*p);
        check(std::fabs(p->mini.toE - 200) < 0.6 && std::fabs(p->mini.toN - 300) < 0.6, "Minimap 2.21.1: Fix ohne Genauigkeitsangabe zaehlt, solange kein genauer da ist");
        fixAt(P, t0 + 1000, 30, 40);
        frame(*p);
        double cE = p->mini.cam.cE, cN = p->mini.cam.cN, k0 = p->mini.cam.k;
        check(p->mini.cam.set && std::fabs(cE - 30) < 0.6 && std::fabs(cN - 40) < 0.6, "Minimap: genauer Fix fuehrt (C am Fahrzeug)");
        check(std::fabs(p->mini.cam.plane.lat0 * 100 - std::round(p->mini.cam.plane.lat0 * 100)) < 1e-9, "Minimap: Ebenenursprung im 0,01°-Raster (keine genaue Position)");
        fixAt(P, t0 + 1500, 400, 400, 50, 90, 80);                        // ungenau, 0,5 s nach einem genauen: bewegt nichts
        frame(*p);
        check(std::fabs(p->mini.toE - 30) < 0.6 && p->mini.cam.cE == cE, "Minimap: ungenauer Fix (80 m) bewegt nichts, solange genaue Fixe kommen");
        for (int i = 1; i <= 60; i++) { fixAt(P, t0 + 1000 + i * 1000, 30 + i * 14.0, 40, 50, 90, 5); if (i % 10 == 0) frame(*p); }
        frame(*p);
        check(std::fabs(p->mini.cam.cE - (30 + 60 * 14.0)) < 0.6 && std::fabs(p->mini.cam.cN - 40) < 0.6 && p->mini.cam.k == k0,
              "Minimap 2.21.1: 60 s Fahrt (840 m) - die Karte faehrt mit, Massstab unveraendert (C Ost " + std::to_string(p->mini.cam.cE) + ")");
        check(p->mini.mesh && p->mini.mesh->roads() && p->miniStatus(false).empty(), "Minimap: Strassen aus dem Offline-Index sichtbar (auch am neuen Ort)");
        frame(*p);
        check(!p->mini.edgeShown, "Minimap 2.21.1: Fahrzeug bleibt in der Karte (keine Randmarke 'Auto' in der Fahrt)");
        fixAt(P, t0 + 61000 + 4000, 30 + 60 * 14.0 + 600, 40, 50, 90, 80);   // genaue Fixe bleiben 4 s aus: der ungenaue ist der Rueckfall
        frame(*p);
        check(std::fabs(p->mini.toE - (30 + 60 * 14.0 + 600)) < 0.6, "Minimap 2.21.1: ungenauer Fix zaehlt als Rueckfall, wenn 3 s kein genauer kam");
        // Von Hand verschobene Karte bleibt stehen: Randmarke „Auto“, Tipp zentriert und die Karte folgt wieder
        p->mini.cam.frei = true; p->mini.cam.handAt = uptime();   // 2.22: eben von Hand verschoben (die Frist bis zum Zurueckfinden laeuft)
        double cF = p->mini.cam.cE;
        fixAt(P, t0 + 66000, 30 + 60 * 14.0 + 1500, 40);
        frame(*p); frame(*p);
        check(p->mini.cam.cE == cF && p->mini.edgeShown, "Minimap: verschobene Karte folgt nicht -> Randmarke 'Auto'");
        float ex = p->mini.edgeX, ey = p->mini.edgeY;
        p->down(ex, ey); p->release(p->pressed >= 0 && p->hitIndex(ex, ey) == p->pressed);
        check(std::fabs(p->mini.cam.cE - p->mini.toE) < 1e-6 && p->mode == Painter::HOME && !p->mini.cam.frei, "Minimap: Tipp auf 'Auto' zentriert (kein Seitenwechsel), die Karte folgt wieder");
        frame(*p);
        check(!p->mini.edgeShown, "Minimap: nach dem Zentrieren wieder normale Fahrzeugmarke");
        fixAt(P, t0 + 67000, 30 + 60 * 14.0 + 1600, 40);
        frame(*p);
        check(std::fabs(p->mini.cam.cE - p->mini.toE) < 1e-6, "Minimap 2.21.1: nach 'Auto' faehrt die Karte wieder mit");
    }
    // ---- Umschalter: Tipp-Regel, zweiter Finger, Kamera bleibt beim Wechsel
    for (int fam = 0; fam < 3; fam++) {
        homePosReset();
        auto p = mk(fam, fam != 1);
        p->miniSync = true;
        fixAt(P, elapsed(), 0, 0);
        frame(*p);
        MiniFrame f = miniFrame(fam, false);
        std::string nm = std::string("Minimap ") + FAM_NAME[fam];
        // Pinch ueber Painter::touch2 (Seitenkoordinaten)
        double mx = (f.px - 40) / 1.25, my = (f.py + 10) / 1.25, aE, aN;
        p->mini.cam.toWorld(mx, my, f.px / 1.25, f.py / 1.25, aE, aN);
        p->down(f.px - 80, f.py + 12);
        p->touch2(4, f.px - 80, f.py + 12, f.px, f.py + 8);
        p->touch2(5, f.px - 110, f.py + 14, f.px + 30, f.py + 6);
        double x, y; p->mini.cam.toView(aE, aN, f.px / 1.25, f.py / 1.25, x, y);
        check(p->mini.cam.k < 1.5 && std::hypot(x - mx, y - my) <= 1.0, nm + ": Pinch im Dashboard vergroessert um den Fingermittelpunkt");
        p->touch2(6, 0, 0, 0, 0);
        p->release(false);
        double cE = p->mini.cam.cE, cN = p->mini.cam.cN, k = p->mini.cam.k;
        frame(*p);
        // zweiter Finger verwirft den Tipp auf den Umschalter
        p->down(f.tx, f.ty);
        p->touch2(4, f.tx, f.ty, f.tx + 30, f.ty + 30);
        p->touch2(6, 0, 0, 0, 0);
        p->release(p->pressed >= 0 && p->hitIndex(f.tx, f.ty) == p->pressed);
        check(p->mode == Painter::HOME, nm + ": zweiter Finger verwirft den Tipp auf den Umschalter");
        // zu langer Druck (> 320 ms) und zu weiter Weg (>= 9 RP) sind kein Tipp
        frame(*p);
        p->down(f.tx, f.ty); p->touchDownAt -= 400;
        p->release(p->pressed >= 0 && p->hitIndex(f.tx, f.ty) == p->pressed);
        check(p->mode == Painter::HOME, nm + ": Druck ueber 320 ms ist kein Tipp");
        frame(*p);
        p->down(f.tx - 6, f.ty); p->drag(f.tx + 7, f.ty);
        p->release(p->pressed >= 0 && p->hitIndex(f.tx + 7, f.ty) == p->pressed);
        check(p->mode == Painter::HOME, nm + ": Weg ueber 9 RP ist kein Tipp");
        // einfacher Tipp in der kleinen Karte bleibt ohne Wirkung
        frame(*p);
        p->down(f.px, f.py); p->release(p->pressed >= 0 && p->hitIndex(f.px, f.py) == p->pressed);
        check(p->mode == Painter::HOME && p->mini.cam.cE == cE, nm + ": Tipp in der kleinen Karte ohne Wirkung");
        p->down(f.px, f.py); p->drag(f.px + 60, f.py + 30); p->release(false);
        check(p->mini.cam.cE == cE && p->mini.cam.cN == cN, nm + ": Ein-Finger-Zug in der kleinen Karte verschiebt nichts");
        // gueltiger Tipp: Vollbild, Kamera unveraendert
        frame(*p);
        p->down(f.tx, f.ty); p->release(p->pressed >= 0 && p->hitIndex(f.tx, f.ty) == p->pressed);
        check(p->mode == Painter::MAP, nm + ": Umschalter oeffnet das Vollbild");
        frame(*p);
        check(p->mini.cam.cE == cE && p->mini.cam.cN == cN && p->mini.cam.k == k, nm + ": Vollbild uebernimmt C und k");
        // Vollbild: erst nach dem Uebergang bedienbar
        p->mini.switchT0=uptime()-151; frame(*p);
        // Vollbild: Ein-Finger-Zug verschiebt die Karte
        MiniFrame b = miniFrame(fam, true);
        p->down(b.px, b.py); p->drag(b.px + 50, b.py); p->drag(b.px + 100, b.py + 50); p->release(false);
        // 2.22.1: Kurs Ost liegt oben. 100 nach rechts und 50 nach unten heisst: Mitte 100 nach Nord und 50 nach Ost
        check(p->mini.cam.w == 90 && std::fabs(p->mini.cam.cE - (cE + 50 / 1.25 * k)) < 1e-6 && std::fabs(p->mini.cam.cN - (cN + 100 / 1.25 * k)) < 1e-6, nm + ": Vollbild verschiebt mit einem Finger, auch gedreht");
        double cE2 = p->mini.cam.cE, cN2 = p->mini.cam.cN;
        // zurueck: innere Ecken im Kopf, dann Android-Zurueck (2.21: erst nach dem 150-ms-Wechsel ist die Vollbildkarte bedienbar)
        std::this_thread::sleep_for(std::chrono::milliseconds(Painter::MAP_SWITCH_MS + 15));
        frame(*p);
        p->down(b.tx, b.ty); p->release(p->pressed >= 0 && p->hitIndex(b.tx, b.ty) == p->pressed);
        check(p->mode == Painter::HOME, nm + ": vier innere Ecken fuehren zu HOME");
        frame(*p);
        check(p->mini.cam.cE == cE2 && p->mini.cam.cN == cN2 && p->mini.cam.k == k, nm + ": HOME uebernimmt die Kamera des Vollbilds");
        p->openMap(); frame(*p);
        check(p->back() && p->mode == Painter::HOME, nm + ": Android-Zurueck fuehrt aus dem Vollbild zu HOME");
        check(!p->back(), nm + ": Zurueck in HOME bleibt beim System");
    }
    // ---- Ruhebild als Textur: neuer Fix baut nicht neu, Kameraaenderung schon; ausserhalb von HOME keine Arbeit
    homePosReset();
    {
        auto p = mk(FAM_NITRO, true);
        p->miniSync = true;
        int64_t t0 = elapsed() - 3000;
        fixAt(P, t0, 0, 0);
        frame(*p); frame(*p);
        int b0 = p->mini.texBuilds, r0 = p->mini.meshReqs;
        check(b0 == 1, "Minimap: Ruhebild einmal gebaut (" + std::to_string(b0) + ")");
        fixAt(P, t0 + 1000, 3, 1); frame(*p);
        fixAt(P, t0 + 2000, 6, 2); frame(*p);
        check(p->mini.texBuilds == b0 && p->mini.meshReqs == r0, "Minimap: Fixe nahe der Kartenmitte bewegen nur das Fahrzeug (kein Neuaufbau, kein Auftrag)");
        fixAt(P, t0 + 2500, 40, 6); frame(*p);
        // 2.22 (Leistung): Das Ruhebild traegt einen Rand und wird beim Nachfahren nur verschoben; neu gebaut wird erst,
        // wenn der Rand aufgebraucht ist (bis 2.21.1: ein Neuaufbau je Schritt, etwa zweimal je Sekunde in der Fahrt).
        check(p->mini.texBuilds == b0 && std::fabs(p->mini.cam.cE - 40) < 0.6 && std::fabs(p->mini.texDx + 40 / p->mini.cam.k * 1.25f) < 1.f,
              "Minimap 2.22: die Karte faehrt nach, das Ruhebild wird nur verschoben (" + std::to_string(p->mini.texBuilds - b0) + " Neuaufbauten, Versatz " + std::to_string(p->mini.texDx) + ")");
        fixAt(P, t0 + 2700, 300, 6); frame(*p);
        check(p->mini.texBuilds == b0 + 1 && std::fabs(p->mini.cam.cE - 300) < 0.6 && p->mini.texDx == 0, "Minimap 2.22: ist der Rand aufgebraucht, entsteht das Ruhebild einmal neu");
        p->miniZoom(1.6); frame(*p);
        check(p->mini.texBuilds == b0 + 2 && !p->mini.cam.frei, "Minimap: Massstabswechsel baut das Ruhebild neu, die Karte folgt weiter");
        p->mode = Painter::SETTINGS; frame(*p); frame(*p);
        int r1 = p->mini.meshReqs;
        fixAt(P, t0 + 2800, 90, 6); frame(*p);
        check(!p->mini.tex && p->mini.meshReqs == r1, "Minimap: ausserhalb von HOME/Vollbild kein Ruhebild und keine Auftraege");
    }
    // ---- Verlorenes Signal: grauer Ring statt Pfeil nach 10 s (bis 2.22.0: 3 s)
    homePosReset();
    {
        auto p = mk(FAM_APEX, true);
        p->miniSync = true;
        fixAt(P, elapsed(), 0, 0);
        frame(*p);
        std::vector<uint8_t> fresh = readTarget(tex.get());
        homePosReset();
        auto q = mk(FAM_APEX, true);
        q->miniSync = true;
        fixAt(P, elapsed() - 12000, 0, 0);
        frame(*q);
        std::vector<uint8_t> lost = readTarget(tex.get());
        MiniFrame f = miniFrame(FAM_APEX, false);
        int d = diffRegion(fresh, lost, (int)f.px - 40, (int)f.py - 40, (int)f.px + 40, (int)f.py + 40);
        check(d > 200, "Minimap: nach 10 s ohne Fix anderes Fahrzeugsymbol (" + std::to_string(d) + " Pixel)");
        // 2.22.1: Eine Luecke von 5 s aendert nichts an Pfeil und Zeile (sonst flackern sie bei seltenen Fixen)
        homePosReset(); auto r = mk(FAM_APEX, true); r->miniSync = true; fixAt(P, elapsed() - 5000, 0, 0); frame(*r);
        d = diffRegion(fresh, readTarget(tex.get()), (int)f.px - 40, (int)f.py - 40, (int)f.px + 40, (int)f.py + 40);
        check(d == 0, "Minimap 2.22.1: nach 5 s ohne Fix steht derselbe Pfeil (" + std::to_string(d) + " Pixel)");
    }
    // ---- Ohne Index: ehrlicher Status statt Strassen
    MapService::get().setIndex("", 0, "");
    homePosReset();
    {
        auto p = mk(FAM_MAXIM, false);
        p->miniSync = true;
        fixAt(P, elapsed(), 0, 0);
        frame(*p);
        check(p->miniStatus(false) == "Keine Kartendaten", "Minimap: ohne Offline-Index 'Keine Kartendaten'");
    }
    homePosReset();
    cmd = "rm -rf '" + root + "'";
    check(system(cmd.c_str()) == 0, "Minimap: Testordner entfernt");
}
