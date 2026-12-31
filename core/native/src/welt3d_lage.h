// Lagefolger der 3D-Fahrt (2.21): gleichmaessige Kamerafahrt zwischen den Standortproben.
//
// Das Radio liefert den Standort einmal je Sekunde, mit schwankender Zustellung; das Fahrzeugtempo kommt alle
// 100 bis 150 ms vom CAN. Die alte Loesung zog die Lage je Probe geradlinig nach und blieb am Ziel stehen: kam
// die naechste Probe ein Bild zu spaet, stand die Welt bei voller Fahrt, und das Welttempo aenderte sich nur
// in Sekundenstufen (Abnahme B-1).
//
// Regeln dieses Folgers:
//  L-1 Weg: Die Kamera faehrt den Weg der echten Proben ab. Zwischen zwei Proben ist er ein Bogen, der in beiden
//      Proben in deren Fahrtrichtung zeigt (kubisch, aus Lage und Kurs; ohne brauchbaren Kurs die Sehne). Die
//      Kamera verlaesst den Weg nur am Ende, geradeaus in Fahrtrichtung, und nie weiter, als das Auto seit der
//      letzten Probe gefahren sein kann (plus 5 m).
//  L-2 Tempo: Der Fortschritt auf dem Weg kommt vom Fahrzeugtempo (CAN), nicht von der Probenfolge. Die Kamera
//      zeigt den Ort, an dem das Auto vor rund 1,3 Probenabstaenden war, und faehrt dessen Tempo von damals;
//      so liegt vor ihr echter Weg. Die Proben stellen nur nach. Erlaubt ist das 0,5- bis 2-fache des
//      aktuellen Tempos, beim Bremsen ausserdem das Tempo von damals: Beim Anfahren bewegt sich die Welt
//      sofort, und solange das Auto faehrt, steht die Kamera nie (Ausnahmen L-4, L-5) und laeuft nie
//      rueckwaerts. Folge: Die Welt bremst und beschleunigt rund 1,3 s nach dem Auto.
//  L-3 Blick: Lage und Blickrichtung sind das gleitende Mittel und die Sehne des Wegs um die Kamera (+-w, 1,5 bis
//      4 m). Die Kamera bewegt sich deshalb immer in Blickrichtung. Eine neue Probe setzt den Weg knickfrei am
//      Wegende fort oder, wenn die Kamera schon dahinter geradeaus faehrt, am vorderen Rand dieses Fensters: kein
//      Sprung beim Eintreffen. Passen Lage und Kurs einer Probe nicht zusammen (Querrauschen), zieht sie den Weg
//      nur zur Haelfte und hoechstens 3 % der Stuecklaenge zur Seite; die Blickrichtung pendelt nicht.
//  L-4 Unsichere Richtung: Liegt eine Probe hinter dem Wegende (ueber 120 Grad), mehr als 3 m hinter der Kamera
//      oder laeuft sie bei Schritttempo zurueck, wird sie nicht angefahren. Bei Fahrt ueber 15 km/h gilt sie als
//      Ausreisser, darunter haelt die Kamera an (Rueckwaertsfahrt ohne Signal), bis das Auto wieder vor ihr ist.
//      Mit echtem Rueckwaertssignal haelt die Kamera sofort an. Die Welt laeuft nie rueckwaerts. Haengt das
//      Signal (AUS-Meldung verloren), widerlegt es die erste Probe mit gutem Kurs in Fahrtrichtung, die mindestens
//      2,5 m vor dem Wegende liegt: Die Welt faehrt weiter und glaubt dem Signal erst wieder, wenn es einmal aus war.
//  L-5 Sprung: Ist die Probe weiter weg, als das Auto gefahren sein kann (ueber 80 m bzw. 4 s Fahrt, oder ueber
//      15 m bei unsicherer Richtung und gutem Kurs), setzt die Kamera dort neu auf, ohne Flug.
//  L-6 Stand: Nach dem Anhalten faehrt die Kamera nur noch den Fahrweg von damals zu Ende (hoechstens 1,3
//      Probenabstaende, sie bremst also wie das Auto) und steht dann. Standortrauschen bewegt sie im Stand nie.
// Reine Rechnung ohne GL, Uhr oder Fahrzeugzugriff; Test: core/native/test/unit_lage.inc.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace welt3d_lage {

