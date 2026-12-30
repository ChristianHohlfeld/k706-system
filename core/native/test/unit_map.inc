// v2.19 Streckenkarte: Abnahmetests B–G (Astra-Vorgabe Abschnitt 12) auf reiner Geometrie.
// Nur fiktives Bezugssystem (Ursprung 1°/1° auf offener See) und relative Meterwerte – keine echten Positionen.
#include "../src/tripgeo.h"

namespace maptest {
static LocalPlane plane() { LocalPlane p; p.set(1.0, 1.0); return p; }
// Messung aus relativen Metern (E, N) zur Zeit ms
static GeoIn at(const LocalPlane& p, int32_t ms, double e, double n, float kmh = 50, uint8_t fl = 0) {
    GeoIn g; p.toGeo(e, n, g.lat, g.lon); g.ms = ms; g.kmh = kmh; g.course = -1; g.acc = -1; g.flags = fl; return g;
}
static GeoIn gap(int32_t ms) { GeoIn g; g.ms = ms; g.lat = NAN; g.lon = NAN; g.kmh = -1; g.course = -1; g.acc = -1; g.flags = GI_BREAK; return g; }
static double side(double x0, double y0, double x1, double y1) { return std::hypot(x1 - x0, y1 - y0); }
}  // namespace maptest

