// 2.22.1, Fahrt: Chris, 01.01.2027, 30 km/h mit 2.22.0: "Die Kartenorientierung stimmt nicht", "sie bleibt staendig stehen", "das
// Flickern kommt erst spaeter". Die Karte liegt in Fahrtrichtung und bewegt sich in jedem Bild. Die Zeit gibt der Test vor (nowE und
// nowU des Painters), deshalb haengt kein Ergebnis von der Maschine ab. Nur erfundene Orte am mathematischen Ursprung.

static void fahrt2221Tests(const std::string& tmp) {
    using namespace k2221;
    if (!flowGl()) { check(false, "2.22.1 Fahrt: kein GL-Kontext"); return; }
    Gfx g; if (!g.init()) { check(false, "2.22.1 Fahrt: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef win = g.makeTarget(1280, 720, 0);
    TopService& T = TopService::get(); T.testHolen = nullptr; T.testNetzErlaubt = nullptr; T.sync = true; MapService::get().setIndex("", 0, "");
    const std::string root = tmp + "/k2221/fahrt"; p2::ordner_anlegen(root + "/omt");
    for (int x = 8186; x <= 8197; x++) for (int y = 8186; y <= 8197; y++) schreibe(root, 14, x, y, kachel(20, 30, 30, 204, 120, false));
    T.testRoot = [root] { return root; }; T.trim();
    const double MG = 111319.490793;
    LocalPlane O; O.set(0, 0);
    auto norm = [](double w) { w = std::fmod(w + 540, 360); return w < 0 ? w + 180 : w - 180; };
    DriveView vor; vor.reverse = DS_OFF; DriveView rueck; rueck.reverse = DS_ON;

    // ---------------------------------------------------------------- Bewegung: jede Kartenkamera faehrt in jedem Bild
    struct Lauf { int bilder = 0, steht = 0, steigt = 0, alt = 0; double maxSchritt = 0, maxDreh = 0, maxAb = 0, soll = 0, maxKurs = 0; };
    // takt: Abstand der Fixe in ms, zitter: Zustellung ±ms, kurve: Grad je Sekunde, gross: Vollbild
    auto fahre = [&](int takt, int zitter, double kurve, bool gross, int lueckeJe, float kmh) {
        homePosReset(); car().reset(); Painter p(g, F); p.prefs.family = FAM_COUNT - 1; p.hasPreviewDrive = true; p.previewDrive = vor; if (gross) p.mode = Painter::MAP;
        Lauf r; const double v = kmh / 3.6; double e = 0, n = 0, kurs = 20, cE = 0, cN = 0, cw = 0; uint32_t z = 7; int64_t faellig = 1000000, an = 0; int nr = 0; double fe = 0, fn = 0, fk = 0; int64_t fa = 0;
        const int64_t T0 = 1000000; r.soll = v * .033;
        for (int64_t t = T0; t < T0 + 60000; t += 33) {
            e += v * .033 * std::sin(kurs * M_PI / 180); n += v * .033 * std::cos(kurs * M_PI / 180); kurs = std::fmod(kurs + kurve * .033 + 360, 360);
            if (t >= faellig && !an) { z = z * 1664525u + 1013904223u; fe = e; fn = n; fk = kurs; fa = t; an = t + zitter + (zitter ? (int)(z >> 8) % (2 * zitter + 1) - zitter : 0); faellig += takt; nr++; if (lueckeJe && nr % lueckeJe == 0) an = 0; }
            if (an && t >= an) { homePosSet(fa, fn / MG, fe / MG, kmh, (float)fk, 4); an = 0; }
            p.testSchritt(t);
            const MiniCam& C = p.mini.cam; const double s = std::hypot(C.cE - cE, C.cN - cN), d = std::fabs(norm(C.w - cw));
            if (t > T0 + 2 * takt + 1000) {
                r.bilder++; r.steht += s < 1e-3; r.maxSchritt = std::max(r.maxSchritt, s); r.maxDreh = std::max(r.maxDreh, d); r.alt += p.mini.alt(t);
                double x, y; p.mini.ort(x, y); double la, lo; C.plane.toGeo(C.cE, C.cN, la, lo); float fx, fy; O.toLocal(la, lo, fx, fy);
                r.maxAb = std::max(r.maxAb, std::hypot(fx - e, fy - n)); r.steigt += std::hypot(x - C.cE, y - C.cN) > 1e-6; r.maxKurs = std::max(r.maxKurs, std::fabs(norm(C.w - p.mini.course)));
            }
            cE = C.cE; cN = C.cN; cw = C.w;
        }
        return r; };
    auto zahl = [](double v) { char b[32]; snprintf(b, sizeof b, "%.2f", v); return std::string(b); };
    for (bool gross : {false, true}) {
        const std::string nm = std::string("2.22.1 Fahrt, ") + (gross ? "Vollbild" : "kleine Karte") + ": ";
        Lauf a = fahre(1000, 120, 0, gross, 0, 30);
        check(a.bilder > 1500 && a.steht == 0, nm + "bei 30 km/h und einem Fix je Sekunde steht sie in keinem Bild (" + std::to_string(a.steht) + " von " + std::to_string(a.bilder) + ")");
        check(a.maxSchritt < 2.2 * a.soll && a.steigt == 0 && a.maxKurs < 1e-6, nm + "sie springt nicht und folgt genau der Marke (groesster Schritt " + zahl(a.maxSchritt) + " m, gleichmaessig waeren " + zahl(a.soll) + " m)");
        check(a.maxAb < 15, nm + "sie bleibt hoechstens 15 m hinter dem Auto (" + zahl(a.maxAb) + " m)");
        a = fahre(1000, 120, 12, gross, 0, 30);
        check(a.steht == 0 && a.maxDreh < 1.6, nm + "in der Kurve dreht sie weich mit (hoechstens " + zahl(a.maxDreh) + " Grad je Bild, gleichmaessig waeren 0,40)");
        a = fahre(1000, 120, 0, gross, 7, 30);
        check(a.maxSchritt < 3 * a.soll, nm + "ein ausgefallener Fix gibt keinen Sprung (" + zahl(a.maxSchritt) + " m)");
        a = fahre(5000, 0, 0, gross, 0, 30);
        check(a.steht == 0 && a.alt == 0 && a.maxSchritt < 1.5 * a.soll, nm + "auch mit einem Fix je 5 s faehrt sie gleichmaessig, Pfeil und Zeile schalten nicht um (" + std::to_string(a.steht) + " stehen, " + std::to_string(a.alt) + " alt, " + zahl(a.maxSchritt) + " m)");
        a = fahre(1000, 120, 0, gross, 0, 120);
        check(a.steht == 0 && a.maxSchritt < 2.2 * a.soll, nm + "ebenso bei 120 km/h (" + zahl(a.maxSchritt) + " m)");
    }
    // ---------------------------------------------------------------- Ausrichtung: woher der Kurs kommt und wann er bleibt
    {
        homePosReset(); car().reset(); Painter p(g, F); p.prefs.family = FAM_COUNT - 1; p.hasPreviewDrive = true; p.previewDrive = vor;
        int64_t t = 2000000, jetzt = t; double e = 0, n = 0;
        auto fix = [&](double de, double dn, float kmh, float kurs, int ms = 1000) { e += de; n += dn; t += ms; homePosSet(t, n / MG, e / MG, kmh, kurs, 4); for (jetzt = t; jetzt < t + 950; jetzt += 33) p.testSchritt(jetzt); };
        auto w = [&] { return p.mini.cam.w; };
        homePosSet(1, 0, 0, -1, 200, -1); p.testSchritt(jetzt = t);
        check(p.mini.courseOk && w() == 200, "2.22.1 Ausrichtung: beim Start gilt der gemerkte Kurs (" + zahl(w()) + ")");
        fix(8, 0, 30, 90); fix(8, 0, 30, 90); check(std::fabs(norm(w() - 90)) < 1, "2.22.1 Ausrichtung: Fahrt nach Osten, Osten liegt oben (" + zahl(w()) + ")");
        double x0, y0, x1, y1; p.mini.cam.toView(p.mini.cam.cE, p.mini.cam.cN, 100, 100, x0, y0); p.mini.cam.toView(p.mini.cam.cE + 100, p.mini.cam.cN, 100, 100, x1, y1);
        check(std::fabs(x1 - x0) < 1 && y1 < y0 - 10, "2.22.1 Ausrichtung: ein Ort voraus liegt ueber dem Auto");
        p.mini.cam.toView(p.mini.cam.cE, p.mini.cam.cN - 100, 100, 100, x1, y1);
        check(x1 > x0 + 10 && std::fabs(y1 - y0) < 1, "2.22.1 Ausrichtung: ein Ort rechts der Strasse liegt rechts vom Auto");
        fix(0, 0, 0, 250); fix(.5, .5, 1, 10); fix(0, 0, 0, -1); check(std::fabs(norm(w() - 90)) < 1, "2.22.1 Ausrichtung: im Stand dreht nichts (" + zahl(w()) + ")");
        fix(8, 0, 30, 91); check(std::fabs(norm(w() - 90)) < 1, "2.22.2 Ausrichtung: Messrauschen von 1 Grad dreht hoechstens 1 Grad (" + zahl(w()) + ")");
        fix(3, 0, 9, 270); check(std::fabs(norm(w() - 90)) < 1, "2.22.1 Ausrichtung: ein einzelner falscher Kurs in Gegenrichtung dreht die Karte nicht um");
        fix(3, 0, 9, 90); p.previewDrive = rueck; fix(-3, 0, 9, 270); fix(-3, 0, 9, 270); fix(-3, 0, 9, 270);
        check(std::fabs(norm(w() - 90)) < 1, "2.22.1 Ausrichtung: beim Rueckwaertsfahren bleibt die Karte, wie das Auto steht (" + zahl(w()) + ")");
        p.previewDrive = vor; fix(-8, 0, 30, 270); fix(-8, 0, 30, 270); fix(-8, 0, 30, 270); check(std::fabs(norm(w() - 270)) < 1, "2.22.1 Ausrichtung: nach dem Wenden gilt die neue Richtung (" + zahl(w()) + ")");
        fix(0, 8, 30, -1); fix(0, 8, 30, -1); fix(0, 8, 30, -1); fix(0, 8, 30, -1); check(std::fabs(norm(w())) < 2, "2.22.1 Ausrichtung: ohne Kursangabe gilt die Bewegung zwischen den Fixen (" + zahl(w()) + ")");
        // von Hand verschobene Vollbildkarte: bleibt erst stehen, findet in der Fahrt nach 20 s zum Auto zurueck, im Stand nie
        p.mode = Painter::MAP; p.mini.cam.frei = true; p.mini.cam.handAt = jetzt; p.mini.cam.cE += 300; const double weg = p.mini.cam.cE, w0 = w();
        for (int i = 0; i < 18; i++) fix(8, 0, 30, 90);
        check(p.mini.cam.frei && p.mini.cam.cE == weg && w() == w0, "2.22.1 Ausrichtung: eine von Hand verschobene Vollbildkarte bleibt 20 s, wie sie ist");
        for (int i = 0; i < 5; i++) fix(8, 0, 30, 90);
        double mE, mN; p.mini.ort(mE, mN);
        check(!p.mini.cam.frei && std::hypot(p.mini.cam.cE - mE, p.mini.cam.cN - mN) < 1e-6 && std::fabs(norm(w() - 90)) < 1, "2.22.1 Ausrichtung: danach faehrt und dreht sie in der Fahrt wieder mit");
        p.mini.cam.frei = true; p.mini.cam.handAt = jetzt; p.mini.cam.cE += 300; const double steh = p.mini.cam.cE; for (int i = 0; i < 40; i++) fix(0, 0, 0, -1);
        check(p.mini.cam.frei && p.mini.cam.cE == steh, "2.22.1 Ausrichtung: im Stand bleibt sie verschoben");
    }
    // ---------------------------------------------------------------- Bild: Inhalt am richtigen Ort, bei jeder Drehung bis in die Ecken gefuellt
    for (int f = 0; f < FAM_COUNT; f++) for (bool gross : {false, true}) {
        const std::string nm = std::string(FAM_NAME[f]) + (gross ? " 2.22.1 Vollbild: " : " 2.22.1 kleine Karte: ");
        homePosReset(); car().reset(); Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.setPreviewClock("06:27"); if (gross) p.mode = Painter::MAP;
        const MiniFrame& mf = miniFrame(f, gross); int falsch = 0, geprueft = 0, leer = 0, maxAufrufe = 0; std::string wo;
        // Mitten der Haeuser und der Gassen dazwischen (Kachelraster: Seite 120, Abstand 204, Beginn 30; 20 je Kachel, 4096 breit)
        const double kachelM = 40075016.68557849 / 16384, je = kachelM / 4096;
        for (int w = 0; w < 360; w += 15) {
            homePosSet(elapsed(), 0.0009, 0.0012, 30, (float)w, 3);
            std::vector<uint8_t> px; for (int i = 0; i < 2; i++) { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); maxAufrufe = std::max(maxAufrufe, c.drawCalls); } px = readTarget(win.get());
            const MiniCam& C = p.mini.cam; if (std::fabs(norm(C.w - w)) > 1e-3) { falsch++; wo += "w" + std::to_string(w) + " "; }
            auto hell = [&](double x, double y) { const uint8_t* q = &px[((size_t)(719 - (int)y) * 1280 + (int)x) * 4]; return std::array<int, 3>{q[0], q[1], q[2]}; };
            auto ab = [](const std::array<int, 3>& a, const std::array<int, 3>& b) { return std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]); };
            std::map<std::array<int, 3>, int> haus, gasse; std::vector<std::array<int, 3>> hp, gp;
            for (int j = -40; j < 40; j++) for (int i = -40; i < 40; i++) for (int art = 0; art < 2; art++) {
                const int ti = (i % 20 + 20) % 20, tj = (j % 20 + 20) % 20; if (art && (ti == 19 || tj == 19)) continue;
                const double tx = (i - ti) / 20, ty = (j - tj) / 20, off = art ? 192 : 90;                        // Gassenkreuzung bzw. Hausmitte
                const double E = (tx * 4096 + ti * 204 + off) * je, N = -(ty * 4096 + tj * 204 + off) * je;
                float le, ln; double la, lo; O.toGeo(E, N, la, lo); C.plane.toLocal(la, lo, le, ln); double x, y; C.toView(le, ln, mf.px / 1.25, mf.py / 1.25, x, y); x *= 1.25; y *= 1.25;
                if (x < mf.l + 20 || x > mf.r - 20 || y < mf.t + 20 || y > mf.b - 20 || std::hypot(x - mf.px, y - mf.py) < 60) continue;
                if (gross ? (x < mf.l + 190 && y < mf.t + 190) || x > mf.r - 130 || y > mf.b - 110 || (x < mf.l + 480 && y < mf.t + 120) : y < mf.t + 75) continue;   // Rose, Bedienung, Zeilen
                const auto q = hell(x, y); (art ? gp : hp).push_back(q); (art ? gasse : haus)[q]++;
            }
            auto meist = [](const std::map<std::array<int, 3>, int>& m) { std::array<int, 3> b{}; int n = 0; for (const auto& q : m) if (q.second > n) { n = q.second; b = q.first; } return b; };
            const auto H = meist(haus), G = meist(gasse); geprueft += (int)(hp.size() + gp.size());
            int dieser = 0; for (const auto& q : hp) dieser += ab(q, H) > ab(q, G); for (const auto& q : gp) dieser += ab(q, G) > ab(q, H);
            if (ab(H, G) < 12 || hp.size() < 3 || gp.size() < 3 || dieser * 50 > (int)(hp.size() + gp.size())) { falsch++; wo += std::to_string(w) + "(" + std::to_string(dieser) + "/" + std::to_string(hp.size() + gp.size()) + "," + std::to_string(ab(H, G)) + ") "; }
            leer += p.mini.topMissing;
        }
        check(falsch == 0 && geprueft > (gross ? 1000 : 200) && leer == 0, nm + "bei 24 Drehungen steht jedes Haus und jede Gasse am richtigen Ort, bis an den Rand (" + std::to_string(geprueft) + " Stellen; Abweichung bei: " + wo + ")");
        check(maxAufrufe <= (gross ? 24 : 8), nm + "die gedrehte Karte braucht keine zusaetzlichen Zeichenaufrufe (" + std::to_string(maxAufrufe) + ")");
    }
    homePosReset(); T.testRoot = nullptr; T.trim(); T.sync = false;

    // ---------------------------------------------------------------- Bildtakt: 30 Bilder je Sekunde vom Beginn an gezaehlt
    {
        const int64_t M = 1000000, V = 16666667; auto raster = [&](int64_t t) { return (t + V - 1) / V * V; };
        for (int arbeit : {3, 9, 15, 22, 29}) {
            int64_t t = 100 * V; int zwei = 0, n = 0; for (int i = 0; i < 300; i++) { const int64_t a = raster(FrameScheduler::naechstes(t, t + arbeit * M, 33)); n++; zwei += a - t > V * 3 / 2 && a - t < V * 5 / 2; t = a; }
            check(zwei == n, "2.22.1 Bildtakt: bei " + std::to_string(arbeit) + " ms Arbeit kommt jedes zweite Displaybild, gleichmaessig 30 je Sekunde (" + std::to_string(zwei) + "/" + std::to_string(n) + ")");
        }
        check(FrameScheduler::naechstes(0, 50 * M, 33) == 50 * M && FrameScheduler::naechstes(0, 5 * M, 1000) == 1005 * M && FrameScheduler::naechstes(0, 5 * M, 0) == 5 * M, "2.22.1 Bildtakt: nie vor dem Ende des Bildes, lange Wartezeiten bleiben, 0 heisst sofort");
    }
}
