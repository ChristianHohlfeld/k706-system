// 2.22: 3D-Fahrt als Fenster in der Bildmitte, Anzeigen ringsum; Karte mit Gebaeuden von oben; nie ein Hinweistext.
// Nur synthetische Werte. Das Weltbild ist eine Farbflaeche (astraWeltAttrappe), die Kacheln sind die erfundenen des
// Fahrt-Tests (fahrt_fixture.py am mathematischen Ursprung).

namespace c222 {
static bool schneidet(const AstraRect& a, const AstraRect& b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }
static bool imBild(const AstraRect& a) { return a.x >= 0 && a.y >= 0 && a.x + a.w <= 1024 && a.y + a.h <= 548.01f && a.w > 0 && a.h > 0; }
static bool in(const AstraRect& o, float l, float t, float r, float b) { return l >= o.x && t >= o.y && r <= o.x + o.w && b <= o.y + o.h; }
// Bildzeilen liegen im FBO von unten (wie diffRegion): y zaehlt hier von oben wie auf dem Bildschirm.
static int farbe(const std::vector<uint8_t>& img, int x, int y) { const uint8_t* q = &img[((size_t)(719 - y) * 1280 + x) * 4]; return (q[0] << 16) | (q[1] << 8) | q[2]; }
/** Nur zur Ansicht: K706_UNIT_BILDER=<ordner> schreibt die geprueften Bilder als PPM. */
static void ablegen(const char* name, int f, const std::vector<uint8_t>& img) {
    const char* dir = getenv("K706_UNIT_BILDER"); if (!dir) return;
    FILE* o = fopen((std::string(dir) + "/" + name + "-" + std::to_string(f) + ".ppm").c_str(), "wb"); if (!o) return;
    fprintf(o, "P6\n1280 720\n255\n"); for (int y = 719; y >= 0; y--) for (int x = 0; x < 1280; x++) fwrite(&img[((size_t)y * 1280 + x) * 4], 1, 3, o);
    fclose(o);
}
static int abstand(int a, int b) { return std::max({std::abs(((a >> 16) & 255) - ((b >> 16) & 255)), std::abs(((a >> 8) & 255) - ((b >> 8) & 255)), std::abs((a & 255) - (b & 255))}); }
}  // namespace c222

