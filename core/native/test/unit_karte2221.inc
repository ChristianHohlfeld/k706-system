// 2.22.1: Pruefungen zu den Maengeln der Abnahme von 2.22.0 – M1 (Karte beim weiten Herauszoomen leer), M2 (Kartenbild
// erholt sich nicht), M3 (Wiederholschleife, ein Worker fuer alles), M4 (doppeltes Laden), H1/H2 (Fenster ohne Weltbild),
// H3 (Lastspitze beim Neuaufbau). Nur erfundene Kacheln am mathematischen Ursprung, kein Netz: "Abrufe" sind Funktionen
// dieses Tests.

namespace k2221 {
using c222::abstand; using c222::farbe;
static std::string var(uint64_t n) { std::string b; while (n > 127) { b.push_back((char)((n & 127) | 128)); n >>= 7; } b.push_back((char)n); return b; }
static std::string feld(int nr, const std::string& b) { return var(((uint64_t)nr << 3) | 2) + var(b.size()) + b; }
static uint32_t zig(int n) { return ((uint32_t)n << 1) ^ (uint32_t)(n >> 31); }
/** Rechteck als Flaeche (Kachelkoordinaten 0..4096, y nach Sueden). mitHoehe: Merkmal 0/0 (render_height) wie die Gebaeude der 3D-Fahrt. */
static std::string flaeche(int x, int y, int w, int h, int id, bool mitHoehe) {
    std::string g = var(9) + var(zig(x)) + var(zig(y)) + var(26) + var(zig(w)) + var(zig(0)) + var(zig(0)) + var(zig(h)) + var(zig(-w)) + var(zig(0)) + var(15);
    return var(8) + var((uint64_t)id) + (mitHoehe ? feld(2, std::string("\0\0", 2)) : std::string()) + var(24) + var(3) + feld(4, g);
}
static std::string ebene(const char* name, const std::string& merkmale, bool mitHoehe) {
    std::string l = feld(1, name) + merkmale;
    if (mitHoehe) l += feld(3, "render_height") + feld(4, var(32) + var(18));
    return feld(3, l + var(40) + var(4096) + var(120) + var(2));
}
static std::string pfad(const std::string& root, int z, int x, int y) { return root + "/omt/" + std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y) + ".mvt"; }
static void schreibe(const std::string& root, int z, int x, int y, const std::string& d) {
    p2::ordner_anlegen(root + "/omt/" + std::to_string(z) + "/" + std::to_string(x));
    p2::datei_schreiben(pfad(root, z, x, y), std::vector<uint8_t>(d.begin(), d.end()));
}
static const std::string LEER(1, '\0');
/** Kachel mit einem Wasserrechteck (jede Stufe) und n x n Gebaeuden (nur die feine Stufe liest sie). */
static std::string kachel(int n, int x0, int y0, int schritt, int seite, bool wasser) {
    std::string h;
    for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) h += feld(2, flaeche(x0 + i * schritt, y0 + j * schritt, seite, seite, j * n + i + 1, true));
    std::string t = n > 0 ? ebene("building", h, true) : std::string();
    if (wasser) t += ebene("water", feld(2, flaeche(600, 600, 2800, 2800, 1, false)), false);
    return t;
}
/** Frist in Echtzeit statt einer Zahl von Bildern: wie schnell Rechner, GL-Treiber und Worker sind, entscheidet kein Ergebnis. */
struct Frist { int64_t ende = uptime() + 30000; bool laeuft() const { return uptime() < ende; } };
static int dateien(const std::string& ordner, const char* teil) {
    int n = 0; DIR* d = opendir(ordner.c_str()); if (!d) return -1;
    while (dirent* e = readdir(d)) if (strstr(e->d_name, teil)) n++;
    closedir(d); return n;
}
struct Zaehlnetz : p2::Netz {
    std::atomic<int>* kacheln; std::string daten; int warteMs;
    int get(const std::string& url, std::vector<uint8_t>& body, uint64_t& n) override {
        if (url == p2::Kachelcache::kTileJson) { std::string j = "{\"tiles\":[\"https://tiles.openfreemap.org/t/{z}/{x}/{y}\"]}"; body.assign(j.begin(), j.end()); n = body.size(); return 200; }
        ++*kacheln; std::this_thread::sleep_for(std::chrono::milliseconds(warteMs));
        body.assign(daten.begin(), daten.end()); n = body.size(); return 200;
    }
};
}  // namespace k2221

