// 2.22.2 Ortung, 2.22.3 Sensorfusion. Regeln O-1 bis O-12 in ortung.h.
#include "ortung.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include "car.h"
#include "k706.h"
#include "minimap.h"

namespace k706 {
namespace {
constexpr double GR = M_PI / 180;
double falte(double g) { return std::remainder(g, 360.0); }
double rund(double g) { g = std::fmod(g, 360.0); return g < 0 ? g + 360 : g; }
double klemm(double x, double a, double b) { return std::max(a, std::min(b, x)); }
double richtung(const WegPunkt& a, const WegPunkt& b) { return std::atan2(b.e - a.e, b.n - a.n) / GR; }
double weite(const WegPunkt& a, const WegPunkt& b) { return std::hypot(b.e - a.e, b.n - a.n); }
constexpr double HINTEN = 40, VORN = 90;                          // m Fahrweg hinter und vor dem Auto
constexpr double FREI_JE = 1.6, VERGESSEN = .75, WECHSEL = .8, NEBENAN = 1.6, GEGEN = .5;   // Kosten des freien Orts je Meldung, Gedaechtnis, Hysterese (auf eine Strasse, fuer die der Kurs nicht spricht)
constexpr double WEIT = 10;                                        // m: ab hier wird die Anzeige zuegig hinuebergezogen
constexpr double LAENGS_R = 3, LAENGS_Q = .012, KURVE_R = 100, LENK_WARTE = .08, NEUSTREU = 25, OHNEQ = 1;                  // GPS-Fehler haengen ueber viele Meldungen zusammen; Fehler des Tachos in m^2 je m
constexpr size_t RING = 192, HOECHSTENS = 6;
}  // namespace

void Ortung::Messwert::neu(double x, int64_t t, double traege) {
    if (t == at) { if (!t) w = x; return; }
    const double d = double(t - at) / 1000;
    if (at && d > .02 && d < 1.2) rate += ((x - w) / d - rate) * (1 - std::exp(-d / traege)); else rate = 0;
    w = x; at = t;
}
double Ortung::Messwert::jetzt(int64_t now) const { return at ? w + rate * klemm(double(now - at) / 1000, 0, .4) : w; }

// ------------------------------------------------------------------ Fahrweg auf dem Strassennetz
double Ortung::abgangKurs(int k, bool vor) const {
    const auto& kt = net->kanten[k]; const V* p = &net->punkte[kt.ab];
    const int n = (int)kt.zahl; const V& a = vor ? p[0] : p[n - 1]; double l = 0; V b = a;
    for (int i = 1; i < n && l < 8; i++) { const V& q = vor ? p[i] : p[n - 1 - i]; const double d = weite(b, q); if (l + d > 8 && d > 0) { const double u = (8 - l) / d; b = {b.e + (q.e - b.e) * u, b.n + (q.n - b.n) * u}; l = 8; } else { b = q; l += d; } }
    return richtung(a, b);
}

/** Naechste Kante am Ende von g (zurueck: davor). kursAn: Fahrtrichtung am Knoten. Die geradeste zaehlt, Einbahn und Strassenart helfen. */
bool Ortung::weiter(const Glied& g, double kursAn, int& kante, bool& vor, bool zurueck, const Annahme* eltern) const {
    const auto& kt = net->kanten[g.kante]; const int kn = (g.vor != zurueck) ? kt.b : kt.a;
    double best = 1e9;
    for (const auto& ab : net->knoten[kn]) {
        if (ab.kante == g.kante && (kt.a != kt.b || ab.vor != (g.vor != zurueck))) continue;   // nicht auf derselben Kante zurueck
        const auto& o = net->kanten[ab.kante];
        // Abgang vom Knoten weg; beim Rueckwaertsverlaengern faehrt das Auto auf ihm zum Knoten hin
        const bool faehrtVor = ab.vor != zurueck;
        double w = std::fabs(falte(abgangKurs(ab.kante, ab.vor) + (zurueck ? 180 : 0) - kursAn));
        if (w > 150) continue;
        double k = w / 45;
        if (o.einbahn && (o.einbahn > 0) != faehrtVor) k += 2;
        if (o.klasse != kt.klasse) k += .2 + (o.klasse > kt.klasse && o.klasse >= 6 ? .4 : 0);
        if (bool(o.einbahn) != bool(kt.einbahn)) k += .1;
        if (o.ebene != kt.ebene) k += .05;
        if (eltern) for (const auto& e : eltern->g) if (e.kante == ab.kante && e.vor == faehrtVor) { k -= 10; break; }
        if (k < best) { best = k; kante = ab.kante; vor = faehrtVor; }
    }
    return best < 1e8;
}

void Ortung::verlaengere(Annahme& a, double bis) const {
    for (int schutz = 0; a.c.back() < bis && schutz < 200; schutz++) {
        const size_t n = a.p.size(); const double kursAn = kurs(a, a.c.back() - 4);
        int k = -1; bool vor = true;
        if (a.g.empty() || a.g.back().kante < 0 || !weiter(a.g.back(), kursAn, k, vor, false, nullptr)) {
            // Strassenende (oder Rand der geladenen Kacheln): gerade weiter, bis eine Meldung es besser weiss
            const double r = kursAn * GR, l = bis - a.c.back() + 5;
            a.p.push_back({a.p[n - 1].e + std::sin(r) * l, a.p[n - 1].n + std::cos(r) * l}); a.c.push_back(a.c.back() + l); a.g.push_back({-1, true, a.c[n - 1], a.c.back()});
            return;
        }
        const auto& kt = net->kanten[k]; const double ab = a.c.back();
        for (uint32_t i = 1; i < kt.zahl; i++) { const V& q = net->punkte[kt.ab + (vor ? i : kt.zahl - 1 - i)]; const double d = weite(a.p.back(), q); if (d < 1e-3) continue; a.p.push_back(q); a.c.push_back(a.c.back() + d); }
        a.g.push_back({k, vor, ab, a.c.back()});
    }
}

/** Fahrweg durch den Ort s (ab Kantenanfang) der Kante, mit Strecke dahinter (moeglichst die der Eltern) und davor. */
Ortung::Annahme Ortung::baue(int kante, bool vor, double s, const Annahme* eltern) const {
    const auto& kt = net->kanten[kante]; if (!vor) s = kt.laenge - s;
    std::vector<Glied> hinten; double l = s; Glied g{kante, vor, 0, 0};
    while (l < (nach || abstand > 2500 ? 4 * HINTEN : HINTEN) && hinten.size() < 60) {
        int k; bool v2; if (!weiter(g, abgangKurs(g.kante, g.vor), k, v2, true, eltern)) break;
        g = {k, v2, 0, 0}; hinten.push_back(g); l += net->kanten[k].laenge;
    }
    Annahme a; std::reverse(hinten.begin(), hinten.end()); hinten.push_back({kante, vor, 0, 0});
    for (Glied& h : hinten) {
        const auto& o = net->kanten[h.kante]; h.ab = a.c.empty() ? 0 : a.c.back();
        for (uint32_t i = 0; i < o.zahl; i++) { const V& q = net->punkte[o.ab + (h.vor ? i : o.zahl - 1 - i)]; const double d = a.p.empty() ? 0 : weite(a.p.back(), q); if (!a.p.empty() && d < 1e-3) continue; a.p.push_back(q); a.c.push_back((a.c.empty() ? 0 : a.c.back()) + d); }
        h.bis = a.c.back(); a.g.push_back(h);
    }
    a.s = a.g.back().ab + s;
    verlaengere(a, a.s + VORN);
    return a;
}

Ortung::V Ortung::ort(const Annahme& a, double s) const {
    const size_t n = a.c.size();
    size_t i = std::upper_bound(a.c.begin(), a.c.end(), s) - a.c.begin();
    i = i < 1 ? 1 : i > n - 1 ? n - 1 : i;
    const double d = a.c[i] - a.c[i - 1], u = d > 0 ? (s - a.c[i - 1]) / d : 0;       // vor dem Anfang und hinter dem Ende gerade weiter
    return {a.p[i - 1].e + (a.p[i].e - a.p[i - 1].e) * u, a.p[i - 1].n + (a.p[i].n - a.p[i - 1].n) * u};
}
double Ortung::kurs(const Annahme& a, double s) const { return richtung(ort(a, s - 3), ort(a, s + 3)); }

/** Wie weit ein Kurs ausserhalb dessen liegt, was der Fahrweg um s (+-r) an Richtungen hat: Ein Auto faehrt die Ecke als Bogen. */
double Ortung::neben(const Annahme& a, double s, double ku, double r) const {
    const double m = kurs(a, s); double lo = 0, hi = 0;
    for (int i = 1; i <= 4; i++) { const double x = falte(kurs(a, s - r * i / 4) - m), y = falte(kurs(a, s + r * i / 4) - m); if (std::fabs(x) < 130) { lo = std::min(lo, x); hi = std::max(hi, x); } if (std::fabs(y) < 130) { lo = std::min(lo, y); hi = std::max(hi, y); } }
    const double d = falte(ku - m); return d < lo ? falte(d - lo) : d > hi ? falte(d - hi) : .15 * std::fabs(d);
}

/** Wo die Anzeige hingehoert: auf der Strasse das gleitende Mittel des Fahrwegs und seine Sehne, sonst der freie Ort. */
Ortung::Ziel Ortung::ziel() const {
    if (nach) return fenster(nachWeg, nachWeg.s);                 // O-10
    if (!kursDa) return {frei, freiKurs};                         // O-9
    if (beste < 0) {                                              // freier Ort von eben (O-8): dort ist die Kurve schon gemessen
        Ring r{0, frei, freiKurs, weg, 0, 0}; const double w = weg - rest_ + v * VORHALT;
        if (w > weg) { const double k = freiKurs + (lenkOk && std::isfinite(lenkJetzt) ? (lenkK * lenkJetzt + lenkN) * (w - weg) : 0), m = (freiKurs + k) / 2 * GR; return {{frei.e + std::sin(m) * (w - weg), frei.n + std::cos(m) * (w - weg)}, k}; }
        for (size_t k = 0; k < ring.size() && r.weg > w; k++) {
            const Ring& q = ring[(ringAn + ring.size() - 1 - k) % ring.size()]; if (q.weg >= r.weg) { if (q.weg > r.weg) break; continue; }
            if (q.weg <= w) { const double u = (w - q.weg) / (r.weg - q.weg); return {{q.p.e + (r.p.e - q.p.e) * u, q.p.n + (r.p.n - q.p.n) * u}, q.kurs + falte(r.kurs - q.kurs) * u}; }
            r = q;
        }
        const double x = std::max(0.0, r.weg - w); return {{r.p.e - std::sin(r.kurs * GR) * x, r.p.n - std::cos(r.kurs * GR) * x}, r.kurs};   // davor ist nichts gemessen: gerade
    }
    return fenster(an[beste], an[beste].s - rest_ + v * VORHALT);
}

Ortung::Ziel Ortung::fenster(const Annahme& a, double hier) const {
    const double l = klemm(.5 * vFenster, 3, 8), h = klemm(.9 * vFenster, 5, 16);
    V m, vo, hi; double sg = 0;
    constexpr int N = 8;
    for (int i = -N; i <= N; i++) { const double g = N + 1 - std::abs(i); const V q = ort(a, hier + l * i / N); m.e += q.e * g; m.n += q.n * g; sg += g; }
    for (int i = 0; i < N; i++) { const double u = h * (i + .5) / N; const V p = ort(a, hier + u), q = ort(a, hier - u); vo.e += p.e; vo.n += p.n; hi.e += q.e; hi.n += q.n; }
    return {{m.e / sg, m.n / sg}, richtung(hi, vo)};
}

// ------------------------------------------------------------------ Zustand
Ortung::Ring Ortung::damals(int64_t t) const {
    Ring r{t, frei, freiKurs, weg, lenkX, lenkS};
    for (size_t k = 0; k < ring.size(); k++) {                    // vom juengsten zurueck
        const Ring& q = ring[(ringAn + ring.size() - 1 - k) % ring.size()];
        if (q.t <= t) { const double u = r.t > q.t ? double(t - q.t) / double(r.t - q.t) : 0; return {t, {q.p.e + (r.p.e - q.p.e) * u, q.p.n + (r.p.n - q.p.n) * u}, q.kurs + falte(r.kurs - q.kurs) * u, q.weg + (r.weg - q.weg) * u, q.lx + (r.lx - q.lx) * u, q.ls + (r.ls - q.ls) * u}; }
        r = q;
    }
    return r;
}

void Ortung::setze(const V& p, double k, bool kd) {
    frei = p; freiKurs = k; kursDa = kd; freiKosten = 0; streu = 25; an.clear(); beste = -1; ring.clear(); ringAn = 0; sehneDa = false; ausreisserDa = false; gegen = -1; drehBis = 0; kursVorAt = 0; hart = true; nach = false; selten = 0; fahrKurs = -1;
}

void Ortung::umsetzen(const LocalPlane& n) {
    auto um = [&](V& p) { double la, lo; ebene_.toGeo(p.e, p.n, la, lo); p.e = GEO_R * n.cos0 * LocalPlane::dlon(lo, n.lon0) * GR; p.n = GEO_R * (la - n.lat0) * GR; };
    um(frei); um(z); um(sehneP); um(letzteP); um(ausreisser); for (Ring& r : ring) um(r.p); for (V& q : nachWeg.p) um(q);
    ebene_ = n; net.reset(); an.clear(); beste = -1;
}

void Ortung::netz(const std::shared_ptr<const Strassennetz>& n) {
    if (n == net || (n && (n->ebene.lat0 != ebene_.lat0 || n->ebene.lon0 != ebene_.lon0))) return;
    if (!n) { net.reset(); an.clear(); beste = -1; return; }
    const auto alt = std::move(an); const int altBest = beste; net = n; an.clear(); beste = -1;
    std::vector<Strassennetz::Treffer> t;
    for (size_t i = 0; i < alt.size(); i++) {                     // laufende Annahmen auf das neue Netz uebertragen
        const V p = ort(alt[i], alt[i].s); const double k = kurs(alt[i], alt[i].s); net->nahe(p.e, p.n, 3, t);
        const Strassennetz::Treffer* b = nullptr; for (const auto& x : t) if (std::fabs(std::remainder(x.kurs - k, 180.0)) < 30 && (!b || x.abstand < b->abstand)) b = &x;
        if (!b) continue;
        Annahme a = baue(b->kante, std::fabs(falte(b->kurs - k)) < 90, b->s, nullptr); a.kosten = alt[i].kosten; an.push_back(std::move(a)); if ((int)i == altBest) beste = (int)an.size() - 1;
    }
    if (an.empty() && da && kursDa) { bewerte(frei, freiKurs, 20, 5, 0, true); if (v == 0) hart = true; }   // Ort und Richtung sind schon bekannt: gleich auf die Strasse
}

/** Annahmen mit einem gemessenen Ort bewerten, neue bilden, die beste waehlen. rueckWeg: Weg seit der Messung. */
void Ortung::bewerte(const V& o, double ku, double sigK, double sig, double rueckWeg, bool start, double anteil) {
    if (!net) { beste = -1; an.clear(); return; }
    auto rest = [&](double quer, double laengs, double dk) { double r = .5 * (quer * quer + .25 * laengs * laengs) / (sig * sig); if (sigK > 0) r += .5 * dk * dk / (sigK * sigK); return std::min(12.0, r) * anteil; };
    const double bogen = klemm(4 + .4 * v, 5, 10);                // m vor und nach der Ecke
    const double merk = std::pow(VERGESSEN, anteil), varL = sig * sig * .45, zugL = start ? klemm(1.6 / sig, .08, .3) : streu / (streu + varL * LAENGS_R / klemm(anteil < 1 ? anteil : abstand / 1000, .1, 6));
    for (Annahme& a : an) {
        if (nach) {                                               // O-10: ohne gemessenen Weg zaehlt die Stelle, die der Meldung am naechsten liegt
            const double um = a.s - rueckWeg; double bs = um, bd = 1e9; verlaengere(a, um + 160);
            for (double x = std::max(0.0, um - 120); x < um + 120; x += 2) { const double w = weite(ort(a, x), o) + .05 * std::fabs(x - um) + (sigK > 0 ? .1 * std::fabs(falte(ku - kurs(a, x))) : 0); if (w < bd) { bd = w; bs = x; } }
            a.s = bs + rueckWeg;
        }
        const double sd = a.s - rueckWeg; const V p = ort(a, sd); const double k = kurs(a, sd), de = o.e - p.e, dn = o.n - p.n;
        const double l = de * std::sin(k * GR) + dn * std::cos(k * GR), q = de * std::cos(k * GR) - dn * std::sin(k * GR);
        a.davor = a.kosten * merk; a.kosten = a.davor + rest(q, l, sigK > 0 ? neben(a, sd, ku, bogen) : 0);
        a.s += klemm(l * (l * l > 9 * (streu + varL) ? std::max(zugL, .3) : zugL), -25, 25);   // passt es gar nicht, stimmt die Streuung nicht
    }
    if (!start) streu *= 1 - zugL;
    const double freiAlt = freiKosten; freiKosten = start ? FREI_JE : freiKosten * merk + FREI_JE * anteil;
    // neue Annahmen: Strassen in der Naehe, deren Richtung zum Kurs passt
    if (sigK > 0) {
        std::vector<Strassennetz::Treffer> t; net->nahe(o.e, o.n, klemm(3 * sig, 15, 45), t);
        const double reich = 45 + klemm(.012 * (abstand - 1500), 0, 75);   // m: so weit kann das Auto seit der letzten Meldung hinter der Ecke sein
        std::vector<Annahme> neu; const Annahme* el = beste >= 0 && beste < (int)an.size() ? &an[beste] : nullptr;
        for (const auto& x : t) for (const bool vor : {true, false}) {
            const auto& kt = net->kanten[x.kante]; const double k = vor ? x.kurs : x.kurs + 180, dk = falte(ku - k);
            if (std::fabs(dk) > 115) continue;
            bool schon = false; const double sx = vor ? x.s : kt.laenge - x.s;
            for (const Annahme& a : an) for (const Glied& g : a.g) if (g.kante == x.kante && g.vor == vor && std::fabs(g.ab + sx - (a.s - rueckWeg)) < 30) schon = true;
            if (schon) continue;
            double eltern = start ? 0 : freiAlt * merk + .6, knoten = 0; const Annahme* von = nullptr;
            if (!start) for (const Annahme& a : an) {             // zweigt die Kante von dem Weg ab, den diese Annahme gerade faehrt?
                const double sd = a.s - rueckWeg; bool nah = false; double ecke = 0;
                for (const Glied& g : a.g) {
                    if (g.kante < 0 || g.bis < sd - reich || g.ab > sd + reich) continue;
                    const auto& e = net->kanten[g.kante];
                    for (const int kn : {e.a, e.b}) {
                        const double wo = (kn == e.b) == g.vor ? g.bis : g.ab; if (std::fabs(wo - sd) > reich) continue;
                        if (kn == (vor ? kt.a : kt.b)) { if (!nah || std::fabs(wo - sd) < std::fabs(ecke - sd)) ecke = wo; nah = true; continue; }
                        for (const auto& u : net->knoten[kn]) if (net->kanten[u.kante].laenge < 30) { const auto& z2 = net->kanten[u.kante]; if ((u.vor ? z2.b : z2.a) == (vor ? kt.a : kt.b) && !nah) { nah = true; ecke = NAN; } }
                    }
                }
                const double c = a.davor + (nah ? 1.0 : 3.5);
                if (c < eltern) { eltern = c; von = nah && std::isfinite(ecke) ? &a : nullptr; knoten = ecke; }
            }
            if (!von && std::fabs(dk) > 60) continue;
            Annahme a = baue(x.kante, vor, x.s, von ? von : el); double dz = dk;
            if (von) {                                            // Abzweig: Ort auf dem Bogen aus gefahrenem Weg und Meldung
                const double kn = a.s - sx, sv = kn + (von->s - rueckWeg - knoten); double bs = a.s, bd = 1e9;
                for (double y = kn - 12; y <= a.s + 12; y += 1) { const double d = weite(ort(a, y), o); if (d < bd) { bd = d; bs = y; } }
                a.s = std::fabs(sv - bs) < 25 && !nach ? (sv + bs) / 2 : bs; dz = neben(a, a.s, ku, bogen);
                if (std::fabs(dz) > 60) continue;
            }
            a.kosten = rest(von ? std::min(x.abstand, weite(ort(a, a.s), o)) : x.abstand, 0, dz) + (kt.einbahn && (kt.einbahn > 0) != vor ? 2.5 : 0) + (kt.klasse >= 6 ? .4 : 0) + (kt.ebene ? .3 : 0) + std::max(0.0, eltern);
            a.davor = a.kosten; a.s += rueckWeg; verlaengere(a, a.s + VORN); neu.push_back(std::move(a));
        }
        for (Annahme& a : neu) an.push_back(std::move(a));
    }
    // beste waehlen (traege), schlechte und doppelte streichen
    const int alt = beste; int b = -1; for (int i = 0; i < (int)an.size(); i++) if (b < 0 || an[i].kosten < an[b].kosten) b = i;
    const double jetzt = alt >= 0 && alt < (int)an.size() ? an[alt].kosten : freiKosten;
    const double bestK = b >= 0 ? an[b].kosten : 1e9; int nimm = alt;
    if (start) nimm = bestK < freiKosten ? b : -1;
    else if (alt >= 0 && alt < (int)an.size()) {
        // Wechsel zwischen Strassen: Der Kurs der Meldung muss fuer die neue sprechen. Liegt das Auto nach seinem Kurs richtig auf der
        // bisherigen, genuegt ein seitlicher GPS-Fehler nicht (Zufahrt neben der Hauptstrasse); zeigt die bisherige quer zum Kurs,
        // gilt die passende schon bei aehnlichen Kosten.
        auto art = [&](const Annahme& a) { const double sd = a.s - rueckWeg; for (const Glied& g : a.g) if (g.kante >= 0 && g.ab <= sd && g.bis >= sd) return (int)net->kanten[g.kante].klasse; return 9; };
        const double kr = sigK > 0 ? ku : fahrKurs >= 0 && std::fabs(weg - rueckWeg - fahrWeg) < 15 ? fahrKurs : kurs(an[alt], an[alt].s - rueckWeg);   // ohne Kurs (Ausrollen): der letzte
        const double da0 = std::fabs(falte(kr - kurs(an[alt], an[alt].s - rueckWeg))); const int artAlt = art(an[alt]);
        double bk = jetzt;
        for (int i = 0; i < (int)an.size(); i++) {
            if (i == alt) continue;
            const double di = std::fabs(falte(kr - kurs(an[i], an[i].s - rueckWeg)));
            double huerde = WECHSEL;
            if (da0 < 25 && di > da0 - 8) huerde = di > da0 + 20 ? 6 : art(an[i]) > artAlt ? NEBENAN + 1 : NEBENAN;
            else if (da0 > 35 && di < 15) huerde = -GEGEN;
            if (an[i].kosten + huerde < bk) { bk = an[i].kosten + std::max(0.0, huerde); nimm = i; }
        }
        if (freiKosten + WECHSEL < (nimm == alt ? jetzt : an[nimm].kosten)) nimm = -1;
    }
    else if (std::min(bestK, freiKosten) + WECHSEL < jetzt) nimm = bestK < freiKosten ? b : -1;
    if (nimm != alt) { wechsel++; streu = std::max(streu, NEUSTREU); }
    std::vector<Annahme> rein; int neuBest = -1; const double grenze = std::min(bestK, freiKosten) + 9;
    std::vector<int> folge((size_t)an.size()); for (int i = 0; i < (int)folge.size(); i++) folge[i] = i;
    std::sort(folge.begin(), folge.end(), [&](int x, int y) { return (x == nimm) != (y == nimm) ? x == nimm : an[x].kosten < an[y].kosten; });
    for (int i : folge) {
        if (i != nimm && (an[i].kosten > grenze || rein.size() >= HOECHSTENS)) continue;
        const V p = ort(an[i], an[i].s); const double k = kurs(an[i], an[i].s); bool dopp = false;
        for (const Annahme& r : rein) if (weite(p, ort(r, r.s)) < 2 && std::fabs(falte(k - kurs(r, r.s))) < 10 && weite(ort(an[i], an[i].s + 25), ort(r, r.s + 25)) < 2) dopp = true;
        if (dopp) continue;
        if (i == nimm) neuBest = (int)rein.size();
        rein.push_back(std::move(an[i]));
    }
    an = std::move(rein); beste = neuBest;
}

/** O-10: Strecke der Anzeige bis zum Ort der juengsten Meldung verlaengern (entlang der Strasse, die gefahren wurde). */
/** takt: s bis zur naechsten Meldung, mindestens der zuletzt gemessene Abstand (abstand lernt noch: sonst kaeme die Anzeige zu frueh an und stuende). */
void Ortung::nachfahren(const V& o, double seit, double takt) {
    Annahme& w = nachWeg;
    auto dazu = [&](const V& q) { const double d = weite(w.p.back(), q); if (d > .5) { w.p.push_back(q); w.c.push_back(w.c.back() + d); } };
    if (!nach) {                                                  // Anfang: an der Anzeige, in ihrer Blickrichtung
        const double r = zKurs * GR; nach = true; nachV = v; w = Annahme();
        w.p = {{z.e - std::sin(r) * 30, z.n - std::cos(r) * 30}, z}; w.c = {0, 30}; w.s = 30;
    }
    else if (w.c.back() > std::max(w.s, nachFest) + .5) {        // was ueber die letzte Meldung hinausging und noch nicht gefahren ist, gilt neu
        const double bis = std::max(w.s, nachFest); const V q = ort(w, bis); while (w.c.size() > 2 && w.c.back() > bis) { w.c.pop_back(); w.p.pop_back(); } dazu(q);
    }
    const V ende = w.p.back();
    if (beste >= 0) {
        const Annahme& a = an[beste]; const double sd = a.s - seit; double ab = sd, bd = 1e9;
        for (double x = std::max(0.0, sd - 400); x <= sd + 120; x += 2) { const double d = weite(ort(a, x), ende) + .02 * std::fabs(sd - x); if (d < bd) { bd = d; ab = x; } }
        if (weite(ort(a, ab), ende) < 15) for (size_t i = 0; i < a.c.size(); i++) if (a.c[i] > ab + 4 && a.c[i] < sd) dazu(a.p[i]);
        const bool vorbei = ab > sd - 1 && bd < 15;               // die Anzeige ist schon dort oder weiter (das Auto hat gebremst): nie zurueck
        if (!vorbei) { dazu(ort(a, sd)); ab = sd; }
        nachFest = w.c.back();
        // Bis zur naechsten Kreuzung ist der Weg bekannt: so weit darf die Anzeige ueber die Meldung hinaus fahren
        double bis = sd + .6 * gpsV * takt;
        for (const Glied& g : a.g) if (g.bis > sd) {
            if (g.kante < 0) { bis = std::min(bis, g.ab); break; }
            const auto& kt = net->kanten[g.kante]; int wege = 0; for (const auto& u : net->knoten[g.vor ? kt.b : kt.a]) wege += net->kanten[u.kante].klasse < 6 || net->kanten[u.kante].klasse <= kt.klasse;
            if (wege != 2) { bis = std::min(bis, g.bis - 4); break; }
        }
        if (bis > ab + 1) { for (size_t i = 0; i < a.c.size(); i++) if (a.c[i] > ab + 1 && a.c[i] < bis) dazu(a.p[i]); dazu(ort(a, bis)); }
    } else { if (weite(ende, o) > 5) dazu(o); nachFest = w.c.back(); }
    nachSoll = std::min(60.0, std::max(0.0, w.c.back() - w.s) / (1.1 * takt));
    if (w.c.size() > 200) { size_t i = 0; while (i + 2 < w.c.size() && w.c[i + 1] < std::min(w.s, nachFest) - 60) i++; w.p.erase(w.p.begin(), w.p.begin() + i); w.c.erase(w.c.begin(), w.c.begin() + i); }
}

// ------------------------------------------------------------------ Eine GPS-Meldung
void Ortung::meldung(int64_t now, const HomePos& p, const Fahrzeug& f, bool steht) {
    const bool genau = p.acc >= 0 && p.acc <= 50;
    if (da && !genau && genauAt && p.at - genauAt <= 3000) return;      // O-7
    const int64_t vorher = meldungAt; if (genau) genauAt = std::max(genauAt, p.at);
    const double acc = p.acc >= 0 ? p.acc : 60;
    if (!ebene_.ok) ebene_.set(std::round(p.lat * 100) / 100, std::round(p.lon * 100) / 100);
    V o{GEO_R * ebene_.cos0 * LocalPlane::dlon(p.lon, ebene_.lon0) * GR, GEO_R * (p.lat - ebene_.lat0) * GR};
    if (da && std::hypot(o.e, o.n) > 20000) {
        LocalPlane n; n.set(std::round(p.lat * 100) / 100, std::round(p.lon * 100) / 100); umsetzen(n);
        o = {GEO_R * ebene_.cos0 * LocalPlane::dlon(p.lon, ebene_.lon0) * GR, GEO_R * (p.lat - ebene_.lat0) * GR};
    }
    meldungAt = p.at;
    const double dtM = vorher ? klemm((double)(p.at - vorher), 50, 10000) : 1000;
    // GPS-Tempo: fuer Autos ohne CAN und zum Abgleich des Tachos
    if (p.kmh >= 0) gpsV = p.kmh < 3 ? 0 : p.kmh / 3.6;
    else { const double d = da ? weite(letzteP, o) : 0; gpsV = d > std::max(10.0, acc) ? std::min(60.0, d / dtM * 1000) : 0; }
    const double seitP = da ? weite(letzteP, o) : 0; letzteP = o;
    selten = f.can || !vorher ? 0 : dtM > 2500 ? std::min(4, selten + 1) : std::max(0, selten - 2);
    const bool nachher = selten >= 2;                             // O-10: erst die zweite Luecke in Folge zaehlt
    if (!da) {
        const bool kd = p.course >= 0 && p.course <= 360 && (p.kmh < 0 || p.kmh >= 5 || !kursDa);
        da = neuAn = true; startOrt = !genau; alterOrt = now - p.at > 3000; setze(o, kd ? p.course : kursDa ? freiKurs : 0, kd || kursDa); nutzAt = p.at;
        if (kursDa) bewerte(frei, freiKurs, 25, klemm(acc, 4, 12) + 2, 0, true);
        return;
    }
    const double anteil = klemm(double(p.at - vorher) / 1000, .15, 1);   // zwei Empfaenger oder 5 Meldungen je Sekunde: jede zaehlt entsprechend weniger
    alterOrt = false; abstand += (dtM - abstand) * (dtM > abstand ? .5 : .25);
    if (f.can && f.kmh > 30 && p.kmh > 30 && std::fabs(f.kmh - letztesCan) < 1.5) skala += (klemm(p.kmh / f.kmh, .85, 1.1) - skala) * .05;
    letztesCan = f.can ? f.kmh : 0;
    const Ring d = damals(std::min(p.at, now)); const double seit = weg - d.weg;
    const V bezug = beste >= 0 ? ort(an[beste], an[beste].s - seit) : d.p; const double fehlt = weite(bezug, o);
    if (steht && !(nachher && seitP > 6)) {                       // O-4
        sehneDa = false; kursVorAt = 0;
        if (fehlt > (startOrt && genau ? 15 : std::max(40.0, 3 * acc))) { spruenge++; setze(o, freiKurs, kursDa); if (kursDa) bewerte(frei, freiKurs, 25, klemm(acc, 4, 12) + 2, 0, true); }
        else if (beste >= 0 && fahrKurs >= 0) {                   // Steht die Strasse quer zum zuletzt gefahrenen Kurs, war sie falsch (so eng dreht kein Auto)
            auto quer = [&](const Annahme& a) { return std::fabs(falte(kurs(a, a.s) - fahrKurs)); };
            if (quer(an[beste]) > 40 + std::fabs(weg - fahrWeg) * 57.3 / 9) { int b = -1; for (int i = 0; i < (int)an.size(); i++) if (quer(an[i]) < 20 && an[i].kosten < an[beste].kosten + 4 && (b < 0 || an[i].kosten < an[b].kosten)) b = i; if (b >= 0) { beste = b; wechsel++; } }
        }
        if (genau) startOrt = false;
        nutzAt = p.at; return;
    }
    // weiter weg, als das Auto gefahren sein kann: einmal kann ein Ausreisser sein, zweimal derselbe Versatz nicht
    if (fehlt > std::max({80.0, 4 * v, 3 * acc, nachher ? .035 * dtM : 0.0}) || (startOrt && genau && fehlt > 30)) {
        const V versatz{o.e - bezug.e, o.n - bezug.n}; const bool sicher = startOrt || now - nutzAt > 3000 || (ausreisserDa && weite(versatz, ausreisser) < .5 * fehlt);
        if (!sicher) { ausreisser = versatz; ausreisserDa = true; return; }
        spruenge++; const bool kd = p.course >= 0 && p.course <= 360 && p.kmh >= 5;
        setze(o, kd ? p.course : freiKurs, kd || kursDa); startOrt = false; nutzAt = p.at;
        if (kursDa) bewerte(frei, freiKurs, 20, klemm(acc, 4, 25) + 2, 0, true);
        return;
    }
    ausreisserDa = false; if (genau) startOrt = false;
    // Kurs dieser Meldung: gemeldet ab 5 km/h, sonst die Sehne zur letzten Meldung derselben Fahrt
    double ku = -1, sigK = 0;
    const bool gemeldet = p.course >= 0 && p.course <= 360 && p.kmh >= 5 && !(p.kursAcc > 60);
    // stuetzt der Ort den gemeldeten Kurs? (seit der letzten Meldung wirklich dorthin gefahren)
    const double gefahren = sehneDa ? std::fabs(d.weg - sehneWeg) : 0;
    const bool gestuetzt = gemeldet && gefahren >= 1 && (o.e - sehneP.e) * std::sin(p.course * GR) + (o.n - sehneP.n) * std::cos(p.course * GR) >= std::max(.5 * gefahren, .3 * acc);
    if (gemeldet) { ku = p.course; sigK = p.kmh >= 30 ? 9 : p.kmh >= 15 ? 12 : p.kmh >= 9 ? 18 : 28; if (p.kursAcc > 0) sigK = klemm(std::max(.7 * sigK, 1.2 * (double)p.kursAcc), 7, 60); }
    else if (!sehneDa || std::fabs(d.weg - sehneWeg) < .2) { if (!sehneDa) { sehneP = o; sehneWeg = d.weg; sehneDa = true; } }
    else {
        const double s = weite(sehneP, o), gef = std::fabs(d.weg - sehneWeg);
        if (s > 1.5 * gef + 3) { sehneP = o; sehneWeg = d.weg; }
        else if (gef >= 5 && s >= std::max(4.0, .5 * gef) && s > .7 * acc) { ku = rund(richtung(sehneP, o)); sigK = s > 2.5 * acc ? 20 : 35; sehneP = o; sehneWeg = d.weg; }
    }
    if (gemeldet) { sehneP = o; sehneWeg = d.weg; sehneDa = true; fahrKurs = f.rueck && !signalHaengt ? -1 : p.course; fahrWeg = d.weg; }
    // O-5: Signal und Bewegung
    if (f.rueck && ku >= 0 && kursDa) {
        if (std::fabs(falte(ku - d.kurs)) < 60) { if (++widerlegt >= (p.kmh >= 10 ? 1 : 2)) signalHaengt = true; } else widerlegt = 0;
        if (!signalHaengt) ku = rund(ku + 180);
    }
    if (ku >= 0 && kursDa && std::fabs(falte(ku - d.kurs)) > 120 && p.kmh < 15 && !gestuetzt && !(f.rueck && !signalHaengt)) {
        if (gegen < 0 || std::fabs(falte(gegen - ku)) > 60) { gegen = ku; ku = -1; sigK = 0; }
    } else if (ku >= 0) gegen = -1;
    // Lenkrad gegen GPS-Kurs (O-6), immer zwei Kurse desselben Empfaengers
    const bool gleiche = (int)p.handy == kursQuelle; if (!gleiche && (!kursVorAt || p.at - kursVorAt > 3000)) { kursQuelle = p.handy; kursVorAt = 0; lenkDa = false; }
    if (!gleiche && (int)p.handy != kursQuelle) {} else if (gemeldet && p.kmh >= 12 && std::isfinite(f.lenkung) && !f.rueck) {
        if (kursVorAt && lenkDa && p.at - kursVorAt < 7000 && d.ls - lenkS0 > 1) {
            const double lx = d.lx - lenkX0, ls = d.ls - lenkS0;
            const double y = falte(p.course - kursVor), m = .998; if (std::fabs(y) < 120) {
                sxx = sxx * m + lx * lx; sxs = sxs * m + lx * ls; sss = sss * m + ls * ls; sxy = sxy * m + lx * y; ssy = ssy * m + ls * y; syy = syy * m + y * y;
                const double det = sxx * sss - sxs * sxs;
                if (det > 1e-6 * sxx * sss && syy > 4500) { lenkK = (sxy * sss - ssy * sxs) / det; lenkN = (ssy * sxx - sxy * sxs) / det; const double erkl = lenkK * sxy + lenkN * ssy; lenkOk = erkl > .75 * syy && std::fabs(lenkK) > .008 && std::fabs(lenkK) < .06; }
            }
        }
        lenkX0 = d.lx; lenkS0 = d.ls; lenkDa = true;
    } else lenkDa = false;
    if ((int)p.handy != kursQuelle) {} else if (gemeldet) {
        if (!lenkOk && kursVorAt && p.at - kursVorAt < 1600 && p.kmh >= 8) { const double r = falte(p.course - kursVor) / double(p.at - kursVorAt) * 1000; drehRate = std::fabs(r) > 5 && std::fabs(r) < 50 ? .5 * r : 0; drehBis = now + 1000; }
        kursVor = p.course; kursVorAt = p.at;
    } else if (now - kursVorAt > 7000) kursVorAt = 0;
    // freier Ort: Meldung mit dem Ort zur Messzeit vergleichen, Korrektur auf heute uebertragen
    double dk = 0;
    if (ku >= 0) { dk = kursDa ? falte(ku - d.kurs) * (sigK <= 14 ? .8 : sigK <= 25 ? .55 : .35) : falte(ku - d.kurs); if (kursDa && std::fabs(falte(ku - d.kurs)) > 60) dk = falte(ku - d.kurs); kursDa = true; }
    const double g = weite(d.p, o) > std::max(40.0, 2 * acc) ? 1 : 1 - std::pow(1 - klemm(3.0 / std::max(3.0, acc), .05, .4), anteil), co = std::cos(dk * GR), si = std::sin(dk * GR);
    const V ve{g * (o.e - d.p.e), g * (o.n - d.p.n)};
    auto dreh = [&](V& q) { const double e = q.e - d.p.e, n = q.n - d.p.n; q = {d.p.e + ve.e + e * co + n * si, d.p.n + ve.n - e * si + n * co}; };
    dreh(frei); freiKurs = rund(freiKurs + dk); for (Ring& r : ring) { if (r.t >= d.t) dreh(r.p); else { r.p.e += ve.e; r.p.n += ve.n; } r.kurs += dk * klemm(double(r.t - nutzAt) / std::max(1.0, double(d.t - nutzAt)), 0, 1); }   // gedreht hat es seit der letzten Meldung
    if (kursDa) bewerte(o, ku, sigK, klemm(acc, 3, 25) + 2, seit, false, nach ? 1 : anteil);
    if (beste < 0 && ku < 0 && !kursDa) an.clear();
    if (nachher && kursDa && zDa) nachfahren(o, seit, std::max(abstand, dtM) / 1000); else nach = false;
    nutzAt = p.at; pruefAt = now;
}

// ------------------------------------------------------------------ Fahrweg fortschreiben
void Ortung::rechne(double dt, const Fahrzeug& f, bool rueck) {
    const double ds = (rueck ? -v : v) * dt;
    if (ds == 0) return;
    weg += ds; if (!kursDa) return;                               // O-9
    double dk = 0;
    if (std::isfinite(lenkJetzt)) { lenkX += lenkJetzt * ds; lenkS += ds; if (lenkOk) dk = (lenkK * lenkJetzt + lenkN) * ds; }
    streu = std::min(400.0, streu + (f.can ? LAENGS_Q : OHNEQ) * std::fabs(ds));
    if (!lenkOk && uhr < drehBis && !rueck) dk = drehRate * dt;
    if (beste >= 0 && lenkOk && !rueck && std::isfinite(lenkJetzt)) {   // O-12: in der Kurve sagt die Richtung, wo auf ihr das Auto ist
        Annahme& a = an[beste]; auto bog = [&](double x) { return richtung(ort(a, x - 6), ort(a, x + 6)); };
        const double k0 = bog(a.s), je = falte(bog(a.s + 2) - bog(a.s - 2)) / 4, ab = falte(freiKurs - k0);
        if (std::fabs(je) > 1.5 && std::fabs(ab) < 70) {
            const double rk = KURVE_R / std::max(.05, std::fabs(ds)), zug = streu * je / (streu * je * je + rk);
            a.s += klemm(zug * ab, -.5 * std::fabs(ds), .5 * std::fabs(ds)); streu *= 1 - zug * je;
        }
    }
    if (beste >= 0) dk += falte(kurs(an[beste], an[beste].s) - freiKurs) * (1 - std::exp(-std::fabs(ds) / (lenkOk ? 40 : 12)));   // auf der Strasse gilt ihre Richtung
    freiKurs = rund(freiKurs + dk); const double r = (freiKurs - dk / 2) * GR;
    frei.e += std::sin(r) * ds; frei.n += std::cos(r) * ds;
    for (Annahme& a : an) {
        a.s += ds; if (a.c.back() < a.s + VORN * .6) verlaengere(a, a.s + VORN);
        if (a.s > 400 && a.g.size() > 2 && a.g[0].bis < a.s - 2 * HINTEN) {   // Gefahrenes abschneiden
            const double weg0 = a.g[0].bis; size_t i = 0; while (i + 2 < a.c.size() && a.c[i + 1] <= weg0 + 1e-6) i++;
            a.p.erase(a.p.begin(), a.p.begin() + i); a.c.erase(a.c.begin(), a.c.begin() + i); a.g.erase(a.g.begin());
        }
    }
}

// ------------------------------------------------------------------ Ein Bild
const Ortung::Lage& Ortung::schritt(int64_t now, const HomePos* alle, int zahl, const Fahrzeug& f) {
    static const HomePos keine; const HomePos& p = zahl > 0 ? alle[zahl - 1] : keine; const HomePos* const juengster = zahl > 0 ? &p : nullptr;
    while (zahl > 0 && alle->seq <= seq) { alle++; zahl--; }
    if (uhr && now <= uhr && !zahl) return aus;
    const double dtG = !uhr ? 0 : f.takt >= 0 && std::fabs(f.takt * 1000 - double(now - uhr)) < 20 ? f.takt : double(now - uhr) / 1000;
    if (!f.rueck) { signalHaengt = false; widerlegt = 0; }
    const bool rueck = f.rueck && !signalHaengt;
    // Anzeige war in Fahrt unterbrochen oder kehrt nach laengerer Pause zurueck: am juengsten Standort neu ansetzen, kein Flug.
    // Im Stand ruht die Anzeige lange zwischen zwei Bildern; das ist keine Unterbrechung.
    if (da && (vonVorn || (dtG > 3 && (hart || !aus.steht)))) { da = false; seq = 0; if (!zahl && juengster) { alle = juengster; zahl = 1; } }
    vonVorn = false; const bool neuDa = zahl > 0;
    // Tempo: CAN gemessen; ohne CAN das GPS-Tempo, bis die naechste Meldung deutlich ueberfaellig ist
    auto sollTempo = [&] {
        if (!da || alterOrt) return 0.0;
        const double still = double(now - meldungAt);
        gefuehrt = f.can && beste >= 0;
        if (f.can) return still < (beste >= 0 ? STRASSE_MS : ALT_MS) && f.kmh > 0 ? std::max(0.0, canV.jetzt(now + 20)) / 3.6 * skala : 0.0;
        return still < std::min(7000.0, 1.8 * abstand + 700) ? gpsV : 0.0;
    };
    // O-8: so weit liegt die Anzeige hinter dem heutigen Ort
    auto warte = [&] { const double lang = klemm((15.5 - v) / 7, 0, 1); return (beste >= 0 ? .7 * lang : .5 + .4 * lang) * (lenkOk ? LENK_WARTE : 1) * v; };
    if (f.can) canV.neu(f.kmh, f.canAt, .3); else canV = Messwert();
    if (std::isfinite(f.lenkung)) { canL.neu(f.lenkung, f.lenkAt ? f.lenkAt : f.canAt, .15); lenkJetzt = canL.jetzt(now); } else { canL = Messwert(); lenkJetzt = NAN; }
    const double soll = sollTempo();
    const double tau = f.can && soll > 0 && now - meldungAt < ALT_MS ? (f.canAt ? .1 : .12) : f.can && f.kmh == 0 ? .08 : .3;
    if (f.can) { nach = false; selten = 0; }
    const Ziel vorher = ziel();
    for (double rest = std::min(dtG, aus.steht ? .05 : 3.0); rest > 1e-6;) {
        const double dt = std::min(rest, .05); rest -= dt;
        v += (soll - v) * (1 - std::exp(-dt / tau)); if (soll == 0 && v < .08) v = 0;
        if (da) rechne(dt, f, rueck);
        restV += (klemm((warte() - rest_) / .4, -.4 * v, .3 * v) - restV) * (1 - std::exp(-dt / .4)); rest_ = std::max(0.0, rest_ + restV * dt);
        if (v == 0) rest_ = restV = 0;
        if (nach) { const double frei_ = nachWeg.c.back() - nachWeg.s; nachV += (std::min(nachSoll, frei_ / .8) - nachV) * (1 - std::exp(-dt / .4)); if (frei_ < .1 || nachV < .05) nachV = 0; nachWeg.s += std::min(frei_, nachV * dt); }
        vFenster += ((nach ? nachV : v) - vFenster) * (1 - std::exp(-dt / 1.0));
    }
    uhr = now;
    const Ziel gefahren = ziel();
    const bool steht = f.can ? f.kmh == 0 && v < .3 : gpsV == 0 && v < .3 && !(neuDa && p.kmh >= 3);
    if (da && dtG > 0) { Ring r{now, frei, freiKurs, weg, lenkX, lenkS}; if (ring.size() < RING) { ring.push_back(r); ringAn = 0; } else { ring[ringAn] = r; ringAn = (ringAn + 1) % RING; } }
    bool gemeldet = false;
    for (int i = 0; i < zahl; i++) { const HomePos& q = alle[i]; if (!q.at || !std::isfinite(q.lat) || !std::isfinite(q.lon)) continue; gemeldet = true; seq = q.seq; meldung(now, q, f, steht); if (neuAn) { neuAn = false; v = vFenster = sollTempo(); rest_ = warte(); restV = 0; } }
    if (gemeldet) {}
    else if (lenkOk && beste >= 0 && kursDa && net && now - pruefAt > 250 && v > 1 && !rueck && std::fabs(falte(freiKurs - kurs(an[beste], an[beste].s))) > 22) {
        pruefAt = now; bewerte(ort(an[beste], an[beste].s), freiKurs, 12, 7, 0, false);  // O-6: das Lenkrad zeigt das Abbiegen, bevor das GPS es meldet
    }
    if (!da) { aus = Lage(); return aus; }
    // Anzeige
    const double vA = nach ? nachV : v;                           // Tempo der Anzeige
    const Ziel zi = ziel(); const V zAlt = z; const double kAlt = zKurs; const double dt = std::min(dtG, .25);
    if (!zDa || hart) {
        z = zi.p; zKurs = rund(zi.kurs); dKurs = dRate = uLaengs = uQuer = uZug = 0; zDa = true; hart = false;
    } else if (dt > 0) {
        // Blick: folgt dem Ziel, Unterschiede klingen kritisch gedaempft ab
        dKurs = falte(kAlt - vorher.kurs) - falte(zi.kurs - gefahren.kurs); dKurs = falte(dKurs);
        const double om = 3.2 + 1.8 * klemm((std::fabs(dKurs) - 90) / 90, 0, 1);
        const double b = dRate + om * dKurs, ex = std::exp(-om * dt), dNeu = (dKurs + b * dt) * ex; dRate = (dRate - om * b * dt) * ex; dKurs = dNeu;
        if (std::fabs(dKurs) < .02 && std::fabs(dRate) < .05) dKurs = dRate = 0;
        if (rueck) { dKurs = falte(kAlt - zi.kurs); dRate = 0; }   // O-5: haelt ganz
        { const double sp = falte(zi.kurs + dKurs - kAlt), mx = (130 + 170 * klemm((std::fabs(dKurs) - 60) / 60, 0, 1)) * dt; if (std::fabs(sp) > mx) { dKurs = falte(kAlt + (sp > 0 ? mx : -mx) - zi.kurs); dRate = 0; } }   // schneller dreht kein Auto
        zKurs = rund(zi.kurs + dKurs);
        if (vA > 0 && !rueck && kursDa) {
            const double m = (kAlt + falte(zKurs - kAlt) / 2) * GR, si = std::sin(m), co = std::cos(m), fahr = vA * dt;
            const V off{z.e - vorher.p.e, z.n - vorher.p.n};      // Abstand der Anzeige vom Ziel, samt neuer Korrektur
            const double fe = zi.p.e - gefahren.p.e - off.e, fn = zi.p.n - gefahren.p.n - off.n;
            const double fl = fe * si + fn * co, fq = fe * co - fn * si;
            const double tl = klemm(.8 * fl, -.55 * vA, .8 * vA), qm = vA * std::min(.35, .03 + .035 * std::fabs(fq)), tq = klemm(.9 * fq, -qm, qm), a = 1 - std::exp(-dt / .35);
            uLaengs += (tl - uLaengs) * a; uQuer += (tq - uQuer) * a;
            const double me = gefahren.p.e - vorher.p.e, mn = gefahren.p.n - vorher.p.n;
            const double schwenk = std::fabs(dKurs), minV = schwenk > 90 ? .05 : .4;
            const double l = klemm(me * si + mn * co + uLaengs * dt, minV * fahr, 2 * fahr);
            const double qg = std::max(.03, std::min(.35, .045 + .035 * std::fabs(fq))) * fahr + 1e-4;
            const double q = klemm(me * co - mn * si + uQuer * dt, -qg, qg);
            z.e += l * si + q * co; z.n += l * co - q * si;
            // Weit daneben (abgebogen zwischen zwei seltenen Meldungen, falscher Zweig einer Gabelung): zuegig hinueber statt sekundenlang durch Haeuser
            const double weit = std::hypot(fe, fn), zug = weit > WEIT ? (weit - .6 * WEIT) / .6 : 0; uZug += (zug - uZug) * (1 - std::exp(-dt / .2));
            if (weit > 1) { const double w = std::min(uZug * dt, weit) / weit, zl = std::max(fl * w, std::min(0.0, minV * fahr - l)), zq = fq * w; z.e += zl * si + zq * co; z.n += zl * co - zq * si; }   // nie rueckwaerts
        } else uLaengs = uQuer = uZug = 0;
    }
    aus.da = true; aus.strasse = beste >= 0; aus.kursDa = kursDa; aus.kurs = (float)zKurs;
    ebene_.toGeo(z.e, z.n, aus.lat, aus.lon);
    aus.tempo = dt > 0 ? (float)(weite(zAlt, z) / dt) : 0; aus.drehung = dt > 0 ? (float)(std::fabs(falte(zKurs - kAlt)) / dt) : 0;
    if (!(aus.tempo < 200)) aus.tempo = 0;
    aus.steht = vA == 0 && dKurs == 0;
    return aus;
}

// ------------------------------------------------------------------ Gelerntes
std::string Ortung::gelernt() const {
    if (!lenkOk && std::fabs(skala - 1) < .002) return "";
    char b[96]; snprintf(b, sizeof b, "1 %.6f %.6f %.4f", lenkOk ? lenkK : 0.0, lenkOk ? lenkN : 0.0, skala); return b;
}
/** Als Vorwissen von einigen Minuten Fahrt: Neue Messungen pruefen es und setzen sich durch, wenn es nicht mehr stimmt. */
bool Ortung::lade(const std::string& t) {
    double k = 0, n = 0, sk = 0;
    if (sscanf(t.c_str(), "1 %lf %lf %lf", &k, &n, &sk) != 3 || !(sk >= .85 && sk <= 1.1)) return false;
    skala = sk; if (k == 0) return true;
    if (!(std::fabs(k) > .008 && std::fabs(k) < .06 && std::fabs(n) < 1)) return false;
    lenkK = k; lenkN = n; sxx = 5000 / (k * k); sss = 12000; sxs = 0; sxy = k * sxx; ssy = n * sss; syy = k * sxy + n * ssy; lenkOk = true; return true;
}

// ------------------------------------------------------------------ Cockpit
Ortung& ortung() { static Ortung o; return o; }

namespace { std::mutex lernMu; std::string lernRein, lernRaus; }
void ortungLaden(const std::string& s) { std::lock_guard<std::mutex> g(lernMu); lernRein = s; }
std::string ortungGelernt() { std::lock_guard<std::mutex> g(lernMu); return lernRaus; }

void ortungBild(int64_t now, bool rueck) {
    Ortung& o = ortung(); const HomePos p = homePos();
    if (now - o.zuletzt() >= 0 && now - o.zuletzt() < 8 && !o.neu(p)) return;   // Karte und 3D-Fenster desselben Bilds
    const CarData c = car().snapshot();
    Ortung::Fahrzeug f; f.can = c.g2show(now); f.kmh = f.can ? c.speed : 0; f.rueck = rueck && f.kmh < 25; f.lenkung = f.can ? c.steerDeg : NAN; f.canAt = c.lastGroup2; f.lenkAt = c.lastSteer;
    if ((!p.seq && o.lage().da) || now < o.zuletzt() - 1000) o.zuruecksetzen();   // Standort geloescht, Uhr zurueckgestellt (nur Tests)
    static Bildtakt takt; f.takt = takt.schritt(now);
    { std::lock_guard<std::mutex> g(lernMu); if (!lernRein.empty()) { o.lade(lernRein); lernRein.clear(); } }
    HomePos neue[8]; int zahl = o.lage().da ? homePosNeu(o.stand(), neue, 8) : 0;   // alle Meldungen beider Empfaenger seit dem letzten Bild
    if (zahl) o.schritt(now, neue, zahl, f); else o.schritt(now, p, f);
    static int64_t lernAt = 0; if (now - lernAt > 10000 || now < lernAt) { lernAt = now; std::string s = o.gelernt(); if (!s.empty()) { std::lock_guard<std::mutex> g(lernMu); lernRaus = std::move(s); } }
    if (o.lage().da) o.netz(StrassenDienst::get().um(o.ebene(), o.lage().lat, o.lage().lon, now));
}

}  // namespace k706
