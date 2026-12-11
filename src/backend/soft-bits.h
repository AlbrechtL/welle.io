/******************************************************************************\
 * Description:
 * Soft bits of the differential demodulation: scales the phase differences
 * of the carriers of a symbol to the range of the soft bits, weighted with
 * the amplitude of the carrier (see OfdmDecoder::decodeDifferential()).
 *
 * The scaling needs a square root and a division for every carrier, which is
 * slow on a small in-order core (Cortex-A53). On AArch64 four carriers are
 * scaled at once with NEON, with a reciprocal square root estimate that is
 * refined with two Newton steps. Other targets use the plain C++ loop.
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
#ifndef SOFT_BITS_H
#define SOFT_BITS_H

#include <cstdint>

#include "dab-constants.h"

// Splits the real and the imaginary part of the count phase differences and
// scales them with the square root of the carrier amplitude relative to the
// mean amplitude of all carriers, so that carriers in a notch of the channel
// or with interference get smaller soft bits:
//
//   norm  = (|re| + |im|) * meanNorm
//   scale = norm > 0 ? 127 / sqrt(norm) : 0
//   re[i] = clamp(-real(diffs[i]) * scale, -127, 127)   (rounded towards 0)
//   im[i] = clamp(-imag(diffs[i]) * scale, -127, 127)
//
// The NEON version may differ from the C++ version by one in the last
// place of a soft bit (the reciprocal square root estimate is not exactly
// rounded).
void scaleSoftBits(const DSPCOMPLEX* diffs, int32_t count, DSPFLOAT meanNorm,
                   softbit_t* re, softbit_t* im);

#endif
