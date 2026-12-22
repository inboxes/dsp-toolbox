/**********************************************************************

   Audacity: A Digital Audio Editor
   Audacity(R) is copyright (c) 1999-2012 Audacity Team.
   License: GPL v2 or later.  See License.txt.

   Resample.cpp
   Dominic Mazzoni, Rob Sykes, Vaughan Johnson

******************************************************************//**

\class Resample
\brief Interface to libsoxr.

   This class abstracts the interface to different resampling libraries:

      libsoxr, written by Rob Sykes. LGPL.

   Since Audacity always does resampling on mono streams that are
   contiguous in memory, this class doesn't support multiple channels
   or some of the other optional features of some of these resamplers.

*//*******************************************************************/

// Copied and trimmed for DSP Toolbox (2026); see Resample.h.

#include "Resample.h"

#include <soxr.h>

Resample::Resample(const double dMinFactor, const double dMaxFactor) {
    soxr_quality_spec_t q_spec;
    if (dMinFactor == dMaxFactor) {
        mbWantConstRateResampling = true; // constant rate resampling
        q_spec = soxr_quality_spec(SOXR_VHQ, 0);
    } else {
        mbWantConstRateResampling = false; // variable rate resampling
        q_spec = soxr_quality_spec(SOXR_HQ, SOXR_VR);
    }
    mHandle.reset(soxr_create(1, dMinFactor, 1, 0, 0, &q_spec, 0));
}

std::pair<size_t, size_t> Resample::Process(double factor, const float* inBuffer, size_t inBufferLen,
                                            bool lastFlag, float* outBuffer, size_t outBufferLen) {
    size_t idone = 0, odone = 0;
    if (mbWantConstRateResampling) {
        soxr_process(mHandle.get(), inBuffer, (lastFlag ? ~inBufferLen : inBufferLen), &idone, outBuffer,
                     outBufferLen, &odone);
    } else {
        soxr_set_io_ratio(mHandle.get(), 1 / factor, 0);

        inBufferLen = lastFlag ? ~inBufferLen : inBufferLen;
        soxr_process(mHandle.get(), inBuffer, inBufferLen, &idone, outBuffer, outBufferLen, &odone);
    }
    return {idone, odone};
}
