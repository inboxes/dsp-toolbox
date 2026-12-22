#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

namespace dsptb {

struct LevelReading {
    float peak[2] = {0.0f, 0.0f}; // linear
    float rms[2] = {0.0f, 0.0f};  // the loudest block's RMS
};

// Carries levels from the audio thread to the meters. It keeps the loudest block since the last take(), so a
// slow UI frame never misses a peak.
class LevelAccumulator {
public:
    void add(const float* l, const float* r, uint32_t n) noexcept { // audio thread
        const float* channel[2] = {l, r};
        for (int c = 0; c < 2; ++c) {
            float peak = 0.0f, sum = 0.0f;
            for (uint32_t i = 0; i < n; ++i) {
                const float v = std::fabs(channel[c][i]);
                peak = v > peak ? v : peak;
                sum += v * v;
            }
            raise(peak_[c], peak);
            raise(rms_[c], n ? std::sqrt(sum / static_cast<float>(n)) : 0.0f);
        }
    }

    LevelReading take() noexcept { // one reader
        LevelReading out;
        for (int c = 0; c < 2; ++c) {
            out.peak[c] = peak_[c].exchange(0.0f, std::memory_order_relaxed);
            out.rms[c] = rms_[c].exchange(0.0f, std::memory_order_relaxed);
        }
        return out;
    }

private:
    static void raise(std::atomic<float>& held, float value) noexcept {
        float now = held.load(std::memory_order_relaxed);
        // Fails only when the reader took the value meanwhile, so this loop ends after a retry.
        while (value > now && !held.compare_exchange_weak(now, value, std::memory_order_relaxed)) {
        }
    }

    std::atomic<float> peak_[2] = {};
    std::atomic<float> rms_[2] = {};
};

} // namespace dsptb