static void mapTests() {
    using namespace maptest;
    LocalPlane P = plane();
    // ---------------------------------------------------------------- B. gleicher Massstab
    {
        // Rundweg Projektion: 100 m Strecke ueber die Ebene hin und zurueck
        float e, n; double la, lo;
        P.toGeo(100, -40, la, lo); P.toLocal(la, lo, e, n);
        check(std::fabs(e - 100) < 0.01f && std::fabs(n + 40) < 0.01f, "Ebene: toGeo/toLocal hin und zurueck");
        check(std::fabs(geoDist(1.0, 1.0, la, lo) - std::hypot(100.0, 40.0)) < 0.05, "Ebene: Grosskreis = lokale Meter (Nahbereich)");
        const double sq[4][2] = {{0, 0}, {100, 0}, {100, 100}, {0, 100}};
        for (double th : {0.0, 45.0, 90.0, 359.0}) {
            double x[4], y[4];
            for (int i = 0; i < 4; i++) geoScreen(sq[i][0] - 50, sq[i][1] - 50, th, 1.25, 320, 200, x[i], y[i]);
            bool ok = true;
            for (int i = 0; i < 4; i++) ok = ok && std::fabs(side(x[i], y[i], x[(i + 1) % 4], y[(i + 1) % 4]) - 80) <= 1;
            check(ok, "Quadrat 100 m bei 1,25 m/px = 80 px Kante, Drehung " + std::to_string((int)th) + "°");
        }
        double x, y;
        geoScreen(100, 0, 90, 1, 0, 0, x, y);
        check(std::fabs(x) < 1e-9 && std::fabs(y + 100) < 1e-9, "Ostwaerts bei θ = 90°: Auto zeigt nach oben");
        geoScreen(0, 100, 90, 1, 0, 0, x, y);
        check(std::fabs(x + 100) < 1e-9 && std::fabs(y) < 1e-9, "θ = 90°: Norden liegt links");
        // ueber eine Kachelgrenze (0,02°) hinweg: gleiche Kantenlaenge wie in der Kachel
        LocalPlane q; q.set(1.03, 1.03);
        float e0, n0, e1, n1, e2, n2;
        q.toLocal(1.0195, 1.0195, e0, n0); q.toLocal(1.0195, 1.0205, e1, n1); q.toLocal(1.0205, 1.0205, e2, n2);
        double d01 = geoDist(1.0195, 1.0195, 1.0195, 1.0205), d12 = geoDist(1.0195, 1.0205, 1.0205, 1.0205);
        check(std::fabs(std::hypot(e1 - e0, n1 - n0) - d01) / 1.25 < 1 && std::fabs(std::hypot(e2 - e1, n2 - n1) - d12) / 1.25 < 1,
              "Kachelnaht: Massstab weicht hoechstens 1 px ab");
        check(std::fabs(LocalPlane::dlon(-179.99, 179.99) - 0.02) < 1e-9, "Datumswechsel: kuerzester Weg");
    }
    // ---------------------------------------------------------------- C. Teilstrecke 620 m ueber 62 s
    {
        std::vector<GeoIn> in;
        for (int i = 0; i <= 62; i++) in.push_back(at(P, 600000 + i * 1000, i * 10.0, 0, 37));
        GeoTrack t = geoBuild(in, P);
        check(std::fabs(t.gpsLenM - 620) < 1, "Teilstrecke: GPS-Laenge 620 m (" + std::to_string(t.gpsLenM) + ")");
        GeoInfo g = geoClassify(t, 1500000, 32.3, false, false, false);
        check(g.kind == GK_PARTIAL && g.label == "GPS-Teilspur \xC2\xB7 620 m", "Teilstrecke: \"" + g.label + "\"");
        check(g.discrepancy, "Teilstrecke: Diskrepanz zur Gesamtstrecke erkannt");
        GeoView v = geoArchiveView(t, g, 552, 464 - 48, {});
        check(v.ok && v.s >= 2.6 - 1e-9 && 620 / v.s <= 239, "Maxim klein: 620 m hoechstens 239 px bei 2,6 m/px (" + std::to_string(620 / v.s) + ")");
        GeoView big = geoArchiveView(t, g, 840, 464 - 50, {});
        check(big.ok && 620 / big.s <= 0.48 * 840 + 0.5, "Grossansicht streckt die Teilspur nicht auf Fensterbreite");
        // Verdraengung: Kosten- und Kompassflaeche bleiben frei
        std::vector<GeoRect> occ = {{0, 0, 552, 90}};
        GeoView w = geoArchiveView(t, g, 552, 416, occ);
        double y = 416 / 2.0 - (0 - w.cN) / w.s;
        check(w.ok && y > 90 + 12, "Verdraengung: Spur unterhalb belegter Flaeche");
    }
    // ---------------------------------------------------------------- D. kurz und leer
    {
        GeoTrack t0 = geoBuild({}, P);
        GeoInfo g0 = geoClassify(t0, 60000, 0, false, false, false);
        check(g0.kind == GK_NONE && t0.pts.empty() && geoArchiveView(t0, g0, 640, 344, {}).ok == false, "Leere Fahrt: kein Bild, keine Division");
        std::vector<GeoIn> one = {at(P, 1000, 0, 0)};
        GeoTrack t1 = geoBuild(one, P);
        GeoInfo g1 = geoClassify(t1, 2000, 0, false, false, false);
        GeoView v1 = geoArchiveView(t1, g1, 640, 344, {});
        check(g1.kind == GK_SINGLE && g1.label == "1 GPS-Punkt" && std::fabs(v1.s - 1.6) < 1e-9, "Ein Fix: Punkt bei 1,6 m/px");
        std::vector<GeoIn> same;
        for (int i = 0; i < 20; i++) same.push_back(at(P, 1000 + i * 1000, 0.3 * (i % 2), 0, 0));
        GeoTrack ts = geoBuild(same, P);
        GeoInfo gs = geoClassify(ts, 21500, 0, false, false, false);
        check(gs.kind == GK_SINGLE && gs.label == "Position erfasst" && !gs.partial, "Deckungsgleiche Punkte: \"Position erfasst\"");
        std::vector<GeoIn> ends = {at(P, 0, 0, 0), at(P, 900000, 9000, 4000)};
        GeoTrack te = geoBuild(ends, P);
        GeoInfo ge = geoClassify(te, 900000, 12, false, false, true);
        check(ge.kind == GK_ENDPOINTS && ge.label == "Nur Endpunkte" && te.segments() == 2 && te.gpsLenM == 0, "Nur Endpunkte: keine Verbindungsgerade");
        std::vector<GeoIn> s80;
        for (int i = 0; i <= 16; i++) s80.push_back(at(P, 1000 + i * 1000, i * 5.0, 0, 18));
        GeoTrack t8 = geoBuild(s80, P);
        GeoInfo g8 = geoClassify(t8, 18000, 0.08, false, false, false);
        GeoView v8 = geoArchiveView(t8, g8, 640, 344, {});
        check(g8.kind == GK_SHORT && !g8.partial && g8.label == "Kurze GPS-Spur \xC2\xB7 80 m", "Kurze vollstaendige Spur: \"" + g8.label + "\", keine erfundene Luecke");
        check(80 / v8.s <= 50 + 1e-6, "80 m gerade Spur hoechstens 50 px");
        std::vector<GeoIn> loop;
        for (int i = 0; i <= 120; i++) { double a = i * 2 * M_PI / 120; loop.push_back(at(P, 1000 + i * 1000, 150 * std::sin(a), 150 - 150 * std::cos(a), 34)); }
        GeoTrack tl = geoBuild(loop, P);
        GeoInfo gl = geoClassify(tl, 122000, 0.95, false, false, false);
        check(gl.roundTrip && gl.kind == GK_REGULAR && tl.segments() == 1, "Rundfahrt erkannt, ein Abschnitt");
        GeoView vl = geoArchiveView(tl, gl, 640, 344, {});
        check(vl.ok && std::isfinite(vl.cE) && std::isfinite(vl.s) && vl.s >= 1.25, "Rundfahrt: gueltiger Ausschnitt");
        check(geoLen(80) == "80 m" && geoLen(620) == "620 m" && geoLen(8420) == "8,4 km" && geoLen(32300) == "32,3 km" && geoLen(123456) == "123 km",
              "Laengentexte mit Dezimalkomma");
        GeoBar b = geoScaleBar(1.25, 105);
        check(b.meters == 100 && std::fabs(b.px - 80) < 1e-3 && b.text == "100 m", "Massstab 1,25 m/px: 100 m = 80 px");
        GeoBar b2 = geoScaleBar(4.5, 105);
        check(b2.meters == 200 && b2.px <= 105, "Massstab 4,5 m/px: 200 m");
        GeoBar b3 = geoScaleBar(30, 105);
        check(b3.meters == 2000 && b3.text == "2 km", "Massstab 30 m/px: 2 km");
        check(geoThumbScale(80, 0, 120, 80, false) >= 6 && geoThumbScale(620, 10, 120, 80, true) >= 620 / (0.48 * 120) - 1e-9, "Miniatur: 6 m/px bzw. 48 % bei Teilspur");
    }
    // ---------------------------------------------------------------- E. Grenzen der Zeitlogik
    {
        auto segs = [&](std::vector<GeoIn> v) { return geoBuild(v, P).segments(); };
        check(segs({at(P, 0, 0, 0), at(P, 2999, 20, 0)}) == 1, "2999 ms: verbunden");
        check(segs({at(P, 0, 0, 0), at(P, 3000, 20, 0)}) == 1, "3000 ms: verbunden");
        check(segs({at(P, 0, 0, 0), at(P, 3001, 20, 0)}) == 2, "3001 ms: getrennt");
        check(segs({at(P, 0, 0, 0), gap(500), at(P, 1000, 10, 0)}) == 2, "Ungueltiger Zwischensatz trennt unter 3 s");
        check(segs({at(P, 2000, 0, 0), at(P, 1000, 10, 0)}) == 2, "Zeitruecksprung trennt");
        check(segs({at(P, 0, 0, 0), at(P, 1000, 10, 0, 40, GI_RESUME)}) == 2, "Fortsetzung trennt");
        GeoTrack dup = geoBuild({at(P, 0, 0, 0), at(P, 1000, 10, 0), at(P, 1000, 10, 0), at(P, 2000, 20, 0)}, P);
        check(dup.pts.size() == 3 && dup.dupes == 1 && std::fabs(dup.gpsLenM - 20) < 0.1, "Gleicher Fixzeitstempel zaehlt einmal");
        // Sprung 1000 m in 1 s und zurueck
        std::vector<GeoIn> j;
        for (int i = 0; i < 10; i++) j.push_back(at(P, i * 1000, i * 12.0, 0));
        j.push_back(at(P, 10000, 120, 1000));
        for (int i = 11; i < 20; i++) j.push_back(at(P, i * 1000, i * 12.0, 0));
        GeoTrack tj = geoBuild(j, P);
        check(tj.suppressed == 1 && tj.maxN < 1 && tj.segments() == 2, "Ausreisser 1000 m: nicht in der Huelle, Spur getrennt");
        check(tj.gpsLenM < 19 * 12 + 1, "Ausreisser: keine Streckenverlaengerung");
        // 20 s Ausfall: neuer Abschnitt ohne Gerade
        std::vector<GeoIn> o;
        for (int i = 0; i < 10; i++) o.push_back(at(P, i * 1000, i * 14.0, 0));
        for (int i = 30; i < 40; i++) o.push_back(at(P, i * 1000, i * 14.0, 0));
        GeoTrack to = geoBuild(o, P);
        GeoInfo go = geoClassify(to, 39500, 0.55, false, false, false);
        check(to.segments() == 2 && std::fabs(to.gpsLenM - 18 * 14) < 0.5 && go.partial && go.gaps == 1, "20 s Ausfall: zwei Abschnitte, keine Gerade");
        check(go.label == "1 GPS-L\xC3\xBC" "cke \xC2\xB7 250 m erfasst", "Luecke in der Kurzinfo: \"" + go.label + "\"");
        GeoInfo gm = geoClassify(geoBuild({at(P, 9000, 0, 0), at(P, 10000, 14, 0), at(P, 11000, 28, 0)}, P), 12000, -1, false, false, false);
        check(gm.missingStart && gm.partial && gm.gaps == 0, "Fehlender Beginn > 3 s: Teilspur, keine Luecke gezaehlt");
        GeoInfo gv = geoClassify(geoBuild({at(P, 1000, 0, 0), at(P, 2000, 14, 0)}, P), 60000, -1, true, false, false);
        check(!gv.missingEnd, "Live: nur verstrichene Zeit bewerten");
    }
    // ---------------------------------------------------------------- F. Tempo
    {
        check(geoSpeedBucket(29.99f) == 0 && geoSpeedBucket(30) == 1 && geoSpeedBucket(30.01f) == 1, "Tempo 30: Grenze");
        check(geoSpeedBucket(59.99f) == 1 && geoSpeedBucket(60) == 2 && geoSpeedBucket(60.5f) == 2, "Tempo 60: Grenze");
        check(geoSpeedBucket(99.99f) == 2 && geoSpeedBucket(100) == 3 && geoSpeedBucket(180) == 3, "Tempo 100: Grenze");
        check(geoSpeedBucket(NAN) == 4 && geoSpeedBucket(-1) == 4 && geoSpeedBucket(0) == 0, "Ohne Wert: grau");
        check(geoSpeedColor(0, true) == 0xFF52DBFF && geoSpeedColor(3, true) == 0xFFFF7166 && geoSpeedColor(4, true) == 0xFFB6BDCB, "Legende dunkel");   // 2.21: Astra-Werte
        check(geoSpeedColor(1, false) == 0xFF057537 && geoSpeedColor(2, false) == 0xFFA05A00 && geoSpeedColor(4, false) == 0xFF606573, "Legende hell");    // 2.21: Astra-Werte
        std::vector<GeoPt> p;
        for (int i = 0; i < 100; i++) { GeoPt q; q.e = i * 10.f; q.n = 0; q.kmh = i < 50 ? 25.f : 45.f; q.course = 90; q.ms = i * 1000; p.push_back(q); }
        std::vector<int> out;
        geoSimplify(p, 0, (int)p.size(), 0.6f, out);
        bool kept = false;
        for (int i : out) if (i == 49 || i == 50) kept = true;
        check(out.size() <= 4 && kept && out.front() == 0 && out.back() == 99, "Vereinfachung: Gerade ausgeduennt, Farbwechsel bleibt Stuetzpunkt");
    }
    // ---------------------------------------------------------------- G. Bewegung (v2.19-Nachtrag: Karte immer Norden oben, nur der Pfeil dreht)
    {
        int notNorth = 0, offCenter = 0;              // Invariante ueber ALLE Bewegungsfaelle: Karte dreht sich nie, Fahrzeug mittig
        auto run = [&notNorth, &offCenter](LiveCam& c, int64_t& t, float e, float n, float kmh, float course, int ms = 1000) {
            c.fix({t, e, n, kmh, course, 10, 5});
            for (int k = 0; k < ms; k += 50) { t += 50; c.step(t); if (c.theta != 0) notNorth++; if (c.anchorY != 0.5f) offCenter++; }
        };
        auto adiff = [](float a, float b) { return std::fabs(std::fmod(a - b + 540.f, 360.f) - 180.f); };
        {   // Stillstand mit Kursrauschen: Karte und Pfeil stehen
            LiveCam c; int64_t t = 1000;
            for (int i = 0; i < 6; i++) run(c, t, 0, 0, 30, 90);           // Kurs Ost
            float m0 = c.markerDeg;
            for (int i = 0; i < 20; i++) run(c, t, (float)(i % 3) * 1.5f, (float)(i % 2), 2, (float)((i * 97) % 360));
            check(adiff(c.markerDeg, m0) < 0.01f && std::fabs(c.camE) < 5 && std::fabs(c.camN) < 5, "Stillstand mit Kursrauschen: kein Taumeln");
            check(c.theta == 0 && m0 > 85 && m0 < 95, "Kurs Ost: Karte bleibt Norden oben, Pfeil zeigt nach rechts (" + std::to_string(m0) + ")");
        }
        {   // Nordübergang 359° -> 1°: Pfeil dreht hoechstens 2° auf kurzem Weg (Totband), Karte steht
            LiveCam c; int64_t t = 1000; float e = 0;
            for (int i = 0; i < 8; i++) { run(c, t, 0, e, 50, 359); e += 14; }
            float before = c.markerDeg, maxStep = 0, prev = c.markerDeg;
            c.fix({t, 0, e, 50, 1, 10, 5});
            for (int k = 0; k < 3000; k += 50) { t += 50; c.step(t); maxStep = std::max(maxStep, adiff(c.markerDeg, prev)); prev = c.markerDeg; }
            float moved = adiff(c.markerDeg, before);
            check(moved <= 2.01f && maxStep < 1 && c.theta == 0, "359° → 1°: Pfeil hoechstens 2° auf kurzem Weg, Karte steht (" + std::to_string(moved) + ")");
        }
        {   // 90°-Kurve: Pfeil folgt zuegig (<= 180°/s, Ziel in 1,5 s), Karte dreht nicht mit
            LiveCam c; int64_t t = 1000; float e = 0;
            for (int i = 0; i < 6; i++) { run(c, t, e, 0, 50, 90); e += 14; }
            float prev = c.markerDeg, maxRate = 0;
            c.fix({t, e, 0, 50, 180, 10, 5});
            for (int k = 0; k < 1500; k += 50) { t += 50; c.step(t); maxRate = std::max(maxRate, adiff(c.markerDeg, prev) / 0.05f); prev = c.markerDeg; }
            check(maxRate <= 180.01f && adiff(c.markerDeg, 180) < 3.1f, "90°-Kurve: Pfeil hoechstens 180°/s (" + std::to_string(maxRate) + "), nach 1,5 s am Ziel");
            check(c.theta == 0, "90°-Kurve: Karte bleibt Norden oben");
        }
        {   // Rueckwaertsfahrt langsam: Pfeil ruhig
            LiveCam c; int64_t t = 1000; float e = 0;
            for (int i = 0; i < 6; i++) { run(c, t, e, 0, 30, 90); e += 8; }
            float m = c.markerDeg;
            for (int i = 0; i < 5; i++) { e -= 1.2f; run(c, t, e, 0, 4, 270); }
            check(adiff(c.markerDeg, m) < 0.01f, "Rueckwaertsfahrt unter 6 km/h: Pfeilwinkel gehalten");
        }
        {   // Rundkurs in alle vier Richtungen: Karte zu keinem Zeitpunkt gedreht
            LiveCam c; int64_t t = 1000; float e = 0, n = 0;
            const float dirs[4] = {0, 90, 180, 270};
            for (int q = 0; q < 4; q++) for (int i = 0; i < 6; i++) {
                float a = dirs[q] * (float)M_PI / 180; e += 14 * std::sin(a); n += 14 * std::cos(a);
                run(c, t, e, n, 50, dirs[q]);
                if (i == 5) check(adiff(c.markerDeg, dirs[q]) < 3.1f, "Rundkurs: Pfeil zeigt " + std::to_string((int)dirs[q]) + "°");
            }
        }
        {   // Stop-and-go um 60 km/h: kein Pendeln
            double lv = 1.25;
            lv = LiveCam::levelFor(61, lv); check(lv == 2.0, "Zoomstufe ab 60 km/h: 2,0 m/px");
            lv = LiveCam::levelFor(57, lv); check(lv == 2.0, "Hysterese: 57 km/h bleibt bei 2,0");
            lv = LiveCam::levelFor(54.9, lv); check(lv == 1.25, "Unter 55 km/h zurueck auf 1,25");
            check(LiveCam::levelFor(100, 1.25) == 3.25 && LiveCam::levelFor(140, 1.25) == 4.5 && LiveCam::levelFor(NAN, 2.0) == 2.0, "Zoomstufen 100/140, unbekanntes Tempo haelt");
            LiveCam c; int64_t t = 1000; float e = 0; int changes = 0; double last = -1;
            for (int i = 0; i < 60; i++) {
                float v = (i / 2) % 2 ? 62.f : 58.f;
                run(c, t, e, 0, v, 90); e += v / 3.6f;
                if (last > 0 && std::fabs(c.s - last) > 1e-6 && i > 10) changes++;
                last = c.s;
            }
            check(changes <= 3, "Stop-and-go um 60 km/h: kein wechselndes Rein- und Rauszoomen (" + std::to_string(changes) + ")");
            check(c.anchorY == 0.5f, "Fahrzeug mittig in Fahrt (Nordkarte)");
        }
        {   // langer gleichmaessiger Abschnitt: Zoom erst nach 4 s, Kamera folgt bis zum juengsten Fix
            LiveCam c; int64_t t = 1000; float e = 0;
            run(c, t, e, 0, 30, 90); e += 8;
            for (int i = 0; i < 3; i++) { run(c, t, e, 0, 110, 90); e += 30; }
            check(c.s < 3.25, "Neue Zoomstufe nicht vor 4 s");
            for (int i = 0; i < 8; i++) { run(c, t, e, 0, 110, 90); e += 30; }
            check(std::fabs(c.s - 3.25) < 1e-6, "Nach 4 s + 1,2 s: 3,25 m/px");
            check(std::fabs(c.camE - (e - 30)) < 0.01, "Keine Bewegung ueber den juengsten Fix hinaus");
            // 20 s Ausfall: Kamera steht
            double ce = c.camE, s = c.s; float m = c.markerDeg;
            c.lost();
            for (int k = 0; k < 20000; k += 50) { t += 50; c.step(t); }
            check(c.camE == ce && c.s == s && c.markerDeg == m && c.theta == 0 && !c.arrow, "20 s Ausfall: Position, Winkel und Zoom gehalten");
        }
        {   // Bewegung reduzieren: Norden oben, Pfeil ohne Animation
            LiveCam c; c.calm = true; int64_t t = 1000; float e = 0;
            for (int i = 0; i < 6; i++) { run(c, t, e, 0, 50, 90); e += 14; }
            c.fix({t, e, 0, 50, 180, 10, 5}); t += 50; c.step(t);
            check(c.theta == 0 && !c.moving && c.markerDeg == 180, "Bewegung reduzieren: Norden oben, Pfeil springt ohne Animation");
        }
        {   // settle (Oeffnen/Wiederempfang): Pfeil direkt, Karte Nord
            LiveCam c; int64_t t = 1000; float e = 0;
            for (int i = 0; i < 4; i++) { run(c, t, e, 0, 50, 90); e += 14; }
            c.fix({t, e, 0, 50, 200, 10, 5}); c.settle(t);
            check(c.markerDeg == 200 && c.theta == 0 && c.anchorY == 0.5f, "Neu aufsetzen: Pfeil direkt auf Kurs, Karte Nord, Fahrzeug mittig");
        }
        check(notNorth == 0, "Invariante: Karte in keinem Bewegungsfall gedreht (" + std::to_string(notNorth) + " Bilder)");
        check(offCenter == 0, "Invariante: Fahrzeug in keinem Bewegungsfall aus der Mitte (" + std::to_string(offCenter) + " Bilder)");
        {   // Notstufe nur aus dem Thermalstatus; Zeichenzeit allein nimmt nie Optik weg
            MapLoad L;
            check(L.eff() == 0, "Normal: volle Karte");
            L.thermal = -1; check(L.eff() == 0, "Thermik unbekannt: volle Karte");
            L.thermal = 2; check(L.eff() == 0, "Thermik maessig: volle Karte");
            L.thermal = 3; check(L.eff() == 1, "Thermik ernst: ohne feine Strassen");
            L.thermal = 4; check(L.eff() == 2, "Thermik kritisch: nur GPS-Spur");
            L.thermal = 6; check(L.eff() == 2, "Thermik Abschaltung: nur GPS-Spur");
        }
        {   // Gegend: zwei uebereinstimmende Auswertungen, Hysterese
            LiveCam c;
            c.densityEval(20, true, 1000, 0, 0); check(c.density == 1, "Gegend: eine Auswertung reicht nicht");
            c.densityEval(20, true, 7000, 0, 0); check(c.density == 0.85, "Gegend: dicht -> 0,85");
            c.densityEval(13, true, 13000, 0, 0); c.densityEval(13, true, 19000, 0, 0); check(c.density == 0.85, "Gegend: 15 % Hysterese");
            c.densityEval(1, false, 25000, 0, 0); c.densityEval(1, false, 31000, 0, 0); check(c.density == 0.85, "Gegend: Leseluecke loest keinen Zoom aus");
        }
    }
}

