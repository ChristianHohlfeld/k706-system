// Lagefolger der 3D-Fahrt (2.21): gleichmaessige Kamerafahrt zwischen den Standortproben.
//
// Das Radio liefert den Standort einmal je Sekunde, mit schwankender Zustellung; das Fahrzeugtempo kommt alle
// 100 bis 150 ms vom CAN. Eine geradlinige Nachfuehrung je Probe ruckelt (Abnahme B-1). Ein Weg, der jeder
// Standortprobe nachfaehrt, schwenkt beim Anfahren nach einem Halt mit wanderndem Standort von der Strasse und
// faehrt bei falscher Anfangsrichtung blind geradeaus (Abnahme B-3, B-4). Deshalb gilt hier der Grundsatz:
//
//   Die BLICKRICHTUNG kommt nur aus echter Fahrt (Kurs der Probe ab 5 km/h, sonst die Sehne zwischen zwei
//   Fahrproben derselben Fahrt, mindestens 4 m). Der STANDORT bestimmt nur, wie weit das Auto ist, und zieht
//   die Kamera seitlich langsam nach. Proben im Stand aendern nichts.
//
// Regeln:
//  L-1 Weg: Der Weg entsteht aus den Richtungen der Fahrproben; je Probe ein Bogen, der mit der bisherigen
//      Richtung beginnt und mit der Richtung der Probe endet. Seine Laenge kommt vom Standort der Probe. Er
//      beginnt am Wegende oder, wenn die Kamera schon dahinter geradeaus faehrt, an der Kamera. Liegt der
//      Standort seitlich neben diesem Weg (Wandern, Rauschen), merkt sich der Folger den Versatz und schiebt
//      die Kamera mit hoechstens 4 % ihres Fahrwegs seitlich hinterher (10 % ab 4 m, 25 % ab 15 m Versatz):
//      Der Blick schwenkt dafuer nicht. Unter 15 km/h zaehlt ein Kurs nur anteilig (zur Haelfte bis 7 km/h), und
//      der Weg dreht nie enger als ein Auto (3,5 m Radius).
//  L-2 Tempo: Der Fortschritt auf dem Weg kommt vom Fahrzeugtempo (CAN), nicht von der Probenfolge. Die Kamera
//      zeigt den Ort, an dem das Auto vor rund 1,3 Probenabstaenden war, und faehrt dessen Tempo von damals;
//      die Proben stellen nur nach. Solange das Auto vorwaerts faehrt, faehrt die Kamera mit mindestens dem
//      halben Tempo (Ausnahme: Drehung nach L-5) und nie rueckwaerts. Folge: Die Welt bremst und beschleunigt
//      rund 1,3 s nach dem Auto.
//  L-3 Blick: Lage und Blickrichtung sind das gleitende Mittel und die Sehne des Wegs um die Kamera (+-w, 1,5 bis
//      4 m). Die Kamera bewegt sich deshalb in Blickrichtung.
//  L-4 Rueckwaerts: Nur mit echtem Rueckwaertssignal haelt die Kamera an. Geht das Signal aus, setzt der Weg an
//      der letzten Probe des Halts neu an, mit dem Bug gegen die gesehene Rueckwaertsbewegung; die naechste
//      Fahrprobe entscheidet endgueltig. Haengt das Signal (AUS verloren), widerlegt es eine Fahrprobe in
//      Fahrtrichtung 2,5 m vor dem Wegende oder die Umkehr der Bewegung. Ohne Signal haelt die Kamera nie an:
//      Rueckwaertsfahrt ist dann von einer Wende nicht zu unterscheiden, und ein Halt auf Verdacht stuende nach
//      dem Wenden in der Vorwaertsfahrt (Abnahme B-5). Die Kamera folgt stattdessen der Bewegung (L-5): Die Welt
//      dreht sich beim Rueckwaertsfahren in die Bewegungsrichtung und beim Vorwaertsfahren wieder zurueck.
//      Die Welt laeuft nie rueckwaerts.
//  L-5 Neuansatz: Ist die Richtung noch nicht durch Fahrt bekannt (Einschalten, Rueckkehr, nach dem Rangieren),
//      meldet eine Fahrprobe die Gegenrichtung (ueber 120 Grad) oder liegt sie nicht vor der Kamera und zeigt
//      ueber 45 Grad zur Seite (mit gemeldetem Kurs ab 15 km/h: ueber 20 Grad), beginnt der Weg an dieser Probe
//      neu, in ihrer Richtung. Eine Gegenrichtung aus einem gemeldeten Kurs unter 15 km/h zaehlt erst, wenn der
//      Standort sie stuetzt (das Auto ist seit der letzten Fahrprobe dorthin gefahren) oder die naechste
//      Fahrprobe sie bestaetigt: Ein einzelner falscher Kurs dreht die Welt nicht um. Die Kamera springt beim
//      Neuansatz nicht: Der Blick dreht in 1 s weich in die neue Richtung, ihr Abstand zum neuen Weg wird im
//      Fahren mit hoechstens 30 % des Fahrwegs abgebaut.
//      Muss der Blick ueber 90 Grad drehen, dreht die Kamera zuerst auf der Stelle (rund 0,5 s). Steht die
//      Kamera nach dem Rangieren vor dem Auto, faehrt sie mit halbem Tempo, bis das Auto sie eingeholt hat.
//  L-6 Stand: Im bestaetigten Stand zaehlt keine Probe: kein Wegstueck, kein Halt, kein Nachstellen. Nach dem
//      Anhalten faehrt die Kamera nur noch den Fahrweg von damals zu Ende (hoechstens 1,3 Probenabstaende) und
//      steht dann. Beim Anfahren faehrt sie in der bekannten Richtung los, bis die erste Fahrprobe eine Richtung
//      liefert (bei ueblichem Anfahren nach 1 bis 2 s, hoechstens wenige Meter).
//  L-7 Sprung: Nur wenn die Probe weiter weg liegt, als das Auto gefahren sein kann (ueber 80 m bzw. 4 s Fahrt),
//      setzt die Kamera dort neu auf.
// Reine Rechnung ohne GL, Uhr oder Fahrzeugzugriff; Test: core/native/test/unit_lage.inc.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace welt3d_lage {

