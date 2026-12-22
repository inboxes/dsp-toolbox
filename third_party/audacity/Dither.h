/**********************************************************************

  Audacity: A Digital Audio Editor

  Steve Harris
  Markus Meyer

**********************************************************************/

// Copied for DSP Toolbox (2026) from audacity/audacity au3/libraries/au3-math at be52ddb01954 (GPL v2 or
// later, used under version 3). Changed: only the noise-shaped float to 16-bit path is kept (Audacity's
// default for high-quality output); no preferences or wxWidgets; the filter state is a member rather than a
// global; the noise comes from a seeded generator instead of rand(), so exports are repeatable.

#pragma once

#include <cstdint>

class Dither {
public:
    Dither() { Reset(); }

    /// Reset state of the dither.
    void Reset();

    /// Noise-shaped dither of one float sample to 16 bit, clipped. Keep one Dither per channel.
    int16_t ShapedToInt16(float sample);

private:
    float Noise(); // white, no dc, -0.5 to 0.5

    uint32_t mSeed;
    int mPhase;
    float mBuffer[8 /* = BUF_SIZE */];
};
