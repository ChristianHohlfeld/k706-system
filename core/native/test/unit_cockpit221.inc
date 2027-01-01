// 2.21 Cockpits (P3.2), Restpunkte Lauf 5: "Stand = kein Bild", Weltbild erzwingt das Praesentieren, Warnfunktionen auf HOME,
// Kartenuebergang 150 ms. Nur synthetische Werte; das Weltbild ist eine Farbflaeche ueber den Testhaken astraWeltAttrappe.

#include <chrono>
#include <thread>
namespace c221 {
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static Texture* weltTex = nullptr; static bool weltNeu = false, weltDa = true; static int weltCalls = 0, weltW = 0, weltH = 0;
static welt3d::Bild welt(int, bool, int w, int h) {
    weltCalls++; weltW = w; weltH = h;
    if (!weltDa || !weltTex) return welt3d::Bild{};
    return welt3d::Bild{weltTex->id, w, h, true, weltNeu};
}
}  // namespace c221

static void cockpit221Tests() {
    // ---- Stand = kein Bild: N identische Fahrzeugmeldungen -> 0 Bildanforderungen (Schluessel der angezeigten Werte)
    {
        car().reset(); drive().reset(); homePosReset();
        AstraDataGate gate;
        int64_t t0 = elapsed() - 30000;
        auto feed = [&](int64_t now, float kmh, int rawTemp = 85) {
            uint64_t before=astraShownKey(car().snapshot(),drive().view(now).key(),now);
            g2At(now, kmh, rawTemp);
            uint64_t after=astraShownKey(car().snapshot(),drive().view(now).key(),now);
            return gate.changed(after) | (before!=after);
        };
        check(feed(t0, 0), "Stand: erste Meldung fordert ein Bild an");
        int woke = 0;
        for (int i = 1; i <= 300; i++) woke += feed(t0 + i * 80, 0) ? 1 : 0;      // 24 s Stand, 12,5 Meldungen/s, identischer Inhalt
        check(woke == 0 && gate.held.load() == 300, "Stand: 300 identische G2-Meldungen -> 0 Bildanforderungen (" + std::to_string(woke) + ")");
        // der Datenkern uebernimmt einen Sprung ggf. erst mit der zweiten gleichen Probe (Plausibilitaet): genau EINE der beiden weckt
        bool c1 = feed(t0 + 301 * 80, 1), c2 = feed(t0 + 302 * 80, 1);
        check(c1 != c2, "Stand: geaendertes Tempo (0 -> 1 km/h) fordert genau ein Bild an");
        check(!feed(t0 + 303 * 80, 1) && !feed(t0 + 304 * 80, 1), "Stand: Wiederholung des neuen Werts fordert kein Bild an");
        check(!feed(t0 + 305 * 80, 1.2f), "Stand: Aenderung unterhalb der Anzeige (1,0 -> 1,2 km/h) fordert kein Bild an");
        check(feed(t0 + 306 * 80, 1.2f, 95) | feed(t0 + 307 * 80, 1.2f, 95), "Stand: geaenderte Aussentemperatur fordert ein Bild an");
        // Luecke: Messwerte verfallen (HOME plant den Ablauf selbst); die erste Meldung danach traegt denselben Inhalt, aber die
        // Anzeige war zwischenzeitlich "—" -> der Schluessel der Zwischenzeit unterscheidet sich
        int64_t late = t0 + 307 * 80 + 9000;
        uint64_t gone = astraShownKey(car().snapshot(), drive().view(late).key(), late);
        check(gone!=gate.last.load(), "Stand: abgelaufene Messwerte ergeben einen anderen Schluessel (Gate unveraendert)");
        check(feed(late + 10, 1.2f, 95), "Stand: identischer Wiederempfang nach Ablauf fordert auch ohne Gate-Update ein Bild an");
        // Tuer, Gurt, Oeldruck, Handbremse sind angezeigte Zustaende
        CarData d = car().snapshot(); int64_t now = late + 20;
        uint64_t k0 = astraShownKey(d, 1, now);
        CarData e = d; e.doors = 1; e.lastDoors = now;
        CarData b = d; b.belt = true; b.lastGroup1 = now;
        CarData o = d; o.oilWarn = true; o.lastGroup3 = now;
        check(astraShownKey(e, 1, now) != k0 && astraShownKey(b, 1, now) != k0 && astraShownKey(o, 1, now) != k0 && astraShownKey(d, 0x21, now) != k0,
              "Stand: Tuer, Gurt, Oeldruck und Gang/Handbremse aendern den Schluessel");
        CarData same = d; same.lastGroup2 = now; same.lastCan = now; same.canFrames += 5; same.volt = d.volt + 0.01f;
        check(astraShownKey(same, 1, now) == k0, "Stand: Empfangszeit, Zaehler und Bordspannung im Normalbereich aendern den Schluessel nicht");
        CarData raw=d;raw.body1Ok=true;raw.lastGroup1=now;raw.body1Extra=0x40; // unzugeordnetes Rohbit
        CarData raw2=raw;raw2.body1Extra=0x80;
        check(astraShownKey(raw,1,now)==astraShownKey(raw2,1,now),"Stand: unzugeordnete Karosserie-Bits fordern kein Bild an");
        raw.body1Extra=0xc0000000;raw2=raw;raw2.body1Extra=0x40000000;
        check(astraShownKey(raw,1,now,0x20080,0x20040)!=astraShownKey(raw2,1,now,0x20080,0x20040),"Stand: zugeordneter Beifahrergurt weckt die Anzeige");
        gate.reset();
        check(gate.changed(k0), "Stand: nach einer Nebenseite fordert die naechste Meldung wieder ein Bild an");
    }
    if (!flowGl()) { check(false, "2.21 Cockpit: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.21 Cockpit: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef win = g.makeTarget(1280, 720, 0);
    auto inject = [&](float kmh, float rpm) {
        CarData d; d.speed = kmh; d.rpm = rpm; d.fuel = 41; d.outTemp = 6.5f; d.volt = 14.1f;
        d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 20;
        car().testInject(d, nullptr, nullptr, 0);
        return d;
    };
    // Fensterbild wie der Renderer: skippable, shownHash nach dem (gedachten) Swap
    auto present = [&](Painter& p, int64_t* next = nullptr) {
        Canvas c(g, 1280, 720, win.get()); c.skippable = true;
        int64_t n = p.draw(c, 1280, 720, true, 0);
        if (next) *next = n;
        if (!c.skipped) { g.shownHash = c.frameHash; g.shownValid = c.frameHash != 0; }
        return !c.skipped;
    };
    for (int f = 0; f < FAM_COUNT; f++) {
        const MiniFrame &small=miniFrame(f,false), &large=miniFrame(f,true);
        bool shared=true;
        for(int i=0;i<1000;i++)shared=shared && (&miniFrame(f,false)==&small) && (&miniFrame(f,true)==&large);
        check(shared,"Minimap: 1000 Rahmenzugriffe verwenden dieselben unveraenderlichen Pfade");
        car().reset(); drive().reset(); homePosReset();
        const auto& L = astraLayout(f);
        std::vector<uint32_t> px((size_t)L.fw * L.fh, 0xFF336699);
        TexRef world = g.makeTexture(L.fw, L.fh, px.data(), false, true);
        c221::weltTex = world.get(); c221::weltNeu = true; c221::weltDa = true; c221::weltCalls = 0;
        astraWeltAttrappe = c221::welt;
        Painter p(g, F);
        p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.tankCap = 55;
        p.hasPreviewDrive = true; p.previewDrive.gearKind = GK_GEAR; p.previewDrive.gear = 3; p.previewDrive.stable = true;
        p.setPreviewClock("06:27");
        inject(0, 840);
        g.shownValid = false;
        present(p); c221::weltNeu = false;
        for (int i = 0; i < 40; i++) { c221::nap(15); inject(0, 840); present(p); }   // Balken/Tank ausschwingen lassen (echte Zeit)
        check(c221::weltW == L.fw && c221::weltH == L.fh, std::string(FAM_NAME[f]) + ": Weltbild in der FBO-Groesse des Themes angefordert (" +
              std::to_string(c221::weltW) + "x" + std::to_string(c221::weltH) + ")");
        // Die Uhr verlangt ihr Bild zur vollen Minute: nicht kurz davor messen, sonst ist die Frist zu Recht kurz.
        if (const int64_t rest = 60000 - wallMs() % 60000; rest < 3000) { c221::nap((int)rest + 20); inject(0, 840); present(p); }
        int shown = 0; int64_t next = 0;
        for (int i = 0; i < 50; i++) { inject(0, 840); shown += present(p, &next) ? 1 : 0; }
        check(shown == 0, std::string(FAM_NAME[f]) + ": 50 Bilder mit identischen Werten und ruhender Welt -> 0 praesentiert (" + std::to_string(shown) + ")");
        check(next > 500, std::string(FAM_NAME[f]) + ": im Stand kein Bildtakt (naechstes Bild erst zur Frist, " + std::to_string((long long)next) + " ms)");
        // Weltbild neu bei GLEICHEM Texturnamen: muss praesentiert werden
        c221::weltNeu = true; inject(0, 840);
        check(present(p), std::string(FAM_NAME[f]) + ": Bild.neu erzwingt das Praesentieren (gleicher Texturname)");
        c221::weltNeu = false; inject(0, 840);
        check(!present(p), std::string(FAM_NAME[f]) + ": danach ruht das Bild wieder");
        // geaenderter angezeigter Wert
        inject(1, 840);
        check(present(p), std::string(FAM_NAME[f]) + ": geaendertes Tempo wird praesentiert");
        // ohne Welt (2.22): Himmel und Boden des Themes im Fenster, kein Hinweistext, kein erfundenes Bild
        c221::weltDa = false; inject(1, 840); present(p);
        check(p.astraHud.values.backdrop, std::string(FAM_NAME[f]) + ": ohne Weltbild zeichnet das Cockpit Himmel und Boden ins Fenster");
        {
            std::vector<uint8_t> img = readTarget(win.get());
            const uint32_t* B = astraBackdrop(f, true);
            // unterste Zeile des Fensters = untere Bodenfarbe; Testbild (0x336699) und eine leere Flaeche in Weltgrundfarbe waeren es nicht
            int x = (int)((L.view.x + L.view.w * 0.25f) * 1.25f), y = (int)((L.view.y + L.view.h) * 1.25f) - 3;
            const uint8_t* q = &img[((size_t)(719 - y) * 1280 + x) * 4];   // FBO-Zeilen von unten
            int dr = std::abs(q[0] - (int)((B[4] >> 16) & 255)), dg = std::abs(q[1] - (int)((B[4] >> 8) & 255)), db = std::abs(q[2] - (int)(B[4] & 255));
            check(dr <= 10 && dg <= 10 && db <= 10, std::string(FAM_NAME[f]) + ": ohne Weltbild zeigt das Fenster den Boden des Themes (" +
                  std::to_string(q[0]) + "," + std::to_string(q[1]) + "," + std::to_string(q[2]) + ")");
        }
        // ---- Warnfunktionen von 2.20 auf HOME
        c221::weltDa = true;
        {
            CarData d = inject(30, 2000);
            d.oilWarn = true; d.battWarn = true; car().testInject(d, nullptr, nullptr, 0); present(p);
            check(p.astraHud.values.noticeKind == 1 && p.astraHud.values.notice.find("ldruck") != std::string::npos && p.astraHud.values.notice.find("+1") != std::string::npos,
                  std::string(FAM_NAME[f]) + ": Oeldruck + Ladekontrolle als kritische Meldung");
            d.oilWarn = d.battWarn = false; d.belt = true; car().testInject(d, nullptr, nullptr, 0); present(p);
            check(p.astraHud.values.noticeKind == 2 && p.astraHud.values.notice == "Gurt Fahrer", std::string(FAM_NAME[f]) + ": Gurt Fahrer als Hinweis");
            d.belt = false; d.volt = 11.2f; car().testInject(d, nullptr, nullptr, 0); present(p);
            check(p.astraHud.values.noticeKind == 2 && p.astraHud.values.notice.find("Bordspannung 11,2 V") == 0, std::string(FAM_NAME[f]) + ": Bordspannung bei laufendem Motor als Hinweis");
            d.rpm = 0; car().testInject(d, nullptr, nullptr, 0); present(p);
            check(p.astraHud.values.noticeKind == 0, std::string(FAM_NAME[f]) + ": Bordspannung bei stehendem Motor ohne Meldung");
            d.volt = 14.1f; d.rpm = 2000; d.doors = 2; d.lastDoors = elapsed() - 10; car().testInject(d, nullptr, nullptr, 0);
            std::vector<uint8_t> closed, open;
            { CarData z = d; z.doors = 0; for (int i = 0; i < 40; i++) { c221::nap(15); z.lastGroup2 = elapsed() - 5; car().testInject(z, nullptr, nullptr, 0); present(p); }
              closed = readTarget(win.get()); check(!p.astraHud.values.door, std::string(FAM_NAME[f]) + ": geschlossene Tueren ohne Symbol"); }
            d.lastGroup2 = elapsed() - 5; d.lastDoors = elapsed() - 5; car().testInject(d, nullptr, nullptr, 0); present(p); open = readTarget(win.get());
            float cx = AstraCockpit::doorX(f) * 1.25f, cy = AstraCockpit::doorY(f) * 1.25f;
            int in = diffRegion(closed, open, (int)cx - 45, (int)cy - 45, (int)cx + 45, (int)cy + 45);
            int all = diffRegion(closed, open, 0, 0, 1280, 720);
            check(p.astraHud.values.door && in > 1500 && all == in, std::string(FAM_NAME[f]) + ": offene Tuer zeichnet das Symbol nur auf seiner Traegerflaeche (" +
                  std::to_string(in) + "/" + std::to_string(all) + " Pixel)");
            // Traegerflaeche liegt im Weltfeld und beruehrt weder Instrumente noch Karte noch Tasten
            float l = cx / 1.25f - 36, r = cx / 1.25f + 36, tp = AstraCockpit::doorY(f) - 36, bt = AstraCockpit::doorY(f) + 36;
            bool freeArea = l >= L.view.x && r <= L.view.x + L.view.w && tp >= L.view.y && bt <= L.view.y + L.view.h
                         && (r < L.map.x || l > L.map.x + L.map.w || bt < L.map.y || tp > L.map.y + L.map.h);
            for (int i = 0; i < 4; i++) freeArea = freeArea && (bt < L.apps[i].y || tp > L.apps[i].y + L.apps[i].h || r < L.apps[i].x || l > L.apps[i].x + L.apps[i].w);
            check(freeArea, std::string(FAM_NAME[f]) + ": Tuerflaeche im 3D-Fenster");
        }
        // ---- Kartenwechsel 150 ms (v5 §4): gleiche Kamera, HOME bleibt darunter stehen, danach Vollbild bzw. Minimap
        {
            float q0[4], q1[4], qh[4]; MiniFrame a = miniFrame(f, false), b = miniFrame(f, true);
            Painter::mapSwitchRect(f, 0, q0); Painter::mapSwitchRect(f, 1, q1); Painter::mapSwitchRect(f, 0.5f, qh);
            check(q0[0] == a.l && q0[1] == a.t && q0[2] == a.r && q0[3] == a.b && q1[0] == b.l && q1[1] == b.t && q1[2] == b.r && q1[3] == b.b &&
                  qh[2] - qh[0] > a.r - a.l && qh[2] - qh[0] < b.r - b.l, std::string(FAM_NAME[f]) + ": Kartenflaeche laeuft von der Minimap zur Vollbildkarte");
            CarData z = inject(0, 840); (void)z;
            p.mini.cam.cE = 120; p.mini.cam.cN = -340; p.mini.cam.k = 2.0; p.mini.cam.set = true; p.mini.cam.rev++;
            present(p);
            int calls = c221::weltCalls; int64_t next = -1;
            p.openMap();
            bool s1 = present(p, &next);
            check(p.mode == Painter::MAP && p.mapSwitching && next == 0 && s1, std::string(FAM_NAME[f]) + ": Oeffnen der Karte startet den Wechsel (Bild je Displaytakt)");
            check(c221::weltCalls == calls + 1, std::string(FAM_NAME[f]) + ": im Wechsel genau eine Weltanforderung je Bild (keine zweite Szene)");
            p.mini.switchT0=uptime()-60; present(p, &next); // deterministische Phase; llvmpipe-Bild kann selbst >150 ms dauern
            check(p.mapSwitching && next == 0, std::string(FAM_NAME[f]) + ": Wechsel laeuft nach 60 ms noch");
            p.mini.switchT0=uptime()-151; calls = c221::weltCalls; present(p, &next);
            check(!p.mapSwitching && p.mode == Painter::MAP && c221::weltCalls == calls, std::string(FAM_NAME[f]) + ": nach 150 ms steht die Vollbildkarte, die Welt ruht");
            check(p.mini.cam.cE == 120 && p.mini.cam.cN == -340 && p.mini.cam.k == 2.0, std::string(FAM_NAME[f]) + ": Vollbild mit demselben Ausschnitt und Zoom");
            check(p.back() && p.mode == Painter::HOME, std::string(FAM_NAME[f]) + ": Zurueck schliesst die Vollbildkarte");
            present(p, &next);
            check(p.mapSwitching && next == 0, std::string(FAM_NAME[f]) + ": Rueckweg mit demselben Wechsel");
            c221::nap(170); present(p, &next);
            check(!p.mapSwitching && p.mini.cam.cE == 120 && p.mini.cam.cN == -340 && p.mini.cam.k == 2.0,
                  std::string(FAM_NAME[f]) + ": zurueck auf HOME mit demselben Ausschnitt und Zoom");
            // Stand: ein Tipp lange nach dem letzten Bild startet den Wechsel trotzdem (Zeit des Tipps)
            c221::nap(40); p.openMap(); c221::nap(5); present(p, &next);
            check(p.mapSwitching, std::string(FAM_NAME[f]) + ": Wechsel startet mit der Zeit des Tipps");
            c221::nap(170); present(p); p.closeMap(); c221::nap(170); present(p);
        }
        astraWeltAttrappe = nullptr; c221::weltTex = nullptr;
    }
    car().reset(); drive().reset(); homePosReset();
    g.shownValid = false;
}
