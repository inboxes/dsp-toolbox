/**********************************************************************

   Audacity: A Digital Audio Editor
   Audacity(R) is copyright (c) 1999-2012 Audacity Team.
   License: GPL v2 or later.  See License.txt.

   Resample.cpp
   Dominic Mazzoni, Rob Sykes, Vaughan Johnson

**********************************************************************/

// Copied for DSP Toolbox (2026) from audacity/audacity au3/libraries/au3-math at be52ddb01954, used under
// GPL version 3. Changed: the preference settings and wxWidgets types are gone, so the quality is fixed at
// Audacity's default ("Best") and the constructor takes no method flag.

#pragma once

#include <cstddef>
#include <memory>
#include <utility>

struct soxr;
extern "C" void soxr_delete(soxr*);
struct soxr_deleter {
    void operator()(soxr* p) const {
        if (p) {
            soxr_delete(p);
        }
    }
};
using soxrHandle = std::unique_ptr<soxr, soxr_deleter>;

class Resample final {
public:
    // dMinFactor and dMaxFactor specify the range of factors (output rate / input rate) for variable-rate
    // resampling. For constant-rate, pass the same value for both.
    Resample(const double dMinFactor, const double dMaxFactor);

    Resample(Resample&&) noexcept = default;
    Resample& operator=(Resample&&) noexcept = default;

    Resample(const Resample&) = delete;
    Resample& operator=(const Resample&) = delete;

    bool Valid() const { return mHandle != nullptr; }

    // Reads mono samples from inBuffer and writes converted samples to outBuffer, stopping when either is
    // exhausted or at a convenient block end, unless lastFlag asks to empty the converter. Returns the number
    // of input samples consumed and the number of output samples created.
    std::pair<size_t, size_t> Process(double factor, const float* inBuffer, size_t inBufferLen, bool lastFlag,
                                      float* outBuffer, size_t outBufferLen);

protected:
    soxrHandle mHandle; // constant-rate or variable-rate resampler (XOR per instance)
    bool mbWantConstRateResampling;
};
