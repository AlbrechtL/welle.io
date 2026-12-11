/******************************************************************************\
 * Description:
 * Soft bits of the differential demodulation, see soft-bits.h.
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

#include <algorithm>
#include <cmath>

#include "soft-bits.h"

// MSVC does not define __aarch64__ / __ARM_NEON, but it has the AArch64
// NEON intrinsics on ARM64
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(_M_ARM64)
#  include <arm_neon.h>
#  define WELLE_SOFTBITS_NEON 1
#endif

void scaleSoftBits(const DSPCOMPLEX* diffs, int32_t count, DSPFLOAT meanNorm,
                   softbit_t* re, softbit_t* im)
{
    int32_t i = 0;
#if defined(WELLE_SOFTBITS_NEON)
    // std::complex<float> is layout compatible with float[2]
    const float* f = reinterpret_cast<const float*>(diffs);
    const float32x4_t vMean = vdupq_n_f32(meanNorm);
    const float32x4_t vZero = vdupq_n_f32(0.0f);
    const float32x4_t vMax = vdupq_n_f32(127.0f);
    const float32x4_t vMin = vdupq_n_f32(-127.0f);
    for (; i + 4 <= count; i += 4) {
        // de-interleave: val[0] = 4 x re, val[1] = 4 x im
        const float32x4x2_t d = vld2q_f32(f + 2 * i);
        const float32x4_t norm = vmulq_f32(
                vaddq_f32(vabsq_f32(d.val[0]), vabsq_f32(d.val[1])), vMean);
        // 1 / sqrt(norm): estimate, then two Newton steps
        float32x4_t inv = vrsqrteq_f32(norm);
        inv = vmulq_f32(inv, vrsqrtsq_f32(vmulq_f32(norm, inv), inv));
        inv = vmulq_f32(inv, vrsqrtsq_f32(vmulq_f32(norm, inv), inv));
        // scale 0 for norm <= 0 (and NaN), where the estimate is infinite
        const uint32x4_t positive = vcgtq_f32(norm, vZero);
        const float32x4_t scale = vreinterpretq_f32_u32(vandq_u32(
                vreinterpretq_u32_f32(vmulq_f32(inv, vMax)), positive));
        // vcvtq_s32_f32 rounds towards zero, like the conversion to int8_t
        const float32x4_t r = vminq_f32(vmaxq_f32(
                vnegq_f32(vmulq_f32(d.val[0], scale)), vMin), vMax);
        const float32x4_t m = vminq_f32(vmaxq_f32(
                vnegq_f32(vmulq_f32(d.val[1], scale)), vMin), vMax);
        const int16x4_t r16 = vmovn_s32(vcvtq_s32_f32(r));
        const int16x4_t m16 = vmovn_s32(vcvtq_s32_f32(m));
        const int8x8_t packed = vmovn_s16(vcombine_s16(r16, m16));
        int8_t out[8];
        vst1_s8(out, packed);
        for (int k = 0; k < 4; k++) {
            re[i + k] = out[k];
            im[i + k] = out[4 + k];
        }
    }
#endif
    for (; i < count; i++) {
        const DSPCOMPLEX r1 = diffs[i];
        const DSPFLOAT norm = (std::abs(real(r1)) + std::abs(imag(r1))) * meanNorm;
        const DSPFLOAT scale = norm > 0 ? 127.0f / std::sqrt(norm) : 0;
        re[i] = std::max(-127.0f, std::min(127.0f, -real(r1) * scale));
        im[i] = std::max(-127.0f, std::min(127.0f, -imag(r1) * scale));
    }
}