struct Lage { bool gueltig = false; double lon = 0, lat = 0; float kurs = 0; };

// 2.21.1 Standortregeln der 3D-Welt (Zeiten in ms, elapsedRealtime; Genauigkeit in m, negativ = ohne Angabe):
//  S-1 Gibt es einen Standort, zeigt die Welt ihn. "Kein GPS" steht nur ganz ohne Standort.
//  S-2 Frisch ist ein Fix bis 3 s nach seiner Messzeit. Ohne frischen Fix steht die Kamera am letzten Standort.
//  S-3 Genau ist ein Fix bis 50 m. Ein ungenauer fuehrt die Kamera nur als Rueckfall: wenn es noch keinen genauen gab
//      oder der letzte genaue mehr als 3 s aelter ist.
constexpr int64_t FRISCH_MS = 3000;
inline bool frisch(int64_t at, int64_t now) { return at > 0 && now - at <= FRISCH_MS; }
inline bool genau(float acc) { return acc >= 0 && acc <= 50; }
inline bool brauchbar(float acc, int64_t at, int64_t genauAt) { return genau(acc) || genauAt == 0 || at - genauAt > FRISCH_MS; }

class Folger {
public:
    static constexpr int N = 96, M = 8, R = 64;
    static constexpr double M_GRAD = 111319.49, PI = 3.14159265358979323846;
    static constexpr double DMIN = 1.0, DMIN_SEHNE = 4.0, W_MIN = 1.5, W_MAX = 4.0, G = 1.2, LO = 0.5, HI = 2.0, K = 0.6, RAND = 0.5;
    static constexpr double R_AUTO = 3.5;       // engster Bogen des Wegs in m
    static constexpr double V_SICHER = 4.2;     // m/s (15 km/h): darueber zaehlt ein Kurs sofort, auch in Gegenrichtung
    static constexpr double V_KURS = 4.0;       // m/s: ab hier zaehlt ein Kurs voll
    static constexpr double BLENDE = 1.0;       // s: Drehung in eine neue Richtung

