// 2.22.2 Ortung, 2.22.3 Sensorfusion: wo das Auto JETZT ist und wohin es schaut – eine Quelle fuer Karte und 3D-Fenster.
//
// Bis 2.22.1 fuhren Karte und Kamera den GPS-Meldungen hinterher (rund 1,3 Meldeabstaende, bei 50 km/h 18 m) und kannten keine
// Strasse: Rauschen von Ort und Kurs stellte die Strasse schraeg ins Bild, und blieb das GPS aus, blieb alles stehen.
//
// Regeln:
//  O-1 Fahrweg: Zwischen zwei GPS-Meldungen laeuft der Ort mit dem gemessenen Fahrzeugtempo (CAN) weiter, in jedem Bild, ohne
//      Verzug. Eine Meldung wird mit dem Ort verglichen, an dem das Auto zu ihrer Messzeit war, nicht mit dem heutigen. Ohne CAN
//      gilt das GPS-Tempo der letzten Meldung, bis die naechste deutlich ueberfaellig ist; dann laeuft die Bewegung weich aus.
//  O-2 Strasse: Liegt das Auto auf einer Strasse der Karte, laeuft der Ort auf ihrer Mitte, und der Blick geht die Strasse
//      entlang. Mehrere Annahmen (Strasse, Richtung, Abzweig) laufen mit; jede Meldung bewertet sie nach seitlichem Abstand,
//      Abstand laengs und Kurs. Passt keine Strasse (Parkplatz, Hof, Feld), gilt der freie Ort aus GPS, Tempo und Kurs.
//  O-3 Anzeige: Jede Korrektur wird in Fahrt weich eingearbeitet: laengs mit hoechstens halbem Tempo Unterschied, seitlich als
//      langsame Spurverschiebung (ab 10 m zuegig, in gut einer Sekunde), der Blick dreht in gut einer Sekunde. Nie ein Sprung – ausser der
//      Standort liegt weiter weg, als das Auto gefahren sein kann, oder die Anzeige war unterbrochen.
//      Auf eine Strasse daneben wechselt der Ort nur, wenn auch der Kurs dafuer spricht: Ein seitlicher GPS-Fehler allein
//      genuegt nicht (Zufahrt neben der Hauptstrasse, die unter der Bruecke abbiegt).
//  O-4 Stand: Steht das Auto, steht die Anzeige. GPS-Meldungen im Stand aendern nichts, es sei denn, der Ort war falsch oder
//      die Strasse steht quer zum zuletzt gefahrenen Kurs.
//  O-5 Rueckwaerts: Mit Rueckwaertssignal haelt die Anzeige, der Ort rechnet rueckwaerts weiter. Widersprechen die Meldungen
//      dem Signal, gilt es als haengen geblieben. Ohne Signal folgt die Anzeige der Bewegung; ein einzelner falscher
//      Gegenkurs dreht nichts um.
//  O-6 Lenkung: Das Lenkrad zaehlt erst, wenn seine Wirkung an GPS-Kursen dieser Fahrt gemessen ist. Dann dreht der freie Ort
//      schon zwischen zwei Meldungen mit und erkennt das Abbiegen sofort.
//  O-7 Genauigkeit: Eine Meldung ueber 50 m (oder ohne Angabe) zaehlt nur, solange es keine genaue der letzten 3 s gibt.
//  O-8 Verzug: Die Anzeige zeigt beim Abbiegen und abseits der Strassen den Ort von eben (hoechstens 0,9 s zurueck, geradeaus auf
//      der Strasse und ab 55 km/h: von jetzt). Dort ist die Kurve schon gemessen; sonst liefe das Bild erst geradeaus und dann herum.
//  O-11 Vorausrechnen: Der CAN liefert Tempo und Lenkrad etwa alle 100 ms. Dazwischen laufen beide mit ihrer gemessenen Aenderung
//      weiter. Die Anzeige zeigt den Ort zu dem Zeitpunkt, an dem das Bild auf dem Display steht (VORHALT), nicht den beim Zeichnen.
//  O-12 Sensorfusion: Alle Quellen zaehlen zugleich, jede nach ihrer Genauigkeit: GPS des Radios und des Handys (Ort, Kurs, Tempo,
//      mit den gemeldeten Genauigkeiten), Tacho, Lenkrad, Rueckwaertssignal und Strassen. Laengs der Strasse fuehrt ein Kalman-Filter
//      den Ort: Zwischen den Meldungen zaehlt der Tacho, jede Meldung zieht nach ihrem Gewicht, und in Kurven legt das Lenkrad den Ort
//      auf den Meter fest (das Auto dreht dort, wo die Strasse dreht). Was ueber das Lenkrad und den Tacho gelernt ist, bleibt ueber
//      den Neustart erhalten und wird weiter geprueft.
//  O-9 Anfang: Der erste Standort gilt sofort. Ist er aelter als 3 s, steht die Anzeige dort bis zur ersten frischen Meldung; ist
//      die Richtung noch unbekannt, steht sie, bis der Kurs oder zwei Orte sie zeigen.
//  O-10 Seltene Meldungen ohne CAN: Kommen sie in Abstaenden ueber 2,5 s und fehlt das Tempo vom Fahrzeug, weiss niemand, wie weit
//      das Auto inzwischen ist. Die Anzeige faehrt dann die bekannte Strecke bis zur letzten Meldung nach, gleichmaessig und rund
//      einen Meldeabstand spaeter, statt geradeaus weiter zu raten.
// Reine Rechnung ohne GL, Uhr und Fahrzeugzugriff. Test: core/native/test/unit_ortung.inc, unit_lage.inc.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "standort.h"
#include "strassen.h"

