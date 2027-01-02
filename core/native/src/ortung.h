// 2.22.2 Ortung, 2.22.3 und 2.22.4 Sensorfusion: wo das Auto JETZT ist und wohin es schaut – eine Quelle fuer Karte und 3D-Fenster.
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
//      Standort liegt weiter weg, als das Auto gefahren sein kann, oder die Anzeige war unterbrochen. Bis 200 m (GLEITEN) gleitet sie
//      in Fahrt auch nach einer langen Luecke hinueber.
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
//  O-8 Verzug: Auf der Strasse zeigt die Anzeige den Ort von jetzt. Bis 2.22.4 blieb sie unter 29 km/h bis 0,7 s zurueck, um die Kurve
//      erst zu messen: Beim Bremsen und Losfahren lief das Bild dadurch wie an einem Gummiband (bei 23 km/h 18 statt 23). Seit die
//      Quellen gemeinsam zaehlen (O-12), bringt das Warten dort nichts mehr. Abseits der Strassen gilt weiter der Ort von eben
//      (hoechstens 0,9 s zurueck; mit eingemessenem Lenkrad fast nichts): Dort ist die Kurve schon gemessen.
//  O-11 Vorausrechnen: Der CAN liefert Tempo und Lenkrad etwa alle 100 ms. Dazwischen laufen beide mit ihrer gemessenen Aenderung
//      weiter. Die Anzeige zeigt den Ort zu dem Zeitpunkt, an dem das Bild auf dem Display steht (T-4, bildtakt.h), nicht den beim Zeichnen.
//  O-12 Sensorfusion: Alle Quellen zaehlen zugleich, jede nach ihrer Genauigkeit: GPS des Radios und des Handys (Ort, Kurs, Tempo,
//      mit den gemeldeten Genauigkeiten), Tacho, Lenkrad, Rueckwaertssignal und Strassen. Laengs der Strasse fuehrt ein Kalman-Filter
//      den Ort: Zwischen den Meldungen zaehlt der Tacho, jede Meldung zieht nach ihrem Gewicht, und in Kurven legt das Lenkrad den Ort
//      auf den Meter fest (das Auto dreht dort, wo die Strasse dreht). Was ueber das Lenkrad und den Tacho gelernt ist, bleibt ueber
//      den Neustart erhalten und wird weiter geprueft.
//      2.22.4: Der Filter schaetzt vier Groessen gemeinsam: den Ort, den Faktor des Tachos und den Verzug jedes der beiden Empfaenger. Faktor
//      und Verzug gelten anfangs als offen; GPS-Tempo gegen Tacho zeigt ab 9 km/h den Faktor (gleichmaessige Fahrt) und den Verzug (Bremsen,
//      Anfahren). Jeder Empfaenger zaehlt nach seiner gemessenen Abweichung quer zur Strasse, nie nach seiner Angabe allein. Das zweite
//      Tempo vom CAN (0x16) und ein Drehsensor, falls vorhanden, zaehlen erst, wenn sie sich an den anderen Quellen bewaehrt haben.
//  O-13 Drehung live: Ist das Lenkrad gelernt (oder ein Drehsensor bewaehrt), dreht der Blick mit der gemessenen Drehung des Autos, auf
//      den Anzeigezeitpunkt vorausgerechnet; Strasse und GPS-Kurs halten nur die Richtung fest: die Strasse auf gerader Strecke schnell,
//      in Kurven und beim Abbiegen kaum. Ohne gelernte Drehung gilt weiter die Richtung der Strasse. Die Drehung des Blicks aendert sich
//      hoechstens um 800 Grad/s^2, also springt sie auch dann nicht, wenn an einer Kreuzung erst der falsche Ast galt.
//  O-14 Fahrspur: Die Karte kennt nur die Mitte der Strasse, gefahren wird rechts davon. Das 3D-Fenster schaut deshalb von der rechten
//      Spur aus (ein Viertel der Breite, in Nebenstrassen mit Gegenverkehr 0,8 m). Der Versatz wechselt ueber rund 15 m Fahrweg.
//  O-9 Anfang: Der erste Standort gilt sofort. Ist er aelter als 3 s, steht die Anzeige dort bis zur ersten frischen Meldung; ist
//      die Richtung noch unbekannt, steht sie, bis der Kurs oder zwei Orte sie zeigen.
//  O-10 Seltene Meldungen ohne CAN: Kommen sie in Abstaenden ueber 2,5 s und fehlt das Tempo vom Fahrzeug, weiss niemand, wie weit
//      das Auto inzwischen ist. Die Anzeige faehrt dann die bekannte Strecke bis zur letzten Meldung und mit deren Tempo weiter, bis zur
//      naechsten Kreuzung, hinter der der Weg offen waere (bis 2.22.3: rund einen Meldeabstand spaeter).
// Reine Rechnung ohne GL, Uhr und Fahrzeugzugriff. Test: core/native/test/unit_ortung.inc, unit_lage.inc.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "standort.h"
#include "bildtakt.h"
#include "strassen.h"