// ---------------------------------------------------------------- H. Kartendienst (synthetische Kacheln, fiktiver Bezug)
#include "../src/osmmap.h"
namespace maptest {
struct TileW {
    std::vector<uint8_t> b;
    int count = 0;
    void i32(int32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)((uint32_t)v >> s)); }
    // Weg aus relativen Metern (E, N) in der Ebene P
    void way(const LocalPlane& P, int32_t id, std::vector<std::pair<double, double>> pts, uint8_t flags = 0) {
        i32(id); b.push_back(50); b.push_back(50); b.push_back(flags);
        b.push_back((uint8_t)(pts.size() >> 8)); b.push_back((uint8_t)pts.size());
        for (auto& q : pts) { double la, lo; P.toGeo(q.first, q.second, la, lo); i32((int32_t)std::lround(la * 1e6)); i32((int32_t)std::lround(lo * 1e6)); }
        count++;
    }
    std::vector<uint8_t> bytes() const {
        std::vector<uint8_t> o;
        for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)(MAP_MAGIC >> s));
        for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)((uint32_t)count >> s));
        o.insert(o.end(), b.begin(), b.end());
        return o;
    }
    void save(const std::string& dir, int iy, int ix) const {
        auto v = bytes();
        std::string p = dir + "/tiles/" + std::to_string(iy) + "_" + std::to_string(ix) + ".bin";
        FILE* f = fopen(p.c_str(), "wb"); if (f) { fwrite(v.data(), 1, v.size(), f); fclose(f); }
    }
};
}  // namespace maptest

