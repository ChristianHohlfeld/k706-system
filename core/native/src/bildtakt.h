// 2.22.5 Bildtakt: die Bewegung laeuft im Takt des Displays, nicht nach der Uhr beim Zeichnen.
//
// Bis 2.22.4 entstanden 3D-Welt und Karte hoechstens 30-mal je Sekunde, und die Schritte der Bewegung nahmen feste 60 Hz an. Das Display
// des K706 laeuft aber mit rund 58 Hz (v2.5-cockpit.md): Der Unterschied sammelte sich an und wurde alle paar Bilder auf einmal
// nachgeholt – im Pruefstand Schritte bis 45 cm daneben. Regeln:
//  T-1 Jedes Bild gilt fuer einen Displaytakt. Der Schritt der Bewegung ist der Abstand dieser Takte (Zeit des Choreographers), gleich
//      wie lange das Zeichnen dauert und wann es beginnt.
//  T-2 In Fahrt entsteht zu jedem Takt ein neues Bild der Welt und der Karte.
//  T-3 Gelingt das nicht gleichmaessig oder wird das Geraet warm, entsteht gleichmaessig jedes zweite (das ist der Takt bis 2.22.4). Nach
//      einer Frist wird der volle Takt wieder versucht; scheitert er erneut, verdoppelt sich die Frist.
//  T-4 Vom Takt bis aufs Display gelten 50 ms. Die Messung am Fenster (EGL_ANDROID_get_frame_timestamps, 2.22.5 und 2.22.6) ist seit
//      2.22.7 ausgebaut (Flackern auf dem Radio, docs/v2.22.7-flackern.md); gezeigt() bleibt fuer eine spaetere Messung.
//  T-5 (2.22.8) Auf dem Radio gilt immer jedes zweite Bild (rund 30 je Sekunde, gleichmaessig): Der volle Takt verdoppelt die Last, und das
//      Radio wurde damit zu langsam (docs/v2.22.8-last.md). T-2 und T-3 gelten nur nach voll(true), derzeit nur im Test.
// Reine Rechnung ohne GL und Uhr; nur der Render-Thread benutzt sie. Test: core/native/test/unit_takt.inc.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace k706 {

class Bildtakt {
  public:
    static constexpr double P60 = 1e9 / 60; static constexpr double VORHALT_S = .05;   // ohne Messung: drei Takte
    static constexpr int FENSTER = 120, ZU_VIEL = 15;             // Bilder je Urteil; so viele verpasste Takte darin heissen: zu schnell
    static constexpr int64_t FRIST0 = 15000000000LL, FRIST_MAX = 240000000000LL, GUT = 60000000000LL;
    static constexpr float WARM = 76, KUEHL = 70;                 // Grad C; die Welt haelt erst bei 85 an (welt3d)