static void karte2221Tests(const std::string& tmp) {
    using namespace k2221; using c222::ablegen;
    if (!flowGl()) { check(false, "2.22.1 Karte: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.22.1 Karte: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef win = g.makeTarget(1280, 720, 0);
    TopService& T = TopService::get();
    const std::string leerRoot = tmp + "/k2221/leer", root = tmp + "/k2221/cache", dicht = tmp + "/k2221/dicht";
    p2::ordner_anlegen(leerRoot + "/omt"); p2::ordner_anlegen(root + "/omt"); p2::ordner_anlegen(dicht + "/omt");
    MapService::get().setIndex("", 0, "");
    auto frisch = [&](const std::string& r) { T.testHolen = nullptr; T.testNetzErlaubt = nullptr; T.testRoot = [r] { return r; }; T.sync = true; T.trim(); };

    // ================================================================ M1: jeder Massstab hat Kacheln
    check(TopService::zoomFuer(MiniCam::KMIN) == draufsicht::ZOOM && TopService::zoomFuer(MiniCam::HAUS_K) == draufsicht::ZOOM && TopService::zoomFuer(MiniCam::HAUS_K * 1.01) == draufsicht::ZOOM_GROB
          && TopService::zoomFuer(MiniCam::KMAX) == draufsicht::ZOOM_GROB && TopService::GROB_AB == MiniCam::HAUS_K,
          "2.22.1 M1: feine Kacheln bis 6 m je Rasterpunkt, darueber die grobe Stufe");
    {
        frisch(leerRoot);
        // Ausschnitt wie Painter::miniTop: Kartenfenster plus 12 % Rand. Jede Familie, kleine Karte und Vollbild, jeder Massstab.
        int faelle = 0, zuViel = 0, leer = 0, andereStufe = 0, luecke = 0, maxKacheln = 0; int64_t now = 1000;
        for (double lat : {0.0, 30.0, 48.5, 55.0, 60.0}) {
            LocalPlane plane; plane.set(lat, 9.0);
            for (int f = 0; f < FAM_COUNT; f++) for (int big = 0; big < 2; big++) {
                const MiniFrame& mf = miniFrame(f, big != 0);
                std::vector<double> ks; for (double k = MiniCam::KMIN; k < MiniCam::KMAX; k *= 1.19) ks.push_back(k);
                ks.push_back(MiniCam::HAUS_K); ks.push_back(MiniCam::HAUS_K * 1.001); ks.push_back(MiniCam::KMAX);
                for (double kk : ks) for (double versatz : {0.0, 611.0}) {   // auch mitten auf einer Kachelgrenze
                    const double k = kk / 1.25, mg = 0.12 * (mf.r - mf.l) * k + 30, cE = versatz, cN = -versatz;
                    std::vector<TopService::Tile> out; TopService::Sicht si;
                    const int m = T.view(plane, cE + (mf.l - mf.px) * k - mg, -cN + (mf.t - mf.py) * k - mg, cE + (mf.r - mf.px) * k + mg, -cN + (mf.b - mf.py) * k + mg, TopService::zoomFuer(kk), now += 10, out, &si);
                    faelle++; maxKacheln = std::max(maxKacheln, m);
                    if (m > TopService::MAX_VIEW) zuViel++;
                    if (m <= 0) leer++;
                    if (si.zoom != TopService::zoomFuer(kk)) andereStufe++;
                    if ((int)si.luecken.size() != m) luecke++;
                }
            }
        }
        check(faelle > 500 && leer == 0 && zuViel == 0, "2.22.1 M1: kein Ausschnitt ist 'zu gross' – jeder Massstab jeder Karte fragt 1 bis " + std::to_string(TopService::MAX_VIEW) + " Kacheln an (" + std::to_string(faelle) + " Faelle, hoechstens " + std::to_string(maxKacheln) + ")");
        check(andereStufe == 0 && luecke == 0, "2.22.1 M1: bis 60 Grad Breite gilt die Stufe des Massstabs (Gebaeude bis 6 m je Rasterpunkt), jede fehlende Kachel ist als Luecke benannt (" + std::to_string(andereStufe) + ")");
        // sehr hohe Breite: die feine Stufe passt nicht mehr -> grobe Stufe statt "nichts"
        LocalPlane pol; pol.set(78.0, 15.0); const MiniFrame& mf = miniFrame(0, true); const double k = 6.0 / 1.25, mg = 0.12 * (mf.r - mf.l) * k + 30;
        std::vector<TopService::Tile> out; TopService::Sicht si;
        const int m = T.view(pol, (mf.l - mf.px) * k - mg, (mf.t - mf.py) * k - mg, (mf.r - mf.px) * k + mg, (mf.b - mf.py) * k + mg, draufsicht::ZOOM, now += 10, out, &si);
        check(m > 0 && m <= TopService::MAX_VIEW && si.zoom == draufsicht::ZOOM_GROB, "2.22.1 M1: passt die feine Stufe nicht (78 Grad Breite), gilt die grobe – nie 'nichts' (" + std::to_string(m) + ")");
    }
    // Erfundene Kacheln: grobe Stufe mit Wasser rund um den Ursprung, feine Stufe mit Gebaeuden nur nordoestlich davon
    for (int x = 2046; x <= 2049; x++) for (int y = 2046; y <= 2049; y++) schreibe(root, 12, x, y, kachel(0, 0, 0, 0, 0, true));
    for (int x = 8188; x <= 8195; x++) for (int y = 8188; y <= 8195; y++) schreibe(root, 14, x, y, x == 8192 && y == 8191 ? kachel(12, 200, 2600, 110, 70, false) : LEER);
    for (int f = 0; f < FAM_COUNT; f++) {
        const std::string nm = std::string(FAM_NAME[f]) + " 2.22.1 ";
        frisch(root); homePosReset(); car().reset();
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.setPreviewClock("06:27");
        homePosSet(elapsed(), 0.0009, 0.0012, 0, -1, 3);
        auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); return readTarget(win.get()); };
        bild(); bild();
        p.openMap(); bild(); p.mini.switchT0 = uptime() - 200; std::vector<uint8_t> nah = bild();
        int haeuser = 0; for (auto& k : p.mini.top) haeuser += k->haeuser;
        check(p.mode == Painter::MAP && p.mini.topZoom == draufsicht::ZOOM && haeuser == 144 && p.mini.topMissing == 0, nm + "M1: Vollbild im Stadtmassstab aus den feinen Kacheln mit Gebaeuden (" + std::to_string(haeuser) + ")");
        // Schritt fuer Schritt herauszoomen bis zum Anschlag: in jedem Schritt Kacheln, nichts fehlt, kein Statustext
        bool immer = true; int schritte = 0, grob = 0; std::string wo;
        std::vector<uint8_t> weit;
        while (p.mini.cam.k < MiniCam::KMAX - 1e-9 && schritte < 40) {
            p.miniZoom(1.3); weit = bild(); schritte++;
            const bool ok = !p.mini.top.empty() && p.mini.topMissing == 0 && p.miniStatus(false).empty() && p.mini.topZoom == TopService::zoomFuer(p.mini.cam.k) && p.mini.bild.da;
            if (!ok) { immer = false; wo += std::to_string(p.mini.cam.k) + " "; }
            if (p.mini.topZoom == draufsicht::ZOOM_GROB) grob++;
        }
        check(immer && grob >= 3 && p.mini.cam.k == MiniCam::KMAX, nm + "M1: beim Herauszoomen bis zum Anschlag hat jeder Schritt Kacheln und kein Statuswort (" + std::to_string(schritte) + " Schritte, " + std::to_string(grob) + " grob; Ausfall bei: " + wo + ")");
        ablegen("weit", f, weit);
        // Das Bild zeigt die grobe Kachel wirklich (Wasserflaeche): gegen denselben Ausschnitt ohne Kacheln
        const MiniFrame& bf = miniFrame(f, true);
        {
            frisch(leerRoot);
            Painter q(g, F); q.prefs.family = f; q.prefs.theme = 2; q.prefs.flow = FLOW_OFF; q.miniSync = true; q.setPreviewClock("06:27");
            auto leerBild = [&]() { Canvas c(g, 1280, 720, win.get()); q.draw(c, 1280, 720, true, 0); return readTarget(win.get()); };
            leerBild(); leerBild(); q.openMap(); leerBild(); q.mini.switchT0 = uptime() - 200; leerBild();
            const std::string nahStatus = q.miniStatus(false);
            while (q.mini.cam.k < MiniCam::KMAX - 1e-9) q.miniZoom(1.3);
            std::vector<uint8_t> ohne = leerBild(); ohne = leerBild();
            const int d = diffRegion(ohne, weit, (int)bf.l + 4, (int)bf.t + 4, (int)bf.r - 4, (int)bf.b - 4);
            check(q.mini.top.empty() && q.mini.topMissing > 0 && d > 20000, nm + "M1: die weit herausgezoomte Karte zeigt Karteninhalt (" + std::to_string(d) + " Bildpunkte anders als ohne Kacheln)");
            check(q.miniStatus(false) == nahStatus, nm + "M1: der Massstab aendert die Diagnose nicht (ohne jede Kachel nah '" + nahStatus + "', weit '" + q.miniStatus(false) + "')");
            frisch(root);
        }
        // zurueck in den Stadtmassstab: die Gebaeude sind wieder da
        while (p.mini.cam.k > 2.0) p.miniZoom(1 / 1.3);
        bild(); haeuser = 0; for (auto& k : p.mini.top) haeuser += k->haeuser;
        check(p.mini.topZoom == draufsicht::ZOOM && haeuser == 144 && p.mini.topMissing == 0, nm + "M1: wieder hineingezoomt sind die Gebaeude zurueck");
        p.closeMap();
    }
    // ---- Ersatz: fehlt die Stufe des Ausschnitts, fuellen geladene Kacheln der anderen Stufe genau die Luecken
    {
        const std::string r2 = tmp + "/k2221/ersatz"; p2::ordner_anlegen(r2 + "/omt");
        for (int x = 8190; x <= 8193; x++) for (int y = 8189; y <= 8193; y++) schreibe(r2, 14, x, y, x == 8192 && y == 8191 ? kachel(12, 200, 2600, 110, 70, false) : LEER);
        frisch(r2);
        LocalPlane plane; plane.set(0, 0);
        std::vector<TopService::Tile> out; TopService::Sicht si; int64_t now = 5000;
        // grober Ausschnitt (6 km um den Ursprung): keine grobe Kachel im Zwischenspeicher
        int m = T.view(plane, -3000, -3000, 3000, 3000, draufsicht::ZOOM_GROB, now, out, &si);
        int fein = 0, haeuser = 0; for (auto& k : out) { fein += k->z == draufsicht::ZOOM; haeuser += k->haeuser; }
        check(m == 4 && si.luecken.size() == 4 && fein == (int)out.size() && fein == 9 && haeuser == 144, "2.22.1 M1: fehlt die grobe Stufe, dienen die feinen Kacheln um die Mitte als Ersatz (" + std::to_string(fein) + " Kacheln, " + std::to_string(m) + " Luecken)");
        // Ersatz zeichnet nur in Luecken
        TopAuftrag a; a.l = -3000; a.r = 3000; a.t = -3000; a.b = 3000; a.sx = 0.1; a.ox = 300; a.oy = 300; a.zoom = draufsicht::ZOOM_GROB; for (auto& q : a.farbe) q = 0xFF336699;
        std::vector<GfxVertex> ecken;
        a.luecken = si.luecken; TopService::baue(a, out, ecken); const size_t inLuecke = ecken.size();
        a.luecken.clear(); TopService::baue(a, out, ecken); const size_t ohneLuecke = ecken.size();
        a.luecken = {TopRect{-2900, 100, -2000, 2900}}; TopService::baue(a, out, ecken); const size_t andereLuecke = ecken.size();   // Luecke im Suedwesten, Gebaeude im Nordosten
        check(inLuecke == 144 * 6 && ohneLuecke == 0 && andereLuecke == 0, "2.22.1 M1: Ersatzkacheln zeichnen nur in die Luecken der Stufe (" + std::to_string(inLuecke) + "/" + std::to_string(ohneLuecke) + "/" + std::to_string(andereLuecke) + " Ecken)");
        // die grobe Kachel des Nordostens kommt nach: ihre Luecke schliesst sich, der Ersatz dort entfaellt
        schreibe(r2, 12, 2048, 2047, kachel(0, 0, 0, 0, 0, true));
        m = T.view(plane, -3000, -3000, 3000, 3000, draufsicht::ZOOM_GROB, now + TopService::RETRY_MS - 1, out, &si);
        const bool nochNicht = m == 4;
        m = T.view(plane, -3000, -3000, 3000, 3000, draufsicht::ZOOM_GROB, now + TopService::RETRY_MS, out, &si);
        int grob = 0; for (auto& k : out) grob += k->z == draufsicht::ZOOM_GROB;
        a.luecken = si.luecken; TopService::baue(a, out, ecken);
        size_t ausErsatz = 0; { std::vector<TopService::Tile> nurFein; for (auto& k : out) if (k->z == draufsicht::ZOOM) nurFein.push_back(k); std::vector<GfxVertex> e2; TopService::baue(a, nurFein, e2); ausErsatz = e2.size(); }
        check(nochNicht && m == 3 && grob == 1 && si.luecken.size() == 3 && !ecken.empty() && ausErsatz == 0,
              "2.22.1 M1/M3: eine nachgeladene Kachel wird nach " + std::to_string(TopService::RETRY_MS) + " ms gefunden, ihre Luecke schliesst sich (" + std::to_string(m) + " fehlen, Ersatz dort " + std::to_string(ausErsatz) + " Ecken)");
    }

    // ================================================================ M3: Wiederholung mit Rueckzug, getrennte Worker
    {
        frisch(leerRoot);
        LocalPlane plane; plane.set(0, 0);
        std::atomic<int> aufrufe{0};
        // (a) kein Netz (Abruf scheitert): zehn Minuten lang jede Sekunde ein Bild der Karte
        T.testHolen = [&](const std::string&, std::vector<uint8_t>&, uint64_t&) { ++aufrufe; return -1; };
        std::vector<TopService::Tile> out; int a0 = T.abrufe(), r0 = T.reads(); std::vector<int64_t> zeiten; int letzte = a0;
        for (int64_t now = 0; now <= 600000; now += 1000) {
            T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, 100000 + now, out);
            if (T.abrufe() != letzte) { zeiten.push_back(now / 1000); letzte = T.abrufe(); }
        }
        std::string z; for (int64_t s : zeiten) z += std::to_string((long long)s) + " ";
        bool waechst = zeiten.size() >= 6; for (size_t i = 2; i < zeiten.size() && i < 6; i++) waechst = waechst && zeiten[i] - zeiten[i - 1] > zeiten[i - 1] - zeiten[i - 2];
        check(zeiten.size() >= 8 && zeiten.size() <= 14 && waechst && zeiten.back() - zeiten[zeiten.size() - 2] <= TopService::NETZ_MAX_MS / 1000 + TopService::RETRY_MS / 1000,
              "2.22.1 M3: ohne Netz zieht sich der Abruf zurueck (in 10 min " + std::to_string(zeiten.size()) + " Versuche statt 600: Sekunde " + z + ")");
        check(T.reads() - r0 <= 600000 / TopService::RETRY_MS + 1 + (int)zeiten.size(), "2.22.1 M3: der Blick in den Zwischenspeicher wiederholt sich hoechstens alle " + std::to_string(TopService::RETRY_MS) + " ms (" + std::to_string(T.reads() - r0) + " Leseversuche in 10 min)");
        // (b) der Dienst lehnt ab (404): seltener, bis 32 min Pause
        frisch(leerRoot); aufrufe = 0;
        T.testHolen = [&](const std::string& url, std::vector<uint8_t>& body, uint64_t& n) {
            if (url == p2::Kachelcache::kTileJson) { std::string j = "{\"tiles\":[\"https://tiles.openfreemap.org/t/{z}/{x}/{y}\"]}"; body.assign(j.begin(), j.end()); n = body.size(); return 200; }
            ++aufrufe; return 404; };
        a0 = T.abrufe(); r0 = T.reads();
        for (int64_t now = 0; now <= 3600000; now += 1000) T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, 900000 + now, out);
        check(aufrufe >= 5 && aufrufe <= 8 && T.abrufe() - a0 == aufrufe, "2.22.1 M3: eine abgelehnte Kachel wird in einer Stunde " + std::to_string(aufrufe.load()) + "-mal angefragt (30 s, dann doppelt bis 32 min)");
        check(T.reads() - r0 <= 2 * aufrufe + 2, "2.22.1 M3: dazwischen auch kein staendiges Nachsehen im Zwischenspeicher (" + std::to_string(T.reads() - r0) + ")");
        remove((leerRoot + "/omt/vorlage.txt").c_str());
        // (c) Abruf nicht erlaubt: kein einziger Versuch
        frisch(leerRoot); aufrufe = 0; T.testHolen = [&](const std::string&, std::vector<uint8_t>&, uint64_t&) { ++aufrufe; return -1; }; T.testNetzErlaubt = [] { return false; };
        for (int64_t now = 0; now <= 60000; now += 1000) T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, 5000000 + now, out);
        check(aufrufe == 0, "2.22.1 M3: ohne Erlaubnis (Karte nicht sichtbar, 3D-Fahrt aus) kein Abruf");
        // ... und dann meldet die Sicht auch kein Laden (Vollbildkarte: nicht "werden geladen"), nur die naechste Nachschau
        {
            frisch(leerRoot); T.sync = false; T.testNetzErlaubt = [] { return false; };
            TopService::Sicht si; int64_t now = uptime(); bool erst = false, spaeter = false, frist = true; int m = 0;
            m = T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, now, out, &si); erst = si.laedt; frist = si.naechst > 0 && si.naechst <= TopService::RETRY_MS;
            T.ruhe();
            for (int i = 1; i <= 12; i++) {
                m = T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, now + i * 1000, out, &si); spaeter = spaeter || si.laedt; T.ruhe();
                frist = frist && si.naechst > 0 && si.naechst <= TopService::RETRY_MS;
            }
            check(m == 1 && erst && !spaeter, "2.22.1 M1: ohne Abruf-Erlaubnis meldet die Karte nach dem ersten Nachsehen kein Laden mehr");
            (void)frist;
            // Stand = kein Bild: Solange im Zwischenspeicher nichts dazukommt, sieht die Karte nicht erneut nach und weckt kein Bild
            const int r1 = T.reads(); bool ruht = true;
            for (int i = 13; i <= 80; i++) { T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, now + i * 1000, out, &si); T.ruhe(); ruht = ruht && si.naechst == INT64_MAX && !si.laedt; }
            check(T.reads() == r1 && ruht, "2.22.1 M3: ohne Abruf-Erlaubnis und ohne neue Dateien ruht die fehlende Kachel (" + std::to_string(T.reads() - r1) + " Leseversuche in 68 s, keine Weckfrist)");
            // kommt im Zwischenspeicher etwas dazu (die 3D-Fahrt hat geladen), wird wieder nachgesehen – und die Kachel gefunden
            schreibe(leerRoot, 14, 8192, 8192, LEER);
            m = T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, now + 81000, out, &si); T.ruhe();
            m = T.view(plane, 10, 10, 60, 60, draufsicht::ZOOM, now + 81100, out, &si);
            check(T.reads() == r1 + 1 && m == 0 && out.size() == 1, "2.22.1 M3: sobald im Zwischenspeicher etwas dazukommt, sieht die Karte wieder nach und findet die Kachel");
            remove(pfad(leerRoot, 14, 8192, 8192).c_str());
            T.sync = true;
        }
    }
    {   // (d) ein haengender Abruf haelt weder das Lesen vorhandener Kacheln noch das Kartenbild auf (echte Worker)
        const std::string r3 = tmp + "/k2221/worker"; p2::ordner_anlegen(r3 + "/omt");
        schreibe(r3, 14, 8192, 8191, kachel(12, 200, 2600, 110, 70, false));          // vorhanden
        const std::string spaet = kachel(3, 1000, 1000, 300, 200, false);              // 8191/8191 fehlt und kommt aus dem "Netz"
        frisch(r3); T.sync = false;
        std::mutex mu; std::condition_variable cv; bool frei = false; std::atomic<bool> haengt{false}; std::atomic<int> geholt{0};
        T.testHolen = [&](const std::string& url, std::vector<uint8_t>& body, uint64_t& n) {
            if (url == p2::Kachelcache::kTileJson) { std::string j = "{\"tiles\":[\"https://tiles.openfreemap.org/t/{z}/{x}/{y}\"]}"; body.assign(j.begin(), j.end()); n = body.size(); return 200; }
            haengt = true; { std::unique_lock<std::mutex> l(mu); cv.wait_for(l, std::chrono::seconds(90), [&] { return frei; }); }
            ++geholt; body.assign(spaet.begin(), spaet.end()); n = body.size(); return 200; };
        LocalPlane plane; plane.set(0, 0);
        std::vector<TopService::Tile> out; TopService::Sicht si; int m = -1;
        const int64_t t0 = uptime();
        auto sicht = [&] { m = T.view(plane, -200, -1200, 300, -10, draufsicht::ZOOM, uptime(), out, &si); };   // zwei Kacheln: 8191/8191 und 8192/8191
        for (Frist z; z.laeuft();) { sicht(); if (haengt && out.size() == 1) break; c221::nap(10); }
        const bool gelesen = haengt && out.size() == 1 && m == 1 && si.laedt;
        TopAuftrag a; a.key = 77; a.l = -200; a.r = 300; a.t = -1200; a.b = -10; a.sx = 1; a.ox = 200; a.oy = 1200; a.zielW = 500; a.zielH = 1190; a.luecken = si.luecken; for (auto& q : a.farbe) q = 0xFF336699;
        const uint64_t nr = T.bild(0, a, out); std::shared_ptr<const TopBild> b;
        for (Frist z; z.laeuft();) { b = T.fertig(0); if (b && b->nr == nr) break; c221::nap(10); }
        const int64_t dauer = uptime() - t0;
        check(gelesen && b && b->nr == nr && b->key == 77 && !b->v.empty() && geholt == 0, "2.22.1 M3: waehrend ein Abruf haengt, wird die vorhandene Kachel gelesen und das Kartenbild gerechnet (" + std::to_string((long long)dauer) + " ms)");
        { std::lock_guard<std::mutex> l(mu); frei = true; } cv.notify_all();
        for (Frist z; z.laeuft();) { sicht(); if (m == 0) break; c221::nap(10); }
        std::vector<uint8_t> datei;
        check(m == 0 && out.size() == 2 && geholt == 1 && p2::datei_lesen(pfad(r3, 14, 8191, 8191), datei) && datei.size() == spaet.size(), "2.22.1 M3: die abgerufene Kachel erscheint danach und liegt im Zwischenspeicher");
        T.ruhe(); T.sync = true;
    }

    // ================================================================ M4: dieselbe Kachel wird nie doppelt geladen
    {
        const std::string r4 = tmp + "/k2221/doppelt"; p2::ordner_anlegen(r4 + "/omt");
        std::atomic<int> abrufe{0};
        Zaehlnetz n1, n2; n1.kacheln = n2.kacheln = &abrufe; n1.daten = n2.daten = kachel(3, 1000, 1000, 300, 200, false); n1.warteMs = n2.warteMs = 150;
        p2::Kachelcache c1, c2; c1.init(r4, &n1); c2.init(r4, &n2);       // wie Welt-Lader und Karte: zwei Zugaenge, ein Ordner
        std::vector<uint8_t> b1, b2; int s1 = -9, s2 = -9;
        std::thread t1([&] { s1 = c1.lade(14, 8000, 8000, b1); }), t2([&] { s2 = c2.lade(14, 8000, 8000, b2); });
        t1.join(); t2.join();
        check(abrufe == 1 && b1.size() == n1.daten.size() && b2 == b1 && ((s1 == 1 && s2 == 0) || (s1 == 0 && s2 == 1)),
              "2.22.1 M4: zwei Lader derselben Kachel -> ein Abruf, der zweite liest die Datei des ersten (" + std::to_string(abrufe.load()) + " Abrufe, Status " + std::to_string(s1) + "/" + std::to_string(s2) + ")");
        // gleichzeitiges Schreiben derselben Datei: immer ein vollstaendiger Inhalt, keine Zwischendatei bleibt liegen
        const std::string ziel = r4 + "/omt/14/8000/8001.mvt"; const std::vector<uint8_t> A(3000, 'a'), B(9000, 'b');
        std::atomic<bool> halb{false}, ende{false};
        std::thread leser([&] { std::vector<uint8_t> d; while (!ende) { if (p2::datei_lesen(ziel, d) && !d.empty()) { const bool ok = (d.size() == A.size() && d == A) || (d.size() == B.size() && d == B); if (!ok) halb = true; } } });
        std::thread w1([&] { for (int i = 0; i < 300; i++) p2::datei_schreiben(ziel, A); }), w2([&] { for (int i = 0; i < 300; i++) p2::datei_schreiben(ziel, B); });
        w1.join(); w2.join(); ende = true; leser.join();
        check(!halb && dateien(r4 + "/omt/14/8000", ".tmp") == 0 && dateien(r4 + "/omt/14/8000", ".mvt") == 2, "2.22.1 M4: gleichzeitiges Schreiben derselben Kachel hinterlaesst nie eine halbe Datei und keine Zwischendatei");
    }

    // ================================================================ H3: Kartenbild in Streifen
    // Dichte Kachel: 120 x 120 Gebaeude auf 720 m Kantenlaenge rund um das Auto
    for (int x = 8190; x <= 8194; x++) for (int y = 8189; y <= 8193; y++) schreibe(dicht, 14, x, y, x == 8192 && y == 8191 ? kachel(120, 0, 2890, 10, 6, false) : LEER);
    {
        frisch(dicht);
        LocalPlane plane; plane.set(0, 0);
        std::vector<TopService::Tile> out; int64_t now = 7000;
        const int m = T.view(plane, 0, -720, 720, 0, draufsicht::ZOOM, now, out);
        int tris = 0; for (auto& k : out) tris += (int)k->art.size() / 3;
        TopAuftrag a; a.l = 0; a.r = 720; a.t = -720; a.b = 0; a.sx = 0.5; a.ox = 0; a.oy = 360; a.zielW = 360; a.zielH = 360; for (auto& q : a.farbe) q = 0xFF336699;
        std::vector<GfxVertex> alle; TopService::baue(a, out, alle);
        auto b = TopService::rechne(a, out, 1);
        const int n = b->streifen(), fach = (a.zielH + TopService::STREIFEN_FAECHER - 1) / TopService::STREIFEN_FAECHER + 1;
        bool ordnung = n > 0 && b->y.size() == (size_t)n + 1 && b->ab.size() == (size_t)n + 1 && b->y[0] == 0 && b->y[n] == a.zielH && b->ab[0] == 0 && b->ab[n] == b->v.size();
        int groesster = 0, zuGross = 0; bool imStreifen = true;
        for (int i = 0; i < n && ordnung; i++) {
            ordnung = b->y[i + 1] > b->y[i] && b->ab[i + 1] >= b->ab[i] && (b->ab[i + 1] - b->ab[i]) % 3 == 0;
            const int t = (int)(b->ab[i + 1] - b->ab[i]) / 3; groesster = std::max(groesster, t);
            if (t > TopService::STREIFEN_DREIECKE && b->y[i + 1] - b->y[i] > fach) zuGross++;
            for (uint32_t j = b->ab[i]; j < b->ab[i + 1]; j += 3) {      // jedes Dreieck eines Streifens beruehrt dessen Zeilen
                const float y0 = std::min({b->v[j].y, b->v[j + 1].y, b->v[j + 2].y}), y1 = std::max({b->v[j].y, b->v[j + 1].y, b->v[j + 2].y});
                if (y1 < b->y[i] - 2 || y0 > b->y[i + 1] + 2) imStreifen = false;
            }
        }
        check(m == 0 && tris >= 28000 && alle.size() / 3 >= 28000, "2.22.1 H3: dichte Pruefkachel (" + std::to_string(tris) + " Dreiecke, davon " + std::to_string(alle.size() / 3) + " im Ausschnitt)");
        check(ordnung && n >= 8 && zuGross == 0 && groesster <= TopService::STREIFEN_DREIECKE + 1500 && imStreifen && b->v.size() >= alle.size(),
              "2.22.1 H3: der Worker ordnet das Kartenbild in Streifen von hoechstens " + std::to_string(TopService::STREIFEN_DREIECKE) + " Dreiecken (" + std::to_string(n) + " Streifen, groesster " + std::to_string(groesster) + ")");
        TopAuftrag eins = a; eins.zielW = eins.zielH = 0; auto c1 = TopService::rechne(eins, out, 2);
        check(c1->streifen() == 1 && c1->v.size() == alle.size(), "2.22.1 H3: ohne Zielgroesse ein Streifen mit allen Ecken");
    }
    for (int f = 0; f < FAM_COUNT; f++) {
        const std::string nm = std::string(FAM_NAME[f]) + " 2.22.1 ";
        const MiniFrame& mf = miniFrame(f, false);
        const int kl = (int)mf.l + 8, kt = (int)mf.t + 70, kr = (int)mf.r - 8, kb = (int)mf.b - 8;
        // Vergleichsbild: alles in einem Zug (miniSync)
        frisch(dicht); homePosReset(); car().reset();
        std::vector<uint8_t> soll;
        {
            Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.setPreviewClock("06:27");
            homePosSet(elapsed(), 0.0028, 0.0028, 0, -1, 3);
            for (int i = 0; i < 3; i++) { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); }
            soll = readTarget(win.get()); ablegen("dicht-soll", f, soll);
            // M2: das Kartenbild geht verloren (GL-Kontext neu) – bei unveraendertem Inhalt entsteht es sofort wieder
            const int b0 = p.mini.bild.builds; p.mini.resetGl();
            { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); }
            std::vector<uint8_t> wieder = readTarget(win.get());
            check(p.mini.bild.da && p.mini.bild.builds == b0 + 1 && diffRegion(soll, wieder, kl, kt, kr, kb) == 0, nm + "M2: nach Verlust des Kartenbilds steht bei unveraendertem Inhalt sofort dasselbe Bild wieder");
        }
        // Wie in der App: Kacheln und Ecken vom Worker, ein Streifen je Bild
        frisch(dicht); T.sync = false;
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = false; p.setPreviewClock("06:27");
        homePosSet(elapsed(), 0.0028, 0.0028, 0, -1, 3);
        int tri = 0;
        auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); tri = c.triangles; return readTarget(win.get()); };
        std::vector<uint8_t> ist;
        for (Frist z; z.laeuft() && !(p.mini.bild.da && p.mini.topMissing == 0 && p.mini.bild.key == p.mini.bild.jobKey && !p.mini.bild.bau);) { ist = bild(); c221::nap(10); }
        ist = bild(); ist = bild(); const int ruheTri = tri;
        check(p.mini.bild.da && diffRegion(soll, ist, kl, kt, kr, kb) == 0, nm + "H3: das Kartenbild vom Worker ist bildpunktgleich mit dem in einem Zug gebauten (" + std::to_string(diffRegion(soll, ist, kl, kt, kr, kb)) + ")");
        // Neuaufbau bei sichtbarem Bild (Inhalt veraltet): Streifen fuer Streifen, das sichtbare Bild bleibt bis zum Tausch
        const int b0 = p.mini.bild.builds, s0 = p.mini.bild.streifen; p.mini.bild.key = 0; p.mini.bild.jobKey = 0;
        int bilder = 0, maxTri = 0, maxStreifenJeBild = 0, geaendertVorTausch = 0, bauBilder = 0;
        for (Frist z; z.laeuft() && p.mini.bild.builds == b0;) {
            const int sv = p.mini.bild.streifen; std::vector<uint8_t> jetzt = bild(); bilder++;
            const int ds = p.mini.bild.streifen - sv; maxStreifenJeBild = std::max(maxStreifenJeBild, ds); if (ds) { bauBilder++; maxTri = std::max(maxTri, tri); }
            if (p.mini.bild.builds == b0 && diffRegion(ist, jetzt, kl, kt, kr, kb) != 0) geaendertVorTausch++;
            if (!ds) c221::nap(5);
        }
        std::vector<uint8_t> neu = bild();
        const int streifen = p.mini.bild.streifen - s0;
        check(p.mini.bild.builds == b0 + 1 && streifen >= 3 && maxStreifenJeBild == 1 && bauBilder == streifen, nm + "H3: der Neuaufbau verteilt sich auf ein Bild je Streifen (" + std::to_string(streifen) + " Streifen in " + std::to_string(bauBilder) + " Bildern)");
        check(maxTri - ruheTri <= TopService::STREIFEN_DREIECKE + 1500, nm + "H3: kein Bild traegt mehr als einen Streifen zusaetzlich (" + std::to_string(maxTri - ruheTri) + " Dreiecke ueber dem Ruhebild mit " + std::to_string(ruheTri) + ")");
        check(geaendertVorTausch == 0 && diffRegion(soll, neu, kl, kt, kr, kb) == 0, nm + "H3: waehrend des Aufbaus bleibt das sichtbare Bild stehen; das fertige ist bildpunktgleich mit dem in einem Zug gebauten (" + std::to_string(geaendertVorTausch) + "/" + std::to_string(diffRegion(soll, neu, kl, kt, kr, kb)) + ")");
        // M2 im echten Pfad: Kartenbild verloren, Schluessel unveraendert -> es kommt von selbst wieder
        p.mini.resetGl();
        const bool weg = !p.mini.bild.da && !p.mini.bild.vorn;
        for (Frist z; z.laeuft();) { ist = bild(); if (p.mini.bild.da && !p.mini.bild.bau) break; c221::nap(10); }
        ist = bild();
        check(weg && p.mini.bild.da && diffRegion(soll, ist, kl, kt, kr, kb) == 0, nm + "M2: nach Verlust des Kartenbilds (Worker-Pfad, unveraenderter Schluessel) erholt sich die Karte von selbst (" + std::to_string(diffRegion(soll, ist, kl, kt, kr, kb)) + ")");
        // 20 m Fahrt: verschieben ohne Neuaufbau, kein Kartendreieck im Bild
        const int b1 = p.mini.bild.builds;
        homePosSet(elapsed() + 5, 0.0028, 0.0028 + 0.0001, 0, -1, 3); bild(); bild();
        check(p.mini.bild.builds == b1 && tri <= ruheTri + 50, nm + "H3: 11 m Fahrt verschieben das Kartenbild ohne Neuaufbau (" + std::to_string(tri) + " Dreiecke)");
        T.ruhe(); T.sync = true;
    }

    // ================================================================ B1/B3: Wechsel kleine Karte <-> Vollbildkarte, Rueckkehr
    // Kein Bild mit Kartenrahmen ohne Karteninhalt, kein Neubau beim erneuten Oeffnen, kein Warten auf den Worker.
    // Unabhaengig von Rechner und GL-Treiber: (1) Gemessen werden gefuellte Felder (24 x 24 Bildpunkte), nicht die Staerke der Kanten –
    // vertritt die Vollbildkarte kurz die kleine, ist sie in ihren eigenen, kontrastaermeren Farben gezeichnet. (2) Der Standort ist in
    // jedem Bild frisch; sonst erschiene nach 10 s die Zeile "Letzter Standort" in der Messflaeche. (3) Die Phase des Wechsels gibt der
    // Test vor, die Ruhe stellt er fest, statt Bilder zu zaehlen. Zweiter Durchgang: Der Worker braucht je Kachel und Bild 80 ms.
    const std::string voll = tmp + "/k2221/voll"; p2::ordner_anlegen(voll + "/omt");   // ueberall Haeuser, damit jede Luecke im Rahmen auffaellt
    for (int x = 8188; x <= 8196; x++) for (int y = 8187; y <= 8195; y++) schreibe(voll, 14, x, y, kachel(60, 0, 0, 68, 51, false));
    for (int f = 0; f < FAM_COUNT; f++) for (int warte : {0, 80}) {
        const std::string nm = std::string(FAM_NAME[f]) + " 2.22.1 " + (warte ? "(langsamer Worker) " : "");
        const MiniFrame &mf = miniFrame(f, false), &bf = miniFrame(f, true);
        frisch(voll); T.sync = false; T.testWarte = warte; homePosReset(); car().reset();
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = false; p.setPreviewClock("06:27");
        int aufrufe = 0;
        auto bild = [&]() { homePosSet(elapsed(), 0.0028, 0.0028, 0, -1, 3); Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); aufrufe = c.drawCalls; return readTarget(win.get()); };
        // Felder im Rechteck: gefuellt, wenn mindestens ein Viertel der Bildpunkte von der haeufigsten Farbe des Felds abweicht. Die Haeuser
        // der Testkacheln bedecken 56 %, im Abstand eines Felds; eine leere Flaeche hat 0 %, zwei sich kreuzende Rasterlinien 8 %. (readTarget liefert die Zeilen von unten.)
        auto felder = [&](const std::vector<uint8_t>& px, float l, float t, float r, float b) {
            std::vector<char> v;
            for (int y0 = (int)t; y0 + 24 <= (int)b; y0 += 24) for (int x0 = (int)l; x0 + 24 <= (int)r; x0 += 24) {
                std::map<uint32_t, int> farben; uint32_t grund = 0; int meist = 0, anders = 0;
                for (int y = y0; y < y0 + 24; y++) for (int x = x0; x < x0 + 24; x++) { uint32_t c; memcpy(&c, &px[((size_t)(719 - y) * 1280 + x) * 4], 4); const int n = ++farben[c]; if (n > meist) { meist = n; grund = c; } }
                for (const auto& c : farben) {
                    int d = 0; for (int i = 0; i < 24; i += 8) d += std::abs((int)(c.first >> i & 255) - (int)(grund >> i & 255));
                    if (d > 5) anders += c.second;
                }
                v.push_back(anders * 4 >= 24 * 24);
            }
            return v; };
        auto anteil = [](const std::vector<char>& v) { int n = 0; for (char x : v) n += x; return v.empty() ? 0 : n * 100 / (int)v.size(); };
        auto klein = [&](const std::vector<uint8_t>& px) { return felder(px, mf.l + 8, mf.t + 70, mf.r - 8, mf.b - 8); };
        // Prozent der Felder, die im fertigen Bild gefuellt sind und es auch hier sind
        auto davon = [](const std::vector<char>& ist, const std::vector<char>& fertig) { int n = 0, da = 0; for (size_t i = 0; i < fertig.size(); i++) if (fertig[i]) { n++; da += ist[i]; } return n ? da * 100 / n : 0; };
        bool stets = true;   // jede Ruhe wurde erreicht
        auto fertig = [&] { const KartenBild& B = p.mode == Painter::MAP ? p.mini.gross : p.mini.bild; return !p.mapSwitching && p.mini.topMissing == 0 && B.da && !B.bau; };
        auto ruhig = [&] {
            std::vector<uint8_t> r; int still = 0;
            for (const int64_t ende = uptime() + 30000; still < 3 && uptime() < ende;) {
                T.ruhe();                                               // der Worker hat alles Bestellte abgeliefert
                const KartenBild& B = p.mode == Painter::MAP ? p.mini.gross : p.mini.bild; const uint64_t job = B.jobKey; const int n = B.builds, st = B.streifen;
                r = bild(); still = fertig() && B.jobKey == job && B.builds == n && B.streifen == st ? still + 1 : 0;
            }
            stets = stets && still >= 3; return r; };
        // Ablauf: kleinster Anteil gefuellter Felder im wandernden Rahmen (neben der Projektionsmitte) und im Rahmen der kleinen Karte,
        // solange er frei liegt; danach jedes Bild der kleinen Karte, bis sie ruht.
        struct Ablauf { int kern = 1 << 30, frei = 1 << 30, wechselBilder = 0; std::vector<std::vector<char>> heim; };
        auto wechsel = [&](bool auf) {
            Ablauf a; if (auf) p.openMap(); else p.closeMap();
            int danach = 0;
            for (const int64_t ende = uptime() + 30000; uptime() < ende;) {
                if (a.wechselBilder < 15 && !danach) p.mini.switchT0 = uptime() - a.wechselBilder * 10;   // Phase vorgeben, auf jedem Rechner dieselbe
                std::vector<uint8_t> px = bild();
                if (p.mapSwitching) {
                    a.wechselBilder++;
                    const float u = clampv((p.bildzeit() - p.mini.switchT0) / (float)Painter::MAP_SWITCH_MS, 0.f, 1.f), e = u * u * (3 - 2 * u); float q[4]; Painter::mapSwitchRect(f, auf ? e : 1 - e, q);
                    // neben der Fahrzeugmarke (sie verdeckt am Ende die Mitte): linkes und rechtes Feld
                    const float w = q[2] - q[0], o = q[1] + (q[3] - q[1]) * .3f, u2 = q[3] - (q[3] - q[1]) * .3f;
                    a.kern = std::min(a.kern, std::min(anteil(felder(px, q[0] + w * .12f, o, q[0] + w * .36f, u2)), anteil(felder(px, q[2] - w * .36f, o, q[2] - w * .12f, u2))));
                    if (q[2] < mf.r - 60) a.frei = std::min(a.frei, anteil(felder(px, std::max(q[2] + 20, mf.l + 8), mf.t + 70, mf.r - 8, mf.b - 8)));
                } else {
                    danach++;
                    if (!auf) a.heim.push_back(klein(px)); else a.kern = std::min(a.kern, anteil(felder(px, bf.l + 200, bf.t + 120, bf.r - 200, bf.b - 120)));
                    const KartenBild& B = auf ? p.mini.gross : p.mini.bild;
                    if (danach >= 8 && fertig() && B.K == p.mini.cam.k) break;
                }
            }
            stets = stets && a.wechselBilder >= 5 && danach >= 8; return a; };
        auto heim = [&](const Ablauf& a, const std::vector<char>& fertigBild) { int m = 1 << 30; for (const auto& v : a.heim) m = std::min(m, davon(v, fertigBild)); return a.heim.empty() ? 0 : m; };
        auto pz = [](int n) { return std::to_string(n) + " %"; };
        bild(); check(anteil(felder(std::vector<uint8_t>((size_t)1280 * 720 * 4, 40), mf.l, mf.t, mf.r, mf.b)) == 0, nm + "B1: Messlatte, eine leere Flaeche hat kein gefuelltes Feld");
        const std::vector<char> soll = klein(ruhig());
        check(anteil(soll) == 100, nm + "B1: Messlatte, die kleine Karte hat ueberall Inhalt (" + pz(anteil(soll)) + ")");
        Ablauf a = wechsel(true);
        check(a.kern >= 95, nm + "B1: erstes Oeffnen, in jedem Bild steht Karte im wachsenden Rahmen (kleinster Anteil " + pz(a.kern) + ")");
        check(a.frei >= 95, nm + "B1: der Rahmen der kleinen Karte ist waehrend des Wechsels nie leer (" + pz(a.frei) + ")");
        ruhig(); check(p.mini.gross.da && p.mini.bild.da && !p.mini.bild.ziel, nm + "B1: im Vollbild bleibt das Bild der kleinen Karte stehen, ohne Zeichenziel");
        check(aufrufe <= 24, nm + "B3: die stehende Vollbildkarte braucht hoechstens 24 Zeichenaufrufe (" + std::to_string(aufrufe) + ")");
        const int kb = p.mini.bild.builds;
        a = wechsel(false); const std::vector<uint8_t> zurueck = bild();
        check(a.kern >= 95 && a.frei >= 95 && heim(a, soll) >= 95, nm + "B1: Schliessen, in jedem Bild steht Karte in beiden Rahmen (" + pz(a.kern) + "/" + pz(a.frei) + "/" + pz(heim(a, soll)) + ")");
        check(p.mini.bild.builds == kb && davon(klein(zurueck), soll) >= 95, nm + "B3: nach dem Schliessen steht das vorhandene Bild der kleinen Karte ohne Neubau");
        check(p.mini.gross.da && !p.mini.gross.ziel, nm + "B3: in HOME haelt die Vollbildkarte nur ihr fertiges Bild");
        ruhig();
        for (int runde = 0; runde < 2; runde++) {
            const int gb = p.mini.gross.builds, gs = p.mini.gross.streifen, tb = p.mini.texBuilds; const uint64_t tk = p.mini.texKey;
            a = wechsel(true); ruhig();
            check(a.kern >= 95 && a.frei >= 95 && p.mini.gross.builds == gb && p.mini.gross.streifen == gs && p.mini.texBuilds == tb && p.mini.texKey == tk,
                  nm + "B3: erneutes Oeffnen zeigt sofort die fertige Karte, ohne Neubau (" + std::to_string(p.mini.gross.streifen - gs) + " Streifen, " + std::to_string(p.mini.texBuilds - tb) + " Ruhebilder)");
            wechsel(false); ruhig();
        }
        // Im Vollbild weit hinausgezoomt, dann geschlossen: Das Bild der kleinen Karte deckt nur die Mitte, das der grossen vertritt es.
        // Zuletzt ohne Pause: geschlossen, bevor die Vollbildkarte im neuen Massstab steht.
        for (bool sofort : {false, true}) {
            p.openMap(); ruhig(); p.miniZoom(2.5); if (!sofort) ruhig();
            a = wechsel(false); const std::vector<char> ende = klein(ruhig());
            check(anteil(ende) == 100 && a.heim.size() >= 8 && heim(a, ende) >= 95, nm + "B1: Schliessen nach dem Hinauszoomen" + (sofort ? " ohne Pause" : "") + ", der Rahmen ist in jedem Bild gefuellt (kleinster Anteil " + pz(heim(a, ende)) + " der Felder, am Ende " + pz(anteil(ende)) + ")");
            p.miniZoom(1 / 2.5); ruhig();
        }
        // Einstellungen und zurueck, anderes Theme, Cockpit verborgen: schon das erste Bild traegt die Karte
        p.mode = Painter::SETTINGS; bild(); check(p.mini.bild.da && !p.mini.bild.ziel && !p.mini.gross.vorn && !p.mini.tex, nm + "B1: ausserhalb von HOME bleibt nur das fertige Bild der kleinen Karte");
        p.mode = Painter::HOME; { const int n = davon(klein(bild()), soll); check(n >= 95, nm + "B1: Rueckkehr aus den Einstellungen, Karte im ersten Bild (" + pz(n) + ")"); }
        p.mode = Painter::SETTINGS; bild(); p.prefs.theme = 1; p.mode = Painter::HOME; { const int n = davon(klein(bild()), soll); check(n >= 95 && p.mini.bild.da, nm + "B1: anderes Theme, Karte im ersten Bild (" + pz(n) + ")"); }
        ruhig(); p.hidden(); int kleinster = 1 << 30; for (int i = 0; i < 40; i++) { kleinster = std::min(kleinster, davon(klein(bild()), soll)); c221::nap(3); }
        check(kleinster >= 95 && p.mini.topDa(), nm + "B1: Cockpit verborgen und wieder da, die Karte steht in jedem Bild (" + pz(kleinster) + ")");
        // Wiederanzeigen kostet keinen Neubau: kleine Karte, Vollbildkarte und (ohne Standort) das Ruhebild der kleinen Karte
        ruhig(); { const int kb = p.mini.bild.builds, tb = p.mini.texBuilds; p.hidden(); const int k0 = davon(klein(bild()), soll);
        check(k0 >= 95 && p.mini.bild.builds == kb && p.mini.texBuilds == tb && !p.mini.gross.vorn, nm + "B3: Wiederanzeigen baut die kleine Karte nicht neu"); }
        p.openMap(); ruhig(); { const int gb = p.mini.gross.builds; p.hidden(); bild();
        check(p.mini.gross.da && p.mini.gross.builds == gb, nm + "B3: Wiederanzeigen baut die Vollbildkarte nicht neu"); }
        p.closeMap(); ruhig(); check(stets, nm + "B1: jeder Ablauf des Tests kam zur Ruhe"); T.ruhe();
        { homePosReset(); Painter q(g, F); q.prefs.family = f; q.prefs.theme = 2; q.prefs.flow = FLOW_OFF; q.miniSync = false; q.setPreviewClock("06:27");
        auto zeichne = [&] { Canvas c(g, 1280, 720, win.get()); q.draw(c, 1280, 720, true, 0); };
        zeichne(); zeichne(); const int tb = q.mini.texBuilds; const bool da = q.mini.tex != nullptr; q.hidden(); zeichne();
        check(da && tb > 0 && q.mini.texBuilds == tb, nm + "B3: Wiederanzeigen ohne Standort baut das Ruhebild der kleinen Karte nicht neu (" + std::to_string(q.mini.texBuilds - tb) + ")"); }
        T.ruhe(); T.testWarte = 0; T.sync = true;
    }
    // ================================================================ B5: Cockpit verborgen und wieder da, auch an einem anderen Ort
    // Der Worker liest (kein Lesen im Aufruf). In keinem Bild ist die kleine Karte oder die Karte im 3D-Fenster leer.
    for (int f = 0; f < FAM_COUNT; f++) {
        const std::string nm = std::string(FAM_NAME[f]) + " 2.22.1 B5: ", fern = tmp + "/k2221/fern";
        p2::ordner_anlegen(fern + "/omt");
        for (int x0 : {8192, 8212}) for (int x = x0 - 2; x <= x0 + 2; x++) for (int y = 8189; y <= 8193; y++) schreibe(fern, 14, x, y, x == x0 && y == 8191 ? kachel(60, 0, 2290, 30, 18, false) : LEER);
        const MiniFrame& mf = miniFrame(f, false); const AstraLayout& L = astraLayout(f); const double weit = 20 * 360.0 / 16384;
        frisch(fern); T.sync = false; homePosReset(); car().reset(); astraWeltAttrappe = nullptr; c221::weltTex = nullptr;
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = false; p.setPreviewClock("06:27");
        auto kanten = [&](const std::vector<uint8_t>& px, float l, float t, float r, float b) { int n = 0, k = 0; for (int y = (int)t + 34; y < (int)b - 34; y += 2) for (int x = (int)l + 34; x < (int)r - 34; x += 2) { n++; k += abstand(farbe(px, x, y), farbe(px, x + 2, y)) > 10; } return 1000 * k / std::max(1, n); };
        int kk = 0, kf = 0;
        auto bild = [&] { { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); } const auto px = readTarget(win.get());
            kk = kanten(px, mf.l, mf.t, mf.r, mf.b); kf = kanten(px, L.view.x * 1.25f, L.view.y * 1.25f, (L.view.x + L.view.w) * 1.25f, (L.view.y + L.view.h) * 1.25f); };
        auto ruhig = [&] { int still = 0; for (Frist z; still < 3 && z.laeuft();) { T.ruhe(); bild(); const KartenBild &A = p.mini.bild, &B = p.fensterBild;
            still = A.da && B.da && p.mini.topMissing == 0 && A.key == A.jobKey && B.key == B.jobKey && !A.bau && !B.bau && !A.haltBis && !B.haltBis ? still + 1 : 0; } };
        auto ort = [&](double lon) { p.mini.fixAt -= 20000; homePosSet(elapsed(), 0.0020, lon, 0, -1, 3); };
        homePosSet(elapsed(), 0.0020, 0.0028, 0, -1, 3); ruhig(); const int vk = kk, vf = kf;
        check(vk > 40 && vf > 40 && p.fensterDa, nm + "Ausgangslage, beide Karten haben Inhalt (" + std::to_string(vk) + "/" + std::to_string(vf) + ")");
        int mk = 0, mw = 0; auto folge = [&](int n) { mk = mw = 1 << 30; for (int i = 0; i < n; i++) { bild();
            for (KartenBild* B : {&p.mini.bild, &p.fensterBild}) if (B->haltBis) B->haltBis = uptime() + 3000;   // die Haltefrist laeuft auf langsamen Rechnern nicht im Test ab
             mk = std::min(mk, kk); mw = std::min(mw, kf); c221::nap(2); } };
        auto text = [&] { return " (kleinster Inhalt " + std::to_string(mk) + "/" + std::to_string(mw) + " von " + std::to_string(vk) + "/" + std::to_string(vf) + ")"; };
        for (int r = 0; r < 3; r++) { p.hidden(); if (r == 2) p.hidden(); folge(20); check(mk * 2 > vk && mw * 2 > vf, nm + "verborgen und wieder da, kein leeres Bild" + text()); }
        p.hidden(); p.prefs.theme = 1; folge(20); ruhig(); check(kk > 0 && kf > 0 && mk * 2 > kk && mw * 2 > kf && p.fensterBild.haltBis == 0, nm + "im Hintergrund hell geworden, kein leeres Bild" + text() + ", am Ende " + std::to_string(kk) + "/" + std::to_string(kf)); p.prefs.theme = 2; ruhig();
        T.testWarte = -1; p.hidden(); ort(0.0028 + weit); bild(); const bool gehalten = p.mini.bild.haltBis > 0 && p.fensterBild.haltBis > 0; mk = kk; mw = kf; for (int teil = 0; teil < 2; teil++) { const int a = mk, b = mw; if (teil) T.testWarte = 0; folge(30); mk = std::min(mk, a); mw = std::min(mw, b); } ruhig();
        check(gehalten && mk * 2 > vk && mw * 2 > vf, nm + "verborgen 44 km gefahren: das alte Bild steht, bis die Kacheln des neuen Orts da sind" + text());
        check(!p.mini.bild.haltBis && !p.fensterBild.haltBis && std::fabs(p.mini.bild.E - p.mini.cam.cE) < 500 && std::fabs(p.fensterBild.E - p.mini.toE) < 500 && kk * 2 > vk && kf * 2 > vf, nm + "danach stehen beide Karten am neuen Ort");
        T.testWarte = -1; p.hidden(); ort(0.0028 + 3 * weit); bild(); const bool h2 = p.mini.bild.haltBis > 0 && p.fensterBild.haltBis > 0 && p.fensterDa; p.mini.bild.haltBis = p.fensterBild.haltBis = 1; bild(); bool ab = !p.fensterDa; for (int i = 0; i < 5; i++) { bild(); ab = ab && !p.fensterDa && !p.mini.bild.haltBis && !p.fensterBild.haltBis; }
        check(h2 && ab, nm + "kommt am neuen Ort keine Kachel, endet das Halten nach der Frist und beginnt nicht von vorn"); T.testWarte = 0;
        T.ruhe(); T.sync = true;
    }
    // Gefuellter Ausschnitt ohne Zeichenaufruf: gleiche Bildpunkte wie ein deckendes Rechteck
    {
        auto male = [&](bool klar, int& n) { Canvas c(g, 1280, 720, win.get()); c.begin(); c.clear(0xFF102030); c.save(); c.clipRect(100, 90, 500, 400); if (klar) c.fillClip(0xFF8A4B21); else c.drawRect(100, 90, 500, 400, Paint(0xFF8A4B21)); c.drawCircle(300, 200, 260, Paint(0xFF20C0A0)); c.restore(); c.drawCircle(900, 300, 90, Paint(0xFFFFFFFF)); c.end(); n = c.drawCalls; return readTarget(win.get()); };
        int n0, n1; const auto a = male(false, n0), b = male(true, n1);
        check(a == b && n1 < n0 + 1, "2.22.1 B3: fillClip fuellt den Ausschnitt bildpunktgleich (" + std::to_string(n0) + " -> " + std::to_string(n1) + " Aufrufe)");
    }

    // ================================================================ H1/H2: Fenster ohne Weltbild zeigt die Karte von oben
    for (int f = 0; f < FAM_COUNT; f++) for (int dark = 0; dark < 2; dark++) {
        const std::string nm = std::string(FAM_NAME[f]) + (dark ? " dunkel" : " hell") + " 2.22.1 ";
        const AstraLayout& L = astraLayout(f); const AstraColors& C = astraColors(f, dark != 0);
        const int vl = (int)(L.view.x * 1.25f), vt = (int)(L.view.y * 1.25f), vr = (int)((L.view.x + L.view.w) * 1.25f), vb = (int)((L.view.y + L.view.h) * 1.25f);
        frisch(root); homePosReset(); car().reset();
        astraWeltAttrappe = nullptr; c221::weltTex = nullptr;            // kein Weltbild; welt3d meldet "3D-Fahrt aus" (dauerhaft)
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = dark ? 2 : 1; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.setPreviewClock("06:27");
        auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); return readTarget(win.get()); };
        std::vector<uint8_t> ohneOrt = bild();
        check(!p.fensterDa && p.astraHud.values.backdrop, nm + "H1: ohne jeden Standort bleiben Himmel und Boden (keine Karte von nirgendwo)");
        homePosSet(elapsed(), 0.0009, 0.0012, 0, -1, 3);
        bild(); std::vector<uint8_t> img = bild(); ablegen(dark ? "fenster-d" : "fenster-h", f, img);
        int haeuser = 0; for (auto& k : p.fensterTop) haeuser += k->haeuser;
        check(welt3d::ersatz() && p.fensterDa && p.fensterBild.da && haeuser == 144 && !p.astraHud.values.backdrop, nm + "H1: 3D-Fahrt abgeschaltet -> das Fenster zeigt die Karte von oben am Standort (" + std::to_string(haeuser) + " Gebaeude)");
        // Gebaeude in der Hausfarbe der Karte im Fenster; die Pruefkachel hat sie nordwestlich des Autos
        const int grund = (int)(C.map & 0xFFFFFF); int anders = 0;
        for (int y = vt + 4; y < vb - 4; y++) for (int x = vl + 4; x < vr - 4; x++) anders += abstand(farbe(img, x, y), grund) > 18 ? 1 : 0;
        check(anders > 3000, nm + "H1: im Fenster steht Karteninhalt, nicht nur Grund (" + std::to_string(anders) + " Bildpunkte)");
        // kein Hinweistext: keine Schrift in Schriftfarbe im Fenster (Fahrzeugmarke in der Mitte ausgenommen)
        // (ohne die vier Eckwinkel des Fensterrahmens, die in Vektor Schriftfarbe tragen)
        int tinte = 0; const int mx = (vl + vr) / 2, my = (vt + vb) / 2, ink = (int)(C.ink & 0xFFFFFF);
        for (int y = vt + 4; y < vb - 4; y++) for (int x = vl + 4; x < vr - 4; x++) {
            if (std::abs(x - mx) < 40 && std::abs(y - my) < 40) continue;
            if ((x < vl + 40 || x > vr - 40) && (y < vt + 40 || y > vb - 40)) continue;
            tinte += abstand(farbe(img, x, y), ink) < 24 ? 1 : 0;
        }
        check(tinte == 0 && !p.astraHud.values.noticeKind, nm + "H1/H2: kein Hinweistext im Fenster (" + std::to_string(tinte) + " Schriftpixel, keine Meldung)");
        // Fahrzeugmarke in der Fenstermitte
        int marke = 0; for (int y = my - 30; y < my + 30; y++) for (int x = mx - 30; x < mx + 30; x++) marke += abstand(farbe(img, x, y), farbe(ohneOrt, x, y)) > 30 && abstand(farbe(img, x, y), grund) > 30 ? 1 : 0;
        check(marke > 60, nm + "H1: die Fahrzeugmarke steht in der Fenstermitte (" + std::to_string(marke) + " Bildpunkte)");
        // nichts ragt aus dem Fenster
        int raus = diffRegion(ohneOrt, img, vl - 9, vt, vl - 3, vb) + diffRegion(ohneOrt, img, vr + 3, vt, vr + 9, vb);
        check(raus == 0, nm + "H1: die Karte im Fenster bleibt im Fenster (" + std::to_string(raus) + ")");
        // beim Losfahren faehrt sie mit: 30 m nach Norden verschieben den Inhalt, ohne das Bild neu zu bauen
        const int b0 = p.fensterBild.builds;
        homePosSet(elapsed() + 5, 0.0009 + 0.00027, 0.0012, 0, -1, 3); std::vector<uint8_t> weiter = bild();
        p.mini.moveDur = 0; weiter = bild();                             // Gleiten der Marke zum neuen Fix ist abgeschlossen
        check(p.fensterDa && p.fensterBild.builds == b0 && diffRegion(img, weiter, vl + 4, vt + 4, vr - 4, vb - 4) > 500, nm + "H1: beim Fahren faehrt die Karte im Fenster mit (verschoben, kein Neuaufbau)");
        // M2 fuer das Fenster
        // (das neue Bild entsteht an der aktuellen Lage; das alte war um einen Bruchteil eines Bildpunkts versetzt verschoben,
        //  deshalb gleichen sich nur die Flaechen, nicht jede Kante)
        p.fensterBild.resetGl(); std::vector<uint8_t> wieder = bild(); const int dw = diffRegion(weiter, wieder, vl + 4, vt + 4, vr - 4, vb - 4);
        p.fensterBild.resetGl(); std::vector<uint8_t> nochmal = bild();
        check(p.fensterBild.da && p.fensterBild.builds == b0 + 2 && dw < 2500 && diffRegion(wieder, nochmal, vl + 4, vt + 4, vr - 4, vb - 4) == 0, nm + "M2: auch das Fensterbild erholt sich bei unveraendertem Inhalt (" + std::to_string(dw) + " Kantenpixel anders)");
        // mit Weltbild gehoert das Fenster wieder der Welt, der Speicher des Ersatzbilds ist frei
        std::vector<uint32_t> px((size_t)L.fw * L.fh, 0xFF204060u); TexRef attrappe = g.makeTexture(L.fw, L.fh, px.data(), false, true);
        astraWeltAttrappe = c221::welt; c221::weltTex = attrappe.get(); c221::weltDa = true; bild();
        check(!p.fensterDa && !p.fensterBild.ziel && !p.fensterBild.vorn, nm + "H1: sobald es ein Weltbild gibt, ist das Ersatzbild weg und sein Speicher frei");
        astraWeltAttrappe = nullptr; c221::weltTex = nullptr;
        bild(); check(p.fensterDa, nm + "H1: faellt das Weltbild wieder weg, ist die Karte im Fenster sofort wieder da");
        // B5: Verborgen bleibt nur das fertige Fensterbild; das erste Bild danach ist bildpunktgleich, ohne Neubau
        { const auto vor = bild(); const int fb = p.fensterBild.builds;
        p.hidden(); check(!p.fensterBild.ziel && p.fensterBild.vorn && p.fensterTop.empty(), nm + "B5: verborgenes Cockpit haelt vom Fensterbild nur die fertige Textur");
        const auto nach = bild(); check(p.fensterDa && p.fensterBild.builds == fb && diffRegion(vor, nach, vl + 4, vt + 4, vr - 4, vb - 4) == 0, nm + "B5: Wiederanzeigen zeigt die Karte im Fenster ab dem ersten Bild, ohne Neubau"); }
    }
    T.testRoot = nullptr; T.testHolen = nullptr; T.testNetzErlaubt = nullptr; T.trim(); T.sync = false;
    homePosReset(); car().reset();
}
