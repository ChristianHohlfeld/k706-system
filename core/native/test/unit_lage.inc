// 2.21 Lagefolger der 3D-Fahrt (welt3d_lage.h), Abnahme B-1: gleichmaessige Kamerafahrt bei Standortproben im
// Sekundentakt. Nur erfundene Bahnen in einem fiktiven Bezugssystem (Ursprung 1°/1°); keine echten Fahrten.
// Wahre Bahn in 1-ms-Schritten, Standortprobe alle fixMs (+- Schwankung, mit Verzug und Rauschen), Fahrzeugtempo im
// 120-ms-Takt auf 0,01 km/h gerundet, Bildschritt 34 ms.
#include "../src/welt3d_lage.h"
#include <functional>

namespace lagetest {
using welt3d_lage::Folger;
using welt3d_lage::Lage;
struct Erg {
    int fahrt = 0, steh = 0, rueck = 0, spruenge = 0, verworfen = 0;
    double tempoMin = 9, tempoMax = 0, stufe = 0, quer = 0, bahn = 0, ende = 0, nachlauf = 0, dreh = 0, ruck = 0, startVerzug = 0;
};
struct Lauf {
    std::function<double(double)> tempo, dreh;   // m/s und Grad/s ueber der Zeit in s
    double dauer = 20; int fixMs = 1000, schwankung = 0, verzug = 0; double rauschen = 0;
    int rueckAb = -1, rueckBis = -1;             // ms: Rueckwaertsfahrt (wahre Bahn laeuft zurueck)
    bool signal = false;                         // echtes Rueckwaertssignal vorhanden
    int haengtBis = -1;                          // ms: Signal bleibt nach der Rueckwaertsfahrt bis hierhin an (AUS verloren)
    int ausfallAb = -1, ausfallBis = -1;         // ms: keine Standortproben
    int sprungBei = -1;                          // ms: Standort springt 500 m
};
static Erg fahre(const Lauf& L) {
    const double lat0 = 1, lon0 = 1, kx = Folger::M_GRAD * std::cos(lat0 * Folger::PI / 180), GR = Folger::PI / 180;
    uint32_t seed = 20261231u;
    auto rnd = [&] { seed = 1664525u * seed + 1013904223u; return double(seed >> 8) / 8388608.0 - 1.0; };
    struct W { double x, y, kurs, v; };
    const int n = int(L.dauer * 1000) + 1;
    std::vector<W> w(n);
    double x = 0, y = 0, k = 20;
    for (int i = 0; i < n; i++) {
        const double t = i / 1000.0, v = L.tempo(t), sinn = i >= L.rueckAb && i < L.rueckBis ? -1 : 1;
        if (i == L.sprungBei) { x += 300; y += 400; }
        w[i] = {x, y, k, v};
        k += L.dreh(t) * 0.001 * sinn;
        x += std::sin(k * GR) * v * 0.001 * sinn; y += std::cos(k * GR) * v * 0.001 * sinn;
    }
    Folger f; Erg e; int64_t naechste = 0; double can = 0; Lage alt; bool hat = false; double altDreh = 0; bool hatDreh = false;
    int stehtSeit = -1, faehrtSeit = -1; bool bewegtNachStart = false; double altVor = -1;
    for (int t = 0; t < n; t += 34) {
        if (t % 120 < 34) can = std::round(w[t].v * 3.6 * 100) / 100 / 3.6;
        const bool zurueck = t >= L.rueckAb && t < L.rueckBis;
        if (t >= naechste) {
            if (!(t >= L.ausfallAb && t < L.ausfallBis)) {
                const W& g = w[std::max(0, t - L.verzug)];
                // Rueckwaerts meldet der Empfaenger die Bewegungsrichtung als Kurs.
                const double kurs = std::fmod(g.kurs + (zurueck ? 180 : 0) + 3600, 360.0);
                f.probe(lat0 + (g.y + L.rauschen * rnd()) / Folger::M_GRAD, lon0 + (g.x + L.rauschen * rnd()) / kx, float(kurs), g.v >= 1.4, 1000000 + t, float(can));
            }
            naechste += L.fixMs + (L.schwankung ? int(L.schwankung * rnd()) : 0);
        }
        const Lage l = f.schritt(1000000 + t, float(can), can == 0, L.signal && (zurueck || (t >= L.rueckAb && t < L.haengtBis)));
        if (hat && l.gueltig) {
            const double dx = (l.lon - alt.lon) * kx, dy = (l.lat - alt.lat) * Folger::M_GRAD, r = l.kurs * GR;
            const double vor = dx * std::sin(r) + dy * std::cos(r), qu = dx * std::cos(r) - dy * std::sin(r), soll = can * 0.034;
            const bool sprung = std::hypot(dx, dy) > 50;
            if (!sprung) {
                if (can >= 1.4 && !zurueck && !(L.ausfallAb >= 0 && t >= L.ausfallAb && t < L.ausfallBis + 1500)) {
                    e.fahrt++;
                    if (vor < 0.3 * soll) e.steh++;
                    e.tempoMin = std::min(e.tempoMin, vor / soll); e.tempoMax = std::max(e.tempoMax, vor / soll);
                    // Tempostufe: Aenderung des Kameraschritts von einem Bild zum naechsten, in Teilen des Fahrwegs je Bild.
                    if (altVor >= 0) e.stufe = std::max(e.stufe, std::fabs(vor - altVor) / soll);
                    altVor = vor;
                } else altVor = -1;
                if (vor < -1e-4) e.rueck++;
                e.quer = std::max(e.quer, std::fabs(qu));
                const double dk = std::remainder(double(l.kurs) - alt.kurs, 360.0) / 0.034;
                e.dreh = std::max(e.dreh, std::fabs(dk));
                if (hatDreh) e.ruck = std::max(e.ruck, std::fabs(dk - altDreh));
                altDreh = dk; hatDreh = true;
                const double lx = (l.lon - lon0) * kx, ly = (l.lat - lat0) * Folger::M_GRAD;
                double best = 1e9;
                for (int q = std::max(0, t - 5000); q <= t; q += 20) best = std::min(best, std::hypot(lx - w[q].x, ly - w[q].y));
                if (!zurueck && t > L.rueckBis + 8000) e.bahn = std::max(e.bahn, best);
                // Anfahren: Zeit vom ersten Fahrzeugtempo bis zur ersten Bewegung der Kamera.
                if (can > 0 && faehrtSeit < 0) { faehrtSeit = t; bewegtNachStart = false; }
                if (can == 0) faehrtSeit = -1;
                if (faehrtSeit >= 0 && !bewegtNachStart && vor > 1e-4) { bewegtNachStart = true; e.startVerzug = std::max(e.startVerzug, double(t - faehrtSeit)); }
                // Stand: wie lange laeuft die Kamera nach.
                if (can == 0) { if (stehtSeit < 0) stehtSeit = t; if (std::hypot(dx, dy) > 1e-6) e.nachlauf = std::max(e.nachlauf, double(t - stehtSeit)); }
                else stehtSeit = -1;
            }
        }
        alt = l; hat = l.gueltig;
    }
    e.ende = std::hypot((alt.lon - lon0) * kx - w[n - 1].x, (alt.lat - lat0) * Folger::M_GRAD - w[n - 1].y);
    e.spruenge = f.spruenge; e.verworfen = f.verworfen;
    return e;
}
static std::string zahlen(const Erg& e) {
    char b[320];
    snprintf(b, sizeof b, " [Fahrtbilder %d, Stehbilder %d, rueckwaerts %d, Tempo %.2f..%.2f, Stufe %.2f, quer %.3f m, Bahn %.2f m, Ende %.2f m, Nachlauf %.0f ms, Anfahren %.0f ms, Drehung %.0f Grad/s, Ruck %.1f, Spruenge %d, verworfen %d]",
             e.fahrt, e.steh, e.rueck, e.tempoMin, e.tempoMax, e.stufe, e.quer, e.bahn, e.ende, e.nachlauf, e.startVerzug, e.dreh, e.ruck, e.spruenge, e.verworfen);
    return b;
}
}  // namespace lagetest

