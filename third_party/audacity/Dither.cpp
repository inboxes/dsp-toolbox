/**********************************************************************

  Audacity: A Digital Audio Editor

  Dither.cpp

  Steve Harris
  Markus Meyer

*******************************************************************//*!

\class Dither
\brief

  This class implements various functions for dithering and is derived
  from the dither code in the Ardour project, written by Steve Harris.

*//*******************************************************************/

// Copied and trimmed for DSP Toolbox (2026); see Dither.h.

#include "Dither.h"

#include <cmath>
#include <cstring>

namespace {

// Constants for the noise shaping buffer
constexpr int BUF_SIZE = 8;
constexpr int BUF_MASK = 7;

// Lipshitz's minimally audible FIR
const float SHAPED_BS[] = {2.033f, -2.165f, 1.959f, -1.590f, 0.6149f};

constexpr auto CONVERT_DIV16 = float(1 << 15);

} // namespace

void Dither::Reset() {
    mSeed = 0x1234567u;
    mPhase = 0;
    std::memset(mBuffer, 0, sizeof(float) * BUF_SIZE);
}

float Dither::Noise() {
    mSeed ^= mSeed << 13;
    mSeed ^= mSeed >> 17;
    mSeed ^= mSeed << 5;
    return static_cast<float>(mSeed >> 8) * (1.0f / 16777216.0f) - 0.5f;
}

int16_t Dither::ShapedToInt16(float sample) {
    // Clip first, or a float above 1.0 would blow up the dithering
    sample = sample > 1.0f ? 1.0f : sample < -1.0f ? -1.0f : sample;
    if (sample != sample) { // test for NaN
        sample = 0;         // and do the best we can with it
    }
    sample *= CONVERT_DIV16;

    // Generate triangular dither, +-1 LSB, flat psd
    float r = Noise() + Noise();
    // Run FIR
    float xe = sample + mBuffer[mPhase] * SHAPED_BS[0] + mBuffer[(mPhase - 1) & BUF_MASK] * SHAPED_BS[1] +
               mBuffer[(mPhase - 2) & BUF_MASK] * SHAPED_BS[2] + mBuffer[(mPhase - 3) & BUF_MASK] * SHAPED_BS[3] +
               mBuffer[(mPhase - 4) & BUF_MASK] * SHAPED_BS[4];

    // Accumulate FIR and triangular noise
    float result = xe + r;

    // Roll buffer and store last error
    mPhase = (mPhase + 1) & BUF_MASK;
    mBuffer[mPhase] = xe - std::lrintf(result);

    long x = std::lrintf(result);
    return static_cast<int16_t>(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}