namespace k706 {

class Ortung {
  public:
    struct Fahrzeug { bool can = false; float kmh = 0; bool rueck = false; float lenkung = NAN; double takt = -1; int64_t canAt = 0, lenkAt = 0; };   // Tempo nur, wenn can; Lenkrad in Grad; takt: s seit dem letzten Bild, <0: aus now; canAt, lenkAt: Empfang der Werte (0: unbekannt)
    struct Lage {
        bool da = false; double lat = 0, lon = 0;
        float kurs = 0; bool kursDa = false;       // Blickrichtung in Grad; kursDa: aus Fahrt, Strasse oder gemerktem Kurs bekannt
        bool strasse = false;                      // Ort laeuft auf einer Strasse der Karte
        bool steht = true;                         // die Anzeige bewegt sich nicht
        float tempo = 0, drehung = 0;              // m/s und Grad/s der Anzeige
    };
    /** Ein Bild weiter. now = elapsedRealtime in ms; p = juengster Standort (seq unterscheidet neue Meldungen). */
    const Lage& schritt(int64_t now, const HomePos& p, const Fahrzeug& f) { return schritt(now, &p, 1, f); }
    /** Dasselbe mit allen Standorten seit dem letzten Bild (GPS des Radios und des Handys), aeltester zuerst. */
    const Lage& schritt(int64_t now, const HomePos* p, int zahl, const Fahrzeug& f);
    /** Gelerntes dieses Autos (Wirkung des Lenkrads, Abgleich des Tachos) als Text; enthaelt keinen Ort. */
    std::string gelernt() const; bool lade(const std::string& s);
    const Lage& lage() const { return aus; }
    /** Meldung ist frisch, oder der Ort laeuft mit gemessenem Tempo auf einer Strasse weiter (Tunnel): kein "Letzter Standort". */
    bool aktuell(int64_t now) const { return now - meldungAt <= ALT_MS || (gefuehrt && now - meldungAt <= STRASSE_MS); }
    /** Anzeige beim naechsten Schritt ohne Uebergang setzen; war sie ueber 3 s unterbrochen oder ist neu gewuenscht, am juengsten Standort. */
    void aufsetzen(bool neu = false) { hart = true; vonVorn = vonVorn || neu; }
    void zuruecksetzen() { *this = Ortung(); }
    int64_t zuletzt() const { return uhr; }
    bool neu(const HomePos& p) const { return p.seq > seq; }
    uint64_t stand() const { return seq; }                        // juengste verarbeitete Meldung
    void netz(const std::shared_ptr<const Strassennetz>& n);      // Ebene des Netzes muss ebene() sein
    const LocalPlane& ebene() const { return ebene_; }
    static constexpr double VORHALT = .05;                        // s vom Zeichnen bis zum Display (drei Takte bei 60 Hz)
    static constexpr int64_t ALT_MS = 10000, STRASSE_MS = 180000; // ohne Meldung: frei hoechstens 10 s weiter, auf der Strasse 3 min
    // Diagnose und Tests
    int spruenge = 0, wechsel = 0; double lenkWirkung() const { return lenkOk ? lenkK : 0; }
    double faktor() const { return skala; }