struct Lage { bool gueltig = false; double lon = 0, lat = 0; float kurs = 0; };

class Folger {
public:
    static constexpr int N = 96, M = 8, R = 64;
    static constexpr double M_GRAD = 111319.49, PI = 3.14159265358979323846;
    static constexpr double DMIN = 1.0, DMIN_SEHNE = 4.0, W_MIN = 1.5, W_MAX = 4.0, G = 1.2, LO = 0.5, HI = 2.0, K = 0.6, RAND = 0.5, QUER = 0.03;

    void zuruecksetzen() { *this = Folger(); }
    bool gueltig() const { return n > 0; }
    Lage lage() const { return aus; }
    bool haelt() const { return halt; }
    // Nach dem Anhalten liegt noch Fahrweg von damals vor der Kamera (L-6): sie laeuft aus.
    bool laeuft_aus(int64_t now) const { return n && !halt && !rueck && odo - damals(now - int64_t(1.3 * double(intervall))) > .01 && anker + (odo - ankerOdo) - s > .01; }
    // Echter Weg vor der Kamera in Metern (negativ: sie faehrt schon geradeaus hinter dem Wegende) und Fensterbreite.
    double vorrat() const { return n ? cum[n - 1] - s : 0; }
    double fenster() const { return w; }
    // Zaehler fuer Tests und Diagnose.
    int spruenge = 0, verworfen = 0;

