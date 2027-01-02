// 2.22.5 Bildtakt (bildtakt.h): ein Bild je Displaytakt bei jeder Displayrate, gleich lange Schritte der Bewegung, halber Takt nur, wenn
// der volle nicht gelingt oder das Geraet warm ist, gemessener Weg bis zum Display. Alle Zeiten sind erfunden.
#include "../src/bildtakt.h"

namespace takttest {
/** Render-Thread am Display: Rueckruf auf dem Raster, kommt bis zu spaet_ms danach an, Arbeit je Bild nach arbeit(Bild). */
struct Lauf {
    double hz = 60, spaet = 3; std::function<double(int)> arbeit = [](int) { return 6.0; }; float grad = NAN; bool voll = true;
    Bildtakt b; std::vector<double> schritt, echt; std::vector<int> teiler; uint32_t z = 99;
    void fahre(int bilder) {
        b.voll(voll);
        const double P = 1e9 / hz; double ruf = 1000 * P; bool dicht = false; int64_t vor = 0; double vorRuf = 0;
        for (int i = 0; i < bilder; i++) {
            z = 1664525u * z + 1013904223u; const double beginn = ruf + (z >> 8) / 16777216.0 * spaet * 1e6;
            b.temperatur(grad); const int64_t t = b.beginne((int64_t)ruf, (int64_t)beginn, dicht && b.teiler() == 1);
            if (vor) { schritt.push_back(double(t - vor)); echt.push_back(ruf - vorRuf); } vor = t; vorRuf = ruf; teiler.push_back(b.teiler());
            const double ende = beginn + arbeit(i) * 1e6, due = (double)b.naechstes((int64_t)ende, b.teiler()); dicht = true;
            ruf = std::ceil(std::max(due, ende) / P) * P;                 // der Rueckruf kommt auf dem naechsten Takt nach dem Termin
        }
    }
    double hoechste(int ab) const { double m = 0; for (size_t i = (size_t)ab; i < schritt.size(); i++) m = std::max(m, std::fabs(schritt[i] - echt[i])); return m / 1e6; }
    int anteil(int ab, double takte) const { int n = 0; for (size_t i = (size_t)ab; i < echt.size(); i++) n += std::fabs(echt[i] * hz / 1e9 - takte) < .1; return n; }
};
static std::string satz(const char* f, ...) { char t[300]; va_list a; va_start(a, f); vsnprintf(t, sizeof t, f, a); va_end(a); return t; }
}  // namespace takttest

