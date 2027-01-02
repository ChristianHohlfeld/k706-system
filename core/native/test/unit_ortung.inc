// 2.22.2 Ortung (ortung.h) auf erfundenen Strassen: gerade im Bild, Abbiegen, Nachbarstrasse, GPS-Luecke, seltene Meldungen, Stand,
// Rueckwaerts, Lenkrad, Anfang. Alle Strecken sind ausgedacht (Ebene um 1 Grad / 1 Grad); keine echten Fahrten, keine Kartendaten.
#include <array>
#include <cstdarg>
#include "../src/ortung.h"
#include "../src/strassen.h"

namespace ortungtest {
using P = WegPunkt;
using Linien = std::vector<draufsicht::Linie>;
static std::string fmt(const char* f, ...) { char b[500]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b; }
static LocalPlane plan() { LocalPlane p; p.set(1, 1); return p; }
static draufsicht::Linie linie(std::initializer_list<P> p, int einbahn = 0, int klasse = 4) {
    draufsicht::Linie l; for (const P& q : p) { l.en.push_back(q.e); l.en.push_back(q.n); } l.einbahn = (int8_t)einbahn; l.klasse = (uint8_t)klasse; return l;
}
static double winkel(double a, double b) { return std::fabs(std::remainder(a - b, 360.0)); }

/** Weg des Autos: Ecken, an denen es im Bogen (Radius 7 m) abbiegt, in 0,25-m-Schritten. */
struct Bahn {
    std::vector<P> p; static constexpr double JE = .25;
    explicit Bahn(const std::vector<P>& e, double radius = 7) {
        std::vector<P> roh{e[0]};
        for (size_t i = 1; i + 1 < e.size(); i++) {
            const P a = e[i - 1], b = e[i], c = e[i + 1]; const double la = std::hypot(b.e - a.e, b.n - a.n), lc = std::hypot(c.e - b.e, c.n - b.n);
            const double w = std::acos(std::max(-1.0, std::min(1.0, ((b.e - a.e) * (c.e - b.e) + (b.n - a.n) * (c.n - b.n)) / (la * lc)))), t = std::min({radius * std::tan(w / 2), la / 2, lc / 2});
            const P x{b.e - (b.e - a.e) / la * t, b.n - (b.n - a.n) / la * t}, y{b.e + (c.e - b.e) / lc * t, b.n + (c.n - b.n) / lc * t};
            for (int k = 0; k <= 24; k++) { const double u = k / 24.0, v = 1 - u; roh.push_back({v * v * x.e + 2 * u * v * b.e + u * u * y.e, v * v * x.n + 2 * u * v * b.n + u * u * y.n}); }
        }
        roh.push_back(e.back()); double rest = 0; p.push_back(roh[0]);
        for (size_t i = 1; i < roh.size(); i++) { const double l = std::hypot(roh[i].e - roh[i - 1].e, roh[i].n - roh[i - 1].n); double s = JE - rest; for (; s <= l; s += JE) { const double u = s / l; p.push_back({roh[i - 1].e + (roh[i].e - roh[i - 1].e) * u, roh[i - 1].n + (roh[i].n - roh[i - 1].n) * u}); } rest = l - (s - JE); }
    }
    double laenge() const { return (double)(p.size() - 1) * JE; }
    P ort(double s) const { const double x = std::max(0.0, std::min(s / JE, (double)p.size() - 1.001)); const size_t i = (size_t)x; const double u = x - (double)i; return {p[i].e + (p[i + 1].e - p[i].e) * u, p[i].n + (p[i + 1].n - p[i].n) * u}; }
    double kurs(double s) const { s = std::max(.5, std::min(s, laenge() - .6)); const P a = ort(s - .5), b = ort(s + .5); return std::atan2(b.e - a.e, b.n - a.n) * 180 / M_PI; }
};
struct Fall {
    Linien netz; std::vector<P> weg; double kmh = 50, start = 0, dauer = 30;
    std::function<double(double, double)> tempo;                  // km/h aus Zeit (s) und Weg (m), statt kmh
    int takt = 1000, verzug = 150; double quer = 0, rausch = 1.5, kursRausch = 3, acc = 4;
    double lueckeAb = 1e9, lueckeBis = 1e9; bool can = true, lenkung = false; double signalAb = 1e9, signalBis = 1e9, zurueckBis = -1; double tacho = 1.02;
    double ab = 8;                                                // s, ab denen gemessen wird (Anfahren aus dem Stand, erster Ort neben der Strasse)
    std::function<bool(double)> zaehl;                            // nur diese Wegstellen werten den Blick
    std::function<void(Ortung&, double)> bild;
    bool handy = false, zeiten = false; double drift = 0; const char* lern = "";   // 2.22.3: zweiter Empfaenger, Empfangszeiten der CAN-Werte, langsam wandernder GPS-Fehler (m), Gelerntes
    double driftH = -1, canBis = 1e9, traege = 0; bool stempel = false, zwei = false, gier = false;   // 2.22.4: Fehler des Handys (m), Ausfall des Haupttempos (s), geglaettetes zweites Tempo; Radio stempelt erst beim Empfang, zweites Tempo, Drehsensor
};
struct Werte { int n = 0, steh = 0, rueck = 0, strasse = 0, folge = 0; double blick = 0, seit = 0, vor = 0, zurueck = 0, sprung = 0, blickEnde = 0, seitEnde = 0, drehMax = 0, stufe = 0, fehler = 0, ruck = 0, live = 0, auge = 0, augeEnde = 0; Ortung o; double mittel() const { return n ? fehler / n : 1e9; } double weg = 0; };
static Werte fahre(const Fall& f) {
    Werte w; const Bahn b(f.weg); const LocalPlane pl = plan(); uint32_t saat = 4711;
    auto z = [&] { double s = 0; for (int i = 0; i < 6; i++) { saat = 1664525u * saat + 1013904223u; s += double(saat >> 8) / 16777216.0 - .5; } return s * 1.41; };   // etwa normalverteilt, Streuung 1
    const auto netz = f.netz.empty() ? nullptr : Strassennetz::baue(f.netz, pl);
    struct M { double da; HomePos p; }; std::vector<M> post; size_t an = 0; HomePos hp; uint64_t seq = 0; std::vector<HomePos> neu; double hNaechst = 400, dH = f.driftH < 0 ? f.drift : f.driftH, kmh2 = 0, dr[4] = {f.drift * z(), f.drift * z(), dH * z(), dH * z()}, schrittAlt = -1; if (*f.lern) w.o.lade(f.lern);
    const int64_t T0 = 9000000; double s = f.start, v = 0, naechst = 0, can = 0, canAn = 0, kAlt = 0, rate = 0; int64_t canAt = 0; P alt; bool hat = false; int folge = 0;
    for (double t = 0; t < f.dauer; t += .0333) {
        const double soll = f.tempo ? f.tempo(t, s) : f.kmh; v += std::max(-.3, std::min(.2, soll - v)); const bool zur = t >= f.signalAb && t < f.zurueckBis;
        s += (zur ? -v : v) / 3.6 * .0333; const P wahr = b.ort(s); const double k = b.kurs(s);
        if (t * 1000 >= naechst) {
            naechst += f.takt; for (int i = 0; i < 4; i++) dr[i] = .96 * dr[i] + .28 * (i < 2 ? f.drift : dH) * z();
            if (t < f.lueckeAb || t >= f.lueckeBis) {
                const double e = wahr.e + dr[0] + f.quer * std::cos(k * M_PI / 180) + f.rausch * z(), n = wahr.n + dr[1] - f.quer * std::sin(k * M_PI / 180) + f.rausch * z();
                HomePos h; pl.toGeo(e, n, h.lat, h.lon); h.at = T0 + (int64_t)(t * 1000); h.kmh = (float)v; h.acc = (float)f.acc;
                h.course = v >= 3 ? (float)std::fmod(k + (zur ? 180 : 0) + f.kursRausch * z() + 720, 360.0) : -1; post.push_back({t + f.verzug / 1000.0, h});
            }
        }
        if (f.handy && t * 1000 >= hNaechst) {
            hNaechst += 1000; HomePos h; pl.toGeo(wahr.e + dr[2] + f.rausch * z(), wahr.n + dr[3] + f.rausch * z(), h.lat, h.lon); h.at = T0 + (int64_t)(t * 1000); h.kmh = (float)v; h.acc = (float)f.acc; h.handy = true;
            h.course = v >= 3 ? (float)std::fmod(k + f.kursRausch * z() + 720, 360.0) : -1; post.push_back({t + .25, h});
        }
        neu.clear(); while (an < post.size() && post[an].da <= t) { hp = post[an].p; if (f.stempel && !hp.handy) hp.at = T0 + (int64_t)(post[an].da * 1000); an++; hp.seq = ++seq; neu.push_back(hp); }
        if (t >= canAn) { canAn = t + .12; canAt = T0 + (int64_t)(t * 1000); can = v < .3 ? 0 : std::round(v * f.tacho * 10) / 10; }
        kmh2 = f.traege > 0 ? kmh2 + (v * f.tacho * 1.01 - kmh2) * std::min(1.0, .0333 / f.traege) : std::floor(v * f.tacho * 1.01 * 16) / 16;
        Ortung::Fahrzeug z2; z2.can = f.can && t < f.canBis; if (f.zwei) { z2.kmh2 = (float)kmh2; z2.kmh2At = T0 + (int64_t)(t * 10) * 100; } z2.kmh = (float)can; z2.rueck = t >= f.signalAb && t < f.signalBis;
        if (f.zeiten) z2.canAt = z2.lenkAt = canAt;
        if (f.lenkung) z2.lenkung = (float)(-std::remainder(b.kurs(s + .5) - b.kurs(s - .5), 360.0) / .025 + 2);
        if (f.gier) { z2.gier = (float)(std::remainder(b.kurs(s + .5) - b.kurs(s - .5), 360.0) * v / 3.6 + 1.5); z2.gierAt = T0 + (int64_t)(t * 1000); }
        const int64_t now = T0 + (int64_t)(t * 1000); const Ortung::Lage& l = w.o.schritt(now, neu.data(), (int)neu.size(), z2);
        if (f.bild) f.bild(w.o, t);
        if (l.da && netz) w.o.netz(netz);
        if (!l.da) continue;
        P p; pl.toLocal(l.lat, l.lon, p.e, p.n);
        double bd = 1e9, bs = s; for (double q = std::max(0.0, s - 90); q < s + 40; q += .5) { const P y = b.ort(q); const double d = std::hypot(y.e - p.e, y.n - p.n); if (d < bd) { bd = d; bs = q; } }
        const double bl = winkel(l.kurs, b.kurs(bs)), si = std::sin(l.kurs * M_PI / 180), co = std::cos(l.kurs * M_PI / 180);
        if (hat && t >= f.ab) {
            const double de = p.e - alt.e, dn = p.n - alt.n, vo = de * si + dn * co, r = std::remainder(l.kurs - kAlt, 360.0) / .0333;
            w.n++; w.strasse += l.strasse; w.sprung = std::max(w.sprung, std::hypot(de, dn) - v / 3.6 * .0333); w.weg += std::hypot(de, dn);
            if (vo < -1e-3) w.rueck++;
            const double sl = std::hypot(de, dn); w.fehler += std::hypot(p.e - wahr.e, p.n - wahr.n); if (schrittAlt >= 0) w.ruck = std::max(w.ruck, std::fabs(sl - schrittAlt)); schrittAlt = sl;
            if (v > 5 && std::hypot(de, dn) < .2 * v / 3.6 * .0333) { w.steh++; w.folge = std::max(w.folge, ++folge); } else folge = 0;
            if (!f.zaehl || f.zaehl(bs)) { w.blick = std::max(w.blick, bl); w.seit = std::max(w.seit, bd); }
            if (v > 5) { w.zurueck = std::max(w.zurueck, s - bs); w.vor = std::max(w.vor, bs - s); }
            if (v > 5) w.live = std::max(w.live, winkel(l.kurs, k));   // 2.22.6: Blick gegen die Richtung des Autos in genau diesem Moment
            w.drehMax = std::max(w.drehMax, std::fabs(r)); if (w.n > 1) w.stufe = std::max(w.stufe, std::fabs(r - rate)); rate = r;
        }
        { P a; pl.toLocal(l.augeLat, l.augeLon, a.e, a.n); const double x = (a.e - p.e) * co - (a.n - p.n) * si, al = w.augeEnde; w.augeEnde = x; if (hat && t >= f.ab) w.auge = std::max(w.auge, std::fabs(x - al)); }   // 2.22.6: Kamera rechts der Strassenmitte (m), groesster Schritt je Bild
        w.blickEnde = bl; w.seitEnde = bd; alt = p; kAlt = l.kurs; hat = true;
    }
    return w;
}
static std::string satz(const Werte& w) { return fmt(" (Blick %.2f am Ende %.2f, seitlich %.2f am Ende %.2f, zurueck %.1f voraus %.1f m, Stehbilder %d, rueckwaerts %d, Sprung %.2f m, Drehung %.0f Grad/s, Strasse %d von %d, Spruenge %d, Wechsel %d)",
    w.blick, w.blickEnde, w.seit, w.seitEnde, w.zurueck, w.vor, w.steh, w.rueck, w.sprung, w.drehMax, w.strasse, w.n, w.o.spruenge, w.o.wechsel); }
static void ruhig(const Werte& w, const char* was, int steh = 0) { check(w.steh <= steh && w.rueck == 0 && w.o.spruenge == 0, std::string(was) + ": laeuft in jedem Bild, nie rueckwaerts, kein Sprung" + satz(w)); }

static void netzTests() {
    // T-Kreuzung: die Nebenstrasse endet mitten auf einem Abschnitt der Hauptstrasse; zwei Kachelstuecke stossen auf 30 cm genau aneinander
    const auto n = Strassennetz::baue({linie({{0, 0}, {0, 200}}), linie({{0, 200.3}, {0, 400}}), linie({{0, 120}, {80, 120}}), linie({{-50, 300}, {50, 300}}, 0, 4)}, plan());
    auto grad = [&](double e, double no) { size_t g = 0; double b = 3; for (size_t i = 0; i < n->knoten.size(); i++) for (const auto& a : n->knoten[i]) { const auto& k = n->kanten[a.kante]; const P& p = n->punkte[a.vor ? k.ab : k.ab + k.zahl - 1]; const double d = std::hypot(p.e - e, p.n - no); if (d < b) { b = d; g = n->knoten[i].size(); } } return g; };
    check(grad(0, 120) == 3, fmt("ortung Netz: Einmuendung verbindet drei Abgaenge (%zu)", grad(0, 120)));
    check(grad(0, 200) == 2, fmt("ortung Netz: Stuecke zweier Kacheln haengen zusammen (%zu)", grad(0, 200)));
    std::vector<Strassennetz::Treffer> t; n->nahe(4, 60, 10, t);
    check(t.size() == 1 && std::fabs(t[0].abstand - 4) < 1e-6 && std::fabs(t[0].s - 60) < 1e-3 && winkel(t[0].kurs, 0) < 1e-3, fmt("ortung Netz: Lot auf die Strasse (%zu Treffer)", t.size()));
    n->nahe(500, 500, 30, t); check(t.empty(), "ortung Netz: fern der Strassen kein Treffer");
}
}  // namespace ortungtest