    // Neue Standortprobe (einmal je neuer Probe). kurs in Grad; kursGut: echter Kurs bei ausreichendem Tempo.
    // at: Empfangszeit in ms, v: aktuelles Fahrzeugtempo in m/s.
    void probe(double lat, double lon, float kurs, bool kursGut, int64_t at, float v) {
        if (!n) { neu(lat, lon, kurs, kursGut, at); return; }
        if (anyAt > 0 && at > anyAt) intervall += (std::clamp<int64_t>(at - anyAt, 100, 1000) - intervall) / 4;   // traege: Zustellschwankung zaehlt kaum
        anyAt = at;
        const V p = lokal(lat, lon);
        const double weit = dist(p, xy);
        if (weit > std::max(80.0, 4.0 * v)) { ++spruenge; neu(lat, lon, kurs, kursGut, at); return; }   // L-5
        const V rel = sub(p, pts[n - 1]);
        const double fern = std::hypot(rel.x, rel.y), laengs = rel.x * ext.x + rel.y * ext.y;
        if (rueck) {
            // L-4: Mit Rueckwaertssignal zaehlt keine Probe - ausser sie belegt Vorwaertsfahrt: guter Kurs in
            // Fahrtrichtung (bis 60 Grad) und klar vor dem Wegende. Dann haengt das Signal (AUS-Meldung verloren),
            // und die Welt faehrt weiter, bis das Signal einmal aus war.
            const V k = aus_kurs(kurs);
            if (!(kursGut && laengs >= 2.5 && k.x * ext.x + k.y * ext.y > .5)) return;
            widerlegt = true; rueck = false; kappen();
        }
        double mess = cum[n - 1] + laengs;                   // Fortschritt der Probe entlang des Wegendes
        // L-4: Probe hinter dem Wegende (ueber 120 Grad), hinter der Kamera oder bei Schritttempo zuruecklaufend.
        if ((fern >= 2.5 && laengs < -.5 * fern) || mess < s - 3.0 || (mess < letzte - 2.5 && v < 4.2f)) {
            ++verworfen;
            if (kursGut && weit > 15) { ++spruenge; neu(lat, lon, kurs, kursGut, at); return; }
            if (v < 4.2f) halt = true;
            return;
        }
        const double front = std::max(cum[n - 1], s + w);    // Wegende, oder der vordere Fensterrand, wenn er dahinter liegt
        const V b = weg(front), d = sub(p, b);
        const double len = std::hypot(d.x, d.y);
        // Ohne brauchbaren Kurs (Schritttempo) zaehlt die Richtung erst ueber eine lange Sehne vom letzten Wegpunkt.
        if (len >= DMIN && (kursGut || fern >= DMIN_SEHNE) && d.x * ext.x + d.y * ext.y > .26 * len) {
            if (n + M + 1 > N) kuerzen();
            if (n + M + 1 > N) { ++spruenge; neu(lat, lon, kurs, kursGut, at); return; }
            if (front > cum[n - 1] + 1e-6) { pts[n] = b; cum[n] = front; ++n; }   // L-3: Weg im Fenster bleibt
            V dir = richtung(d, ext);
            const V t1 = kursGut ? aus_kurs(kurs) : richtung(rel, dir);
            V ziel = p;
            if (kursGut && extGut) {
                // Passen Lage und die beiden Kurse nicht zusammen, ist das meist Querrauschen der Probe: Die
                // Sehne zweier Kurse zeigt in deren Mitte. Die Probe zieht den Weg nur zur Haelfte dorthin;
                // ein echter Versatz ist nach wenigen Proben eingeholt, die Blickrichtung pendelt nicht.
                const V mitte = richtung({ext.x + t1.x, ext.y + t1.y}, dir);
                V rest{(d.x - mitte.x * len) * .5, (d.y - mitte.y * len) * .5};
                // Auf einem kurzen Stueck (Einschwingen nach dem Aufsetzen) waere schon wenig Versatz ein Schlenker.
                const double r = std::hypot(rest.x, rest.y), grenze = QUER * len;
                if (r > grenze) { rest.x *= grenze / r; rest.y *= grenze / r; }
                ziel = {b.x + mitte.x * len + rest.x, b.y + mitte.y * len + rest.y};
                dir = richtung(sub(ziel, b), dir);
            }
            // L-1: Bogen von b (Richtung ext) nach p (Richtung t1); weicht t1 zu weit von der Sehne ab, gerade.
            const bool bogen = t1.x * dir.x + t1.y * dir.y > .26;
            const double lang = dist(ziel, b);
            for (int j = 1; j <= (bogen ? M : 1); ++j) {
                V q = ziel;
                if (bogen && j < M) {
                    const double t = double(j) / M, t2 = t * t, t3 = t2 * t;
                    const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
                    q = {h00 * b.x + h10 * ext.x * lang + h01 * ziel.x + h11 * t1.x * lang,
                         h00 * b.y + h10 * ext.y * lang + h01 * ziel.y + h11 * t1.y * lang};
                }
                cum[n] = cum[n - 1] + dist(q, pts[n - 1]); pts[n] = q; ++n;
            }
            ext = t1; extGut = kursGut;
            mess = cum[n - 1];
        }
        halt = false; letzte = mess;
        // L-2: Die Vorhersage aus dem gefahrenen Weg wird von der Probe nur nachgestellt.
        const double vorhersage = anker + (odo - ankerOdo);
        anker = vorhersage + K * (mess - vorhersage);
        ankerOdo = odo;
    }