// Abnahme 2.22.2 Punkt 1: ohne GPS auf einer Strasse (Tiefgarage, Tunnel). Der Ort gilt dort 3 Minuten weiter; im Stand
// verlangt das keine Bilder, in der Fahrt hoechstens 30 je Sekunde.
static void ohneGpsTests() {
    Gfx g; if (!flowGl() || !g.init()) { check(false, "2.22.3 ohne GPS: kein GL-Kontext"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts"); TexRef win = g.makeTarget(1280, 720, 0);
    for (int f = 0; f < FAM_COUNT; f++) for (const bool gross : {false, true}) for (const float kmh : {0.f, 50.f}) {
        homePosReset(); car().reset(); ortung().zuruecksetzen();
        LocalPlane eb; std::shared_ptr<const Strassennetz> netz;
        StrassenDienst::get().testNetz = [&](const LocalPlane& e) { if (!netz || eb.lat0 != e.lat0 || eb.lon0 != e.lon0) { eb = e; draufsicht::Linie l; l.en = {-3000, 0, 9000, 0}; l.klasse = 3; netz = Strassennetz::baue({l}, e); } return netz; };
        const int64_t jetzt = elapsed(), fix = jetzt - 20000; homePosSet(fix, 1, 1, kmh, 90, 4);
        const HomePos hp = homePos(); Ortung::Fahrzeug fz; fz.can = true; fz.kmh = kmh;
        for (int64_t t = fix + 50; t <= jetzt; t += 50) { ortung().schritt(t, hp, fz); ortung().netz(StrassenDienst::get().um(ortung().ebene(), 1, 1, t)); }
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.prefs.tankCap = 55; p.setPreviewClock("06:27");
        p.hasPreviewDrive = true; p.previewDrive.gearKind = GK_GEAR; p.previewDrive.gear = 3; p.previewDrive.stable = true;
        int64_t next = 0; auto bild = [&] { CarData d; d.speed = kmh; d.rpm = 1500; d.fuel = 41; d.outTemp = 6.5f; d.volt = 14.1f; d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = elapsed() - 20; car().testInject(d, nullptr, nullptr, 0); Canvas c(g, 1280, 720, win.get()); next = p.draw(c, 1280, 720, true, 0); };
        bild(); if (gross) p.openMap();
        for (int i = 0; i < 40; i++) { c221::nap(15); bild(); }
        int kurz = 0; int64_t klein = INT64_MAX; for (int i = 0; i < 12; i++) { c221::nap(5); bild(); klein = std::min(klein, next); kurz += next <= 5; }
        const std::string was = std::string(FAM_NAME[f]) + (gross ? " Vollbildkarte" : " HOME") + (kmh > 0 ? " in Fahrt" : " im Stand");
        check(!p.mini.alt(elapsed()) && elapsed() - p.mini.fixAt > MiniState::ALT_MS, "2.22.3 ohne GPS auf der Strasse, " + was + ": der Ort gilt weiter");
        check(kurz <= 2, "2.22.3 ohne GPS auf der Strasse, " + was + ": kein Dauerzeichnen (" + std::to_string(kurz) + " von 12 Bildern mit abgelaufener Frist, kuerzeste " + std::to_string((long long)klein) + " ms)");
    }
    StrassenDienst::get().testNetz = nullptr; homePosReset(); car().reset(); ortung().zuruecksetzen();
}

static void cockpit222Tests(const std::string& tmp) {
    using namespace c222;
    // ---- Layout: Fenster in der Mitte, nichts ueberlappt, alles im Bild
    for (int f = 0; f < FAM_COUNT; f++) {
        const AstraLayout& L = astraLayout(f); const std::string nm = std::string(FAM_NAME[f]) + " 2.22: ";
        check(std::fabs(L.view.x + L.view.w / 2 - 512) < 0.01f && L.view.w == 512, nm + "3D-Fenster steht waagerecht in der Bildmitte");
        check(std::fabs(L.view.w / L.view.h - (float)L.fw / L.fh) < 0.01f, nm + "Fenster hat das Seitenverhaeltnis des Weltbilds (keine Verzerrung)");
        if (f != 1) check(L.view.w * 1.25f == L.fw && L.view.h * 1.25f == L.fh && L.view.x * 1.25f == std::floor(L.view.x * 1.25f) && L.view.y * 1.25f == std::floor(L.view.y * 1.25f),
                          nm + "Weltbild 640 x 360 steht bildpunktgenau im Fenster (keine Skalierung)");
        check(L.fw * L.fh <= 640 * 360, nm + "die Engine rechnet nicht mehr Bildpunkte als in 2.21");
        const AstraRect* alle[] = {&L.view, &L.map, &L.tank, &L.rpm, &L.tape, &L.hist, &L.accel, &L.apps[0], &L.apps[1], &L.apps[2], &L.apps[3]};
        const char* namen[] = {"Fenster", "Karte", "Tank", "Drehzahl", "Kurs", "Verlauf", "Beschleunigung", "App 1", "App 2", "App 3", "App 4"};
        bool ok = true; std::string wer;
        for (int i = 0; i < 11; i++) {
            if (!imBild(*alle[i])) { ok = false; wer += std::string(namen[i]) + " ausserhalb; "; }
            for (int j = i + 1; j < 11; j++) if (schneidet(*alle[i], *alle[j])) { ok = false; wer += std::string(namen[i]) + "/" + namen[j] + "; "; }
        }
        check(ok, nm + "alle Felder im Bild, keines ueberlappt (" + wer + ")");
        check(L.map.x >= L.view.x + L.view.w && L.speedX < L.view.x && L.gearX < L.view.x && L.apps[0].y >= L.view.y + L.view.h, nm + "Tempo links, Karte rechts, Apps unter dem Fenster");
        // Tempolimit, Meldung, Tuer und Handbremse liegen im Fenster und beruehren einander nicht
        AstraRect schild{L.limitX - 42, L.limitY - 42, 84, 126}, meldung{L.noticeX - 199, L.noticeY - 16, 398, 32}, tuer{L.doorX - 36, L.doorY - 36, 72, 72}, park{L.parkX - 25, L.parkY - 25, 50, 50};
        check(in(L.view, schild.x, schild.y, schild.x + schild.w, schild.y + schild.h) && in(L.view, meldung.x, meldung.y, meldung.x + meldung.w, meldung.y + meldung.h) &&
              in(L.view, tuer.x, tuer.y, tuer.x + tuer.w, tuer.y + tuer.h) && in(L.view, park.x, park.y, park.x + park.w, park.y + park.h), nm + "Schild, Meldung, Tuer und Handbremse im 3D-Fenster");
        check(!schneidet(schild, meldung) && !schneidet(schild, tuer) && !schneidet(schild, park) && !schneidet(meldung, tuer) && !schneidet(meldung, park) && !schneidet(tuer, park),
              nm + "Schild, Meldung, Tuer und Handbremse ueberdecken einander nicht");
        for (int i = 0; i < 4; i++) {
            const AstraRect& a = L.apps[i];
            check(astraAppAt(f, a.x + a.w / 2, a.y + a.h / 2) == i && astraAppAt(f, a.x + a.w / 2, a.y - 2) == -1 && astraAppAt(f, a.x + a.w / 2, a.y + a.h + 1) == -1, nm + "App-Taste " + std::to_string(i + 1) + " trifft nur sich selbst");
        }
        if (f == 0) check(astraAppAt(f, (L.apps[0].x + L.apps[0].w + L.apps[1].x) / 2, L.apps[0].y + 10) == -1, nm + "zwischen zwei Tasten kein Treffer");
        check(L.settings.x >= L.map.x - 8 && L.settings.y == 0 && L.settings.h <= L.view.y, nm + "Einstellungen ueber das Statusfeld oben rechts");
    }
    if (!flowGl()) { check(false, "2.22 Cockpit: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "2.22 Cockpit: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef win = g.makeTarget(1280, 720, 0);
    static int64_t ht[320]; static float hv[320];
    auto inject = [&](float kmh, float rpm, float volt, int n = 0, bool flat = false) {
        CarData d; d.speed = kmh; d.rpm = rpm; d.fuel = 41; d.outTemp = 6.5f; d.volt = volt;
        int64_t now = elapsed();
        d.lastCan = d.lastGroup1 = d.lastGroup2 = d.lastGroup3 = now - 20;
        for (int i = 0; i < n; i++) { ht[i] = now - (int64_t)(n - 1 - i) * 100; hv[i] = flat ? rpm : 900 + 3000.f * i / n; }
        car().testInject(d, n ? ht : nullptr, n ? hv : nullptr, n);
        return d;
    };
    for (int f = 0; f < FAM_COUNT; f++) for (int dark = 1; dark >= 0; dark--) {
        const std::string nm = std::string(FAM_NAME[f]) + (dark ? " dunkel 2.22: " : " hell 2.22: ");
        car().reset(); drive().reset(); homePosReset(); flowAccel().reset();
        const AstraLayout& L = astraLayout(f); const AstraColors& C = astraColors(f, dark);
        std::vector<uint32_t> px((size_t)L.fw * L.fh, 0xFF336699);
        TexRef world = g.makeTexture(L.fw, L.fh, px.data(), false, true);
        c221::weltTex = world.get(); c221::weltNeu = true; c221::weltDa = true;
        astraWeltAttrappe = c221::welt;
        Painter p(g, F);
        p.prefs.family = f; p.prefs.theme = dark ? 2 : 1; p.prefs.flow = FLOW_OFF; p.prefs.tankCap = 55;
        p.hasPreviewDrive = true; p.previewDrive.gearKind = GK_GEAR; p.previewDrive.gear = 3; p.previewDrive.stable = true;
        p.setPreviewClock("06:27");
        int64_t next = 0; int calls = 0, tris = 0;
        auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); next = p.draw(c, 1280, 720, true, 0); calls = c.drawCalls; tris = c.triangles; return readTarget(win.get()); };
        inject(0, 840, 14.1f); bild();
        for (int i = 0; i < 40; i++) { c221::nap(15); inject(0, 840, 14.1f); bild(); }      // Tank und Balken ausschwingen lassen
        std::vector<uint8_t> ruhe = bild(); ablegen(dark ? "ruhe-d" : "ruhe-h", f, ruhe);
        // Weltbild nur im Fenster, dort unverfaelscht
        const int vl = (int)(L.view.x * 1.25f), vt = (int)(L.view.y * 1.25f), vr = (int)((L.view.x + L.view.w) * 1.25f), vb = (int)((L.view.y + L.view.h) * 1.25f);
        bool innen = true;
        for (int q = 0; q < 5; q++) { int x = q == 1 || q == 3 ? vr - 5 : q == 4 ? (vl + vr) / 2 : vl + 5, y = q >= 2 && q != 4 ? vb - 5 : q == 4 ? (vt + vb) / 2 : vt + 5; innen = innen && abstand(farbe(ruhe, x, y), 0x336699) <= 2; }
        check(innen, nm + "das Weltbild fuellt das Fenster bis in die Ecken, unverfaelscht");
        check(abstand(farbe(ruhe, vl - 12, (vt + vb) / 2), 0x336699) > 30 && abstand(farbe(ruhe, vr + 6, vb + 30), 0x336699) > 30 && abstand(farbe(ruhe, (vl + vr) / 2, vt - 20), 0x336699) > 30 &&
              abstand(farbe(ruhe, 60, 400), 0x336699) > 30, nm + "ausserhalb des Fensters steht kein Weltbild (Anzeigen ringsum)");
        check(calls <= 5 && tris <= 2600, nm + "HOME im Budget (" + std::to_string(calls) + " Zeichenaufrufe, " + std::to_string(tris) + " Dreiecke)");
        // Bordspannung: gemessen, 0,1 V mit Hysterese; fehlt sie, steht ein Strich
        check(std::fabs(p.astraHud.values.volt - 14.1f) < 0.01f, nm + "Bordspannung im Statusfeld (14,1 V)");
        inject(0, 840, 14.14f); bild();
        check(std::fabs(p.astraHud.values.volt - 14.1f) < 0.01f, nm + "Bordspannung springt nicht bei 0,04 V");
        inject(0, 840, 12.4f); std::vector<uint8_t> v124 = bild();
        check(std::fabs(p.astraHud.values.volt - 12.4f) < 0.01f, nm + "Bordspannung folgt dem Messwert (12,4 V)");
        const int sl = (int)(L.settings.x * 1.25f), sb = (int)(L.view.y * 1.25f) - 2;
        check(diffRegion(ruhe, v124, sl, 0, 1280, sb) > 20 && diffRegion(ruhe, v124, 0, sb + 4, 1280, 720) == 0 && diffRegion(ruhe, v124, 0, 0, sl - 4, 720) == 0,
              nm + "Bordspannung aendert nur das Statusfeld oben rechts");
        inject(0, 840, 0); bild();
        check(p.astraHud.values.volt < 0, nm + "ohne Messwert keine Bordspannung (Strich)");
        // Verbindungen: WLAN/VPN hell = aktiv
        inject(0, 840, 14.1f); bild(); bild();
        p.host.wifi = true; p.host.vpn = true; std::vector<uint8_t> netz = bild();
        check(p.astraHud.values.wifi && p.astraHud.values.vpn && diffRegion(ruhe, netz, sl, 0, 1280, sb) > 10 && diffRegion(ruhe, netz, 0, sb + 4, 1280, 720) == 0, nm + "WLAN und VPN im Statusfeld");
        p.host.wifi = false; p.host.vpn = false;
        // Drehzahlverlauf der letzten 30 s
        inject(0, 840, 14.1f, 300); std::vector<uint8_t> verlauf = bild();
        const int hl = (int)(L.hist.x * 1.25f) - 3, htp = (int)(L.hist.y * 1.25f) - 3, hr = (int)((L.hist.x + L.hist.w) * 1.25f) + 3, hb = (int)((L.hist.y + L.hist.h) * 1.25f) + 3;
        check(p.astraHud.values.histN == 300 && diffRegion(ruhe, verlauf, hl, htp, hr, hb) > 150, nm + "Drehzahlverlauf zeichnet die Proben der letzten 30 s (" + std::to_string(diffRegion(ruhe, verlauf, hl, htp, hr, hb)) + " Pixel)");
        check(diffRegion(ruhe, verlauf, vl, vt, vr, vb) == 0 && diffRegion(ruhe, verlauf, 0, (int)(L.apps[0].y * 1.25f), 1280, 720) == 0, nm + "der Verlauf beruehrt weder Fenster noch Apps");
        check(next <= 1001 && !p.astraHud.values.histRuht, nm + "bewegter Verlauf rueckt im Stand einmal je Sekunde weiter (" + std::to_string((long long)next) + " ms)");
        {   // frischer Painter (der Verlaufspuffer oben traegt noch die Rampe)
            Painter r(g, F); r.prefs.family = f; r.prefs.theme = dark ? 2 : 1; r.prefs.flow = FLOW_OFF; r.prefs.tankCap = 55; r.setPreviewClock("06:27");
            r.hasPreviewDrive = true;                                    // keine Fristen der Ganglogik in dieser Messung
            car().reset();                                               // testInject haengt Proben an: Rampe von oben verwerfen
            inject(0, 840, 14.1f, 310, true);                            // einmal 31 s gleichmaessiger Leerlauf
            for (int i = 0; i < 5; i++) { c221::nap(15); inject(0, 840, 14.1f); Canvas c(g, 1280, 720, win.get()); r.draw(c, 1280, 720, true, 0); }
            check(r.astraHud.values.histN > 290 && r.astraHud.values.histRuht, nm + "ruhende volle Linie fordert kein Bild an (kein Takt aus dem Verlauf)");
        }
        // Beschleunigung: gemessen aus dem Fahrzeugtempo, Balken rechts = Gas, links = Bremsen, im Stand leer
        const int al = (int)(L.accel.x * 1.25f), at = (int)(L.accel.y * 1.25f) - 3, ar = (int)((L.accel.x + L.accel.w) * 1.25f), ab = (int)((L.accel.y + L.accel.h) * 1.25f) + 3, am = (al + ar) / 2;
        inject(40, 2000, 14.1f); std::vector<uint8_t> gleich = bild();
        check(!(std::fabs(p.astraHud.values.ax) >= 0.15f), nm + "ohne Tempoaenderung kein Ausschlag");
        { int64_t now = elapsed(); for (int i = 0; i <= 10; i++) flowAccel().sample(now - 1000 + i * 100, 40 + 7.2f * i * 0.1f, 1); }      // 2 m/s²
        inject(47, 2000, 14.1f); std::vector<uint8_t> gas = bild();
        check(std::fabs(p.astraHud.values.ax - 2) < 0.4f && diffRegion(gleich, gas, am + 4, at, ar, ab) > 100 && diffRegion(gleich, gas, al, at, am - 4, ab) == 0,
              nm + "Beschleunigen fuellt den Balken nach rechts (" + std::to_string(p.astraHud.values.ax) + " m/s²)");
        flowAccel().reset();
        { int64_t now = elapsed(); for (int i = 0; i <= 10; i++) flowAccel().sample(now - 1000 + i * 100, 47 - 10.8f * i * 0.1f, 1); }      // -3 m/s²
        inject(36, 2000, 14.1f); std::vector<uint8_t> bremse = bild();
        check(std::fabs(p.astraHud.values.ax + 3) < 0.5f && diffRegion(gleich, bremse, al, at, am - 4, ab) > 100 && diffRegion(gleich, bremse, am + 4, at, ar, ab) == 0,
              nm + "Bremsen fuellt den Balken nach links");
        flowAccel().reset();
        // Kursband: ohne echten Fahrkurs ein Strich, mit Kurs Marken und Himmelsrichtungen; nie ein geschaetzter Kurs
        inject(0, 840, 14.1f); std::vector<uint8_t> ohneKurs = bild();
        check(!std::isfinite(p.astraHud.values.heading), nm + "ohne Fahrt kein Kurs");
        homePosSet(elapsed(), 0.0006, 0.0, 30, 90, 3); inject(0, 840, 14.1f); bild(); std::vector<uint8_t> mitKurs = bild();
        const int tl = (int)(L.tape.x * 1.25f), tt = (int)(L.tape.y * 1.25f), tr = (int)((L.tape.x + L.tape.w) * 1.25f), tb = (int)((L.tape.y + L.tape.h) * 1.25f);
        check(std::fabs(p.astraHud.values.heading - 90) < 1 && diffRegion(ohneKurs, mitKurs, tl, tt, tr, tb) > 150, nm + "Kursband zeigt den Kurs der Fahrt (Ost)");
        homePosReset();
        // ---- Vorgabe 31.12.: Das Fenster ist nie leer und zeigt nie einen Hinweistext
        c221::weltDa = false; inject(0, 840, 14.1f);
        Painter q(g, F);                                                 // frischer Painter: kein Standort, keine Karte, kein Weltbild
        q.prefs.family = f; q.prefs.theme = dark ? 2 : 1; q.prefs.flow = FLOW_OFF; q.prefs.tankCap = 55; q.setPreviewClock("06:27");
        { Canvas c(g, 1280, 720, win.get()); q.draw(c, 1280, 720, true, 0); }
        std::vector<uint8_t> leer = readTarget(win.get()); ablegen(dark ? "leer-d" : "leer-h", f, leer);
        check(q.astraHud.values.backdrop, nm + "ohne Weltbild Himmel und Boden statt einer leeren Flaeche");
        const uint32_t* B = astraBackdrop(f, dark);
        check(abstand(farbe(leer, vl + (vr - vl) / 4 + 7, vt + 2), (int)(B[0] & 0xFFFFFF)) <= 12 && abstand(farbe(leer, vl + (vr - vl) / 4 + 7, vb - 3), (int)(B[4] & 0xFFFFFF)) <= 12, nm + "Himmel oben, Boden unten in den Farben des Themes");
        {   // nichts vom Fensterinhalt ragt ueber das Fenster hinaus (Vektor: Fluchtlinien des Bodens)
            std::vector<uint8_t> mitWelt = ruhe; int raus = diffRegion(leer, mitWelt, vl - 8, vb + 3, vr + 8, vb + 9) + diffRegion(leer, mitWelt, vl - 9, vt, vl - 3, vb) + diffRegion(leer, mitWelt, vr + 3, vt, vr + 9, vb);
            check(raus == 0, nm + "der Fensterinhalt ohne Weltbild bleibt im Fenster (" + std::to_string(raus) + " Pixel daneben)");
        }
        // Jede Himmelszeile ist ueber die ganze Fensterbreite einfarbig: dort steht keine Schrift (frueher "3D-Fahrt aus", "Kein GPS")
        bool glatt = true; int zeilen = 0;
        for (int y = vt + 6; y < vt + (vb - vt) * 0.5f; y += 4) { zeilen++; int c0 = farbe(leer, vl + 6, y); for (int x = vl + 6; x < vr - 6 && glatt; x += 2) glatt = abstand(farbe(leer, x, y), c0) <= 3; }
        check(glatt && zeilen > 20, nm + "kein Hinweistext im Fenster ohne Weltbild (" + std::to_string(zeilen) + " Zeilen geprueft)");
        // Karte ohne Standort und ohne Daten: Grund und Raster, keine Schrift in Schriftfarbe
        const MiniFrame& mf = miniFrame(f, false); int tinte = 0;
        for (int y = (int)mf.t + 62; y < (int)mf.b - 4; y++) for (int x = (int)mf.l + 4; x < (int)mf.r - 4; x++) tinte += abstand(farbe(leer, x, y), (int)(C.ink & 0xFFFFFF)) < 40 ? 1 : 0;
        check(q.miniStatus(false) == "GPS fehlt" && tinte == 0, nm + "Karte ohne Standort: kein Hinweistext (" + std::to_string(tinte) + " Schriftpixel)");
        c221::weltDa = true;
        astraWeltAttrappe = nullptr; c221::weltTex = nullptr;
    }
    // Bordspannung im Schluessel der angezeigten Werte: 0,2-V-Stufen wecken, Rauschen nicht
    {
        CarData d; int64_t now = elapsed(); d.speed = 0; d.rpm = 840; d.volt = 14.10f; d.lastCan = d.lastGroup2 = now - 10;
        CarData e = d; e.volt = 14.11f; CarData n = d; n.volt = 12.4f;
        check(astraShownKey(d, 1, now) == astraShownKey(e, 1, now) && astraShownKey(d, 1, now) != astraShownKey(n, 1, now), "2.22: Bordspannung weckt die Anzeige erst bei sichtbarer Aenderung");
    }
    // ---- Draufsicht: Gebaeude von oben aus den Kacheln der 3D-Fahrt (erfundene Kacheln am Ursprung)
    {
        TopService& T = TopService::get(); T.trim();
        T.testRoot = [tmp] { return tmp + "/fixture/cache"; };
        MapService::get().setIndex("", 0, "");                           // kein Offline-Index: frueher "Keine Kartendaten"
        for (int f = 0; f < FAM_COUNT; f++) {
            const std::string nm = std::string(FAM_NAME[f]) + " 2.22 Karte: ";
            homePosReset(); car().reset();
            Painter p(g, F); p.prefs.family = f; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.setPreviewClock("06:27");
            homePosSet(elapsed(), 0.0009, 0.0012, 0, -1, 3);              // Auto oestlich der sechs Gebaeude (die Marke verdeckt keines)
            auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0); return readTarget(win.get()); };
            bild(); std::vector<uint8_t> img = bild(); ablegen("karte", f, img);
            int haeuser = 0; for (auto& k : p.mini.top) haeuser += k->haeuser;
            check(p.mini.topDa() && haeuser == 6 && p.miniStatus(false).empty(), nm + "Kacheln der 3D-Fahrt liefern die Gebaeude (" + std::to_string(haeuser) + "), kein Status");
            // Gebaeude im Kartenfenster: Bildpunkte, die vom Kartengrund abweichen (ohne Plattenrand, Nordmarke, Taste und
            // Fahrzeugmarke). Die erfundenen Kacheln enthalten nur Gebaeude, gezeichnet als Flaeche in der Hausfarbe des Themes.
            static const int HAUS[3] = {0x5939AB, 0x1B5C43, 0x1A3964};
            const MiniFrame& mf = miniFrame(f, false); const int grund = (int)(astraColors(f, true).map & 0xFFFFFF);
            auto gebaeude = [&](const std::vector<uint8_t>& bildp, int farbeSoll) {
                int z = 0;
                for (int y = (int)mf.t + 64; y < (int)mf.b - 26; y++) for (int x = (int)mf.l + 26; x < (int)mf.r - 26; x++) {
                    if (std::abs(x - (int)mf.px) < 46 && std::abs(y - (int)mf.py) < 46) continue;
                    const int c2 = farbe(bildp, x, y);
                    if (farbeSoll >= 0 ? abstand(c2, farbeSoll) <= 6 : abstand(c2, grund) > 25) z++;
                }
                return z;
            };
            const int n = gebaeude(img, -1);
            check(n > 600 && gebaeude(img, HAUS[f]) > n / 2, nm + "Gebaeude von oben in der Farbe des Themes (" + std::to_string(n) + " Pixel)");
            // Leistung: nur Zellen im Ausschnitt, das Kartenbild wird beim Nachfahren verschoben statt neu gebaut
            {
                int tris = 0; for (auto& k : p.mini.top) tris += (int)k->art.size() / 3;
                int b0 = p.mini.texBuilds; std::vector<uint8_t> vor = img;
                homePosSet(elapsed() + 5, 0.0009, 0.0012 + 0.00018, 0, -1, 3); std::vector<uint8_t> nach = bild();     // 20 m nach Osten
                Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, true, 0);
                check(p.mini.texBuilds == b0 && diffRegion(vor, nach, (int)mf.l + 8, (int)mf.t + 70, (int)mf.r - 8, (int)mf.b - 8) > 300,
                      nm + "20 m Fahrt verschieben das Kartenbild ohne Neuaufbau (" + std::to_string(p.mini.texBuilds - b0) + ")");
                check(c.triangles <= 2600, nm + "ein Bild ohne Neuaufbau zeichnet keine Kartendreiecke (" + std::to_string(c.triangles) + " Dreiecke; Kacheln: " + std::to_string(tris) + ")");
                bool zellen = true; for (auto& k : p.mini.top) zellen = zellen && k->zelle.size() == (size_t)draufsicht::ARTEN * draufsicht::FAECHER + 1 && k->zelle.back() == k->art.size();
                check(zellen, nm + "Kacheln tragen die Zellenordnung fuer die Sichtbarkeitsauswahl");
                // fertige Ecken: nur was im Ausschnitt liegt; ein Ausschnitt ohne Gebaeude liefert keine Ecken
                TopAuftrag weg; weg.l = 5000; weg.r = 5600; weg.t = 5000; weg.b = 5700; weg.sx = 1; for (auto& q : weg.farbe) q = 0xFF112233;
                std::vector<GfxVertex> ecken; TopService::baue(weg, p.mini.top, ecken);
                TopAuftrag hier = weg; hier.l = -200; hier.r = 300; hier.t = -400; hier.b = 100; std::vector<GfxVertex> da; TopService::baue(hier, p.mini.top, da);
                check(ecken.empty() && !da.empty() && (int)da.size() <= tris * 3 && da[0].c == premul(0xFF112233), nm + "der Worker liefert nur Ecken im Ausschnitt, Farbe vormultipliziert (" + std::to_string(da.size()) + ")");
                homePosSet(elapsed() + 10, 0.0009, 0.0012, 0, -1, 3); bild();
            }
            check(p.astraHud.values.credits.find("OpenFreeMap") != std::string::npos, nm + "Quellenzeile nennt die Kartenquelle");
            // Vollbild zeigt dieselben Gebaeude
            p.openMap(); bild(); p.mini.switchT0 = uptime() - 200; std::vector<uint8_t> gross = bild(); ablegen("vollbild", f, gross);
            const MiniFrame& bf = miniFrame(f, true); int m = 0;
            const MapLook ML = kartenLook(f, true); const int hausGross = (int)(mapMix(ML.land2, ML.mid, 0.55f) & 0xFFFFFF);   // Vollbild: Palette der Kartenseite
            for (int y = (int)bf.t; y < (int)bf.b; y++) for (int x = (int)bf.l; x < (int)bf.r; x++) m += abstand(farbe(gross, x, y), hausGross) <= 6 ? 1 : 0;
            check(p.mode == Painter::MAP && m > n * 0.8, nm + "Vollbild zeigt dieselben Gebaeude in der Farbe seiner Seite (" + std::to_string(m) + " zu " + std::to_string(n) + " Pixel)");
            check(kartenLook(f, true).land == astraColors(f, true).map && kartenLook(f, true).ac == astraColors(f, true).accent, nm + "Vollbildkarte in den Farben des Cockpit-Themes");
            p.closeMap();
            // Massstab ueber 6 m je Rasterpunkt: keine Gebaeude mehr (kleiner als ein Bildpunkt), aber kein Hinweistext
            p.mini.switchT0 = uptime() - 200; bild(); p.mini.cam.k = 8; p.mini.cam.rev++; std::vector<uint8_t> weit = bild(); int w = 0;
            w = gebaeude(weit, -1);
            check(w < n / 20, nm + "ueber 6 m je Rasterpunkt keine Gebaeude (" + std::to_string(w) + " zu " + std::to_string(n) + " Pixel)");
        }
        // ---- Zwei Finger verschieben und zoomen; in HOME findet die Karte von selbst zum Auto zurueck
        {
            homePosReset();
            Painter p(g, F); p.prefs.family = 0; p.prefs.theme = 2; p.prefs.flow = FLOW_OFF; p.miniSync = true; p.interactive = true; p.setPreviewClock("06:27");
            homePosSet(elapsed(), 0.0009, 0.0012, 0, -1, 3);
            int64_t next = 0;
            auto bild = [&]() { Canvas c(g, 1280, 720, win.get()); next = p.draw(c, 1280, 720, true, 0); };
            bild(); bild();
            const MiniFrame& mf = miniFrame(0, false);
            const double cE = p.mini.cam.cE, cN = p.mini.cam.cN, k = p.mini.cam.k;
            p.down(mf.px - 40, mf.py);
            p.touch2(4, mf.px - 40, mf.py, mf.px + 40, mf.py);
            p.touch2(5, mf.px - 40 + 50, mf.py - 30, mf.px + 40 + 50, mf.py - 30);          // beide Finger 50 nach rechts, 30 nach oben
            check(std::fabs(p.mini.cam.k - k) < 1e-9 && std::fabs(p.mini.cam.cE - (cE - 50 / 1.25 * k)) < 1e-6 && std::fabs(p.mini.cam.cN - (cN - 30 / 1.25 * k)) < 1e-6,
                  "2.22 Karte: zwei Finger verschieben die kleine Karte in jede Richtung, Massstab bleibt");
            p.touch2(5, mf.px - 80 + 50, mf.py - 30, mf.px + 80 + 50, mf.py - 30);          // Finger auseinander: vergroessern
            check(p.mini.cam.k < k * 0.6, "2.22 Karte: Finger auseinander vergroessert");
            p.touch2(6, 0, 0, 0, 0); p.release(false);
            check(p.mini.cam.frei && !p.mini.pinch.on, "2.22 Karte: der gewaehlte Ausschnitt bleibt nach dem Loslassen stehen");
            const double vE = p.mini.cam.cE, vN = p.mini.cam.cN, vk = p.mini.cam.k;
            homePosSet(elapsed(), 0.0009, 0.00122, 0, -1, 3); bild();
            check(p.mini.cam.cE == vE && p.mini.cam.cN == vN && next <= MiniCam::RUECK_MS + 1, "2.22 Karte: neuer Standort reisst den Ausschnitt nicht weg; Frist bis zum Zurueckfinden laeuft");
            p.mini.cam.handAt = uptime() - MiniCam::RUECK_MS - 10; bild();
            check(!p.mini.cam.frei && p.mini.cam.gleitet && next <= 33, "2.22 Karte: 8 s nach der Geste beginnt die Karte zum Auto zurueckzugleiten");
            p.mini.cam.gleitT0 = uptime() - MiniCam::GLEIT_MS / 2; bild();
            const double halb = std::hypot(p.mini.cam.cE - p.mini.toE, p.mini.cam.cN - p.mini.toN), ganz = std::hypot(vE - p.mini.toE, vN - p.mini.toN);
            check(p.mini.cam.gleitet && halb > 0.2 * ganz && halb < 0.8 * ganz, "2.22 Karte: das Zurueckfinden gleitet (kein Sprung)");
            p.mini.cam.gleitT0 = uptime() - MiniCam::GLEIT_MS - 5; bild();
            check(!p.mini.cam.gleitet && std::fabs(p.mini.cam.cE - p.mini.toE) < 1e-6 && std::fabs(p.mini.cam.cN - p.mini.toN) < 1e-6 && p.mini.cam.k == vk,
                  "2.22 Karte: danach steht das Auto wieder in der Kartenmitte, der gewaehlte Massstab bleibt");
            bild();
            check(!p.mini.edgeShown, "2.22 Karte: nach dem Zurueckfinden normale Fahrzeugmarke");
            // Im Vollbild bleibt der Ausschnitt, bis der Fahrer das Fadenkreuz oder „Auto“ antippt
            p.openMap(); bild(); p.mini.switchT0 = uptime() - 200; bild();
            const MiniFrame& bf = miniFrame(0, true);
            p.down(bf.px, bf.py); p.drag(bf.px + 60, bf.py); p.drag(bf.px + 120, bf.py + 40); p.release(false);
            const double fE = p.mini.cam.cE;
            p.mini.cam.handAt = uptime() - 60000; bild(); bild();
            check(p.mini.cam.frei && p.mini.cam.cE == fE && !p.mini.cam.gleitet, "2.22 Karte: im Vollbild bleibt der verschobene Ausschnitt auch nach einer Minute");
            p.miniRecenter(); bild();
            check(!p.mini.cam.frei && std::fabs(p.mini.cam.cE - p.mini.toE) < 1e-6, "2.22 Karte: Fadenkreuz bzw. 'Auto' bringt die Karte zum Auto zurueck");
        }
        T.testRoot = nullptr; T.trim(); T.sync = false;
        homePosReset(); car().reset();
    }
}