static void mapServiceTests(const std::string& tmp) {
    using namespace maptest;
    LocalPlane P = plane();
    // Dekoder: Grenzen und Restbytes
    {
        TileW w; w.way(P, 7, {{0, 0}, {100, 0}});
        auto v = w.bytes();
        MapTile t;
        check(mapDecode(v.data(), v.size(), t) && t.ways() == 1 && t.ll.size() == 4, "Dekoder: gueltige Kachel");
        auto bad = v; bad.push_back(0);
        check(!mapDecode(bad.data(), bad.size(), t) && t.state == 2, "Dekoder: Restbytes abgewiesen");
        auto big = v; big[7] = 0xFF; big[6] = 0x7F;
        check(!mapDecode(big.data(), big.size(), t), "Dekoder: unmoegliche Anzahl vor Allokation abgewiesen");
        auto one = v; one[8 + 8] = 1;
        check(!mapDecode(one.data(), one.size(), t), "Dekoder: n < 2 abgewiesen");
        auto neg = v; neg[8 + 7] = 0x80;
        check(!mapDecode(neg.data(), neg.size(), t), "Dekoder: negative Punktzahl abgewiesen");
        auto pt = v; pt[8 + 9] = 0x7F;
        check(!mapDecode(pt.data(), pt.size(), t), "Dekoder: ungueltiger Punkt abgewiesen");
        check(!mapDecode(v.data(), 5, t) && !mapDecode(nullptr, 0, t), "Dekoder: zu kurz");
    }
    std::string root = tmp + "/k706-unit-osm";
    std::string cmd = "rm -rf '" + root + "' && mkdir -p '" + root + "/tiles'";
    check(system(cmd.c_str()) == 0, "Testordner");
    double la, lo; P.toGeo(0, 0, la, lo);
    int iy = mapTileIdx(la), ix = mapTileIdx(lo);
    // Kachel A (Ursprung) mit Weg 7, Kachel B rechts daneben mit demselben Weg 7 (Naht) und einem anderen Weg 7
    double tileN0;
    float eA, nA, eB, nB;
    P.toLocal(iy * MAP_TILE_DEG, ix * MAP_TILE_DEG, eA, nA);
    P.toLocal(iy * MAP_TILE_DEG, (ix + 1) * MAP_TILE_DEG, eB, nB);
    tileN0 = nA;
    double seam = eB;                                       // Ostgrenze der Kachel A in m
    TileW A, B;
    std::vector<std::pair<double, double>> cross = {{seam - 300, tileN0 + 600}, {seam + 300, tileN0 + 600}};
    A.way(P, 7, cross); B.way(P, 7, cross);                                     // doppelt ueber die Naht
    B.way(P, 7, {{seam + 100, tileN0 + 900}, {seam + 400, tileN0 + 950}});      // gleiche gekuerzte ID, andere Geometrie
    for (int i = 0; i < 30; i++) A.way(P, 100 + i, {{seam - 650 + i * 20.0, tileN0 + 100}, {seam - 650 + i * 20.0, tileN0 + 120}});
    A.way(P, 200, {{seam - 690, tileN0 + 1000}, {seam - 100, tileN0 + 1000}, {seam - 100, tileN0 + 1250}});
    A.save(root, iy, ix); B.save(root, iy, ix + 1);
    {   FILE* f = fopen((root + "/tiles/" + std::to_string(iy - 1) + "_" + std::to_string(ix) + ".bin").c_str(), "wb");
        if (f) { fputs("kaputt", f); fclose(f); } }                             // beschaedigte Nachbarkachel
    MapService& S = MapService::get();
    S.setIndex(root, 1, "2026-01-01");
    MapReq q; q.plane = P; q.cE = seam; q.cN = tileN0 + 600; q.half = 700; q.visHalf = 600; q.s = 1.25; q.shortSideM = 430;
    auto m = S.build(q);
    check(m->present >= 2 && m->bad >= 1 && !m->tooMany && m->roads(), "Kacheln: vorhandene, beschaedigte und fehlende getrennt gezaehlt");
    check(m->dupes == 1, "Doppelter Weg ueber die Naht erscheint einmal (" + std::to_string(m->dupes) + ")");
    check(m->ways == 33, "Anderer Weg mit gleicher gekuerzter ID bleibt erhalten (" + std::to_string(m->ways) + ")");
    int strong = 0, fine = 0;
    for (uint8_t c : m->cls) { if (c == MC_STRONG) strong++; if (c == MC_FINE) fine++; }
    check(strong > 0 && fine > 0, "Klassen nach Geometrie: lange Linie und feine Linien");
    bool inWorld = true;
    for (size_t i = 0; i < m->xy.size(); i += 2) if (std::fabs(m->xy[i] - q.cE) > q.half + 60 || std::fabs(-m->xy[i + 1] - q.cN) > q.half + 60) inWorld = false;
    check(inWorld, "Geometrie im Ladebereich (Weltmeter, y = −N)");
    {   // Zellenordnung: lueckenlos, Klassenreihenfolge, jedes Dreieck hoechstens eine Zelle neben seiner Zelle
        const int NC = MAP_CELLS * MAP_CELLS;
        bool ok = m->cell.size() == (size_t)MC_N * NC + 1 && m->cell.front() == 0 && m->cell.back() == m->cls.size();
        for (size_t k = 0; ok && k + 1 < m->cell.size(); k++) ok = m->cell[k] <= m->cell[k + 1];
        bool near = true, order = true;
        for (int cl = 0; ok && cl < MC_N; cl++) for (int q = 0; q < NC; q++) {
            int i = q % MAP_CELLS, j = q / MAP_CELLS;
            for (uint32_t v = m->cell[(size_t)cl * NC + q]; v < m->cell[(size_t)cl * NC + q + 1]; v++) {
                double x = m->xy[2 * v], y = m->xy[2 * v + 1];
                if (x < m->gx0 + (i - 1) * m->gcw - 1 || x > m->gx0 + (i + 2) * m->gcw + 1 || y < m->gy0 + (j - 1) * m->gch - 1 || y > m->gy0 + (j + 2) * m->gch + 1) near = false;
                if ((cl == MC_FINE && m->cls[v] != MC_FINE) || (cl == MC_NORMAL && m->cls[v] != MC_NORMAL)) order = false;
            }
        }
        check(ok && near && order, "Zellen: lueckenlos, je Klasse geordnet, Dreiecke nahe ihrer Zelle (Sichtauswahl)");
    }
    // Halbe/leere/korrupte Gruppe
    MapReq e = q; e.cE = seam - 60000; e.cN = tileN0 - 60000;
    auto me = S.build(e);
    check(me->present == 0 && !me->roads() && me->missing > 0, "Leere Gruppe: keine Strassen, keine Daten erfunden");
    // zu grosse Huelle: keine Strassen, nie Teilausschnitt
    MapReq big = q; big.half = 20000; big.visHalf = 20000;
    auto mb = S.build(big);
    check(mb->tooMany && !mb->roads(), "Mehr als 16 sichtbare Kacheln: nur GPS-Spur");
    // Cache: Bytegrenze und Stueckzahl
    check(S.cacheTiles() <= MAP_LRU_TILES && S.cacheBytes() <= MAP_CACHE_BYTES, "LRU hoechstens 24 Kacheln / Bytegrenze");
    int reads = S.fileReads();
    S.build(q);
    check(S.fileReads() == reads, "Warme Karte: keine erneuten Dateizugriffe");
    // Dichte
    MapReq d = q; d.density = true; d.dE = seam - 400; d.dN = tileN0 + 400;
    auto md = S.build(d);
    check(md->density > 0, "Dichte aus dekodierter Laenge: " + std::to_string(md->density) + " km/km²");
    // Indexwechsel: Cache atomar verworfen
    uint64_t g0 = S.indexGen();
    S.setIndex(root, 2, "2026-01-02");
    check(S.indexGen() == g0 + 1 && S.cacheTiles() == 0, "Neuer Datenstand: Cache verworfen");
    // ---------------------------------------------------------------- 2.19 Leistungspruefung K1: Zeichenpfad wartet nie
    {
        std::mutex hm; std::condition_variable hc; bool inB = false, rel = false;
        S.testInBuild = [&] { std::unique_lock<std::mutex> l(hm); inB = true; hc.notify_all(); hc.wait_for(l, std::chrono::seconds(5), [&] { return rel; }); };
        std::thread th([&] { S.build(q); });
        { std::unique_lock<std::mutex> l(hm); hc.wait_for(l, std::chrono::seconds(5), [&] { return inB; }); }
        auto t0 = std::chrono::steady_clock::now();
        bool hi = S.hasIndex(); std::string ds = S.datenstand();
        S.setIndex(root, 3, "2026-01-03");                        // Java-Thread: neuer Datenstand waehrend des Aufbaus
        bool hi2 = S.hasIndex(); std::string ds2 = S.datenstand();
        double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        { std::lock_guard<std::mutex> l(hm); rel = true; hc.notify_all(); }
        th.join();
        S.testInBuild = nullptr;
        check(inB && hi && ds == "2026-01-02" && hi2 && ds2 == "2026-01-03" && waited < 1000,
              "K1: Index-Abfragen und neuer Datenstand waehrend eines Kartenaufbaus ohne Warten (" + std::to_string((int)waited) + " ms)");
        int r0 = S.fileReads();
        auto m3 = S.build(q);
        check(m3->roads() && m3->indexGen == S.indexGen() && S.fileReads() > r0, "K1: naechster Aufbau verwirft den alten Cache und liest neu");
    }
    // ---------------------------------------------------------------- K4: Bytegrenze hart, ueberholte Auftraege brechen ab
    {
        // vier grosse Kacheln (je ~2,6 MB dekodiert, zusammen > 8 MB) rund um eine Kachelecke, Wege weit weg vom Ladebereich
        int by = iy + 5, bx = ix + 5;
        for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) {
            std::vector<uint8_t> v;
            auto i32 = [&](int32_t x) { for (int sh = 24; sh >= 0; sh -= 8) v.push_back((uint8_t)((uint32_t)x >> sh)); };
            i32((int32_t)MAP_MAGIC); i32(10);
            int32_t la = (int32_t)std::lround((by + dy + 0.5) * MAP_TILE_DEG * 1e6), lo = (int32_t)std::lround((bx + dx + 0.5) * MAP_TILE_DEG * 1e6);
            for (int w = 0; w < 10; w++) {
                i32(9000 + w); v.push_back(50); v.push_back(50); v.push_back(0); v.push_back(32000 >> 8); v.push_back(32000 & 255);
                for (int k = 0; k < 32000; k++) { i32(la); i32(lo + k % 7); }
            }
            std::string fp = root + "/tiles/" + std::to_string(by + dy) + "_" + std::to_string(bx + dx) + ".bin";
            FILE* f = fopen(fp.c_str(), "wb"); if (f) { fwrite(v.data(), 1, v.size(), f); fclose(f); }
        }
        float ce, cn; P.toLocal((by + 1) * MAP_TILE_DEG, (bx + 1) * MAP_TILE_DEG, ce, cn);
        MapReq bq = q; bq.cE = ce; bq.cN = cn; bq.half = 500; bq.visHalf = 400;
        auto mbg = S.build(bq);
        check(mbg->present == 4 && mbg->tiles == 4, "K4: alle vier sichtbaren Kacheln im Ergebnis (keine Strasse fehlt)");
        check(S.cacheBytes() <= MAP_CACHE_BYTES, "K4: Kachel-Cache haelt die Bytegrenze auch bei grossen Kacheln (" +
              std::to_string(S.cacheBytes()) + " <= " + std::to_string(MAP_CACHE_BYTES) + ")");
        // ueberholter Auftrag bricht ab, der neueste wird veroeffentlicht
        std::mutex hm; std::condition_variable hc; bool inB = false, rel = false; std::atomic<int> nb{0};
        S.testInBuild = [&] { if (nb++ != 0) return; std::unique_lock<std::mutex> l(hm); inB = true; hc.notify_all(); hc.wait_for(l, std::chrono::seconds(5), [&] { return rel; }); };
        int a0 = S.aborted();
        S.request(bq);
        { std::unique_lock<std::mutex> l(hm); hc.wait_for(l, std::chrono::seconds(5), [&] { return inB; }); }
        uint64_t g2 = S.request(q);
        { std::lock_guard<std::mutex> l(hm); rel = true; hc.notify_all(); }
        std::shared_ptr<const MapMesh> got;
        for (int i = 0; i < 500 && !(got && got->gen == g2); i++) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); got = S.latest(); }
        S.testInBuild = nullptr;
        check(S.aborted() > a0 && got && got->gen == g2 && got->roads(), "K4: ueberholter Auftrag bricht ab, der neueste erscheint");
        S.cancel();
        check(!S.latest(), "K4: Seite verlassen gibt das letzte Ergebnis frei");
        S.trim();
        int ct = -1;
        for (int i = 0; i < 300 && ct != 0; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); ct = S.cacheTiles(); }
        check(ct == 0, "K4: Fahrtenbuch verlassen gibt den Kachel-Cache frei (Worker, ohne Warten)");
    }
    S.setIndex("", 0, "");
    auto mn = S.build(q);
    check(mn->noIndex && !mn->roads(), "Ohne Index: GPS-Spur ohne Strassen");
    check(system(("rm -rf '" + root + "'").c_str()) == 0, "Testordner entfernt");
    // Polylinie -> Dreiecke: Breite stimmt
    std::vector<float> pl = {0, 0, 100, 0}, out; std::vector<uint8_t> tags; uint8_t tg = 1;
    meshStroke<uint8_t>(pl.data(), 2, 4, false, &tg, out, tags);
    check(out.size() == 12 && std::fabs(out[1] - 4) < 1e-5f && std::fabs(out[3] + 4) < 1e-5f, "Linienband: halbe Breite je Seite");
}