static void taktTests() {
    using namespace takttest;
    // 2.22.8 Drehzahl: Leerlauf schwankt zwischen 1140 und 1170, zehn Werte je Sekunde -> die Zahl steht; Gasstoss sofort; Endwert stimmt
    { DrehzahlRuhe r; int z = Painter::NONE, wechsel = 0; int64_t t = 1000;
      for (int i = 0; i < 300; i++, t += 100) { const int n = hyst(z, r.schritt(i % 2 ? 1170 : 1140, t), 10, 6); if (i > 30) wechsel += n != z; z = n; }
      check(wechsel == 0 && std::abs(z - 1155) <= 15, satz("Drehzahl: Schwanken im Leerlauf bewegt die Zahl nicht (%d Wechsel, %d)", wechsel, z));
      z = hyst(z, r.schritt(2480, t), 10, 6); check(z == 2480, satz("Drehzahl: Gasstoss gilt sofort (%d)", z));
      for (int i = 0; i < 40; i++) { t += 100; z = hyst(z, r.schritt(2400, t), 10, 6); } check(std::abs(z - 2400) <= 10, satz("Drehzahl: kleine Aenderung kommt an (%d)", z));
      check(r.schritt(-1, t) < 0 && r.schritt(900, t + 10) == 900, "Drehzahl: nach fehlendem Wert gilt der erste sofort"); }
    // T-1, T-2: jede Displayrate, jede Arbeit unter einem Takt: ein Bild je Takt, Schritt = Abstand der Takte
    for (double hz : {50.0, 57.0, 58.3, 59.94, 60.0, 61.0, 75.0}) for (double ms : {2.0, 7.0, 10.0}) {
        Lauf l; l.hz = hz; l.arbeit = [ms](int) { return ms; }; l.fahre(400);
        check(l.anteil(0, 1) == (int)l.echt.size() && l.b.teiler() == 1, satz("Bildtakt %.1f Hz, %.0f ms Arbeit: zu jedem Displaytakt ein Bild (%d von %zu)", hz, ms, l.anteil(0, 1), l.echt.size()));
        check(l.hoechste(60) < .01 && std::fabs(l.b.hz() - hz) < .15, satz("Bildtakt %.1f Hz: Schritte so lang wie die Takte (%.3f ms daneben), Rate erkannt (%.2f)", hz, l.hoechste(60), l.b.hz()));
    }
    // ein einzelnes langes Bild: der Schritt danach ist so lang wie die Pause, kein Wechsel auf den halben Takt
    { Lauf l; l.hz = 58.3; l.arbeit = [](int i) { return i % 50 == 49 ? 25.0 : 6.0; }; l.fahre(1500); check(l.hoechste(60) < .01 && l.b.halbe() == 0 && l.anteil(0, 2) > 20, satz("Bildtakt: einzelne lange Bilder aendern den Takt nicht (%d doppelte, %.3f ms daneben)", l.anteil(0, 2), l.hoechste(60))); }
    // Rueckruf kommt ueber einen Takt zu spaet an: es zaehlt der juengste Takt
    { Bildtakt b; const int64_t P = (int64_t)Bildtakt::P60, t = 5000000000LL; b.beginne(t, t + 1000, false); check(std::llabs(b.beginne(t + P, t + P * 3 + 2000000, true) - (t + P * 3)) < 100, "Bildtakt: verspaeteter Rueckruf gilt fuer den juengsten Takt");
      check(b.beginne(0, t + P * 9, false) == t + P * 9 && b.beginne(t - 9000000000LL, t + P * 20, false) == t + P * 20, "Bildtakt: unmoegliche Rueckrufzeit: die Uhr zaehlt"); }
    // T-3: 21 ms je Bild: nach kurzer Zeit gleichmaessig jeder zweite Takt, Versuche werden seltener
    { Lauf l; l.hz = 58.3; l.arbeit = [](int i) { return i % 3 ? 21.0 : 12.0; }; l.fahre(12000); int wechsel = 0, voll = 0; for (size_t i = 1; i < l.teiler.size(); i++) { wechsel += l.teiler[i] != l.teiler[i - 1]; voll += l.teiler[i] == 1; }
      check(l.b.halbe() >= 3 && l.b.halbe() <= 7 && voll < (int)l.teiler.size() / 15, satz("Bildtakt: zu schwere Bilder laufen gleichmaessig im halben Takt (%lld Wechsel, %d von %zu Bildern im vollen Takt)", (long long)l.b.halbe(), voll, l.teiler.size()));
      int ungleich = 0; for (size_t i = 1; i < l.echt.size(); i++) if (l.teiler[i] == 2 && l.teiler[i - 1] == 2 && std::fabs(l.echt[i - 1] * l.hz / 1e9 - 2) > .1) ungleich++; check(ungleich == 0, satz("Bildtakt: im halben Takt ist jeder Schritt gleich (%d nicht)", ungleich)); }
    // wird es wieder leicht, kehrt der volle Takt zurueck
    { Lauf l; l.arbeit = [](int i) { return i < 200 ? 21.0 : 6.0; }; l.fahre(3000); check(l.b.halbe() == 1 && l.b.teiler() == 1, "Bildtakt: nach der Frist wieder voller Takt"); }
    // T-5 (2.22.8): ohne voll(true) gleichmaessig jeder zweite Takt, auch wenn das Zeichnen schnell ist
    for (double hz : {58.3, 60.0}) for (double ms : {4.0, 20.0}) { Lauf l; l.voll = false; l.hz = hz; l.arbeit = [ms](int) { return ms; }; l.fahre(600);
      check(l.anteil(0, 2) == (int)l.echt.size() && l.hoechste(60) < .01 && l.b.halbe() == 0, satz("Bildtakt %.1f Hz, %.0f ms Arbeit: auf dem Radio jedes zweite Bild, Schritte gleich lang (%d von %zu, %.3f ms daneben)", hz, ms, l.anteil(0, 2), l.echt.size(), l.hoechste(60))); }
    // Waerme
    { Bildtakt b; b.voll(true); b.temperatur(NAN); check(b.teiler() == 1, "Bildtakt: unbekannte Temperatur bremst nicht"); b.temperatur(77); check(b.teiler() == 2, "Bildtakt: ab 76 Grad halber Takt"); b.temperatur(73); check(b.teiler() == 2, "Bildtakt: bleibt bis 70 Grad"); b.temperatur(NAN); check(b.teiler() == 2, "Bildtakt: Luecke der Messung aendert nichts"); b.temperatur(69); check(b.teiler() == 1, "Bildtakt: kuehl wieder voller Takt"); }
    // T-4
    { Bildtakt b; const int64_t t = 9000000000LL; for (int i = 0; i < 200; i++) { const double vor = b.vorhalt(); b.gezeigt(t, t + (i % 7 == 3 ? 52000000 : 34000000)); check(std::fabs(b.vorhalt() - vor) <= .0010001, "Bildtakt: Vorhalt aendert sich nie ruckartig"); } check(b.gemessen() && std::fabs(b.vorhalt() - .034 - .5 / 60) < .0002, satz("Bildtakt: gemessener Weg bis zur Bildmitte %.1f ms", b.vorhalt() * 1000));
      Bildtakt c; for (int i = 0; i < 50; i++) { c.gezeigt(t, t - 5); c.gezeigt(t, t + 900000000LL); } check(!c.gemessen() && c.vorhalt() == Bildtakt::VORHALT_S, "Bildtakt: unmoegliche Messwerte zaehlen nicht"); }
    check(FrameScheduler::jeder(FrameScheduler::JEDER_MS) && !FrameScheduler::jeder(0) && !FrameScheduler::jeder(25) && !FrameScheduler::jeder(33), "Bildtakt: Effekte bleiben bei 30 Bildern je Sekunde");
    // von Ende zu Ende: 50 km/h auf einem 58,3-Hz-Display, Zeichenbeginn schwankt um 8 ms – jeder Schritt der Anzeige ist gleich lang
    { const double P = 1e9 / 58.3; Bildtakt b; Ortung o; HomePos p; p.lat = p.lon = 1; p.acc = 4; p.kmh = 50; p.course = 0; Ortung::Fahrzeug f; f.can = true; f.kmh = 50; uint32_t z = 5; int64_t vor = 0, now = 0; double lo = 1e9, hi = 0, alt = 0; const int64_t T0 = 100000000000LL;
      for (int i = 0; i < 900; i++) { const int64_t ruf = T0 + (int64_t)(i * P); z = 1664525u * z + 1013904223u; const int64_t jetzt = ruf + (int64_t)((z >> 8) / 16777216.0 * 8e6); const int64_t t = b.beginne(ruf, jetzt, true); now = jetzt / 1000000;
        if (!p.seq) { p.at = now; p.seq = 1; } f.canAt = now - now % 100; f.takt = vor ? double(t - vor) / 1e9 : -1; vor = t; o.schritt(now, p, f); const double n = o.lage().lat * 111319.49; if (i > 200 && i < 560) { lo = std::min(lo, n - alt); hi = std::max(hi, n - alt); } alt = n; }
      check(hi - lo < .0005 && lo > .2, satz("Bildtakt Fahrt: jeder Schritt gleich lang (%.2f bis %.2f cm)", lo * 100, hi * 100)); printf("  Fahrt auf 58,3 Hz: Schritt %.3f bis %.3f cm\n", lo * 100, hi * 100); }
}