namespace k706 {

class Ortung {
  public:
    struct Fahrzeug { bool can = false; float kmh = 0; bool rueck = false; float lenkung = NAN; double takt = -1; int64_t canAt = 0, lenkAt = 0;   // Tempo nur, wenn can; Lenkrad in Grad; takt: s seit dem letzten Bild, <0: aus now; canAt, lenkAt: Empfang der Werte (0: unbekannt)
        float kmh2 = -1; int64_t kmh2At = 0; float gier = NAN; int64_t gierAt = 0; };   // zweites Tempo vom CAN (0x16); Drehung um die Hochachse in Grad/s, rechtsherum positiv (Drehsensor, falls vorhanden)
    struct Lage {
        bool da = false; double lat = 0, lon = 0;
        double augeLat = 0, augeLon = 0;           // Ort der Kamera: auf der rechten Fahrspur statt auf der Strassenmitte (O-14)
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
    double vorhalt = Bildtakt::VORHALT_S;                         // s vom Takt des Bilds bis zum Display (T-4)
    static constexpr int64_t ALT_MS = 10000, STRASSE_MS = 180000; // ohne Meldung: frei hoechstens 10 s weiter, auf der Strasse 3 min
    // Diagnose und Tests
    int spruenge = 0, wechsel = 0; double lenkWirkung() const { return lenkOk ? lenkK : 0; }
    double faktor() const { return skala; } bool zweitesTempo() const { return tempo2.ok; } bool drehsensor() const { return gierOk; } double verzug(bool handy) const { return verz[handy]; } double abweichung(bool handy) const { return std::sqrt(quer2[handy]); }

  private:
    using V = WegPunkt;
    struct Glied { int kante; bool vor; double ab, bis; };        // Abschnitt des Fahrwegs auf einer Kante
    struct Annahme { std::vector<V> p; std::vector<double> c; std::vector<Glied> g; double s = 0, kosten = 0, davor = 0; };
    struct Ring { int64_t t; V p; double kurs, weg, lx, ls, can, gx; };   // can: Tacho in m/s, unberichtigt; gx: Drehung des Drehsensors bis hier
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
    double kursVar = 100;                                         // Unsicherheit von freiKurs (Grad^2): waechst mit dem Weg, sinkt mit jedem gemeldeten Kurs
    double drehRate = 0; int64_t drehBis = 0;
    // Messwert vom CAN, auf jetzt vorausgerechnet (O-11)
    struct Messwert { double w = 0, rate = 0; int64_t at = 0; void neu(double x, int64_t t, double traege); double jetzt(int64_t now) const; };
    Messwert canV, canL, gierW; double lenkJetzt = NAN;
    // O-12: zweites Tempo und Drehsensor zaehlen erst, wenn sie ueber genug Messungen zum Hauptwert passen
    struct Abgleich { double n = 0, xx = 0, xy = 0, yy = 0, lo = 1e9, hi = 0, f = 1; int64_t at = 0; bool ok = false; void neu(double x, double y); };
    Abgleich tempo2; double gierX = 0, gierX0 = 0; int64_t gierT0 = 0; double gxx = 0, gxt = 0, gtt = 0, gxy = 0, gty = 0, gyy = 0, gierK = 1, gierN = 0; bool gierOk = false;
    double biegung = NAN; bool drehDa = false;                    // Drehung je Meter aus Drehsensor oder Lenkrad (NAN: unbekannt); drehDa: eine der beiden Quellen ist eingemessen
    // O-12: Kalman-Filter mit vier gemeinsam geschaetzten Groessen: Ort laengs der Strasse (m), Faktor des Tachos, Verzug des GPS von
    // Radio und Handy (s). K: ihre Unsicherheit samt Zusammenhang. Der Faktor gilt als offen, bis GPS-Tempo und GPS-Ort ihn zeigen.
    enum { ORT, TACHO, VERZ };
    double K[4][4] = {}, verz[2] = {0, 0};
    double quer2[2] = {0, 0}, querN[2] = {0, 0};                  // gemessene Abweichung je Empfaenger quer zur Strasse (m^2), Zahl der Meldungen
    double unruhe[2] = {1, 1}, querVor[2] = {0, 0}, querG[2] = {60, 60}, uneinig = 0; V letzte[2]; int64_t querAt[2] = {0, 0}, passtAt[2] = {0, 0};   // wie stark diese Abweichung von Meldung zu Meldung springt (m^2); wann der Empfaenger zuletzt zum Ort passte
    void filterNeu(bool alles); void ortUnklar(double var);
    void schaetze(const double h[4], double ab, double r, bool mitOrt);
    double genauigkeit(const HomePos& p) const;
    int kursQuelle = 0;
    // Tempo
    bool nach = false; int selten = 0; Annahme nachWeg; double nachV = 0, nachSoll = 0, nachFest = 0;   // O-10: nachgefahrene Strecke, Ort darauf in nachWeg.s
    double v = 0, gpsV = 0, skala = 1, canRoh = 0; int64_t uhr = 0;
    // Lenkrad: Drehung = lenkK * (Lenkung * Weg) + lenkN * Weg, laufend angepasst
    double lenkX = 0, lenkS = 0, lenkX0 = 0, lenkS0 = 0, sxx = 0, sxs = 0, sss = 0, sxy = 0, ssy = 0, syy = 0, lenkK = 0, lenkN = 0, lenkZahl = 0; bool lenkOk = false, lenkDa = false; int64_t pruefAt = 0;
    // Anzeige
    V z; double zKurs = 0, dKurs = 0, dRate = 0, uLaengs = 0, uQuer = 0, uZug = 0, vFenster = 0, rest_ = 0, restV = 0, spur = 0, zRate = 0; bool zDa = false, hart = false, vonVorn = false, erstDreh = false; Lage aus;