    void zuruecksetzen() { *this = Folger(); }
    bool gueltig() const { return n > 0; }
    Lage lage() const { return aus; }
    bool haelt() const { return rueck; }
    // Nach dem Anhalten liegt noch Fahrweg von damals vor der Kamera (L-6): sie laeuft aus.
    bool laeuft_aus(int64_t now) const { return n && !rueck && odo - damals(now - int64_t(1.3 * double(intervall))) > .01 && anker + (odo - ankerOdo) - s > .01; }
    // Echter Weg vor der Kamera in Metern (negativ: sie faehrt schon geradeaus hinter dem Wegende) und Fensterbreite.
    double vorrat() const { return n ? cum[n - 1] - s : 0; }
    double fenster() const { return w; }
    // Zaehler fuer Tests und Diagnose: Spruenge (L-7), im Halt uebergangene Proben, Neuansaetze (L-5), davon in Gegenrichtung.
    int spruenge = 0, verworfen = 0, neuansaetze = 0, wenden = 0;

    // Neue Standortprobe (einmal je neuer Probe). kurs in Grad; kursGut: echter Kurs bei ausreichendem Tempo.
    // at: Empfangszeit in ms, v: aktuelles Fahrzeugtempo in m/s (0 im bestaetigten Stand).
    void probe(double lat, double lon, float kurs, bool kursGut, int64_t at, float v) {
        if (!n) { neu(lat, lon, kurs, kursGut, at, v); return; }
        if (anyAt > 0 && at > anyAt) intervall += (std::clamp<int64_t>(at - anyAt, 100, 1000) - intervall) / 4;   // traege: Zustellschwankung zaehlt kaum
        anyAt = at;
        const V p = lokal(lat, lon);
        if (dist(p, xy) > std::max(80.0, 4.0 * double(v))) { ++spruenge; neu(lat, lon, kurs, kursGut, at, v); return; }   // L-7
        if (!(v > 0)) { refDa = false; return; }             // L-6: im Stand zaehlt keine Probe
        // Richtung dieser Fahrprobe: ihr Kurs, sonst die Sehne zur letzten Fahrprobe derselben Fahrt.
        // Eine Sehne zaehlt nur, wenn das Auto laut Fahrzeugtempo dazwischen wirklich so weit gefahren ist; sonst ist
        // sie Standortrauschen (etwa die letzte Probe vor dem Stillstand) und die Messung beginnt neu.
        V m; bool hat = false;
        const double gefahren = odo - refOdo, sehne = refDa ? dist(p, ref) : 0;
        // Stuetzt der Standort den gemeldeten Kurs? (Das Auto ist seit der letzten Fahrprobe in dessen Richtung gefahren.)
        const bool gestuetzt = kursGut && refDa && gefahren >= 1.0 && dot(sub(p, ref), aus_kurs(kurs)) >= .5 * gefahren;
        if (kursGut) { m = aus_kurs(kurs); hat = true; ref = p; refOdo = odo; refDa = true; }
        else if (!refDa || sehne > 1.5 * gefahren + 1.0) { ref = p; refOdo = odo; refDa = true; }
        else if (sehne >= DMIN_SEHNE && gefahren >= .75 * DMIN_SEHNE) { m = richtung(sub(p, ref), ext); hat = true; ref = p; refOdo = odo; }
        if (!hat) return;
        if (rueck) {                                         // L-4: Halt, bis die Bewegung wieder umkehrt
            ++verworfen;
            bool vorwaerts = false;
            if (!rGut) {
                // Mit Signal, noch keine Bewegung gesehen. Faehrt das Auto in der bekannten Richtung klar ueber das
                // Wegende hinaus, haengt das Signal; sonst ist dies die Richtung der Rueckwaertsfahrt.
                const V rel = sub(sub(p, versatz), pts[n - 1]);
                if (bestaetigt && dot(m, ext) > .5) { if (kursGut && dot(rel, ext) >= 2.5) vorwaerts = true; }
                else { rRicht = m; rGut = true; rOrt = p; rOrtOdo = odo; }
            } else if (dot(m, rRicht) < -.5) vorwaerts = true;
            else { rRicht = m; rOrt = p; rOrtOdo = odo; }
            if (!vorwaerts) return;
            widerlegt = true;
            rueck = false;
            neuansatz(p, m, 0);
            return;
        }
        if (!bestaetigt) { gegenDa = false; neuansatz(p, m, 0); return; }   // L-5: erste Richtung aus echter Fahrt
        if (dot(m, ext) < -.5) {                             // Gegenrichtung (ueber 120 Grad)
            // Ohne Signal ist Rueckwaertsfahrt von einer Wende nicht zu unterscheiden; ein Halt auf Verdacht stuende
            // nach dem Wenden in der Vorwaertsfahrt (Abnahme B-5). Die Kamera folgt deshalb der Bewegung (L-5). Ein
            // gemeldeter Kurs unter 15 km/h zaehlt dafuer erst, wenn der Standort ihn stuetzt oder die naechste
            // Fahrprobe ihn bestaetigt: Ein einzelner falscher Kurs dreht die Welt nicht um. Bis dahin faehrt die
            // Kamera weiter.
            if (kursGut && v < V_SICHER && !gestuetzt && !(gegenDa && dot(m, gegenRicht) > .5)) { gegenRicht = m; gegenDa = true; return; }
            gegenDa = false; ++wenden;
            neuansatz(p, m, 0);
            return;
        }
        gegenDa = false;
        // L-1: Die Probe verlaengert den Weg ab dem Wegende oder, wenn die Kamera schon dahinter geradeaus faehrt, ab
        // der Kamera.
        const double front = std::max(cum[n - 1], s);
        const V b = weg(front), d = sub(sub(p, versatz), b);
        const double vor = dot(d, ext);
        double mess = front + vor;                           // Fortschritt des Autos entlang des Wegs
        // Liegt die Probe nicht vor der Kamera und faehrt das Auto deutlich anders (ueber 45 Grad), als die Kamera
        // geradeaus weiterfuehre, darf sie nicht blind weiterfahren: Neuansatz (L-5). Ab 15 km/h ist der gemeldete
        // Kurs verlaesslich; dann genuegen 20 Grad, sonst blickte die Kamera nach dem Rangieren schraeg, bis das
        // Auto sie eingeholt hat.
        if (vor < DMIN && (dot(m, ext) < .7071 || (kursGut && v >= V_SICHER && dot(m, ext) < .9397))) { neuansatz(p, m, 0); return; }
        if (vor >= DMIN) {
            const double g = std::clamp(double(v) / V_KURS, .5, 1.0);
            const double phi = std::clamp(g * std::atan2(ext.y * m.x - ext.x * m.y, dot(ext, m)), -vor / R_AUTO, vor / R_AUTO);
            const V t1 = drehe(ext, phi), mitte = drehe(ext, phi / 2);
            const double len = dot(d, mitte);
            if (len >= DMIN) {
                if (n + M + 1 > N) kuerzen();
                if (n + M + 1 > N) { neuansatz(p, m, 0); return; }
                // Beginnt der neue Bogen im Fenster der Kamera, aendert er Mittel und Sehne: Lage und Blick bleiben
                // trotzdem stetig, der Unterschied wird wie in L-5 abgebaut.
                const bool naht = front < s + w;
                const V c = xy; const float blick = aus.kurs;
                if (front > cum[n - 1] + 1e-6) { pts[n] = b; cum[n] = front; ++n; }
                // Seitlicher Rest: Der Standort liegt neben dem Weg. Zur Haelfte gemerkt (Rauschen mittelt sich).
                versatz.x += .5 * (d.x - mitte.x * len); versatz.y += .5 * (d.y - mitte.y * len);
                const V ziel{b.x + mitte.x * len, b.y + mitte.y * len};
                for (int j = 1; j <= M; ++j) {
                    V q = ziel;
                    if (j < M) {
                        const double t = double(j) / M, t2 = t * t, t3 = t2 * t;
                        const double h00 = 2 * t3 - 3 * t2 + 1, h10 = t3 - 2 * t2 + t, h01 = -2 * t3 + 3 * t2, h11 = t3 - t2;
                        q = {h00 * b.x + h10 * ext.x * len + h01 * ziel.x + h11 * t1.x * len,
                             h00 * b.y + h10 * ext.y * len + h01 * ziel.y + h11 * t1.y * len};
                    }
                    cum[n] = cum[n - 1] + dist(q, pts[n - 1]); pts[n] = q; ++n;
                }
                ext = t1;
                if (naht) {
                    const double rest = drehRest();
                    setzen();
                    abstand.x += c.x - xy.x; abstand.y += c.y - xy.y;
                    drehAb = rest + std::remainder(double(blick) - double(aus.kurs), 360.0); drehT = 0;
                    setzen();
                }
                mess = cum[n - 1];
            }
        }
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
        if (faehrt) odo += double(v) * dt;                   // gefahrener Weg aus dem Fahrzeugtempo
        if (!rn || now - ringT[(rk + R - 1) % R] >= 30) { ringT[rk] = now; ringO[rk] = odo; rk = (rk + 1) % R; rn = std::min(rn + 1, R); }
        // L-2: Die Kamera zeigt den Ort, an dem das Auto vor l0 Sekunden war; sie faehrt also dessen Tempo von damals.
        const int64_t l0 = int64_t(1.3 * double(intervall));
        const double alt = damals(now - l0);
        const double schub = vorNow > 0 ? std::clamp(alt - damals(vorNow - l0), 0.0, 60.0 * dt) : 0;   // Fahrweg von damals in diesem Bild
        vorNow = now;
        // L-4: Halt mit Signal; ein widerlegtes Signal zaehlt erst wieder, wenn es einmal aus war.
        if (!rueckwaerts) widerlegt = false;
        const bool signal = rueckwaerts && !widerlegt;
        if (signal && !rueck) { rueck = true; rGut = false; gegenDa = false; }
        else if (!signal && rueck) halt_ende();
        if (rueck) return aus;
        if (!faehrt) {                                       // L-6: nur den Fahrweg von damals zu Ende fahren
            // Nicht, solange der Blick nach einem Neuansatz noch ueber 90 Grad neben dem Weg liegt: Das waere rueckwaerts.
            if (schub > 0 && std::fabs(drehRest()) <= 90) { const double weiter = std::min(schub, std::max(0.0, anker + (odo - ankerOdo) - s)); s += weiter; nachziehen(weiter); setzen(); }
            return aus;
        }
        const double rand = std::min(w + RAND, .5 * double(v));          // Fenster bleibt auf echtem Weg
        const double e = anker - ankerOdo + alt - rand - s;
        double schritt = std::clamp(schub + G * e * dt * 1000.0 / double(l0), LO * v * dt, std::max(HI * v * dt, schub));
        // Nie weiter als 5 m vor das Auto; steht die Kamera schon weiter vorn (L-5), faehrt sie mit halbem Tempo.
        schritt = std::min(schritt, std::max(LO * v * dt, anker + (odo - ankerOdo) + 5.0 - s));
        if (drehT < 1) {                                     // L-5: weiche Drehung in die neue Richtung
            if (std::fabs(drehRest()) > 90) schritt = 0;     // erst drehen, dann fahren: nie rueckwaerts zur Blickrichtung
            drehT = std::min(1.0, drehT + dt / BLENDE);
        }
        s += schritt;
        nachziehen(schritt);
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
    V versatz, ausV;                 // Standort minus Weg (seitlich, geschaetzt); davon schon in der Ausgabe
    V abstand;                       // Kamera minus Weg nach einem Neuansatz (L-5); wird im Fahren abgebaut
    V ref; bool refDa = false;       // letzte Fahrprobe dieser Fahrt (fuer die Sehne)
    V rRicht; bool rGut = false;     // Bewegungsrichtung der Rueckwaertsfahrt
    V rOrt;                          // Ort ihrer letzten Probe
    V gegenRicht; bool gegenDa = false;   // Kurs der letzten Fahrprobe in Gegenrichtung, noch unbestaetigt
    double lat0 = 0, lon0 = 0, kx = 1;
    double s = 0, w = W_MIN, anker = 0;
    double odo = 0, ankerOdo = 0, refOdo = 0, rOrtOdo = 0;   // gefahrener Weg aus dem Fahrzeugtempo; Stand bei der letzten Probe; bei ref; bei rOrt
    double drehAb = 0, drehT = 1;                  // Blickversatz in Grad beim Neuansatz und Fortschritt seiner Blende
    int64_t vorNow = 0;
    int64_t ringT[R] = {}; double ringO[R] = {}; int rk = 0, rn = 0;
    int64_t anyAt = 0, lastNow = 0, intervall = 1000;
    bool rueck = false, widerlegt = false;         // Halt mit Rueckwaertssignal; Signal als haengend widerlegt
    bool bestaetigt = false;                       // Richtung aus Fahrt bekannt
    Lage aus;

    static V sub(V a, V b) { return {a.x - b.x, a.y - b.y}; }
    static double dot(V a, V b) { return a.x * b.x + a.y * b.y; }
    static double dist(V a, V b) { return std::hypot(a.x - b.x, a.y - b.y); }
    static V richtung(V d, V sonst) { const double l = std::hypot(d.x, d.y); return l > 1e-6 ? V{d.x / l, d.y / l} : sonst; }
    static V aus_kurs(float grad) { const double r = double(grad) * PI / 180.0; return {std::sin(r), std::cos(r)}; }
    static V drehe(V a, double rad) { const double c = std::cos(rad), q = std::sin(rad); return {a.x * c + a.y * q, -a.x * q + a.y * c}; }   // im Uhrzeigersinn
    static float grad(V r) { double g = std::atan2(r.x, r.y) * 180.0 / PI; if (g < 0) g += 360; return float(g); }
    V lokal(double lat, double lon) const { return {(lon - lon0) * kx, (lat - lat0) * M_GRAD}; }
    double drehRest() const { const double t = drehT; return drehAb * (1.0 - t * t * (3.0 - 2.0 * t)); }

    void neu(double lat, double lon, float kurs, bool kursGut, int64_t at, float v) {
        const int sp = spruenge, ve = verworfen, na = neuansaetze, we = wenden; const int64_t iv = intervall, ln = lastNow;
        *this = Folger();
        spruenge = sp; verworfen = ve; neuansaetze = na; wenden = we; intervall = iv; lastNow = ln;
        lat0 = lat; lon0 = lon; kx = M_GRAD * std::cos(lat * PI / 180.0);
        n = 1;
        ext = aus_kurs(kurs);
        bestaetigt = kursGut && v > 0;
        anyAt = at;
        setzen();
    }
    // L-5: Der Weg beginnt an dieser Fahrprobe neu, in ihrer Richtung. Die Kamera bleibt, wo sie ist, und blickt, wohin
    // sie blickt; Abstand und Blickversatz werden danach abgebaut.
    // seit: Weg, den das Auto seit dieser Probe in Richtung m gefahren ist.
    void neuansatz(V p, V m, double seit) {
        const V c = xy; const float blick = aus.kurs;
        const double zurueck = std::max(30.0, dist(p, c) + 20.0);
        pts[0] = {p.x - m.x * zurueck, p.y - m.y * zurueck}; pts[1] = p; cum[0] = 0; cum[1] = zurueck; n = 2;
        ext = m; versatz = {}; ausV = {};
        s = std::max(W_MAX + 1.0, zurueck + dot(sub(c, p), m));
        anker = zurueck + seit; ankerOdo = odo;              // dort ist das Auto jetzt
        abstand = sub(c, weg(s));
        drehAb = std::remainder(double(blick) - double(grad(m)), 360.0); drehT = 0;
        bestaetigt = true;
        ++neuansaetze;
        setzen();
    }
    // Ende eines Halts (L-4): Das Signal ist aus, das Auto steht mit dem Bug gegen die gesehene Rueckwaertsbewegung.
    // Mit dieser Annahme setzt der Weg an der letzten Probe des Halts neu an; die Richtung bleibt offen, bis die
    // naechste Fahrprobe sie liefert (L-5). War keine Bewegung zu sehen, gilt das Auto als an der Kamera.
    void halt_ende() {
        rueck = false;
        if (rGut) neuansatz(rOrt, V{-rRicht.x, -rRicht.y}, rOrtOdo - odo);
        else { anker = s; ankerOdo = odo; }
        bestaetigt = false; refDa = false; rGut = false;
    }
    // Seitliches Nachziehen, immer nur mit einem Bruchteil des Fahrwegs: dem gemerkten Versatz des Standorts langsam
    // hinterher (L-1), den Abstand aus einem Neuansatz zuegig abbauen (L-5).
    void nachziehen(double schritt) {
        if (schritt <= 0 || std::fabs(drehRest()) > 60) return;   // waehrend einer grossen Drehung nicht: sonst ginge es zur Blickrichtung rueckwaerts
        const V del = sub(versatz, ausV); double l = std::hypot(del.x, del.y);
        if (l > 1e-9) {
            const double weit = std::min(l, (l > 15 ? .25 : l > 4 ? .10 : .04) * schritt);
            ausV.x += del.x * weit / l; ausV.y += del.y * weit / l;
        }
        l = std::hypot(abstand.x, abstand.y);
        if (l > 1e-9) {
            const double bleibt = 1.0 - std::min(l, std::clamp(l / 8.0, .05, .30) * schritt) / l;
            abstand.x *= bleibt; abstand.y *= bleibt;
        }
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
    // L-3: exaktes Mittel des stueckweise geraden Wegs ueber [s-w, s+w], Blick entlang der Sehne; dazu Versatz und Blende.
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
        xy = {sum.x / (b - a) + ausV.x + abstand.x, sum.y / (b - a) + ausV.y + abstand.y};
        const V c = sub(weg(b), weg(a));
        aus.gueltig = true;
        aus.lat = lat0 + xy.y / M_GRAD; aus.lon = lon0 + xy.x / kx;
        if (std::hypot(c.x, c.y) > .2) {
            double k = std::fmod(double(grad(c)) + drehRest(), 360.0);
            if (k < 0) k += 360;
            aus.kurs = float(k);
        }
    }
    // Alte Wegpunkte hinter dem Fenster abgeben.
    void kuerzen() {
        int weg0 = 0;
        while (n - weg0 > 2 && cum[weg0 + 1] < s - w - 1.0) ++weg0;
        if (!weg0) return;
        for (int i = weg0; i < n; ++i) { pts[i - weg0] = pts[i]; cum[i - weg0] = cum[i]; }
        n -= weg0;
    }
};

}  // namespace welt3d_lage