static void lageTests() {
    using namespace lagetest;
    auto konst = [](double v) { return [v](double) { return v; }; };
    auto null = [](double) { return 0.0; };
    auto profil = [](double t) { return t < 1 ? 0.0 : t < 7 ? 15.0 * (t - 1) / 6 : t < 12 ? 15.0 : t < 18 ? 15.0 * (18 - t) / 6 : 0.0; };   // 0 -> 54 -> 0 km/h
    auto kurve = [](double t) { return t > 5 && t < 9 ? 22.0 : 0.0; };                                                            // 88 Grad in 4 s
    struct Fall { const char* name; Lauf l; double bahn, ende, ruck, stufe; };   // Grenzen je Fall
    const Fall faelle[] = {
        {"gerade 50 km/h, 1 Hz exakt", {konst(13.9), null, 20, 1000, 0, 0, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, 1 Hz +-70 ms", {konst(13.9), null, 20, 1000, 70, 0, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, +-70 ms, Verzug 300 ms", {konst(13.9), null, 20, 1000, 70, 300, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, Rauschen 0,3 m", {konst(13.9), null, 20, 1000, 70, 300, .3}, .6, 99, 6, .05},
        {"0-54-0 km/h, 1 Hz exakt", {profil, null, 20, 1000, 0, 0, 0}, .4, 3, .5, .25},
        {"0-54-0 km/h, 1 Hz +-70 ms", {profil, null, 20, 1000, 70, 0, 0}, .4, 3, .5, .25},
        {"0-54-0 km/h mit Kurve 22 Grad/s, +-70 ms", {profil, kurve, 20, 1000, 70, 0, 0}, .5, 3, 14, .25},
        {"0-54-0 km/h mit Kurve, Verzug 300 ms, Rauschen 0,3 m", {profil, kurve, 20, 1000, 70, 300, .3}, .8, 6, 14, .25},
        {"Stadt 20 km/h, Kurve 30 Grad/s", {konst(5.6), [](double t) { return t > 5 && t < 8 ? 30.0 : 0.0; }, 16, 1000, 70, 200, .3}, .6, 99, 14, .08},
        {"Autobahn 130 km/h, Bogen 3 Grad/s", {konst(36.1), [](double t) { return t > 5 && t < 15 ? 3.0 : 0.0; }, 20, 1000, 70, 300, .5}, 1.0, 99, 8, .05},
        {"spaete Proben, 1,6 s Abstand", {konst(13.9), null, 20, 1600, 0, 0, 0}, .3, 99, .5, .05},
        {"Probe in jedem Bild (34 ms)", {profil, kurve, 20, 34, 0, 0, 0}, .4, 3, 6, .5},
    };
    for (const Fall& c : faelle) {
        const Erg e = fahre(c.l);
        const std::string z = std::string("Lage ") + c.name + zahlen(e);
        check(e.fahrt > 300 && e.steh == 0, "kein Stehbild in Fahrt: " + z);
        check(e.rueck == 0, "nie rueckwaerts: " + z);
        check(e.tempoMin >= .49 && e.tempoMax <= 3.3, "Welttempo 0,5- bis 3,3-fach: " + z);
        check(e.stufe <= c.stufe, "keine Tempostufen von Bild zu Bild: " + z);
        check(e.quer <= .03, "Bewegung in Blickrichtung (quer hoechstens 3 cm je Bild): " + z);
        check(e.bahn <= c.bahn, "bleibt auf dem gefahrenen Weg: " + z);
        check(e.ende <= c.ende, "Halt nahe am echten Haltepunkt: " + z);
        check(e.ruck <= c.ruck, "Drehung ohne Ruck: " + z);
        check(e.startVerzug <= 160, "Welt bewegt sich beim Anfahren sofort: " + z);
        check(e.nachlauf <= 1500, "Welt steht spaetestens 1,5 s nach dem Halt: " + z);
        check(e.spruenge == 0 && e.verworfen == 0, "keine Probe verworfen, kein Sprung: " + z);
    }
    {   // Schritttempo mit starkem Standortrauschen: langsam, aber weder Stehbild noch Rueckwaertslauf.
        const Erg e = fahre({konst(1.4), null, 30, 1000, 70, 200, 1.0});
        const std::string z = "Lage Schritttempo 5 km/h, Rauschen 1 m" + zahlen(e);
        check(e.rueck == 0, "nie rueckwaerts: " + z);
        check(e.steh <= 60, "hoechstens zwei kurze Halte bei unsicherer Richtung: " + z);
        check(e.bahn <= 2.5, "bleibt am Weg: " + z);
    }
    {   // Standortausfall 2,5 s bei 50 km/h: Die Kamera faehrt geradeaus weiter und findet ohne Rueckwaertslauf zurueck.
        Lauf l{konst(13.9), null, 20, 1000, 0, 0, 0}; l.ausfallAb = 8000; l.ausfallBis = 10500;
        const Erg e = fahre(l);
        const std::string z = "Lage Standortausfall 2,5 s" + zahlen(e);
        check(e.rueck == 0 && e.steh == 0, "Ausfall ohne Stehbild und Rueckwaertslauf: " + z);
        check(e.bahn <= .5 && e.spruenge == 0, "Ausfall ohne Sprung: " + z);
    }
    {   // Rueckwaertsfahrt mit echtem Signal: Kamera haelt sofort, laeuft nie rueckwaerts, faehrt danach weiter.
        auto v = [](double t) { return t < 1 ? 0.0 : t < 6 ? 2.0 : t < 8 ? 0.0 : t < 20 ? 6.0 : 0.0; };
        Lauf l{v, null, 22, 1000, 70, 200, .2}; l.rueckAb = 1000; l.rueckBis = 7000; l.signal = true;
        const Erg e = fahre(l);
        const std::string z = "Lage rueckwaerts mit Signal, dann vorwaerts" + zahlen(e);
        check(e.rueck == 0, "Welt laeuft nie rueckwaerts: " + z);
        check(e.fahrt > 250 && e.steh <= 90, "nach dem Rangieren faehrt die Welt wieder mit: " + z);
        check(e.bahn <= 1.5, "findet auf den Weg zurueck: " + z);
    }
    {   // AUS-Meldung verloren: Das Signal bleibt nach dem Rangieren an, das Auto faehrt vorwaerts (unter 25 km/h).
        // Die Welt darf nicht stehen bleiben: Die erste Probe klar vor dem Wegende widerlegt das Signal.
        auto v = [](double t) { return t < 1 ? 0.0 : t < 6 ? 2.0 : t < 8 ? 0.0 : t < 20 ? 6.0 : 0.0; };
        Lauf l{v, null, 22, 1000, 70, 200, .2}; l.rueckAb = 1000; l.rueckBis = 7000; l.signal = true; l.haengtBis = 22000;
        const Erg e = fahre(l);
        const std::string z = "Lage haengendes Rueckwaertssignal bei Vorwaertsfahrt" + zahlen(e);
        check(e.rueck == 0, "Welt laeuft nie rueckwaerts: " + z);
        check(e.fahrt > 250 && e.steh <= 110, "haengendes Signal haelt die Welt nicht fest: " + z);
        check(e.bahn <= 1.5, "findet auf den Weg zurueck: " + z);
    }
    {   // Dasselbe ohne Rangieren davor: Signal haengt seit dem Start, das Auto faehrt 20 km/h vorwaerts.
        Lauf l{konst(5.6), null, 16, 1000, 70, 200, .2}; l.rueckAb = 0; l.rueckBis = 0; l.signal = true; l.haengtBis = 16000;
        const Erg e = fahre(l);
        const std::string z = "Lage Rueckwaertssignal haengt seit dem Start" + zahlen(e);
        check(e.rueck == 0 && e.steh <= 75, "Welt faehrt nach hoechstens 2,5 s mit: " + z);
        check(e.bahn <= 1.5, "bleibt am Weg: " + z);
    }
    {   // Rueckwaertsfahrt ohne Signal: hoechstens kurzes Vorkriechen, dann Halt; nie rueckwaerts.
        auto v = [](double t) { return t < 1 ? 0.0 : t < 6 ? 2.0 : t < 8 ? 0.0 : t < 20 ? 6.0 : 0.0; };
        Lauf l{v, null, 22, 1000, 70, 200, .2}; l.rueckAb = 1000; l.rueckBis = 7000;
        const Erg e = fahre(l);
        const std::string z = "Lage rueckwaerts ohne Signal, dann vorwaerts" + zahlen(e);
        check(e.rueck == 0, "Welt laeuft nie rueckwaerts: " + z);
        check(e.bahn <= 1.5, "findet auf den Weg zurueck: " + z);
    }
    {   // Standort springt 500 m (Rueckkehr nach langem Ausfall): neu aufsetzen statt Kameraflug.
        Lauf l{konst(8.0), null, 16, 1000, 0, 0, 0}; l.sprungBei = 8000;
        const Erg e = fahre(l);
        const std::string z = "Lage Sprung 500 m" + zahlen(e);
        check(e.spruenge == 1 && e.tempoMax <= 3.3, "ein Sprung, kein Flug: " + z);
        check(e.rueck == 0 && e.ende <= 25, "danach wieder am Weg: " + z);
    }
    {   // Stand: Standortrauschen bewegt die Kamera nie; ohne Vorgeschichte sitzt sie genau auf der Probe.
        Folger f; const double lat = 1, lon = 1;
        f.probe(lat, lon, 77, false, 5000, 0);
        Lage a = f.schritt(5000, 0, true, false);
        check(a.gueltig && a.lat == lat && a.lon == lon && std::fabs(a.kurs - 77) < 1e-3, "Lage: erste Probe wird genau uebernommen");
        bool gleich = true; uint32_t s = 7;
        for (int i = 1; i <= 120; ++i) {
            s = 1664525u * s + 1013904223u; const double dx = (double(s >> 8) / 8388608.0 - 1.0) * 3e-5;
            s = 1664525u * s + 1013904223u; const double dy = (double(s >> 8) / 8388608.0 - 1.0) * 3e-5;
            if (i % 30 == 0) f.probe(lat + dy, lon + dx, float(i), false, 5000 + i * 34, 0);
            const Lage b = f.schritt(5000 + i * 34, 0, true, false);
            gleich &= b.lat == a.lat && b.lon == a.lon && b.kurs == a.kurs;
        }
        check(gleich, "Lage: im Stand bewegen Standortrauschen (3 m) und Kursrauschen die Kamera nicht");
        f.zuruecksetzen();
        check(!f.gueltig() && !f.schritt(9000, 5, false, false).gueltig, "Lage: nach dem Ruecksetzen gibt es keine Lage bis zur naechsten Probe");
    }
}
