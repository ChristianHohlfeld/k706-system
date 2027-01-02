// 2.22.4: eigene Formen der Nebenseiten je Design (formen.cpp, docs/v2.22-dashboard.md §9). Gemessen am fertigen Bild, in allen sechs
// Varianten: Violett-Neon schraeg und umrandet, Vektor rechtwinklig mit feiner Linie, Flutlicht schraeg mit roter Kante.
// Die Tippflaechen liegen in allen drei Designs gleich.
static void formenTests() {
    using namespace c222; using ortungtest::fmt;
    Gfx g; if (!flowGl() || !g.init()) { check(false, "Formen: kein GL-Kontext"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts"); TexRef win = g.makeTarget(1280, 720, 0);
    for (int f = 0; f < FAM_COUNT; f++) for (int n = 0; n < 2; n++) {
        Painter p(g, F); p.prefs.family = f; p.prefs.theme = n ? 2 : 1; p.prefs.flow = FLOW_OFF; p.interactive = true; p.setPreviewClock("06:27");
        auto l = std::make_shared<std::vector<AppEntry>>(); for (int i = 0; i < 7; i++) { AppEntry a; a.label = "Programm"; a.key = a.pkg = "x.y" + std::to_string(i); l->push_back(a); } p.host.apps = l; p.host.appsGen = 1;
        MyDesign d; d.name = "Eins"; d.family = (f + 1) % 3; p.host.myDesigns.push_back(d);
        int aufrufe = 0; auto bild = [&](int m) { p.mode = m; for (int i = 0; i < 2; i++) { Canvas c(g, 1280, 720, win.get()); p.draw(c, 1280, 720, false, 0); aufrufe = c.drawCalls; } return readTarget(win.get()); };
        const int form = kartenStil(f); const FamPal& q = FAM_BASE[f][n ? 0 : 1]; const int akzent = q.a & 0xFFFFFF, rot = n ? 0xF74151 : 0xBA1638; const std::string nm = std::string(FAM_NAME[f]) + (n ? " dunkel" : " hell");
        // linke Kante einer Taste in drei Hoehen: wo beginnt sie? (erster Bildpunkt von links, der vom Grund davor deutlich abweicht)
        auto kante = [&](const std::vector<uint8_t>& b, int l0, int y) { const int grund = farbe(b, l0 - 5, y); for (int x = l0 - 4; x < l0 + 40; x++) if (abstand(farbe(b, x, y), grund) > 14) return x; return 999; };
        struct Ort { int m; const char* was; int l, t, b; };
        for (const Ort& o : {Ort{Painter::SETTINGS, "Einstellungen", 40, 636, 712}, Ort{Painter::DESIGNS, "Design", 40, 544, 612}, Ort{Painter::THEME, "Farben", 40, 636, 712}, Ort{Painter::MYDESIGNS, "Meine Designs", 648, 636, 712}}) {
            const auto b = bild(o.m); ablegen(("formen-" + std::to_string(n) + "-" + o.was).c_str(), f, b);
            const int oben = kante(b, o.l, o.t + 12), mitte = kante(b, o.l, (o.t + o.b) / 2), unten = kante(b, o.l, o.b - 14); char z[96]; snprintf(z, sizeof z, " (linke Kante oben %d, Mitte %d, unten %d, %d Aufrufe)", oben, mitte, unten, aufrufe);
            int rote = 0, helle = 0; for (int y = o.t + 8; y < o.b - 8; y += 2) for (int x = o.l - 1; x < o.l + 24; x++) { rote += abstand(farbe(b, x, y), rot) < 24; helle += abstand(farbe(b, x, y), akzent) < 24; }
            if (form == FAM_APEX) check(std::abs(oben - unten) <= 1 && std::abs(oben - o.l) <= 1 && rote == 0, "Formen " + nm + " " + o.was + ": Taste rechtwinklig, feine Linie" + z);
            else if (form == FAM_NITRO) check(oben - unten >= 5 && mitte >= unten && helle > 20, "Formen " + nm + " " + o.was + ": Taste schraeg und umrandet" + z);
            else check(oben - unten >= 8 && mitte > unten && rote > 60, "Formen " + nm + " " + o.was + ": Taste schraeg mit roter Kante" + z);
            check(aufrufe < 400, "Formen " + nm + " " + o.was + ": wenige Zeichenaufrufe" + z);
        }
        // die gewaehlte Taste (Dunkel oder Hell auf der Designseite): Gold in Violett-Neon, sonst der Akzent
        { p.openDesigns(); const auto b = bild(Painter::DESIGNS); const int c = farbe(b, (n ? 338 : 40) + 60, 146); const bool gold = ((c >> 16) & 255) > 230 && ((c >> 8) & 255) > 140 && (c & 255) < 120; check(form == FAM_NITRO ? gold : abstand(c, akzent) < 12, fmt("Formen %s: gewaehlte Taste in der Farbe des Designs (%06x)", nm.c_str(), c)); }
        {   // Tippflaechen wie bisher, auch an der Ecke, die die Schraege ausspart
            bild(Painter::SETTINGS); p.down(42, 638); p.release(true); const bool a = p.mode == Painter::HOME; bild(Painter::SETTINGS); p.down(954, 638); p.release(true); const bool b = p.mode == Painter::DIAG;
            p.openDesigns(); bild(Painter::DESIGNS); p.down(42, 546); p.release(true); check(a && b && p.mode == Painter::THEME, fmt("Formen %s: Tippflaechen unveraendert (%d %d %d)", nm.c_str(), a, b, p.mode)); }
        for (int m : {Painter::APPS, Painter::GARAGE, Painter::DIAG, Painter::VERSIONS}) { const auto b = bild(m); ablegen(("formen-" + std::to_string(n) + "-seite" + std::to_string((int)m)).c_str(), f, b); check(aufrufe >= 3 && aufrufe < 400, fmt("Formen %s Seite %d: %d Aufrufe", nm.c_str(), (int)m, aufrufe)); }
    }
}
