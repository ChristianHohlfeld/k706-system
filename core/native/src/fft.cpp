#include "fft.h"
#include <cmath>

namespace k706 {

static int pow2(int n) { return n >= 2 && (n & (n - 1)) == 0 ? n : 2; }   // Aufrufer pruefen 2^k; sonst harmlos klein

FftC::FftC(int n_) : n(pow2(n_)), re(n), im(n), cs(n / 2), sn(n / 2), win(n), rev(n) {
    for (int i = 0; i < n / 2; i++) { cs[i] = (float)std::cos(-2 * M_PI * i / n); sn[i] = (float)std::sin(-2 * M_PI * i / n); }
    for (int i = 0; i < n; i++) win[i] = (float)(0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1)));
    int bits = 0; while ((1 << bits) < n) bits++;
    for (int i = 0; i < n; i++) {
        unsigned r = 0, x = (unsigned)i;
        for (int b = 0; b < bits; b++) { r = (r << 1) | (x & 1); x >>= 1; }
        rev[i] = (int)r;
    }
}

void FftC::power(const int16_t* x, float* mag) {
    for (int i = 0; i < n; i++) { int j = rev[i]; re[j] = x[i] * win[i]; im[j] = 0; }
    transform();
    for (int i = 0; i < n / 2; i++) mag[i] = re[i] * re[i] + im[i] * im[i];
}

void FftC::transform() {
    float* R = re.data(); float* I = im.data();
    for (int size = 2; size <= n; size <<= 1) {
        int half = size >> 1, step = n / size;
        for (int i = 0; i < n; i += size) {
            for (int j = 0, k = 0; j < half; j++, k += step) {
                int a = i + j, b = a + half;
                float tr = R[b] * cs[k] - I[b] * sn[k], ti = R[b] * sn[k] + I[b] * cs[k];
                R[b] = R[a] - tr; I[b] = I[a] - ti;
                R[a] += tr; I[a] += ti;
            }
        }
    }
}

float selectK(float* a, int n, int k) {
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        float pv = a[(unsigned)(lo + hi) >> 1];
        int i = lo, j = hi;
        while (i <= j) {
            while (a[i] < pv) i++;
            while (a[j] > pv) j--;
            if (i <= j) { float t = a[i]; a[i] = a[j]; a[j] = t; i++; j--; }
        }
        if (k <= j) hi = j; else if (k >= i) lo = i; else return a[k];
    }
    return a[k];
}

PeakResult analyzePeak(const float* p, int n, int rate) {
    float tmp[101];
    int half = n / 2;
    int lo = 500 * n / rate, hi = 12000 * n / rate, best = -1;
    float bestProm = 0;
    for (int i = lo; i < hi && i + 1 < half; i++) {
        if (p[i] < p[i - 1] || p[i] < p[i + 1]) continue;
        int a = i - 50 > 1 ? i - 50 : 1, b = i + 50 < half - 1 ? i + 50 : half - 1, m = b - a;
        for (int q = 0; q < m; q++) tmp[q] = p[a + q];
        float med = selectK(tmp, m, m / 2);
        float prom = (float)(10 * std::log10((p[i] + 1e-9f) / (med + 1e-9f)));
        if (prom > bestProm) { bestProm = prom; best = i; }
    }
    return {best, bestProm};
}

}  // namespace k706
