#pragma once

// Spots a driver that calls back far less often than its rate and buffer size require. Such a stream drops
// audio but counts no underrun, because the missing callbacks never happen.

#include <cstdint>

namespace dsptb {

inline uint64_t expectedCallbacks(double seconds, uint32_t sampleRate, uint32_t bufferFrames) {
    if (seconds <= 0.0 || bufferFrames == 0)
        return 0;
    return static_cast<uint64_t>(seconds * sampleRate / bufferFrames);
}

// True below 80 % of the expected count: a healthy driver loses a few to start-up. A run too short to expect
// 20 callbacks is not judged.
inline bool callbacksFallShort(uint64_t callbacks, double seconds, uint32_t sampleRate,
                               uint32_t bufferFrames) {
    const uint64_t expected = expectedCallbacks(seconds, sampleRate, bufferFrames);
    return expected >= 20 && callbacks * 5 < expected * 4;
}

} // namespace dsptb
