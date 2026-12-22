#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace dsptb {

// Windowed-sinc interpolation between samples, for following a second sound card's clock. The kernel is a
// table built in prepare(); reading it is real-time safe. It is flat to about 0.83 of Nyquist (20 kHz at
// 48 kHz) and delays the signal by kTaps / 2 frames.
class SincInterpolator {
public:
    static constexpr int kTaps = 64;

    // `ratio` is input frames per output frame. Above 1 the cutoff moves down so nothing folds back.
    void prepare(double ratio) {
        constexpr double kPi = 3.14159265358979323846, kBeta = 8.0, kCutoff = 0.915;
        const double fc = kCutoff / (ratio > 1.0 ? ratio : 1.0);
        table_.assign(static_cast<size_t>(kPhases + 1) * kTaps, 0.0f);
        for (int p = 0; p <= kPhases; ++p) {
            double row[kTaps], sum = 0.0;
            for (int k = 0; k < kTaps; ++k) {
                const double d = k - (kTaps / 2 - 1) - static_cast<double>(p) / kPhases;
                const double x = kPi * fc * d;
                const double r = d / (kTaps / 2);
                const double window =
                    std::fabs(r) < 1.0 ? besselI0(kBeta * std::sqrt(1.0 - r * r)) / besselI0(kBeta) : 0.0;
                row[k] = (x == 0.0 ? 1.0 : std::sin(x) / x) * window;
                sum += row[k];
            }
            for (int k = 0; k < kTaps; ++k) // unity gain at DC for every phase
                table_[static_cast<size_t>(p) * kTaps + k] = static_cast<float>(row[k] / sum);
        }
    }

    // The value `t` (0 to 1) of the way from x[kTaps/2 - 1] to x[kTaps/2]; x holds kTaps samples.
    float at(const float* x, double t) const noexcept {
        const double scaled = t * kPhases;
        int p = static_cast<int>(scaled);
        p = p < 0 ? 0 : p >= kPhases ? kPhases - 1 : p;
        const float mix = static_cast<float>(scaled - p);
        const float* a = table_.data() + static_cast<size_t>(p) * kTaps;
        const float* b = a + kTaps;
        float ya = 0.0f, yb = 0.0f;
        for (int k = 0; k < kTaps; ++k) {
            ya += a[k] * x[k];
            yb += b[k] * x[k];
        }
        return ya + (yb - ya) * mix;
    }

private:
    static constexpr int kPhases = 512;

    static double besselI0(double x) {
        double sum = 1.0, term = 1.0;
        for (int i = 1; i < 32; ++i) {
            term *= (x * x) / (4.0 * i * i);
            sum += term;
        }
        return sum;
    }

    std::vector<float> table_;
};

} // namespace dsptb
