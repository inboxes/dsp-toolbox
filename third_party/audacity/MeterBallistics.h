/*
* Audacity: A Digital Audio Editor
*/

// Copied for DSP Toolbox (2026) from audacity/audacity src/audio/internal/audiometer.cpp at be52ddb01954
// (GPL version 3). Changed: only the level ballistics are kept; time comes from the caller instead of Qt
// timers, so the hold is in seconds rather than a count of timer ticks, and the scale ends at -60 dB (-100 there).

#pragma once

#include <algorithm>
#include <cmath>

namespace audacity {

constexpr float decayDbPerSecond = 36.0f;
constexpr float leastDb = -60.0f;

struct LevelState {
    float db = leastDb;
    float hangover = 0.0f; // seconds the level still holds before it falls
};

inline void decay(LevelState& level, float seconds) {
    if (level.hangover <= 0.0f) {
        level.db = std::max(level.db - decayDbPerSecond * seconds, leastDb);
    } else {
        level.hangover -= seconds;
    }
}

inline void maybeBumpUp(LevelState& level, float newLinValue, float hangover) {
    const float newDb = newLinValue > 0.0f ? 20.0f * std::log10(newLinValue) : leastDb;
    if (level.db < newDb) {
        level.db = newDb;
        level.hangover = hangover;
    }
}

} // namespace audacity