static void ortungTests() {
    using namespace ortungtest;
    netzTests();
    const double GR = M_PI / 180; auto auf = [&](double k, double l, double e = 0, double n = 0) { return P{e + std::sin(k * GR) * l, n + std::cos(k * GR) * l}; };
    // Die Meldung von Chris: gerade Strasse, das GPS liegt 4 m daneben und sein Kurs schwankt. Die Strasse steht trotzdem gerade im Bild.
    { Fall f; f.netz = {linie({auf(37, -300), auf(37, 1500)})}; f.weg = {auf(37, -200), auf(37, 1400)}; f.quer = 4; f.kursRausch = 5;
      const auto w = fahre(f); check(w.blick < .3 && w.seit < .3 && w.zurueck < 8 && w.vor < 8, "ortung gerade Strasse: Blick laengs, Auto auf der Strasse, Ort von jetzt" + satz(w)); ruhig(w, "ortung gerade Strasse");
      check(w.strasse == w.n, "ortung gerade Strasse: immer auf der Strasse"); check(w.stufe < 3, fmt("ortung gerade Strasse: kein Zittern des Blicks (%.2f Grad/s je Bild)", w.stufe));
      f.netz.clear(); const auto o = fahre(f); check(o.blick > .8 && o.seit > 2, "ortung Gegenprobe: ohne Strassen zeigt der Test das Rauschen" + satz(o)); ruhig(o, "ortung ohne Strassen"); }
    // Kreuzung: geradeaus bleibt gerade, Abbiegen dreht einmal herum und steht dann wieder gerade
    const Linien kreuz{linie({{0, -400}, {0, 0}}), linie({{0, 0}, {0, 900}}), linie({{-500, 0}, {0, 0}}), linie({{0, 0}, {900, 0}})};
    { Fall f; f.netz = kreuz; f.weg = {{0, -350}, {0, 800}}; f.kmh = 50; const auto w = fahre(f); check(w.blick < 1 && w.seit < .5, "ortung Kreuzung geradeaus: Blick bleibt" + satz(w)); ruhig(w, "ortung Kreuzung geradeaus"); }
    for (const int sinn : {1, -1}) {
        Fall f; f.netz = kreuz; f.weg = {{0, -200}, {0, 0}, {450.0 * sinn, 0}}; f.dauer = 40;
        f.tempo = [](double, double s) { return s > 165 && s < 215 ? 20.0 : 45.0; }; f.zaehl = [](double s) { return s < 180 || s > 240; };
        const auto w = fahre(f); const std::string n = sinn > 0 ? "rechts" : "links";
        check(w.blick < 12 && w.blickEnde < .5 && w.seitEnde < .3, "ortung Abbiegen " + n + ": davor und 40 m danach gerade" + satz(w)); ruhig(w, ("ortung Abbiegen " + n).c_str());
        check(w.drehMax < 200, "ortung Abbiegen " + n + ": Blick schwenkt, springt nicht" + satz(w));
        check(w.stufe < 30, fmt("ortung Abbiegen %s: der Blick wechselt die Drehrichtung nicht schlagartig (%.1f Grad/s je Bild)", n.c_str(), w.stufe));
        f.lenkung = true; const auto l = fahre(f); ruhig(l, ("ortung Abbiegen mit Lenkrad " + n).c_str()); check(l.blickEnde < .5, "ortung Abbiegen mit Lenkrad " + n + satz(l));
    }
    // 2.22.6 (Chris: "Rotation auch smooth? Live!"): Mit gelerntem Lenkrad dreht der Blick mit dem Auto, auch an der Ecke und in Kurven.
    for (const int fall : {0, 1, 2}) {
        Fall f; f.dauer = 50; f.lenkung = f.zeiten = true; f.lern = "2 -.025 .05 1.02 .15 .15";
        if (fall < 2) { const double x = fall ? -450 : 450; f.netz = kreuz; f.weg = {{0, -200}, {0, 0}, {x, 0}}; f.tempo = [](double, double s) { return s > 165 && s < 215 ? 20.0 : 45.0; }; }
        else { std::vector<P> q; for (int i = 0; i <= 700; i++) q.push_back({20 * std::sin(i / 25.0), i - 100.0}); draufsicht::Linie l; for (const P& p : q) { l.en.push_back(p.e); l.en.push_back(p.n); } l.klasse = 4; f.netz = {l}; f.weg = q; f.kmh = 30; }
        const auto w = fahre(f); const char* n = fall == 0 ? "rechts" : fall == 1 ? "links" : "Kurven"; ruhig(w, fmt("ortung Drehung live %s", n).c_str());
        check(w.live < 5, fmt("ortung Drehung live %s: Blick zeigt, wohin das Auto jetzt zeigt (hoechstens %.1f Grad daneben, %.1f Grad/s je Bild)", n, w.live, w.stufe));
        check(w.stufe < 12, fmt("ortung Drehung live %s: gleichmaessig (%.1f Grad/s je Bild)", n, w.stufe));
        if (fall == 2) continue;                                  // in der sanften Kurve passt auch die Richtung der Strasse
        f.lenkung = false; f.lern = ""; const auto o = fahre(f); check(o.live > 2 * w.live, fmt("ortung Drehung live %s, Gegenprobe ohne Lenkrad: %.1f Grad", n, o.live));
    }
    // 2.22.6 O-14: Kamera auf der rechten Spur, je nach Breite der Strasse; ohne Strasse und in schmalen Einbahnstrassen mittig
    for (const auto& x : std::vector<std::array<double, 3>>{{4, 0, 2}, {0, 0, 3.5}, {5, 0, .8}, {5, 1, 0}, {-1, 0, 0}}) {
        Fall f; if (x[0] >= 0) f.netz = {linie({{0, -300}, {0, 1500}}, (int)x[1], (int)x[0])}; f.weg = {{0, -200}, {0, 1400}}; const auto w = fahre(f);
        check(std::fabs(w.augeEnde - x[2]) < .05 && w.auge < .1, fmt("ortung Fahrspur: Klasse %.0f, Einbahn %.0f: %.2f m rechts der Mitte (erwartet %.1f), groesster Schritt %.3f m", x[0], x[1], w.augeEnde, x[2], w.auge));
    }
    // Nachbarstrasse 14 m daneben, GPS 4 m zu ihr hin versetzt: kein Wechsel
    { Fall f; f.netz = {linie({{0, -300}, {0, 1500}}), linie({{14, -300}, {14, 1500}})}; f.weg = {{0, -200}, {0, 1400}}; f.quer = 4; f.dauer = 60;
      const auto w = fahre(f); check(w.seit < 1 && w.o.wechsel == 1, "ortung Nachbarstrasse: bleibt auf der eigenen" + satz(w)); }
    // Abnahme 2.22.2 Punkt 2: knapp 10 m neben der Hauptstrasse laeuft eine Zufahrt, die unter der Bruecke abbiegt; das GPS liegt zu ihr hin.
    // Das Auto bremst und haelt dort. Der Blick bleibt auf der Hauptstrasse, auch im Stand.
    for (const double quer : {4.0, 5.0, 6.0}) for (const double halt : {398.0, 406.0, 1e9}) {
        Fall f; f.netz = {linie({{0, -300}, {0, 1500}}), linie({{0, 240}, {9.5, 262}, {9.5, 400}, {22, 410}, {160, 410}}, 0, 6)}; f.weg = {{0, 0}, {0, 1400}}; f.quer = quer; f.rausch = 1; f.dauer = 50;
        f.tempo = [halt](double, double s) { return s > halt - 2 ? 0.0 : s > halt - 30 ? 14.0 : 45.0; };
        const auto w = fahre(f); check(w.blick < 5 && w.seit < 1.5 && w.blickEnde < .5, fmt("ortung Zufahrt neben der Hauptstrasse (GPS %.1f m daneben, Halt %.0f): bleibt auf ihr", quer, halt) + satz(w)); }
    // Liegt das GPS ganz auf der Zufahrt, darf sie gelten. Biegt sie ab und das Auto nicht, steht das Bild spaetestens im Stand wieder gerade.
    { Fall f; f.netz = {linie({{0, -300}, {0, 1500}}), linie({{7, -300}, {7, 400}, {9, 402}, {160, 402}}, 0, 4)}; f.weg = {{0, 0}, {0, 1400}}; f.quer = 7; f.rausch = .5; f.kursRausch = 1; f.dauer = 50; f.kmh = 30;
      for (const double halt : {401.0, 404.0, 408.0, 412.0}) { f.tempo = [halt](double, double s) { return s > halt - 1 ? 0.0 : s > halt - 30 ? 9.0 : 40.0; };
          const auto w = fahre(f); check(w.blickEnde < 8, fmt("ortung Halt neben einer abbiegenden Strasse (%.0f m): Blick am Ende gerade", halt) + satz(w)); } }
    // Getrennte Fahrbahnen: Einbahnen in beide Richtungen, 9 m auseinander
    { Fall f; f.netz = {linie({{0, -300}, {0, 2500}}, 1, 1), linie({{-9, -300}, {-9, 2500}}, -1, 1)}; f.weg = {{0, -200}, {0, 2400}}; f.quer = -4; f.kmh = 90; f.dauer = 60;
      const auto w = fahre(f); check(w.blick < 1 && w.seitEnde < 1, "ortung getrennte Fahrbahnen: nicht auf der Gegenfahrbahn" + satz(w)); ruhig(w, "ortung getrennte Fahrbahnen"); }
    // Kurvige Strasse
    std::vector<P> kurve{{0, 0}}; Linien kurv; { draufsicht::Linie l; l.klasse = 3; double k = 0; for (int i = 0; i < 160; i++) { const P& q = kurve.back(); k = 50 * std::sin(i * .16); kurve.push_back({q.e + 12 * std::sin(k * GR), q.n + 12 * std::cos(k * GR)}); } for (const P& q : kurve) { l.en.push_back(q.e); l.en.push_back(q.n); } kurv.push_back(l); }
    { Fall f; f.netz = kurv; f.weg = kurve; f.kmh = 60; f.dauer = 80; const auto w = fahre(f); check(w.blick < 8 && w.seit < 1.2, "ortung Kurven: Blick folgt der Strasse" + satz(w)); ruhig(w, "ortung Kurven");
      // GPS faellt 25 s aus (Tunnel): Tacho und Strasse fuehren weiter
      f.lueckeAb = 20; f.lueckeBis = 45; int fremd = 0; f.bild = [&](Ortung& o, double t) { if (t > 21 && t < 45 && !o.aktuell(9000000 + (int64_t)(t * 1000))) fremd++; };
      const auto g = fahre(f); ruhig(g, "ortung 25 s ohne GPS"); check(g.blick < 9 && g.seit < 1.5 && g.zurueck < 14 && g.vor < 14 && !fremd, "ortung 25 s ohne GPS: faehrt auf der Strasse weiter, gilt als aktuell" + satz(g));
      f.netz.clear(); f.bild = nullptr; f.lueckeBis = 1e9; f.dauer = 50; f.ab = 32; const auto o = fahre(f); check(o.weg < .01, "ortung ohne GPS und ohne Strasse: haelt nach 10 s an" + satz(o)); }
    // Seltene Meldungen
    { Fall f; f.netz = {linie({auf(70, -300), auf(70, 2500)})}; f.weg = {auf(70, -200), auf(70, 2400)}; f.takt = 5000; f.dauer = 60; f.ab = 16; const auto w = fahre(f); ruhig(w, "ortung Meldung alle 5 s"); check(w.blick < .5 && w.zurueck < 12 && w.vor < 12, "ortung Meldung alle 5 s: gerade und von jetzt" + satz(w)); }
    // Abnahme 2.22.2 Punkt 4: zwischen zwei seltenen Meldungen abgebogen. Nach der naechsten Meldung ist die Anzeige in gut 2 s auf der neuen Strasse;
    // ohne CAN raet sie nicht, sondern faehrt nach und ist nie daneben.
    for (const bool can : {true, false}) for (const int phase : {0, 15, 30, 45}) {
        Fall f; f.netz = kreuz; f.weg = {{0, -350.0 - phase}, {0, 0}, {850, 0}}; f.takt = 5000; f.can = can; f.dauer = 70; f.ab = 22; f.kmh = 45;
        f.tempo = [phase](double, double s) { const double e = 350 + phase; return s > e - 25 && s < e + 12 ? 18.0 : 45.0; }; double falsch = 0, lauf = 0, lang = 0; const Bahn b(f.weg); const LocalPlane pl = plan();
        f.bild = [&](Ortung& o, double t) { if (t < 15 || !o.lage().da) return; P p; pl.toLocal(o.lage().lat, o.lage().lon, p.e, p.n); double bd = 1e9, bs = 0; for (double q = 0; q < b.laenge(); q += 1) { const P y = b.ort(q); const double d = std::hypot(y.e - p.e, y.n - p.n); if (d < bd) { bd = d; bs = q; } }
            const double e = 350 + phase; const bool gerade = bs < e - 15 || bs > e + 15; if (bd > 12 || (gerade && winkel(o.lage().kurs, b.kurs(bs)) > 30)) { falsch += .0333; lang = std::max(lang, lauf += .0333); } else lauf = 0; };
        const auto w = fahre(f); check(lang < (can ? 5.5 : .7) && w.blickEnde < .5 && w.seitEnde < .5, fmt("ortung Abbiegen bei Meldung alle 5 s, %s CAN (%d m): daneben %.1f s, laengstens %.1f s", can ? "mit" : "ohne", phase, falsch, lang) + satz(w));
        check(w.steh <= 1 || !can, fmt("ortung Abbiegen bei Meldung alle 5 s, %s CAN: kein Stehbild", can ? "mit" : "ohne") + satz(w)); }
    { Fall f; f.netz = {linie({auf(70, -300), auf(70, 2500)})}; f.weg = {auf(70, -200), auf(70, 2400)}; f.takt = 5000; f.can = false; f.dauer = 90; f.ab = 30; const auto w = fahre(f);
      check(w.steh == 0 && w.rueck == 0 && w.blick < 1 && w.seit < .5 && w.zurueck < 75, "ortung Meldung alle 5 s ohne CAN: faehrt gleichmaessig nach" + satz(w));
      f.netz.clear(); const auto o = fahre(f); check(o.rueck == 0 && o.steh == 0 && o.seit < 8 && o.blick < 15, "ortung Meldung alle 5 s ohne CAN und ohne Strasse: folgt den Meldungen" + satz(o)); }
    // Ohne CAN: GPS-Tempo, eine ausgefallene Meldung faellt nicht auf
    { Fall f; f.netz = {linie({auf(70, -300), auf(70, 2500)})}; f.weg = {auf(70, -200), auf(70, 2400)}; f.can = false; f.dauer = 30; f.ab = 12; f.lueckeAb = 14.5; f.lueckeBis = 15.5; const auto w = fahre(f); ruhig(w, "ortung ohne CAN"); check(w.blick < .5 && w.zurueck < 12 && w.vor < 12, "ortung ohne CAN: gerade und von jetzt" + satz(w));
      f.lueckeBis = 1e9; f.ab = 20; const auto o = fahre(f); check(o.weg < .01, "ortung ohne CAN und ohne GPS: haelt an" + satz(o)); }
    // Halt: GPS wandert, die Anzeige steht; danach geht es ohne Sprung weiter
    // 2.22.4: Halt mitten in der Kurve: Der Blick bleibt, er dreht im Stand nicht zur Strasse weiter vorn
    { std::vector<P> bogen{{0, -200}}; draufsicht::Linie l; for (int i = 0; i <= 24; i++) { const double w = i * 7.5 * M_PI / 180; bogen.push_back({25 - 25 * std::cos(w), 25 * std::sin(w)}); } for (const P& q : bogen) { l.en.push_back(q.e); l.en.push_back(q.n); } l.klasse = 4; double weit = 0, ruck = 0;
      for (int halt = 20; halt <= 60; halt += 5) { Fall f; f.netz = {l}; f.weg = bogen; f.rausch = .3; f.kursRausch = 1; f.dauer = 40; const double ende = 200 + halt; f.tempo = [ende](double, double x) { return x > ende ? 0.0 : std::min(40.0, 4 + 2.2 * (ende - x)); }; double k0 = -1, vor = 0;
        f.bild = [&](Ortung& o, double t) { const auto& a = o.lage(); if (t > 15 && k0 < 0 && a.tempo == 0) k0 = vor; if (k0 >= 0) { weit = std::max(weit, winkel(a.kurs, k0)); ruck = std::max(ruck, winkel(a.kurs, vor)); } vor = a.kurs; }; fahre(f); check(k0 >= 0, "ortung Halt in der Kurve: steht"); }
      check(weit < 3 && ruck < .5, fmt("ortung Halt in der Kurve: Blick dreht im Stand %.1f Grad weiter, groesster Schritt %.2f Grad", weit, ruck)); printf("  Halt in der Kurve: %.1f Grad, Schritt %.2f\n", weit, ruck); }
    { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 800}}; f.rausch = 5; f.acc = 6; f.dauer = 70; f.tempo = [](double t, double) { return t > 15 && t < 50 ? 0.0 : 40.0; }; double lat = 0, lon = 0; float ku = 0; int anders = 0;
      f.bild = [&](Ortung& o, double t) { const auto& l = o.lage(); if (t < 24 || t > 49) return; if (lat != 0 && (l.lat != lat || l.lon != lon || l.kurs != ku || !l.steht)) anders++; lat = l.lat; lon = l.lon; ku = l.kurs; };
      const auto w = fahre(f); check(anders == 0, fmt("ortung Halt: 25 s bildgenau still (%d Bilder anders)", anders)); ruhig(w, "ortung Anfahren nach dem Halt", 12); check(w.blick < 2 && w.seitEnde < .5, "ortung Anfahren nach dem Halt: sofort gerade" + satz(w)); }
    // Parkplatz 70 m neben der Strasse: bleibt frei
    { Fall f; f.netz = {linie({{0, -300}, {0, 900}})}; f.weg = {{70, 0}, {70, 60}, {130, 60}, {130, 0}, {70, 0}}; f.kmh = 12; f.dauer = 50; const auto w = fahre(f); check(w.strasse == 0 && w.seit < 7, "ortung Parkplatz: nicht auf die ferne Strasse gezogen" + satz(w)); }
    // Rueckwaerts mit Signal: Anzeige haelt; danach vorwaerts weiter
    { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 800}}; f.dauer = 45; f.signalAb = 14; f.signalBis = f.zurueckBis = 22; f.tempo = [](double t, double) { return t < 10 ? 30.0 : t < 15 ? 0.0 : t < 20 ? 6.0 : t < 25 ? 0.0 : 30.0; };
      P an; bool hat = false; double weg = 0; f.bild = [&](Ortung& o, double t) { if (t < 14.5 || t > 21.5) return; P p; plan().toLocal(o.lage().lat, o.lage().lon, p.e, p.n); if (hat) weg = std::max(weg, std::hypot(p.e - an.e, p.n - an.n)); else { an = p; hat = true; } };
      const auto w = fahre(f); check(weg < .01 && w.rueck == 0 && w.blick < 2 && w.blickEnde < .5, fmt("ortung Rueckwaertsgang: Anzeige haelt (%.3f m)", weg) + satz(w)); }
    // Rueckwaerts aus einer Ecke heraus, ohne Strasse: auch der Blick haelt
    { Fall f; f.weg = {{0, 0}, {0, 60}, {80, 60}}; f.dauer = 40; f.signalAb = 20; f.signalBis = f.zurueckBis = 34; f.lenkung = true; f.tempo = [](double t, double s) { return t < 20 ? (s < 75 ? 20.0 : 0.0) : 7.0; };
      float ku = -1; double weit = 0; f.bild = [&](Ortung& o, double t) { if (t < 20.5 || t > 33.5) return; if (ku < 0) ku = o.lage().kurs; weit = std::max(weit, winkel(o.lage().kurs, ku)); };
      fahre(f); check(weit < .01, fmt("ortung Rueckwaerts um die Ecke: Blick haelt (%.2f Grad)", weit)); }
    // Lenkrad: Wirkung wird aus den GPS-Kursen gelernt (hier -0,025 Grad je Grad und Meter), verschobene Mitte stoert nicht
    { Fall f; f.netz = kurv; f.weg = kurve; f.kmh = 60; f.dauer = 110; f.lenkung = true; const auto w = fahre(f); check(std::fabs(w.o.lenkWirkung() + .025) < .004, fmt("ortung Lenkrad: Wirkung gelernt (%.4f)", w.o.lenkWirkung()));
      f.lenkung = false; const auto o = fahre(f); check(o.o.lenkWirkung() == 0, "ortung Lenkrad: ohne Lenkrad nichts gelernt"); }
    // 2.22.3 Sensorfusion (O-11, O-12): jede Quelle mehr macht den Ort genauer, und was gelernt ist, gilt nach dem Neustart sofort
    { Fall f; f.netz = kurv; f.weg = kurve; f.kmh = 60; f.dauer = 80; f.drift = 4; f.rausch = 1; f.kursRausch = 2; f.zeiten = true; const auto a = fahre(f); ruhig(a, "ortung Fusion Radio und Tacho");
      f.handy = true; const auto b = fahre(f); ruhig(b, "ortung Fusion mit Handy"); check(b.mittel() < a.mittel(), fmt("ortung Fusion: das Handy macht den Ort genauer (%.2f statt %.2f m)", b.mittel(), a.mittel()));
      f.lenkung = true; f.lern = "1 -0.025 0.05 0.98"; const auto c = fahre(f); ruhig(c, "ortung Fusion mit allem"); check(c.mittel() < .9 * a.mittel() && c.mittel() < 1.35, fmt("ortung Fusion: mit Handy und Lenkrad genauer (%.2f statt %.2f m, mit Handy %.2f m)", c.mittel(), a.mittel(), b.mittel()));
      check(c.ruck < .12, fmt("ortung Fusion: gleichmaessige Schritte trotz Werten nur alle 120 ms (%.3f m Unterschied)", c.ruck)); }
    { Ortung o; check(o.gelernt().empty() && !o.lade("") && !o.lade("2 -.02 0 1") && !o.lade("3 -.02 0 1 0 0") && !o.lade("2 -.02 0 1 5 0") && !o.lade("1 -.5 0 1") && !o.lade("1 -.02 0 3") && !o.lade("Unsinn") && o.lenkWirkung() == 0, "ortung Gelerntes: Unmoegliches wird nicht uebernommen");
      check(o.lade("1 -.024 .03 .97") && std::fabs(o.lenkWirkung() + .024) < 1e-9 && std::fabs(o.faktor() - .97) < 1e-9 && o.gelernt() == "2 -0.024000" " 0.030000 1.0000 0.00 0.00", "ortung Gelerntes: Stand von 2.22.3 uebernommen, der Tacho wird neu geprueft");
      Ortung n; check(n.lade("2 -.024 .03 .97 .31 .12") && std::fabs(n.verzug(false) - .31) < 1e-9 && std::fabs(n.verzug(true) - .12) < 1e-9, "ortung Gelerntes: Tacho und Verzug beider Empfaenger geladen"); }
    { Fall f; f.netz = kurv; f.weg = kurve; f.kmh = 60; f.dauer = 200; f.lenkung = true; f.lern = "1 0.03 0 1"; const auto w = fahre(f); check(std::fabs(w.o.lenkWirkung() + .025) < .005 || w.o.lenkWirkung() == 0, fmt("ortung Gelerntes: falsches Vorwissen setzt sich nicht fest (%.4f)", w.o.lenkWirkung())); }
    // 2.22.4: Der Tacho zeigt zu viel. Der Abgleich lernt schon im langsamen Stadtverkehr, das Bild faehrt nicht vor dem Auto her.
    for (const double zuviel : {1.03, 1.08}) { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 880}}; f.kmh = 29; f.dauer = 90; f.ab = 30; f.drift = .5; f.rausch = .3; f.zeiten = true; f.tacho = zuviel; f.lern = "1 0 0 1"; const auto w = fahre(f);
      check(w.mittel() < 1.5 && w.vor < 4 && std::fabs(w.o.faktor() * zuviel - 1) < .015, fmt("ortung Tacho %.0f %% zu viel bei 29 km/h: Ort stimmt (%.2f m, hoechstens %.1f m davor, Faktor %.3f)", (zuviel - 1) * 100, w.mittel(), w.vor, w.o.faktor())); ruhig(w, "ortung Tacho zeigt zu viel"); }
    // 2.22.4: Das Handy nennt 4 m, liegt aber 14 m daneben: Es zaehlt nach seiner wirklichen Abweichung, der Ort wird nicht schlechter
    { Fall f; f.netz = kurv; f.weg = kurve; f.kmh = 50; f.dauer = 120; f.ab = 20; f.drift = 3; f.rausch = 1; f.zeiten = true; const auto a = fahre(f); f.handy = true; f.driftH = 14; const auto w = fahre(f);
      check(w.mittel() < a.mittel() + .6, fmt("ortung schlechtes Handy: Ort haelt (%.2f statt %.2f m, gemessene Abweichung Radio %.1f m, Handy %.1f m)", w.mittel(), a.mittel(), w.o.abweichung(false), w.o.abweichung(true))); ruhig(w, "ortung schlechtes Handy"); }
    // 2.22.4: Das Radio stempelt erst beim Empfang, 300 ms zu spaet. Beim Bremsen und Anfahren zeigt das Tempo den Verzug.
    { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 880}}; f.dauer = 110; f.ab = 40; f.verzug = 300; f.stempel = f.zeiten = true; f.drift = .5; f.rausch = .5; f.tempo = [](double t, double) { return std::fmod(t, 16) < 9 ? 50.0 : 18.0; }; const auto w = fahre(f);
      check(w.o.verzug(false) > .15 && w.o.verzug(false) < .45 && w.mittel() < 2.2, fmt("ortung Verzug des Empfaengers gelernt (%.2f s, Ort auf %.2f m)", w.o.verzug(false), w.mittel())); ruhig(w, "ortung Verzug"); }
    // 2.22.4: seltenes GPS ohne Tempo vom Fahrzeug: nahe an jetzt statt einen Meldeabstand zurueck
    for (const int takt : {3000, 5000}) { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 880}}; f.can = false; f.takt = takt; f.dauer = 85; f.ab = 25; const auto w = fahre(f); check(w.mittel() < 9, fmt("ortung seltenes GPS (%.0f s) ohne Fahrzeugtempo: nahe am Auto (%.1f m)", takt / 1000.0, w.mittel())); ruhig(w, "ortung seltenes GPS", 25); }   // vor einer Kreuzung wartet sie auf die naechste Meldung
    // 2.22.4: zweites Tempo vom CAN. Faellt das erste aus, faehrt es allein weiter; ein geglaettetes, nachhinkendes zaehlt nicht
    { Fall f; f.netz = kreuz; f.weg = {{0, -390}, {0, 880}}; f.dauer = 90; f.ab = 42; f.zeiten = f.zwei = true; f.canBis = 40; f.lueckeAb = 41; f.lueckeBis = 80; f.tempo = [](double t, double) { return std::fmod(t, 14) < 8 ? 50.0 : 22.0; }; const auto w = fahre(f);
      check(w.o.zweitesTempo() && w.mittel() < 6, fmt("ortung zweites Tempo: faehrt 39 s ohne GPS und ohne Haupttempo richtig weiter (%.1f m)", w.mittel())); ruhig(w, "ortung zweites Tempo");
      f.traege = 1.5; const auto g = fahre(f); check(!g.o.zweitesTempo(), "ortung zweites Tempo: ein nachhinkendes zaehlt nicht"); }
    // 2.22.4: Drehsensor. Er zaehlt erst, wenn er zu den GPS-Kursen passt, samt Nullpunktfehler (hier 1,5 Grad/s), und hilft dann wie das Lenkrad
    { Fall f; for (int i = 0; i < 20; i++) { const double x = (i % 4 == 1 || i % 4 == 2) * 160, y = (i % 4 >= 2) * 160; f.weg.push_back({x, y}); } for (int i = 0; i < 4; i++) f.netz.push_back(linie({f.weg[i], f.weg[i + 1]}));   // fuenfmal um den Block
      f.kmh = 26; f.dauer = 380; f.ab = 200; f.drift = 4; f.rausch = 1; f.zeiten = true; const auto a = fahre(f); f.gier = true; const auto w = fahre(f);
      check(!a.o.drehsensor() && w.o.drehsensor() && w.mittel() < a.mittel(), fmt("ortung Drehsensor: eingemessen und genauer (%.2f statt %.2f m)", w.mittel(), a.mittel())); ruhig(w, "ortung Drehsensor"); }
    { float g = 0; int64_t t = 0; Drehsensor d; d.lies(g, t); check(!std::isfinite(g), "ortung Drehsensor: ohne Werte nichts"); d.neu(true, 10, 0, 0, 1); d.lies(g, t); check(!std::isfinite(g), "ortung Drehsensor: ohne Schwerkraft nichts");
      d.neu(false, 20, 0, 0, 9.81f); d.neu(true, 30, .3f, .2f, -.1f); d.lies(g, t); check(std::fabs(g - 5.73f) < .01f && t == 30, fmt("ortung Drehsensor: liegend eingebaut (%.2f)", g));
      Drehsensor s; s.neu(false, 20, 0, 6.937f, 6.937f); s.neu(true, 30, 5, -.0707107f, -.0707107f); s.lies(g, t); check(std::fabs(g - 5.73f) < .01f, fmt("ortung Drehsensor: schraeg eingebaut dieselbe Drehung (%.2f)", g)); }
    // 2.22.4: Nennt der Empfaenger die Genauigkeit seines Tempos, zaehlt es danach
    { auto lerne = [](float genau) { Ortung o; HomePos p; Ortung::Fahrzeug f; f.can = true; f.kmh = 50; p.lat = p.lon = 1; p.acc = 4; p.kmh = 46; p.course = 0; p.tempoAcc = genau; int64_t t = 1000000; for (int i = 0; i < 300; i++) { if (i % 30 == 0) { p.at = t; p.seq++; } f.canAt = t; o.schritt(t += 33, p, f); } return o.faktor(); };
      const double scharf = lerne(.1f), grob = lerne(2); check(scharf < .94 && grob > scharf + .01, fmt("ortung Tempogenauigkeit: genaues GPS-Tempo zaehlt mehr (%.3f gegen %.3f)", scharf, grob)); }
    // 2.22.4: nach einer langen Luecke in Fahrt gleitet die Anzeige hinueber, statt zu springen
    { Fall f; f.netz = kreuz; f.weg = {{0, -200}, {0, 0}, {450, 0}}; f.dauer = 45; f.takt = 9000; f.tempo = [](double, double s) { return s > 165 && s < 215 ? 20.0 : 45.0; }; const auto w = fahre(f); check(w.sprung < 8 && w.rueck == 0, fmt("ortung lange Luecke: kein Sprung (groesster Schritt %.1f m)", w.sprung)); }
    // beide Empfaenger kommen getrennt an: keiner verdeckt den anderen, auch wenn die aeltere Messung spaeter eintrifft
    { homePosReset(); HomePos n[8]; homePosSet(5000, 1, 1, 30, 10, 4, false, 6); homePosSet(4800, 1.0001, 1, 30, 10, 5, true); homePosSet(4700, 1, 1, 30, 10, 4, false); const int z = homePosNeu(0, n, 8);
      check(z == 2 && !n[0].handy && n[0].kursAcc == 6 && n[1].handy && n[1].at == 4800 && homePos().at == 5000 && homePosNeu(n[1].seq, n, 8) == 0, "ortung Meldungen: Radio und Handy zaehlen beide, jede einmal");
      check(!homeVomHandy(5100) && !homeVomHandy(10100) && (homePosSet(10000, 1, 1, 30, 10, 5, true), homeVomHandy(10100)), "ortung Meldungen: erst ohne Radio steht dort Handy"); homePosReset(); }
    // Anfang (O-9) und falsche Angaben
    { Ortung o; HomePos p; Ortung::Fahrzeug f; f.can = true; f.kmh = 50; p.lat = p.lon = 1; p.acc = 4; p.kmh = 50; p.course = 90; p.at = 1000000; p.seq = 1; int64_t t = 1005000;
      check(!o.schritt(t, HomePos(), f).da, "ortung Anfang: ohne Standort keine Lage");
      for (int i = 0; i < 60; i++) o.schritt(t += 33, p, f);
      check(o.lage().da && std::fabs(o.lage().lat - 1) < 1e-9 && o.lage().steht && winkel(o.lage().kurs, 90) < .01, "ortung Anfang: alter Standort steht");
      p.at = t; p.seq = 2; for (int i = 0; i < 60; i++) o.schritt(t += 33, p, f); check(!o.lage().steht && o.lage().lon > 1.0001, "ortung Anfang: mit frischer Meldung faehrt es");
      const double lon = o.lage().lon; p.lat = NAN; p.seq = 3; p.at = t; o.schritt(t += 33, p, f); check(std::isfinite(o.lage().lat) && o.lage().lon >= lon, "ortung: kaputte Meldung zaehlt nicht"); }
    { Ortung o; HomePos p; Ortung::Fahrzeug f; f.can = true; f.kmh = 50; p.lat = p.lon = 1; p.acc = 4; p.kmh = 50; p.course = -1; p.at = 1000000; p.seq = 1; int64_t t = 1000000; for (int i = 0; i < 90; i++) o.schritt(t += 33, p, f);
      check(std::fabs(o.lage().lat - 1) < 1e-9 && std::fabs(o.lage().lon - 1) < 1e-9 && !o.lage().kursDa, "ortung Anfang: ohne Richtung faehrt nichts nach Norden los"); }
    // Falscher Ort im Stand: gilt nach der naechsten Meldung, ohne Flug
    { Ortung o; HomePos p; Ortung::Fahrzeug f; f.can = true; p.lat = p.lon = 1; p.acc = 5; p.kmh = 0; p.course = 10; p.at = 1000000; p.seq = 1; int64_t t = 1000000; for (int i = 0; i < 9; i++) o.schritt(t += 33, p, f);
      p.lat = 1.002; p.at = t; p.seq++; o.schritt(t += 33, p, f); check(std::fabs(o.lage().lat - 1.002) < 1e-9 && o.lage().steht, "ortung Stand: falscher Ort wird auf einmal berichtigt"); }
}