  public:
    Ortung() { filterNeu(true); }
  private:
    void meldung(int64_t now, const HomePos& p, const Fahrzeug& f, bool steht);
    void rechne(double dt, const Fahrzeug& f, bool rueck);
    void bewerte(const V& ort, double kurs, double sigKurs, double sig, double rueckWeg, bool start, double anteil = 1, int quelle = -1);
    Annahme baue(int kante, bool vor, double s, const Annahme* eltern) const;
    void verlaengere(Annahme& a, double bis) const;
    bool weiter(const Glied& g, double kursAn, int& kante, bool& vor, bool zurueck, const Annahme* eltern) const;
    double abgangKurs(int kante, bool vor) const;
    V ort(const Annahme& a, double s) const; double kurs(const Annahme& a, double s) const;
    double neben(const Annahme& a, double s, double ku, double r) const;
    double spurZiel() const; Ziel ziel() const; Ziel fenster(const Annahme& a, double hier) const;
    void nachfahren(const V& o, double seit, double takt);
    void setze(const V& p, double kurs, bool kd);
    void umsetzen(const LocalPlane& n);
    Ring damals(int64_t t) const;
};

/** Drehung des Autos um die Hochachse aus den Rohwerten eines Gyroskops (rad/s) und der Schwerkraft (m/s²), beide in Achsen des Geraets.
 *  Die Einbaulage ist gleichgueltig. Ein Thread schreibt, der Render-Thread liest. */
class Drehsensor {
  public:
    void neu(bool dreh, int64_t t, float x, float y, float z) {
        std::lock_guard<std::mutex> g(mu); if (!std::isfinite(x + y + z)) return;
        if (!dreh) { const double a = sAt ? 1 - std::exp(-klemme(double(t - sAt) / 1000) / 1.0) : 1; sx += (x - sx) * a; sy += (y - sy) * a; sz += (z - sz) * a; sAt = t; return; }
        const double n = std::sqrt(sx * sx + sy * sy + sz * sz); if (!sAt || t - sAt > 1000 || n < 7 || n > 12) return;
        grad = float(-(x * sx + y * sy + z * sz) / n * 57.29578); at = t;   // ruhend zeigt die Messung nach oben; dagegen linksherum positiv
    }
    void lies(float& gradProSek, int64_t& t) { std::lock_guard<std::mutex> g(mu); gradProSek = at ? grad : NAN; t = at; }
  private:
    static double klemme(double s) { return std::min(1.0, std::max(0.0, s)); }
    std::mutex mu; double sx = 0, sy = 0, sz = 0; int64_t sAt = 0, at = 0; float grad = 0;
};
Drehsensor& drehsensor();

/** Die Ortung des Cockpits (Render-Thread): speist sich aus homePos(), CAN und dem Strassennetz. */
Ortung& ortung();
/** Einmal je Bild, vor Karte und 3D-Fenster. rueck: echtes Rueckwaertssignal. */
void ortungBild(int64_t now, bool rueck);
/** Gelerntes ueber den Neustart: Java laedt den Text beim Start und speichert ihn ab und zu. Nur Lenkrad und Tacho, kein Ort. */
void ortungLaden(const std::string& s); std::string ortungGelernt();

}  // namespace k706