// v2.19-Nachtrag (Leistung): Ist die Fahrtseite nicht sichtbar, landen Live-Fixe nur im RAM-Ring – kein Neuaufbau,
// kein Paket an den Renderer. Beim Wiederoeffnen wird der Ring zusammengefuehrt (nichts geht verloren).
#include "../src/tripmap.h"
static void tripLiveTests() {
    using namespace maptest;
    const LocalPlane P = plane();
    TripLive& L = TripLive::get();
    std::vector<GeoIn> in;
    for (int i = 0; i < 5; i++) in.push_back(at(P, i * 1000, i * 14.0, 0));
    auto g = L.open(7, "LT1", TG_LIVE, 4000, 0.06, in);
    check(g && g->track.pts.size() == 5, "Live geoeffnet: 5 Punkte");
    auto g2 = L.fix("LT1", at(P, 5000, 70, 0), 1000, true);
    check(g2 && g2->track.pts.size() == 6, "Fahrtseite offen: neuer Fix -> neues Paket");
    L.close();                                                    // Cockpit/andere Seite (jni tripFix bei mode != TRIP)
    int built = 0;
    for (int i = 6; i < 66; i++) if (L.fix("LT1", at(P, i * 1000, i * 14.0, 0), 1000 + i, true)) built++;
    check(built == 0, "Fahrtseite zu: 60 Fixe ohne Neuaufbau und ohne Paket (" + std::to_string(built) + ")");
    check(L.ringSize() >= 60, "Fixe bleiben im RAM-Ring (" + std::to_string(L.ringSize()) + ")");
    auto g3 = L.open(8, "LT1", TG_LIVE, 4000, 0.06, in);
    check(g3 && g3->track.pts.size() == 66 && g3->track.segments() == 1, "Wiederoeffnen: Ring lueckenlos zusammengefuehrt (" +
          std::to_string(g3 ? g3->track.pts.size() : 0) + ")");
    L.close();
}

