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
 * The phase continues across calls and across changes of the shift, like the
 * running table index it replaces. The single precision step has a rounding
 * error of at most a few 1e-8 rad per sample, which is a frequency error of
 * about 0.01 Hz, far below the resolution of the frequency correction.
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

#endif