    // Ein Bildschritt. v: Fahrzeugtempo in m/s, steht: bestaetigter Stand, rueckwaerts: echtes Rueckwaertssignal.
    Lage schritt(int64_t now, float v, bool steht, bool rueckwaerts) {
        if (!n) return {};
        const double dt = lastNow > 0 ? double(std::clamp<int64_t>(now - lastNow, 0, 250)) / 1000.0 : 0;
        lastNow = now;
        const bool faehrt = !steht && v > 0;
        if (faehrt) odo += v * dt;                           // gefahrener Weg aus dem Fahrzeugtempo
        if (!rn || now - ringT[(rk + R - 1) % R] >= 30) { ringT[rk] = now; ringO[rk] = odo; rk = (rk + 1) % R; rn = std::min(rn + 1, R); }
        // L-2: Die Kamera zeigt den Ort, an dem das Auto vor l0 Sekunden war; sie faehrt also dessen Tempo von damals.
        const int64_t l0 = int64_t(1.3 * double(intervall));
        const double alt = damals(now - l0);
        const double schub = vorNow > 0 ? std::clamp(alt - damals(vorNow - l0), 0.0, 60.0 * dt) : 0;   // Fahrweg von damals in diesem Bild
        vorNow = now;
        if (!rueckwaerts) widerlegt = false;
        const bool zurueck = rueckwaerts && !widerlegt;
        if (rueck && !zurueck) kappen();                     // Weg vor der Kamera gilt nach dem Rangieren nicht mehr
        rueck = zurueck;
        if (rueck || halt) return aus;                       // L-4
        if (!faehrt) {                                       // L-6: nur den Fahrweg von damals zu Ende fahren
            halt = false;
            if (schub > 0) { s += std::min(schub, std::max(0.0, anker + (odo - ankerOdo) - s)); setzen(); }
            return aus;
        }
        const double rand = std::min(w + RAND, .5 * double(v));          // Fenster bleibt auf echtem Weg
        const double e = anker - ankerOdo + alt - rand - s;
        double schritt = std::clamp(schub + G * e * dt * 1000.0 / double(l0), LO * v * dt, std::max(HI * v * dt, schub));
        schritt = std::min(schritt, std::max(0.0, anker + (odo - ankerOdo) + 5.0 - s));   // L-1
        s += schritt;
        const double ziel = std::clamp(0.15 * double(v), W_MIN, W_MAX);
        w += std::clamp(ziel - w, -.5 * dt, .5 * dt);        // Fensterbreite aendert sich hoechstens 0,5 m je Sekunde
        setzen();
        return aus;
    }

private:
    struct V { double x = 0, y = 0; };
    V pts[N]; double cum[N] = {};
    int n = 0;
    V ext{0, 1}, xy;                 // Fahrtrichtung am Wegende; letzte ausgegebene Lage in Metern
    double lat0 = 0, lon0 = 0, kx = 1;
    double s = 0, w = W_MIN, anker = 0, letzte = 0;
    double odo = 0, ankerOdo = 0;                  // gefahrener Weg aus dem Fahrzeugtempo; Stand bei der letzten Probe
    int64_t vorNow = 0;
    int64_t ringT[R] = {}; double ringO[R] = {}; int rk = 0, rn = 0;
    int64_t anyAt = 0, lastNow = 0, intervall = 1000;
    bool halt = false, rueck = false, widerlegt = false, extGut = false;
    Lage aus;

    static V sub(V a, V b) { return {a.x - b.x, a.y - b.y}; }
    static double dist(V a, V b) { return std::hypot(a.x - b.x, a.y - b.y); }
    static V richtung(V d, V sonst) { const double l = std::hypot(d.x, d.y); return l > 1e-6 ? V{d.x / l, d.y / l} : sonst; }
    static V aus_kurs(float grad) { const double r = grad * PI / 180.0; return {std::sin(r), std::cos(r)}; }
    static float grad(V r) { double g = std::atan2(r.x, r.y) * 180.0 / PI; if (g < 0) g += 360; return float(g); }
    V lokal(double lat, double lon) const { return {(lon - lon0) * kx, (lat - lat0) * M_GRAD}; }