// 2.19 Leistungspruefung K2/K3: Live-Karte im echten Painter (Mesa). Spur nur bei neuem Paket neu, verdeckt keine Pakete,
// Rueckkehr ohne falsches "GPS fehlt", Karte bleibt Norden oben.
static void tripLivePainterTests() {
    using namespace maptest;
    if (!flowGl()) { check(false, "K3: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "K3: Gfx init"); return; }
    Fonts F; F.loadSystem("/nonexistent-k706-fonts");
    TexRef tex = g.makeTarget(1280, 720, 0);
    const LocalPlane P = plane();
    MapService::get().setIndex("", 0, "");
    Painter p(g, F);
    auto frame = [&] { Canvas c(g, 1280, 720, tex.get()); p.draw(c, 1280, 720, true, 0); };
    p.openTrip("K3");
    p.host.tripDetail = {"D\t" + std::to_string(p.tripReq) + "\tK3\tok", "H\t29.12.2026 / seit 16:12", "S\tL\xC3\xA4uft\t0\t", "O\tDauer\t2 min"};
    p.host.tripDetailRev++;
    p.tripTab = 0; p.tripBig = false;
    frame();
    check(p.tripLayerReady(), "Fahrtenbuch-Hintergrund als Ebene");
    p.dropGl();                                                   // Kontextverlust (Renderer::recoverContext)
    check(!p.tripLayerReady(), "Kontextverlust: Fahrtenbuch-Ebene freigegeben, kein alter GL-Name");
    frame();
    check(p.tripLayerReady(), "Kontextverlust: Fahrtenbuch-Ebene neu gebacken");
    TripLive& L = TripLive::get();
    std::vector<GeoIn> in;
    for (int i = 0; i < 100; i++) in.push_back(at(P, i * 1000, i * 14.0, i * 3.0, 50));
    p.tripGeoIn(L.open(p.tripReq, "K3", TG_LIVE, 99000, 1.4, in));
    frame();
    check(L.isShown(), "K2: sichtbare Live-Karte gemeldet");
    int sec = 100, pk = 0;
    auto feed = [&](bool build) { auto g2 = L.fix("K3", at(P, sec * 1000, sec * 14.0, sec * 3.0, 50), uptime(), true, build); sec++; if (g2) { pk++; p.tripGeoIn(g2); } return g2 != nullptr; };
    for (int i = 0; i < 12; i++) { frame(); std::this_thread::sleep_for(std::chrono::milliseconds(40)); }   // Zoom eingeschwungen
    uint32_t b0 = p.tmap.trackBuilds; int frames = 0; pk = 0;
    for (int i = 0; i < 60; i++) {                                 // 2,4 s Fahrt mit 25 Bildern/s, Fix je Sekunde
        if (i % 25 == 0) feed(true);
        frame(); frames++;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    uint32_t builds = p.tmap.trackBuilds - b0;
    check(p.tmap.cam.moving || p.tmap.cam.hasPos, "K3: Kamera faehrt mit");
    check(builds <= (uint32_t)pk + 1, "K3: Spur nur bei neuem Paket trianguliert (" + std::to_string(builds) + " Aufbauten, " + std::to_string(pk) +
          " Pakete, " + std::to_string(frames) + " Bilder)");
    check(p.tmap.cam.theta == 0, "K3: Karte bleibt Norden oben");
    // Reiter wechseln: Karte verdeckt -> Fixe nur anhaengen
    p.tripTab = 1; frame();
    check(!L.isShown(), "K2: anderer Reiter meldet die Karte als verdeckt");
    int pk0 = pk, n0 = L.openSize();
    for (int i = 0; i < 8; i++) feed(L.isShown());
    check(pk == pk0 && L.openSize() == n0 + 8, "K2: verdeckt kein Paket, Punkte werden angehaengt (" + std::to_string(L.openSize() - n0) + ")");
    // App im Hintergrund, Rueckkehr nach > 2 s: kein falsches "GPS fehlt", Nachholpaket setzt die Kamera auf die juengste Position
    p.tripTab = 0; p.hidden();
    check(!L.isShown(), "K2: App verdeckt meldet die Karte als verdeckt");
    std::this_thread::sleep_for(std::chrono::milliseconds(2200));
    p.tmap.wasLost = false;
    frame();
    check(L.isShown() && !p.tmap.wasLost, "K2: Rueckkehr zeigt nicht faelschlich 'GPS-Signal fehlt'");
    feed(true);
    frame();
    float le = 0, ln = 0; double la, lo; P.toGeo((sec - 1) * 14.0, (sec - 1) * 3.0, la, lo);
    if (p.tmap.geo) p.tmap.geo->plane.toLocal(la, lo, le, ln);            // Spur in der Ebene des Pakets
    check(std::hypot(p.tmap.cam.camE - le, p.tmap.cam.camN - ln) < 30 && p.tmap.cam.theta == 0,
          "K2: Nachholpaket enthaelt alle verdeckten Punkte, Kamera an der juengsten Position (" +
          std::to_string((int)std::hypot(p.tmap.cam.camE - le, p.tmap.cam.camN - ln)) + " m)");
    // ohne weiteres Paket ist der Signalverlust nach der Schonfrist wieder ehrlich sichtbar
    std::this_thread::sleep_for(std::chrono::milliseconds(2600));
    frame();
    check(p.tmap.wasLost, "K2: echter Signalverlust bleibt nach der Schonfrist sichtbar");
    L.close();
    p.mode = Painter::HOME; frame();
    check(!L.isShown(), "K2: Cockpit meldet keine sichtbare Karte");
}

// 2.19 Leistungspruefung: Schnell-Wege fuer Regen/Schnee sind pixelgleich zu den allgemeinen Wegen (keine Optikaenderung)
static void gfxFastPathTests() {
    if (!flowGl()) { check(false, "Schnellweg: kein GL-Kontext"); return; }
    Gfx g;
    if (!g.init()) { check(false, "Schnellweg: Gfx init"); return; }
    TexRef A = g.makeTarget(640, 400, 4), Bt = g.makeTarget(640, 400, 4);
    std::mt19937 rng(706);
    std::uniform_real_distribution<float> U(0, 1);
    struct C { float x, y, r; uint32_t col; };
    std::vector<C> cs;
    for (int i = 0; i < 400; i++) cs.push_back({U(rng) * 600 + 20, U(rng) * 360 + 20, 0.3f + U(rng) * (i % 5 == 0 ? 40.f : 6.f),
                                               (uint32_t)(((int)(U(rng) * 200) + 55) << 24) | (rng() & 0xFFFFFF)});
    bool same = true; int px = 0;
    for (int variant = 0; variant < 3 && same; variant++) {
        auto paint = [&](Texture* t, bool fast) {
            Canvas c(g, 640, 400, t);
            c.begin(); c.clear(0xFFFFFFFF);
            if (variant == 1) c.scale(0.8f, 0.8f);
            if (variant == 2) { c.translate(320, 200); c.rotate(17); c.scale(1.25f, 1.25f); c.translate(-320, -200); }
            for (auto& q : cs) { if (fast) c.fillCircle(q.x, q.y, q.r, q.col); else c.drawCircle(q.x, q.y, q.r, Paint(q.col)); }
            c.end();
        };
        paint(A.get(), false); paint(Bt.get(), true);
        auto a = readTarget(A.get()), b = readTarget(Bt.get());
        for (size_t i = 0; i < a.size(); i++) if (a[i] != b[i]) px++;
        same = a == b;
    }
    check(same, "fillCircle pixelgleich zu drawCircle (400 Kreise, 3 Transformationen, " + std::to_string(px) + " Bytes verschieden)");
    // drawFan: gleiche Ecken/Reihenfolge wie drawTriangles mit (q0, qi, qi+1)
    std::vector<float> poly; for (int i = 0; i < 10; i++) { float a = (float)(i * 2 * M_PI / 10); poly.push_back(300 + 37 * std::cos(a)); poly.push_back(200 + 23 * std::sin(a)); }
    auto paint2 = [&](Texture* t, bool fast) {
        Canvas c(g, 640, 400, t);
        c.begin(); c.clear(0xFF203040); c.translate(5, 3); c.scale(1.1f, 0.9f);
        for (int k = 0; k < 50; k++) {
            std::vector<float> p = poly; for (size_t i = 0; i < p.size(); i += 2) { p[i] += k * 3.f; p[i + 1] += (k % 7) * 9.f; }
            uint32_t col = 0x80FFFFFFu ^ (uint32_t)(k * 0x010203);
            if (fast) c.drawFan(p.data(), 10, col);
            else { std::vector<float> xy; std::vector<uint32_t> cc; for (int i = 1; i + 1 < 10; i++) for (int j : {0, i, i + 1}) { xy.push_back(p[2 * j]); xy.push_back(p[2 * j + 1]); cc.push_back(col); }
                   c.drawTriangles(xy.data(), cc.data(), (int)cc.size()); }
        }
        c.end();
    };
    paint2(A.get(), false); paint2(Bt.get(), true);
    check(readTarget(A.get()) == readTarget(Bt.get()), "drawFan pixelgleich zu drawTriangles (Regen-/Schneekapseln)");
}
