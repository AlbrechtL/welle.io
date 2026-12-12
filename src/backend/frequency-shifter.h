/******************************************************************************\
 * Description:
 * Frequency shifter of the OFDM processor: multiplies the samples with a
 * rotating phasor exp(-j 2 pi f n / INPUT_RATE) for a shift f in whole Hz.
 *
 * It replaces a lookup in a table of INPUT_RATE (2 048 000) complex values,
 * which needed 16 MB per receiver, about two million sin/cos calls at start
 * and missed the cache on nearly every sample on small cores. The phasor is
 * advanced by one complex multiplication per sample. To avoid a serial chain
 * of dependent multiplications, four phasors run in parallel (NEON on
 * AArch64, SSE2 on x86-64, plain C++ elsewhere), each advanced by the fourth
 * power of the step.
 *
 * updateSignalLevel() belongs to the same loop over the samples: it folds a
 * block of shifted samples into the slow running average of the signal level
 * (OFDMProcessor::sLevel) with the same SIMD instructions.
 *
 * The phase continues across calls and across changes of the shift, like the
 * running table index it replaces. The phasor magnitude is pulled back to 1
 * every 256 samples and at the end of every call, so it stays 1 however the
 * samples are cut into calls. The single precision step has a rounding error
 * of at most a few 1e-8 rad per sample, which is a frequency error of about
 * 0.01 Hz, far below the resolution of the frequency correction. Because of
 * it the phase still depends slightly on the cut: the scalar loop (calls of
 * fewer than four samples, the tail of a call) advances by step, the vector
 * loops by step^4, and the two round differently (up to about 1e-3 rad after
 * 50 000 samples at 250 kHz).
 *
 * This file was generated with the help of an AI assistant
 * (Oh my Pi with DeepSeek V4.1 Flash).
 *
 ******************************************************************************
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free Software
 * Foundation; either version 2 of the License, or (at your option) any later
 * version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program; if not, write to the Free Software Foundation, Inc.,
 * 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA
 *
\******************************************************************************/
#ifndef FREQUENCY_SHIFTER_H
#define FREQUENCY_SHIFTER_H

#include <cstdint>

#include "dab-constants.h"

class FrequencyShifter {
public:
    // Phase 0 (phasor 1), no shift
    void reset();

    // Shift the signal by -hz Hz (INPUT_RATE is the sample rate): the sample
    // n after this call is multiplied with exp(-j 2 pi hz n / INPUT_RATE).
    // The phase of the phasor is kept.
    void setShift(int32_t hz);

    // Shift count samples in place
    void rotate(DSPCOMPLEX* samples, int32_t count);

    // Shift count samples in place with the plain C++ loop, whatever rotate()
    // uses on this target. Lets the tests run the scalar path on every build
    // and compare it with the vector paths.
    void rotateScalar(DSPCOMPLEX* samples, int32_t count);

private:
    // Phasor of the last sample that was shifted, |phasor| is 1 (up to
    // rounding). Interleaved re, im like the samples.
    float phasorRe = 1.0f;
    float phasorIm = 0.0f;
    // step^1 .. step^4 of the current shift
    float stepRe[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float stepIm[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    int32_t shiftHz = 0;
};

// The signal level is a running average of |I| + |Q| with a weight of 1e-5
// per sample. Folds count samples into it at once: the old level decays with
// the exact factor (1 - 1e-5)^count, the new samples enter with their mean,
// so that a constant signal keeps its level exactly. Every sample of the
// block gets the same weight instead of 1e-5 * (1 - 1e-5)^(samples after
// it); the weights differ by at most 1 - (1 - 1e-5)^count, which is 2.5 % for
// a block of 2552 samples (T_s of mode I).
float updateSignalLevel(float level, const DSPCOMPLEX* samples, int32_t count);

#endif
