// 2.21 Kamerafahrt der 3D-Fahrt (seit 2.22.2 ortung.h, hier ohne Strassennetz): gleichmaessige Kamerafahrt bei Standortproben im Sekundentakt
// (Abnahme B-1), Anfahren nach einem Halt mit wanderndem Standort (B-3), Kaltstart ohne Kurs und Ausparken mit
// Lenkeinschlag (B-4), Wenden und Rangieren ohne Rueckwaertssignal (B-5). Nur erfundene Bahnen in einem fiktiven Bezugssystem (Ursprung 1°/1°); keine echten Fahrten.
// Wahre Bahn in 1-ms-Schritten, Standortprobe alle fixMs (+- Schwankung, mit Verzug und Rauschen), Fahrzeugtempo im
// 120-ms-Takt auf 0,01 km/h gerundet, Bildschritt 34 ms. Aufruffolge und Kursregel wie in welt3d.cpp bild().
#include "../src/ortung.h"
#include <functional>

namespace lagetest {
struct Lage { bool gueltig = false; double lon = 0, lat = 0; float kurs = 0; };
/** Die Ortung ohne Strassennetz, gefuettert wie im Cockpit: Meldung und Fahrzeugtempo, ein Schritt je Bild. */
struct Folger {
    static constexpr double M_GRAD = GEO_R * M_PI / 180, PI = M_PI;
    Ortung o; HomePos p;
    void probe(double lat, double lon, float kurs, float kmh, int64_t at) { p.lat = lat; p.lon = lon; p.course = kurs; p.kmh = kmh; p.at = at; p.acc = 4; p.seq++; }
    Lage schritt(int64_t now, float v, bool rueck, int64_t canAt = 0) {
        Ortung::Fahrzeug f; f.can = true; f.canAt = canAt; f.kmh = v * 3.6f; f.rueck = rueck && f.kmh < 25;
        const Ortung::Lage& l = o.schritt(now, p, f); return {l.da, l.lon, l.lat, l.kurs};
    }
};
struct Erg {
    int fahrt = 0, steh = 0, rueck = 0, spruenge = 0, verworfen = 0;
    double tempoMin = 9, tempoMax = 0, stufe = 0, quer = 0, bahn = 0, ende = 0, nachlauf = 0, dreh = 0, ruck = 0, startVerzug = 0;
    double stehMs = 0;      // laengste Folge von Stehbildern in Vorwaertsfahrt ab 5 km/h
    double hub = 0;         // groesster Kameraschritt eines Bilds ueber den Fahrweg des Autos hinaus, in m (ohne L-7)
    double blick = 0;       // groesster Blickfehler gegen die Fahrzeugrichtung, ab blickAb nach jedem Anfahren vorwaerts
    double richtig = 0;     // ms nach dem Anfahren vorwaerts, ab denen Blick (unter 25 Grad) und Ort (Nachlauf + 4 m) stimmen
    double seite = 0;       // groesster seitlicher Abstand der Kamera von der Geraden durch den Start in Richtung k0, in m
    double zuletzt = 0;     // wie richtig, aber nur fuer die letzte Vorwaertsfahrt des Laufs
};
struct Lauf {
    std::function<double(double)> tempo, dreh;   // m/s und Grad/s ueber der Zeit in s
    double dauer = 20; int fixMs = 1000, schwankung = 0, verzug = 0; double rauschen = 0;
    int rueckAb = -1, rueckBis = -1;             // ms: Rueckwaertsfahrt (wahre Bahn laeuft zurueck)
    bool signal = false;                         // echtes Rueckwaertssignal vorhanden
    int haengtBis = -1;                          // ms: Signal bleibt nach der Rueckwaertsfahrt bis hierhin an (AUS verloren)
    int ausfallAb = -1, ausfallBis = -1;         // ms: keine Standortproben
    int sprungBei = -1;                          // ms: Standort springt 500 m
    double rauschStand = 0;                      // m: Standortrauschen nur im Stand (gleichverteilt, je Probe neu)
    double wandern = 0;                          // m: langsam wandernder Standort (Streuung, Abklingzeit 30 s)
    double kursRauschen = 0;                     // Grad: Kursrauschen unter 11 km/h (darueber ein Viertel)
    bool kalt = false;                           // App-Start im Stand: noch kein Kurs, der Adapter meldet Norden
    bool ohneKurs = false;                       // Empfaenger liefert nie einen Kurs: Richtung nur aus der Sehne
    double k0 = 20;                              // Fahrzeugrichtung am Anfang in Grad
    int blickAb = 3000;                          // ms nach dem Anfahren, ab denen der Blick stimmen muss
    uint32_t saat = 20261231u;
    std::function<bool(double)> rueck = nullptr; // mehrere Rueckwaertsfahrten: wahr, solange es rueckwaerts geht (statt rueckAb/rueckBis)
};
static Erg fahre(const Lauf& L) {
    const double lat0 = 1, lon0 = 1, kx = Folger::M_GRAD * std::cos(lat0 * Folger::PI / 180), GR = Folger::PI / 180;
    uint32_t seed = L.saat;
    auto rnd = [&] { seed = 1664525u * seed + 1013904223u; return double(seed >> 8) / 8388608.0 - 1.0; };
    struct W { double x, y, kurs, v; };
    const int n = int(L.dauer * 1000) + 1;
    auto rw = [&](int ms) { return L.rueck ? L.rueck(ms / 1000.0) : ms >= L.rueckAb && ms < L.rueckBis; };
    std::vector<W> w(n);
    double x = 0, y = 0, k = L.k0;
    for (int i = 0; i < n; i++) {
        const double t = i / 1000.0, v = L.tempo(t), sinn = rw(i) ? -1 : 1;
        if (i == L.sprungBei) { x += 300; y += 400; }
        w[i] = {x, y, k, v};
        k += L.dreh(t) * 0.001 * sinn;
        x += std::sin(k * GR) * v * 0.001 * sinn; y += std::cos(k * GR) * v * 0.001 * sinn;
    }
    Folger f; Erg e; int64_t naechste = 0; double can = 0; int canT = 0; Lage alt; bool hat = false; double altDreh = 0; bool hatDreh = false;
    int stehtSeit = -1, faehrtSeit = -1; bool bewegtNachStart = false; double altVor = -1;
    double wx = 0, wy = 0; float letzterKurs = L.kalt ? -1.f : float(L.k0);
    int vorSeit = -1, stehFolge = 0; double richtigAb = -1;
    auto falte = [&] { if (vorSeit >= 0) { e.zuletzt = richtigAb < 0 ? 1e9 : richtigAb; e.richtig = std::max(e.richtig, e.zuletzt); } };
    for (int t = 0; t < n; t += 34) {
        if (t % 120 < 34) { can = std::round(w[t].v * 3.6 * 100) / 100 / 3.6; canT = t; }
        const bool zurueck = rw(t);
        if (t >= naechste) {
            if (!(t >= L.ausfallAb && t < L.ausfallBis)) {
                const W& g = w[std::max(0, t - L.verzug)];
                if (L.wandern > 0) {
                    const double a = std::exp(-L.fixMs / 30000.0), b = L.wandern * std::sqrt(1 - a * a);
                    wx = wx * a + b * (rnd() + rnd() + rnd()); wy = wy * a + b * (rnd() + rnd() + rnd());
                }
                const double r = L.rauschen + (g.v < .3 ? L.rauschStand : 0);
                // Der Empfaenger meldet einen Kurs nur in Bewegung, rueckwaerts die Bewegungsrichtung. Wie im Adapter
                // gilt ohne Kurs der letzte gemeldete, vor dem ersten Norden; als Fahrtrichtung zaehlt er ab 5 km/h.
                const bool hatKurs = !L.ohneKurs && g.v >= .3;
                if (hatKurs) letzterKurs = float(std::fmod(g.kurs + (zurueck ? 180 : 0) + L.kursRauschen * rnd() * (g.v < 3 ? 1 : .25) + 3600, 360.0));
                f.probe(lat0 + (g.y + wy + r * rnd()) / Folger::M_GRAD, lon0 + (g.x + wx + r * rnd()) / kx, hatKurs || !f.p.seq ? letzterKurs : -1.f, float(g.v * 3.6), 1000000 + std::max(0, t - L.verzug));
            }
            naechste += L.fixMs + (L.schwankung ? int(L.schwankung * rnd()) : 0);
        }
        const Lage l = f.schritt(1000000 + t, float(can), L.signal && (zurueck || (t >= L.rueckAb && t < L.haengtBis)), 1000000 + canT);
        if (hat && l.gueltig) {
            const double dx = (l.lon - alt.lon) * kx, dy = (l.lat - alt.lat) * Folger::M_GRAD, r = l.kurs * GR;
            const double vor = dx * std::sin(r) + dy * std::cos(r), qu = dx * std::cos(r) - dy * std::sin(r), soll = can * 0.034;
            const bool sprung = std::hypot(dx, dy) > 50;
            // Anfahren vorwaerts: nach Stand oder Rueckwaertsfahrt.
            const bool vorwaerts = w[t].v > 0 && !zurueck;
            if (vorwaerts && vorSeit < 0) { vorSeit = t; richtigAb = -1; }
            if (!vorwaerts && vorSeit >= 0) { falte(); vorSeit = -1; }
            if (!sprung) {
                e.hub = std::max(e.hub, std::hypot(dx, dy) - soll);
                e.seite = std::max(e.seite, std::fabs((l.lon - lon0) * kx * std::cos(L.k0 * GR) - (l.lat - lat0) * Folger::M_GRAD * std::sin(L.k0 * GR)));
                if (vorwaerts) {
                    const double lx = (l.lon - lon0) * kx, ly = (l.lat - lat0) * Folger::M_GRAD;
                    const double bf = std::fabs(std::remainder(double(l.kurs) - w[t].kurs, 360.0));
                    if (can >= 1.4 && t - vorSeit >= L.blickAb) e.blick = std::max(e.blick, bf);
                    if (bf < 25 && std::hypot(lx - w[t].x, ly - w[t].y) < 2.0 * can + 4) { if (richtigAb < 0) richtigAb = t - vorSeit; } else richtigAb = -1;
                }
                if (can >= 1.4 && !zurueck && !(L.ausfallAb >= 0 && t >= L.ausfallAb && t < L.ausfallBis + 1500)) {
                    e.fahrt++;
                    if (vor < 0.3 * soll) { e.steh++; e.stehMs = std::max(e.stehMs, 34.0 * ++stehFolge); } else stehFolge = 0;
                    e.tempoMin = std::min(e.tempoMin, vor / soll); e.tempoMax = std::max(e.tempoMax, vor / soll);
                    // Tempostufe: Aenderung des Kameraschritts von einem Bild zum naechsten, in Teilen des Fahrwegs je Bild.
                    if (altVor >= 0) e.stufe = std::max(e.stufe, std::fabs(vor - altVor) / soll);
                    altVor = vor;
                } else { altVor = -1; stehFolge = 0; }
                if (vor < -1e-4) e.rueck++;
                // Seitlich zieht die Kamera hoechstens 4 % ihres Fahrwegs nach (L-1); gezaehlt wird, was darueber liegt.
                e.quer = std::max(e.quer, std::fabs(qu) - .045 * std::hypot(dx, dy));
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
    falte();
    e.ende = std::hypot((alt.lon - lon0) * kx - w[n - 1].x, (alt.lat - lat0) * Folger::M_GRAD - w[n - 1].y);
    e.spruenge = f.o.spruenge;
    return e;
}
static std::string zahlen(const Erg& e) {
    char b[480];
    snprintf(b, sizeof b, " [Fahrtbilder %d, Stehbilder %d (laengstens %.0f ms), rueckwaerts %d, Tempo %.2f..%.2f, Stufe %.2f, quer %.3f m, Bahn %.2f m, Ende %.2f m, Nachlauf %.0f ms, Anfahren %.0f ms, Drehung %.0f Grad/s, Ruck %.1f, Blick %.1f Grad, richtig ab %.0f ms, seitlich %.2f m, Schritt ueber Fahrweg %.2f m, Spruenge %d, verworfen %d]",
             e.fahrt, e.steh, e.stehMs, e.rueck, e.tempoMin, e.tempoMax, e.stufe, e.quer, e.bahn, e.ende, e.nachlauf, e.startVerzug, e.dreh, e.ruck, e.blick, e.richtig, e.seite, e.hub, e.spruenge, e.verworfen);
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
    // 2.22.2: Diese Faelle laufen OHNE Strasse und ohne Lenkrad. Die Anzeige folgt dem Auto jetzt auf 0,5 bis 0,9 s statt 1,3
    // Meldeabstaende; in einer Kurve, von der sie erst mit der naechsten Meldung erfaehrt, weicht sie deshalb einige Meter vom
    // Fahrweg ab (bis 2.22.1: unter 1 m, aber weit hinter dem Auto). Auf einer Strasse der Karte gilt unit_ortung.inc.
    const Fall faelle[] = {
        {"gerade 50 km/h, 1 Hz exakt", {konst(13.9), null, 20, 1000, 0, 0, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, 1 Hz +-70 ms", {konst(13.9), null, 20, 1000, 70, 0, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, +-70 ms, Verzug 300 ms", {konst(13.9), null, 20, 1000, 70, 300, 0}, .3, 99, .5, .05},
        {"gerade 50 km/h, Rauschen 0,3 m", {konst(13.9), null, 20, 1000, 70, 300, .3}, .6, 99, 6, .05},
        {"0-54-0 km/h, 1 Hz exakt", {profil, null, 20, 1000, 0, 0, 0}, .4, 3, .5, .25},
        {"0-54-0 km/h, 1 Hz +-70 ms", {profil, null, 20, 1000, 70, 0, 0}, .4, 3, .5, .25},
        {"0-54-0 km/h mit Kurve 22 Grad/s, +-70 ms", {profil, kurve, 20, 1000, 70, 0, 0}, 4, 3, 25, .25},
        {"0-54-0 km/h mit Kurve, Verzug 300 ms, Rauschen 0,3 m", {profil, kurve, 20, 1000, 70, 300, .3}, 5.7, 6, 25, .25},   // 2.22.4: der Ort ist naeher an jetzt, weicht in der noch unbekannten Kurve also etwas weiter ab
        {"Stadt 20 km/h, Kurve 30 Grad/s", {konst(5.6), [](double t) { return t > 5 && t < 8 ? 30.0 : 0.0; }, 16, 1000, 70, 200, .3}, 2.5, 99, 25, .08},
        {"Autobahn 130 km/h, Bogen 3 Grad/s", {konst(36.1), [](double t) { return t > 5 && t < 15 ? 3.0 : 0.0; }, 20, 1000, 70, 300, .5}, 5, 99, 8, .05},
        {"spaete Proben, 1,6 s Abstand", {konst(13.9), null, 20, 1600, 0, 0, 0}, .3, 99, .5, .05},
        {"Probe in jedem Bild (34 ms)", {profil, kurve, 20, 34, 0, 0, 0}, .4, 3, 14, .5},
    };
    for (const Fall& c : faelle) {
        const Erg e = fahre(c.l);
        const std::string z = std::string("Lage ") + c.name + zahlen(e);
        check(e.fahrt > 300 && e.steh == 0, "kein Stehbild in Fahrt: " + z);
        check(e.rueck == 0, "nie rueckwaerts: " + z);
        check(e.tempoMin >= .49 && e.tempoMax <= 3.3, "Welttempo 0,5- bis 3,3-fach: " + z);
        check(e.stufe <= c.stufe, "keine Tempostufen von Bild zu Bild: " + z);
        check(e.quer <= .055, "Bewegung in Blickrichtung (quer hoechstens 4,5 % des Fahrwegs und 5,5 cm je Bild): " + z);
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
        check(e.steh == 0, "kein Stehbild: " + z);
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
    {   // Rueckwaertsfahrt ohne Signal gleich nach dem Start (Fahrtrichtung noch nie belegt): Die Kamera folgt der
        // Bewegung und dreht beim Vorwaertsfahren um; nie rueckwaerts, kein langes Stehbild.
        auto v = [](double t) { return t < 1 ? 0.0 : t < 6 ? 2.0 : t < 8 ? 0.0 : t < 20 ? 6.0 : 0.0; };
        Lauf l{v, null, 22, 1000, 70, 200, .2}; l.rueckAb = 1000; l.rueckBis = 7000;
        const Erg e = fahre(l);
        const std::string z = "Lage rueckwaerts ohne Signal, dann vorwaerts" + zahlen(e);
        check(e.rueck == 0, "Welt laeuft nie rueckwaerts: " + z);
        check(e.stehMs <= 700 && e.spruenge == 0, "hoechstens kurze Drehung auf der Stelle, kein Sprung: " + z);
        check(e.bahn <= 1.5, "findet auf den Weg zurueck: " + z);
    }
    {   // Standort springt 500 m (Rueckkehr nach langem Ausfall): neu aufsetzen statt Kameraflug.
        Lauf l{konst(8.0), null, 16, 1000, 0, 0, 0}; l.sprungBei = 8000;
        const Erg e = fahre(l);
        const std::string z = "Lage Sprung 500 m" + zahlen(e);
        check(e.spruenge == 1 && e.tempoMax <= 3.3, "ein Sprung, kein Flug: " + z);
        check(e.rueck == 0 && e.ende <= 25, "danach wieder am Weg: " + z);
    }
    // Schlechtester Wert ueber mehrere Zufallsverlaeufe.
    auto schlimmster = [](Lauf l, int laeufe) {
        Erg m;
        for (int k = 0; k < laeufe; ++k) {
            l.saat = 20261231u + 7919u * uint32_t(k);
            const Erg e = fahre(l);
            m.fahrt += e.fahrt; m.steh += e.steh; m.rueck += e.rueck; m.spruenge += e.spruenge; m.verworfen += e.verworfen;
            m.tempoMin = std::min(m.tempoMin, e.tempoMin); m.tempoMax = std::max(m.tempoMax, e.tempoMax);
            m.stufe = std::max(m.stufe, e.stufe); m.quer = std::max(m.quer, e.quer); m.bahn = std::max(m.bahn, e.bahn); m.ende = std::max(m.ende, e.ende);
            m.nachlauf = std::max(m.nachlauf, e.nachlauf); m.dreh = std::max(m.dreh, e.dreh); m.ruck = std::max(m.ruck, e.ruck);
            m.startVerzug = std::max(m.startVerzug, e.startVerzug); m.stehMs = std::max(m.stehMs, e.stehMs); m.hub = std::max(m.hub, e.hub);
            m.blick = std::max(m.blick, e.blick); m.richtig = std::max(m.richtig, e.richtig); m.seite = std::max(m.seite, e.seite); m.zuletzt = std::max(m.zuletzt, e.zuletzt);
        }
        return m;
    };
    {   // Abnahme B-3: Anfahren nach einem Halt, waehrend der Standort rauscht und wandert. 50 km/h, Bremsen, 20 s Halt,
        // Anfahren in 5 s auf 50 km/h oder auf Schritttempo (6 km/h), weiter geradeaus. Je 12 Zufallsverlaeufe.
        // Der Blick muss ab 1 s nach dem Anfahren stimmen; die Kamera darf nie stehen und nie springen.
        struct Art { const char* name; double rauschStand, wandern, rauschen, kursRauschen; int schwankung, verzug; bool ohneKurs; double blick, seite; };
        const Art arten[] = {
            {"Standortrauschen 3 m im Stand", 3, 0, 0, 0, 0, 0, false, 3, .5},
            {"Wandern 2 m, Rauschen 0,3 m, +-70 ms, Verzug 300 ms", 0, 2, .3, 0, 70, 300, false, 3, 6},
            {"Rauschen 3 m im Stand, Wandern 2 m, Kursrauschen 8 Grad", 3, 2, .3, 8, 70, 300, false, 12, 6},
            {"Rauschen 3 m im Stand, Wandern 2 m, Empfaenger ohne Kurs (Richtung nur aus der Sehne)", 3, 2, .3, 0, 70, 300, true, 25, 8},
        };
        for (const double ziel : {13.9, 1.67}) for (const Art& a : arten) {
            auto v = [ziel](double t) { return t < 6 ? 13.9 : t < 10 ? 13.9 * (10 - t) / 4 : t < 30 ? 0.0 : t < 35 ? ziel * (t - 30) / 5 : ziel; };
            Lauf l{v, null, ziel > 5 ? 48.0 : 70.0, 1000, a.schwankung, a.verzug, a.rauschen};
            l.rauschStand = a.rauschStand; l.wandern = a.wandern; l.kursRauschen = a.kursRauschen; l.ohneKurs = a.ohneKurs; l.blickAb = 1000;
            const Erg e = schlimmster(l, 12);
            const std::string z = std::string("Lage Anfahren nach Halt auf ") + (ziel > 5 ? "50 km/h, " : "Schritttempo, ") + a.name + zahlen(e);
            check(e.blick <= a.blick, "Blick bleibt auf der Strasse: " + z);
            check(e.fahrt > 3000 && e.steh == 0 && e.startVerzug <= 160, "kein Stehbild, Welt faehrt sofort mit: " + z);
            check(e.hub <= .3 && e.spruenge == 0 && e.rueck == 0, "kein Sprung, nie rueckwaerts: " + z);
            check(e.seite <= a.seite, "Kamera bleibt an der Strasse: " + z);
        }
    }
    {   // Abnahme B-4: App-Start im Stand ohne Kurs (der Adapter meldet Norden), Losfahren in acht Himmelsrichtungen,
        // in 6 s auf 30 km/h; Standort fehlerfrei. Probe faellt auf den Anfahrmoment oder 500 ms daneben.
        for (int richtung = 0; richtung < 360; richtung += 45) for (const int phase : {0, 500}) {
            const double t0 = 4 + phase / 1000.0;
            auto v = [t0](double t) { return t < t0 ? 0.0 : std::min(8.33, (t - t0) / 6 * 8.33); };
            Lauf l{v, null, 24, 1000, 0, 0, 0}; l.kalt = true; l.k0 = richtung; l.blickAb = 3500;
            const Erg e = fahre(l);
            char name[96]; snprintf(name, sizeof name, "Lage Kaltstart ohne Kurs, Fahrt nach Kurs %d, Probenlage %d ms", richtung, phase);
            const std::string z = name + zahlen(e);
            check(e.stehMs <= 950, "kein Stehbild ueber 0,95 s (2.22.2: ohne bekannte Richtung steht die Kamera bis zum ersten Kurs, statt nach Norden zu fahren): " + z);
            check(e.hub <= .5 && e.spruenge == 0 && e.rueck == 0, "kein Sprung, nie rueckwaerts: " + z);
            check(e.blick <= 4 && e.richtig <= 3500, "Blick und Ort stimmen spaetestens 3,5 s nach dem Anfahren: " + z);
            check(e.bahn <= 3, "Kamera faehrt hoechstens wenige Meter in die falsche Richtung: " + z);
        }
    }
    {   // Abnahme B-4: Ausparken. 8 m rueckwaerts (5,4 km/h: Empfaenger meldet Kurs; 3,6 km/h: nur Sehne), wahlweise mit
        // Lenkeinschlag, 2 s Stand, dann vorwaerts in 6 s auf 30 km/h. Mit Signal (EIN bis 1 s nach dem Zuruecksetzen)
        // und ohne; nach einer Anfahrt mit 30 km/h (Fahrtrichtung belegt) und direkt nach dem App-Start im Stand.
        for (const bool vorher : {true, false}) for (const double tempo : {1.5, 1.0}) for (const int einschlag : {0, 45, 90}) for (const bool signal : {true, false}) {
            const double t0 = vorher ? 12 : 3, t1 = t0 + 8 / tempo, t2 = t1 + 2;
            auto v = [=](double t) { return t < t0 ? (!vorher ? 0.0 : t < 6 ? 8.33 : t < 9 ? 8.33 * (9 - t) / 3 : 0.0) : t < t1 ? tempo : t < t2 ? 0.0 : std::min(8.33, (t - t2) / 6 * 8.33); };
            auto d = [=](double t) { return t >= t0 && t < t1 ? einschlag / (t1 - t0) : 0.0; };
            Lauf l{v, d, t2 + 20, 1000, 0, 0, 0};
            l.rueckAb = int(t0 * 1000); l.rueckBis = int(t1 * 1000); l.signal = signal; l.haengtBis = l.rueckBis + 1000; l.kalt = !vorher; l.blickAb = 4000;
            const Erg e = fahre(l);
            char name[160]; snprintf(name, sizeof name, "Lage Ausparken %s, zurueck mit %.1f km/h, Einschlag %d Grad, %s Signal", vorher ? "nach Anfahrt" : "nach App-Start", tempo * 3.6, einschlag, signal ? "mit" : "ohne");
            const std::string z = name + zahlen(e);
            check(e.stehMs <= 1000, "kein Stehbild ueber 1 s nach dem Anfahren vorwaerts: " + z);
            check(e.hub <= 1.0 && e.spruenge == 0 && e.rueck == 0, "kein Sprung, nie rueckwaerts: " + z);
            check(e.blick <= 10 && e.richtig <= 3500, "Blick und Ort stimmen spaetestens 3,5 s nach dem Anfahren: " + z);
            check(e.bahn <= 6, "8 s nach dem Zuruecksetzen hoechstens 6 m neben dem Fahrweg: " + z);
        }
    }
    {   // Abnahme B-5: Wenden und Rangieren OHNE Rueckwaertssignal. Die Welt darf in der Vorwaertsfahrt nie stehen
        // bleiben: Ohne Signal haelt die Kamera nicht auf Verdacht, sie folgt der Bewegung (L-4, L-5).
        // Ein Zug: 1 s anfahren, gleichmaessig, 1 s bremsen; weg Meter mit hoechstens vmax.
        struct Zug { double ab, weg, vmax; bool zurueck; double radius; };   // radius in m, 0 = gerade; Bug dreht immer nach links
        auto zugDauer = [](const Zug& z) { return z.weg / z.vmax + 1; };
        auto zugTempo = [=](const Zug& z, double t) { const double T = zugDauer(z), u = t - z.ab; return u <= 0 || u >= T ? 0.0 : z.vmax * std::min(1.0, std::min(u, T - u)); };
        struct Fahrt { std::vector<Zug> zuege; double anfahrt, los, ziel, bogenBis; };   // Anfahrt mit diesem Tempo, Stand, Zuege, ab los auf ziel
        auto lauf = [=](const Fahrt& F, double dauer, bool rauh) {
            auto v = [=](double t) {
                if (t < 4) return F.anfahrt;
                if (t < 7) return F.anfahrt * (7 - t) / 3;
                if (t >= F.los) return std::min(F.ziel, (t - F.los) * 1.5);
                double s = 0; for (const Zug& z : F.zuege) s += zugTempo(z, t);
                return s;
            };
            auto d = [=](double t) {
                if (t >= F.los) return t < F.bogenBis ? -std::min(F.ziel, (t - F.los) * 1.5) / 6 * 180 / Folger::PI : 0.0;
                for (const Zug& z : F.zuege) if (z.radius > 0 && t > z.ab && t < z.ab + zugDauer(z)) return (z.zurueck ? 1 : -1) * zugTempo(z, t) / z.radius * 180 / Folger::PI;
                return 0.0;
            };
            Lauf l = rauh ? Lauf{v, d, dauer, 1000, 70, 300, .5} : Lauf{v, d, dauer, 1000, 0, 0, 0};
            if (rauh) l.kursRauschen = 8;
            l.blickAb = 5000;
            l.rueck = [=](double t) { for (const Zug& z : F.zuege) if (z.zurueck && t >= z.ab && t < z.ab + zugDauer(z)) return true; return false; };
            l.rueckBis = int(F.los * 1000);                  // Bahn zaehlt ab 8 s nach dem letzten Zug
            return l;
        };
        auto pruefe = [&](const std::string& name, const Lauf& l, bool rauh, double richtigBis) {
            const Erg e = rauh ? schlimmster(l, 6) : fahre(l);
            char zus[64]; snprintf(zus, sizeof zus, ", zuletzt richtig ab %.0f ms", e.zuletzt);
            const std::string z = name + (rauh ? ", verrauscht" : ", fehlerfrei") + zahlen(e) + zus;
            check(e.stehMs <= 1000, "kein Stehbild ueber 1 s in der Vorwaertsfahrt: " + z);
            check(e.hub <= 1.0 && e.spruenge == 0 && e.rueck == 0, "kein Sprung, nie rueckwaerts: " + z);
            if (richtigBis > 0) check(e.zuletzt <= richtigBis, "Blick und Ort stimmen wieder: " + z);
        };
        // Wenden in drei Zuegen: Anfahrt mit 30 km/h (Fahrtrichtung belegt), Halt, vor-links (Radius 5 m), zurueck-rechts,
        // dann vorwaerts mit kurzem Linksbogen auf 40 km/h oder mit 10 km/h weiter.
        for (const double a1 : {3.0, 4.5, 6.0, 7.5}) for (const double a2 : {2.5, 4.0, 5.5}) for (const double vr : {4.0, 6.0}) for (const int nach : {40, 10}) for (const int phase : {0, 500}) for (const bool rauh : {false, true}) {
            Fahrt F; F.anfahrt = 8.33; F.ziel = nach / 3.6;
            const Zug z1{9 + phase / 1000.0, a1, 6 / 3.6, false, 5}; const Zug z2{z1.ab + zugDauer(z1) + 1.5, a2, vr / 3.6, true, 5};
            F.zuege = {z1, z2}; F.los = z2.ab + zugDauer(z2) + 1.5; F.bogenBis = F.los + 2;
            char name[160]; snprintf(name, sizeof name, "Lage Wenden in drei Zuegen ohne Signal, vor %.1f m, zurueck %.1f m mit %.0f km/h, weiter mit %d km/h, Probenlage %d ms", a1, a2, vr, nach, phase);
            // Fehlerfrei stimmen Blick und Ort 3,5 s nach dem Losfahren. Verrauscht erkennt der Folger die kurzen Zuege
            // unter 5 km/h nicht immer; dann steht die Kamera einige Meter neben dem Auto und holt bei 10 km/h langsam auf.
            pruefe(name, lauf(F, F.los + 16, rauh), rauh, !rauh ? 3500 : nach == 40 ? 6000 : 10000);
        }
        // Rangieren in sechs kurzen Zuegen (je 3,3 m zurueck und vor, Bug dreht weiter), dann Fahrt auf 30 km/h.
        for (const double vz : {4.0, 6.0}) for (const int phase : {0, 500}) for (const bool rauh : {false, true}) {
            Fahrt F; F.anfahrt = 5.56; F.ziel = 8.33; double t = 9 + phase / 1000.0;
            for (int i = 0; i < 6; ++i) { const Zug z{t, 3.3, vz / 3.6, i % 2 == 0, 5}; F.zuege.push_back(z); t += zugDauer(z) + 1.5; }
            F.los = t; F.bogenBis = t;
            char name[128]; snprintf(name, sizeof name, "Lage Rangieren in sechs Zuegen ohne Signal mit %.0f km/h, Probenlage %d ms", vz, phase);
            pruefe(name, lauf(F, F.los + 20, rauh), rauh, 0);
        }
        // 35 m rueckwaerts mit 7 km/h, 2 s Stand, dann vorwaerts auf 30 km/h.
        for (const int phase : {0, 500}) for (const bool rauh : {false, true}) {
            Fahrt F; F.anfahrt = 8.33; F.ziel = 8.33;
            const Zug z{9 + phase / 1000.0, 35, 7 / 3.6, true, 0};
            F.zuege = {z}; F.los = z.ab + zugDauer(z) + 2; F.bogenBis = F.los;
            char name[128]; snprintf(name, sizeof name, "Lage 35 m rueckwaerts ohne Signal, dann vorwaerts, Probenlage %d ms", phase);
            pruefe(name, lauf(F, F.los + 16, rauh), rauh, rauh ? 4500 : 3500);
        }
    }
    {   // Halt an einer Einmuendung (40 km/h, Bremsen, 3 s Stand), dann Abbiegen aus dem Stand mit Radius 6 und 10 m,
        // in 5 s auf 30 km/h; Standort fehlerfrei. Die Kamera darf nicht geradeaus ueber die Einmuendung hinausfahren.
        for (const double radius : {6.0, 10.0}) for (const int winkel : {45, 90}) for (const int phase : {0, 500}) {
            const double t0 = 15 + phase / 1000.0, a = 8.33 / 5, dauer = std::sqrt(2 * radius * winkel * Folger::PI / 180 / a);   // Bogen endet vor 30 km/h
            auto v = [=](double t) { return t < 8 ? 11.1 : t < 12 ? 11.1 * (12 - t) / 4 : t < t0 ? 0.0 : std::min(8.33, (t - t0) * a); };
            auto d = [=](double t) { return t >= t0 && t < t0 + dauer ? (t - t0) * a / radius * 180 / Folger::PI : 0.0; };
            Lauf l{v, d, 40, 1000, 0, 0, 0}; l.blickAb = 6000;
            const Erg e = fahre(l);
            char name[128]; snprintf(name, sizeof name, "Lage Abbiegen aus dem Stand, Radius %.0f m, %d Grad, Probenlage %d ms", radius, winkel, phase);
            const std::string z = name + zahlen(e);
            check(e.steh == 0 && e.startVerzug <= 160, "kein Stehbild, Welt faehrt sofort mit: " + z);
            check(e.hub <= .3 && e.spruenge == 0 && e.rueck == 0, "kein Sprung, nie rueckwaerts: " + z);
            check(e.blick <= 8, "Blick stimmt 6 s nach dem Anfahren: " + z);
            check(e.bahn <= 2.5, "Kamera bleibt am Fahrweg: " + z);
        }
    }
    {   // Stand: Standortrauschen bewegt die Kamera nie; ohne Vorgeschichte sitzt sie genau auf der Probe.
        Folger f; const double lat = 1, lon = 1;
        f.probe(lat, lon, 77, 0, 5000);
        Lage a = f.schritt(5000, 0, false);
        check(a.gueltig && std::fabs(a.lat - lat) < 1e-9 && std::fabs(a.lon - lon) < 1e-9 && std::fabs(a.kurs - 77) < 1e-3, "Lage: erste Probe wird genau uebernommen");
        bool gleich = true; uint32_t s = 7;
        for (int i = 1; i <= 120; ++i) {
            s = 1664525u * s + 1013904223u; const double dx = (double(s >> 8) / 8388608.0 - 1.0) * 3e-5;
            s = 1664525u * s + 1013904223u; const double dy = (double(s >> 8) / 8388608.0 - 1.0) * 3e-5;
            if (i % 30 == 0) f.probe(lat + dy, lon + dx, float(i), 0, 5000 + i * 34);
            const Lage b = f.schritt(5000 + i * 34, 0, false);
            gleich &= b.lat == a.lat && b.lon == a.lon && b.kurs == a.kurs;
        }
        check(gleich && f.o.lage().steht, "Lage: im Stand bewegen Standortrauschen (3 m) und Kursrauschen die Kamera nicht");
        f.o.zuruecksetzen();
        check(!f.o.schritt(9000, HomePos(), {}).da, "Lage: nach dem Ruecksetzen gibt es keine Lage bis zur naechsten Probe");
    }
    {   // O-7 (2.21.1, Chris 31.12.: "kein GPS" in der Fahrt): ungenaue Meldungen zaehlen nur, solange es keine genaue der letzten 3 s gibt.
        auto weg = [](float acc1, float acc2, int nach) {
            Ortung o; HomePos p; p.at = 20000; p.lat = p.lon = 1; p.kmh = 0; p.course = 0; p.acc = acc1; p.seq = 1; o.schritt(20000, p, {});
            p.at += nach; p.lat = 1.01; p.acc = acc2; p.seq = 2; o.schritt(20000 + nach, p, {});
            return (o.lage().lat - 1) / .01;
        };
        check(weg(5, 5, 1000) > .99, "Standort O-7: genaue Meldung fuehrt immer");
        check(weg(80, 90, 1000) > .99 && weg(-1, -1, 1000) > .99, "Standort O-7: ungenaue Meldung fuehrt, solange es noch keine genaue gab");
        check(std::fabs(weg(5, 80, 1000)) < 1e-6 && std::fabs(weg(5, -1, 3000)) < 1e-6, "Standort O-7: ungenaue Meldung fuehrt nicht, solange genaue kommen");
        check(weg(5, 80, 3001) > .99 && weg(50, -1, 9000) > .99, "Standort O-7: ungenaue Meldung ist der Rueckfall, wenn 3 s keine genaue kam");
    }
}