    void neu(double lat, double lon, float kurs, bool kursGut, int64_t at) {
        const int sp = spruenge, ve = verworfen; const int64_t iv = intervall, ln = lastNow;
        *this = Folger();
        spruenge = sp; verworfen = ve; intervall = iv; lastNow = ln;
        lat0 = lat; lon0 = lon; kx = M_GRAD * std::cos(lat * PI / 180.0);
        n = 1;
        ext = aus_kurs(kurs); extGut = kursGut;
        anyAt = at; vorNow = 0;
        setzen();
    }
    // Gefahrener Weg zum Zeitpunkt t (zwischen den gemerkten Staenden geradlinig).
    double damals(int64_t t) const {
        if (!rn) return odo;
        int i = (rk + R - rn) % R;
        if (t <= ringT[i]) return ringO[i];
        for (int k = 1; k < rn; ++k) {
            const int j = (i + 1) % R;
            if (t <= ringT[j]) return ringO[i] + (ringO[j] - ringO[i]) * double(t - ringT[i]) / double(std::max<int64_t>(1, ringT[j] - ringT[i]));
            i = j;
        }
        return ringO[i];
    }
    // Punkt des Wegs bei Bogenlaenge u; vor dem Anfang und hinter dem Ende geradeaus weiter.
    V weg(double u) const {
        if (u >= cum[n - 1]) return {pts[n - 1].x + ext.x * (u - cum[n - 1]), pts[n - 1].y + ext.y * (u - cum[n - 1])};
        if (u <= cum[0]) {
            const V a = n > 1 ? richtung(sub(pts[1], pts[0]), ext) : ext;
            return {pts[0].x + a.x * (u - cum[0]), pts[0].y + a.y * (u - cum[0])};
        }
        int i = 1;
        while (i < n - 1 && cum[i] < u) ++i;
        const double t = (u - cum[i - 1]) / std::max(1e-9, cum[i] - cum[i - 1]);
        return {pts[i - 1].x + (pts[i].x - pts[i - 1].x) * t, pts[i - 1].y + (pts[i].y - pts[i - 1].y) * t};
    }
    // L-3: exaktes Mittel des stueckweise geraden Wegs ueber [s-w, s+w], Blick entlang der Sehne.
    void setzen() {
        const double a = s - w, b = s + w;
        double u0 = a; V p0 = weg(a), sum;
        for (int i = 0; i <= n; ++i) {
            const double u1 = i < n ? std::clamp(cum[i], a, b) : b;
            if (u1 <= u0) continue;
            const V p1 = weg(u1);
            sum.x += (p0.x + p1.x) * .5 * (u1 - u0); sum.y += (p0.y + p1.y) * .5 * (u1 - u0);
            u0 = u1; p0 = p1;
        }
        xy = {sum.x / (b - a), sum.y / (b - a)};
        const V c = sub(weg(b), weg(a));
        aus.gueltig = true;
        aus.lat = lat0 + xy.y / M_GRAD; aus.lon = lon0 + xy.x / kx;
        if (std::hypot(c.x, c.y) > .2) aus.kurs = grad(c);
    }
    // Alte Wegpunkte hinter dem Fenster abgeben.
    void kuerzen() {
        int weg0 = 0;
        while (n - weg0 > 2 && cum[weg0 + 1] < s - w - 1.0) ++weg0;
        if (!weg0) return;
        for (int i = weg0; i < n; ++i) { pts[i - weg0] = pts[i]; cum[i - weg0] = cum[i]; }
        n -= weg0;
    }
    // Weg am vorderen Fensterrand abschneiden: dahinter geht es geradeaus weiter, das Fenster bleibt unveraendert.
    void kappen() {
        const double front = s + w;
        if (front < cum[n - 1]) {
            int i = 1;
            while (i < n - 1 && cum[i] < front) ++i;
            const V b = weg(front), r = richtung(sub(pts[i], pts[i - 1]), ext);
            pts[i] = b; cum[i] = front; n = i + 1; ext = r;
        }
        anker = letzte = s; ankerOdo = odo; halt = false;
    }
};

}  // namespace welt3d_lage