  private:
    using V = WegPunkt;
    struct Glied { int kante; bool vor; double ab, bis; };        // Abschnitt des Fahrwegs auf einer Kante
    struct Annahme { std::vector<V> p; std::vector<double> c; std::vector<Glied> g; double s = 0, kosten = 0, davor = 0; };
    struct Ring { int64_t t; V p; double kurs, weg, lx, ls; };
    struct Ziel { V p; double kurs; };
    // freier Ort
    LocalPlane ebene_; bool da = false, kursDa = false; V frei; double freiKurs = 0, freiKosten = 0;
    double weg = 0;                                               // gefahrener Weg (rueckwaerts negativ)
    std::vector<Ring> ring; size_t ringAn = 0;
    // Annahmen auf der Strasse; beste = -1: frei
    std::shared_ptr<const Strassennetz> net; std::vector<Annahme> an; int beste = -1; bool gefuehrt = false;
    // Meldungen
    uint64_t seq = 0; int64_t meldungAt = 0, genauAt = 0, nutzAt = 0; double abstand = 1000;
    V sehneP; double sehneWeg = 0; bool sehneDa = false; double gegen = -1; V ausreisser; bool ausreisserDa = false;
    V letzteP; bool startOrt = false, neuAn = false, alterOrt = false; int widerlegt = 0; bool signalAlt = false, signalHaengt = false;
    double kursVor = 0; int64_t kursVorAt = 0; double fahrKurs = -1, fahrWeg = 0;   // letzter gemeldeter Kurs der Fahrt und Weg dort
    double drehRate = 0; int64_t drehBis = 0;
    // Messwert vom CAN, auf jetzt vorausgerechnet (O-11)
    struct Messwert { double w = 0, rate = 0; int64_t at = 0; void neu(double x, int64_t t, double traege); double jetzt(int64_t now) const; };
    Messwert canV, canL; double lenkJetzt = NAN;
    double streu = 25;                                            // Varianz des Orts laengs der Strasse in m^2 (O-12)
    int kursQuelle = 0;
    // Tempo
    bool nach = false; int selten = 0; Annahme nachWeg; double nachV = 0, nachSoll = 0, nachFest = 0;   // O-10: nachgefahrene Strecke, Ort darauf in nachWeg.s
    double v = 0, gpsV = 0, skala = 1, letztesCan = 0; int64_t uhr = 0;
    // Lenkrad: Drehung = lenkK * (Lenkung * Weg) + lenkN * Weg, laufend angepasst
    double lenkX = 0, lenkS = 0, lenkX0 = 0, lenkS0 = 0, sxx = 0, sxs = 0, sss = 0, sxy = 0, ssy = 0, syy = 0, lenkK = 0, lenkN = 0; bool lenkOk = false, lenkDa = false; int64_t pruefAt = 0;
    // Anzeige
    V z; double zKurs = 0, dKurs = 0, dRate = 0, uLaengs = 0, uQuer = 0, uZug = 0, vFenster = 0, rest_ = 0, restV = 0; bool zDa = false, hart = false, vonVorn = false; Lage aus;

    void meldung(int64_t now, const HomePos& p, const Fahrzeug& f, bool steht);
    void rechne(double dt, const Fahrzeug& f, bool rueck);
    void bewerte(const V& ort, double kurs, double sigKurs, double sig, double rueckWeg, bool start, double anteil = 1);
    Annahme baue(int kante, bool vor, double s, const Annahme* eltern) const;
    void verlaengere(Annahme& a, double bis) const;
    bool weiter(const Glied& g, double kursAn, int& kante, bool& vor, bool zurueck, const Annahme* eltern) const;
    double abgangKurs(int kante, bool vor) const;
    V ort(const Annahme& a, double s) const; double kurs(const Annahme& a, double s) const;
    double neben(const Annahme& a, double s, double ku, double r) const;
    Ziel ziel() const; Ziel fenster(const Annahme& a, double hier) const;
    void nachfahren(const V& o, double seit, double takt);
    void setze(const V& p, double kurs, bool kd);
    void umsetzen(const LocalPlane& n);
    Ring damals(int64_t t) const;
};

/** Gleichmaessige Bildzeit: Das Display zeigt Bilder in festem Takt, die Uhr beim Zeichenbeginn schwankt um einige ms. Ohne Glaettung
 *  waeren die Schritte der Anzeige bei gleichem Tempo verschieden gross. Abweichungen ueber einem halben Takt gelten sofort. */
struct Bildtakt {
    static constexpr double TAKT_MS = 1000.0 / 60;
    double zeit = 0;
    /** Sekunden seit dem letzten Bild. */
    double schritt(int64_t now) {
        const double alt = zeit, n = std::max(1.0, std::round((double(now) - zeit) / TAKT_MS)), soll = zeit + n * TAKT_MS, ab = double(now) - soll;
        zeit = alt > 0 && std::fabs(ab) < TAKT_MS * .6 && n < 20 ? soll + .08 * ab : double(now);
        return alt > 0 ? (zeit - alt) / 1000 : 0;
    }
};

/** Die Ortung des Cockpits (Render-Thread): speist sich aus homePos(), CAN und dem Strassennetz. */
Ortung& ortung();
/** Einmal je Bild, vor Karte und 3D-Fenster. rueck: echtes Rueckwaertssignal. */
void ortungBild(int64_t now, bool rueck);
/** Gelerntes ueber den Neustart: Java laedt den Text beim Start und speichert ihn ab und zu. Nur Lenkrad und Tacho, kein Ort. */
void ortungLaden(const std::string& s); std::string ortungGelernt();

}  // namespace k706
