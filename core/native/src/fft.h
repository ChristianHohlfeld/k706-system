// Radix-2-FFT (Port von Fft.java) und Motorgeraeusch-Spitzenanalyse (Kern von EngineSound.run).
#pragma once
#include <vector>
#include <cstdint>

namespace k706 {

class FftC {
  public:
    explicit FftC(int n);
    int n;
    void power(const int16_t* x, float* mag);   // Hann-Fenster, |X|^2 in mag[0..n/2)
    void transform();
    std::vector<float> re, im;
  private:
    std::vector<float> cs, sn, win;
    std::vector<int> rev;
};

/** k-kleinstes Element von a[0..n) (Hoare-Auswahl wie EngineSound.select). */
float selectK(float* a, int n, int k);

/** Staerkster tonaler Peak 500 Hz..12 kHz mit Prominenz gegen den lokalen Median (+-50 Bins). */
struct PeakResult { int bin; float prominenceDb; };
PeakResult analyzePeak(const float* p, int n, int rate);

}  // namespace k706