    /** Beginn eines Bilds. rueckruf: Zeit des Choreographers, jetzt: Uhr (beide CLOCK_MONOTONIC in ns); dicht: das vorige Bild wollte
     *  dieses zum naechstmoeglichen Takt. @return Displaytakt, fuer den dieses Bild gilt. */
    int64_t beginne(int64_t rueckruf, int64_t jetzt, bool dicht) {
        if (rueckruf <= 0 || rueckruf > jetzt + (int64_t)periode_ || jetzt - rueckruf > 1000000000LL) rueckruf = jetzt;
        // Kam der Rueckruf verspaetet an, zaehlt der juengste Takt vor dem Zeichnen
        if (jetzt > rueckruf) rueckruf += (int64_t)(std::floor(double(jetzt - rueckruf) / periode_) * periode_);
        const int64_t d = takt_ ? rueckruf - takt_ : 0;
        if (d < 0 || d > 1000000000LL) { takt_ = rueckruf; n_ = daneben_ = 0; return takt_; }
        if (d > 0) lerne(double(d));
        takt_ = rueckruf; if (dicht && d > 0) urteile(double(d), rueckruf);
        return takt_;
    }
    void temperatur(float c) { if (!std::isfinite(c)) return; if (c >= WARM) warm_ = true; else if (c <= KUEHL) warm_ = false; }
    /** 1: zu jedem Displaytakt ein Bild, 2: zu jedem zweiten (T-3). */
    int teiler() const { return !voll_ || warm_ || takt_ < langsamBis_ ? 2 : 1; }
    /** 2.22.8: Der volle Takt ist nur auf Wunsch an (T-5). */
    void voll(bool an) { voll_ = an; }
    /** Termin des naechsten Bilds der laufenden Bewegung: einen halben Takt vor dem Ziel, damit der Rueckruf genau darauf kommt. */
    int64_t naechstes(int64_t ende, int teil) const { return std::max(takt_ + (int64_t)((teil - .5) * periode_), ende); }
    /** Gemessener Weg eines Bilds: fuer den Takt gezeichnet, zu dieser Zeit auf dem Display. */
    void gezeigt(int64_t takt, int64_t display) {
        const double ms = double(display - takt) / 1e6; if (!(ms > 4 && ms < 120)) return;
        proben_[zahl_++ % PROBEN] = ms; if (zahl_ < PROBEN) return;
        double s[PROBEN]; std::copy(proben_, proben_ + PROBEN, s); std::nth_element(s, s + PROBEN / 2, s + PROBEN);
        const double soll = s[PROBEN / 2] / 1000 + periode_ / 2e9;   // das Display schreibt von oben nach unten: Bildmitte
        vorhalt_ += std::max(-.001, std::min(.001, soll - vorhalt_)); gemessen_ = true;   // hoechstens 1 ms je Messung: kein Schritt im Bild
    }
    int64_t takt() const { return takt_; } double periode() const { return periode_; } double hz() const { return 1e9 / periode_; }
    double vorhalt() const { return vorhalt_; } bool gemessen() const { return gemessen_; }
    int64_t halbe() const { return halbe_; }                      // wie oft auf den halben Takt gewechselt wurde

  private:
    static constexpr int PROBEN = 9;
    void lerne(double d) {
        const double n = std::max(1.0, std::round(d / periode_)), p = d / n;
        if (n <= 3 && std::fabs(p / periode_ - 1) < .05) { periode_ += (p - periode_) * .05; fremd_ = 0; return; }
        // ganz anderes Display (50, 75, 90 Hz): gilt, wenn zwanzig Abstaende hintereinander dasselbe sagen
        if (d < 7e6 || d > 24e6) return;
        if (fremd_ && std::fabs(d / fremdP_ - 1) < .03) { fremdP_ += (d - fremdP_) / ++fremd_; if (fremd_ >= 20) { periode_ = fremdP_; fremd_ = 0; } } else { fremdP_ = d; fremd_ = 1; }
    }
    void urteile(double d, int64_t t) {
        if (teiler() == 2) { n_ = daneben_ = 0; return; }
        if (gutSeit_ == 0 || t < langsamBis_) gutSeit_ = t;
        if (t - gutSeit_ > GUT) frist_ = FRIST0;
        n_++; if (d > 1.5 * periode_) daneben_++;
        if (daneben_ >= ZU_VIEL) { langsamBis_ = t + frist_; frist_ = std::min(FRIST_MAX, frist_ * 2); halbe_++; gutSeit_ = 0; n_ = daneben_ = 0; }
        else if (n_ >= FENSTER) n_ = daneben_ = 0;
    }
    double periode_ = P60, fremdP_ = 0, vorhalt_ = VORHALT_S, proben_[PROBEN] = {};
    int fremd_ = 0, n_ = 0, daneben_ = 0, zahl_ = 0; bool warm_ = false, gemessen_ = false, voll_ = false;
    int64_t takt_ = 0, langsamBis_ = 0, frist_ = FRIST0, gutSeit_ = 0, halbe_ = 0;
};

/** Takt des laufenden Cockpit-Bilds. 0: kein Bild des Displays (Vorschau, Test) – dann zaehlt die Uhr. Nur Render-Thread. */
struct Bildzeit { int64_t takt = 0; double vorhalt = Bildtakt::VORHALT_S; int teiler = 1; };
Bildzeit& bildzeit();

}  // namespace k706
