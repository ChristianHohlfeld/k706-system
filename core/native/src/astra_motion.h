#pragma once
// K706 P3.2 · C++17 · ein Zustand pro Cockpit, Zeit in Sekunden.
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace k706 { namespace astra {
enum class Theme { V, P, F, Vektor=P }; // Slot 1 bleibt kompatibel
enum class Pedal { Unknown, Released, Pressed };
using Value = std::optional<double>;

struct Input {
    double dt = 0.0;                    // monotone Zeit seit dem letzten Aufruf
    Value kmh, rpm, fill, ax, ay;        // fill 0..1, ax vorwärts, ay rechts in m/s²
    std::optional<int> gear;             // R = -1, unbekannt = nullopt
    Pedal pedal = Pedal::Unknown;
    bool estimated = false;
    bool shiftConfirmed = false;         // genau einmal auf der neuen Gangprobe
    bool externalPose = true;            // true, wenn die Engine den Weg vorgibt
};

struct Frame {
    Value kmh, rpm, rpmBar, fill;
    std::optional<int> gear;
    Pedal pedal = Pedal::Unknown;
    bool estimated = false;
    double accent = 0.0, deltaMetres = 0.0;
    double shinePosition = 0.0, shineAlpha = 0.0;
    std::array<double,17> liquidY{};     // Anteil H ab Oberkante, nur bei fill nutzen
    bool animate = false;                // nur Bedarf lokaler Effekte
};

class Motion {
    struct Tuning { double shift, rpmTau, amplitude, decay; };
    static constexpr Tuning tune(Theme t) noexcept {
        if (t == Theme::P) return {0.210, 0.070, 0.079, 0.35};
        if (t == Theme::F) return {0.150, 0.045, 0.080, 0.35};
        return {0.240, 0.065, 0.090, 0.38};
    }
    static Value valid(Value x, double lo, double hi) noexcept {
        if (!x || !std::isfinite(*x) || *x < lo || *x > hi) return {};
        return x;
    }
    static double sat(double x) noexcept { return std::clamp(x,-1.0,1.0); }

    Theme theme_;
    Tuning cfg_;
    bool started_ = false, previousExternal_ = true;
    Value lastKmh_, lastRpm_;
    std::optional<int> lastGear_;
    double bar_ = 0.0, stable_ = 0.0, shiftAge_ = 1.0;
    double x_ = 0.0, v_ = 0.0, still_ = 0.0;

    void liquid(Frame& f, double h, double q, bool moving) noexcept {
        constexpr double w = 8.796459430051420; // 2 pi * 1.4
        still_ = moving ? 0.0 : std::min(1.30, still_ + h);
        if (!f.fill || !f.kmh || still_ >= 1.30 - 1e-9) {
            x_ = v_ = 0.0;
        } else if (x_ != q || v_ != 0.0) {
            const double lambda = 1.0 / cfg_.decay;
            const double z = x_ - q, e = std::exp(-lambda*h);
            const double c = std::cos(w*h), s = std::sin(w*h);
            x_ = q + e * (z*c + (v_ + lambda*z)*s/w);
            v_ = e * (v_*c - (lambda*v_ + (w*w + lambda*lambda)*z)*s/w);
            if (std::abs(x_-q) + std::abs(v_/w) < 0.0001) {
                x_ = q;
                v_ = 0.0;
            }
        }
        if (!f.fill) return;
        const double level = 1.0 - *f.fill;
        const double amp = std::min({cfg_.amplitude, *f.fill, level});
        if (amp == 0.0 || (x_ == 0.0 && v_ == 0.0)) {
            f.liquidY.fill(level);
            return;
        }
        // sin(2 pi i/16) vorab berechnet
        static constexpr double wave[17] = {
            0,.382683432365,.707106781187,.923879532511,1,.923879532511,
            .707106781187,.382683432365,0,-.382683432365,-.707106781187,
            -.923879532511,-1,-.923879532511,-.707106781187,-.382683432365,0
        };
        double mean = 0.0, peak = 1.0;
        for (int i=0; i<=16; ++i) {
            const double a = sat(x_)*(i/8.0-1.0) + 0.26*sat(v_/w)*wave[i];
            f.liquidY[i] = a;
            mean += (i==0 || i==16 ? 0.5 : 1.0) * a / 16.0;
        }
        for (double a : f.liquidY) peak = std::max(peak,std::abs(a-mean));
        for (double& a : f.liquidY) a = level + (a-mean)*(amp/peak);
        f.animate |= x_ != q || v_ != 0.0;
    }
public:
    explicit Motion(Theme t) noexcept : theme_(t), cfg_(tune(t)) {}

    Frame step(const Input& a) noexcept {
        const bool sync = !started_ || !std::isfinite(a.dt) || a.dt < 0 || a.dt > 0.25;
        if (sync) *this = Motion(theme_);
        const double h = sync ? 0.0 : a.dt;
        Frame f;
        f.kmh = valid(a.kmh,0.0,999.0);
        f.rpm = valid(a.rpm,0.0,99999.0);
        f.fill = valid(a.fill,0.0,1.0);
        f.pedal = a.pedal;
        const bool moving = f.kmh && *f.kmh > 0.0;
        if (f.kmh) {
            const double t = std::min(1.0,*f.kmh/100.0);
            f.accent = t*t*(3.0-2.0*t);
            if (lastKmh_ && !a.externalPose && !previousExternal_)
                f.deltaMetres = (*lastKmh_ + *f.kmh) * h / 7.2;
        }
        // Nur den Balken filtern, niemals Text, Pedal oder Gang verzögern.
        if (f.rpm) {
            stable_ = lastRpm_ == f.rpm ? std::min(0.40,stable_+h) : 0.0;
            if (!lastRpm_ || stable_ >= 0.40 - 1e-9) bar_ = *f.rpm;
            else bar_ += (*f.rpm-bar_)*(-std::expm1(-h/cfg_.rpmTau));
            if (std::abs(*f.rpm-bar_) < 0.1) bar_ = *f.rpm;
            f.rpmBar = bar_;
            f.animate = bar_ != *f.rpm;
        }
        if (a.gear && (*a.gear == -1 || (*a.gear >= 1 && *a.gear <= 9 &&
                                        (moving || (!f.kmh && !a.estimated)))))
            f.gear = a.gear;
        f.estimated = f.gear && a.estimated;
        if (!f.gear || !moving) shiftAge_ = cfg_.shift;
        else if (lastGear_ != f.gear)
            shiftAge_ = a.shiftConfirmed && !sync ? 0.0 : cfg_.shift;
        else shiftAge_ = std::min(cfg_.shift,shiftAge_+h);
        if (shiftAge_ < cfg_.shift - 1e-9) {
            const double p = std::clamp(shiftAge_/cfg_.shift,0.0,1.0);
            const double u = 1.0 - p;
            f.shinePosition = theme_ == Theme::P ? 0.0 : 1.0-u*u*u;
            f.shineAlpha = theme_ == Theme::P ? u*u : 4.0*p*u;
            f.animate = true;
        }
        const double ax = valid(a.ax,-30,30).value_or(0.0);
        const double ay = valid(a.ay,-30,30).value_or(0.0);
        liquid(f,h,moving ? sat((ay+0.65*ax)/3.5) : 0.0,moving);
        lastKmh_ = f.kmh;
        lastRpm_ = f.rpm;
        previousExternal_ = a.externalPose;
        lastGear_ = f.gear;
        started_ = true;
        return f;
    }
};
}} // namespace k706::astra
