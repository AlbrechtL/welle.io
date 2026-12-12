/******************************************************************************\
 * Description:
 * Frequency shifter of the OFDM processor, see frequency-shifter.h.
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

#include <cmath>
#include <cstddef>

#include "frequency-shifter.h"

// MSVC does not define __aarch64__ / __ARM_NEON, but it has the AArch64
// NEON intrinsics on ARM64
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(_M_ARM64)
#  include <arm_neon.h>
#  define WELLE_SHIFTER_NEON 1
#elif defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_X64))
#  include <emmintrin.h>
#  define WELLE_SHIFTER_SSE2 1
#endif

// The phasor is pulled back to magnitude 1 every normalizeInterval samples,
// not only at the end of a rotate() call: rounding errors in the step make
// |phasor| drift by a few 1e-8 per sample, and without this the result would
// depend on how the samples are cut into calls (about 1.5e-3 after 50 000
// samples in one call on the scalar path). One Newton step per 256 samples
// is negligible.
static const int32_t normalizeInterval = 256;

#if defined(WELLE_SHIFTER_SSE2)
// Multiply two interleaved complex values by two phasors:
// value = [re0, im0, re1, im1], phasor = [pr0, pi0, pr1, pi1].
static inline __m128 cmul2(__m128 value, __m128 phasor)
{
    const __m128 pr = _mm_shuffle_ps(phasor, phasor, _MM_SHUFFLE(2, 2, 0, 0));
    const __m128 pi = _mm_shuffle_ps(phasor, phasor, _MM_SHUFFLE(3, 3, 1, 1));
    const __m128 swapped = _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 3, 0, 1));
    const __m128 cross = _mm_mul_ps(swapped, pi);
    // re * pr - im * pi, im * pr + re * pi: the real lanes (0 and 2) of
    // cross = [im * pi, re * pi, ...] are subtracted
    const __m128 sign = _mm_castsi128_ps(_mm_set_epi32(
            0, static_cast<int>(0x80000000u),
            0, static_cast<int>(0x80000000u)));
    return _mm_add_ps(_mm_mul_ps(value, pr), _mm_xor_ps(cross, sign));
}

// Pull the magnitudes of two interleaved phasors back to 1 (one Newton step
// of 1 / sqrt): phasors = [re0, im0, re1, im1]
static inline __m128 normalize2(__m128 phasors)
{
    const __m128 sq = _mm_mul_ps(phasors, phasors);
    const __m128 mag2 = _mm_add_ps(
            sq, _mm_shuffle_ps(sq, sq, _MM_SHUFFLE(2, 3, 0, 1)));
    const __m128 gain = _mm_sub_ps(_mm_set1_ps(1.5f),
                                   _mm_mul_ps(_mm_set1_ps(0.5f), mag2));
    return _mm_mul_ps(phasors, gain);
}
#endif

void FrequencyShifter::reset()
{
    *this = FrequencyShifter{};
}

void FrequencyShifter::setShift(int32_t hz)
{
    if (hz == shiftHz)
        return;
    // The steps are computed in double precision and rounded once, so that
    // step^4 is as exact as step^1
    const double angle = -2.0 * M_PI * hz / INPUT_RATE;
    for (int k = 0; k < 4; k++) {
        stepRe[k] = static_cast<float>(std::cos((k + 1) * angle));
        stepIm[k] = static_cast<float>(std::sin((k + 1) * angle));
    }
    shiftHz = hz;
}

// Pull the magnitude back to 1 (one Newton step of 1 / sqrt)
static inline void normalizePhasor(float& re, float& im)
{
    const float gain = 1.5f - 0.5f * (re * re + im * im);
    re *= gain;
    im *= gain;
}

// The plain C++ loop: advance the phasor and multiply one sample at a time,
// from index begin to count - 1. It is the tail of the vector loops and, on
// targets without NEON or SSE2, the whole shift; rotateScalar() runs it as a
// reference on every target.
static void rotatePlain(float* iq, std::size_t begin, std::size_t count,
                        float& re, float& im, float sr, float si)
{
    for (std::size_t i = begin; i < count; i++) {
        const float nr = re * sr - im * si;
        im = re * si + im * sr;
        re = nr;
        const float x = iq[2 * i], y = iq[2 * i + 1];
        iq[2 * i]     = x * re - y * im;
        iq[2 * i + 1] = x * im + y * re;
        if (((i + 1) & (normalizeInterval - 1)) == 0)
            normalizePhasor(re, im);
    }
}

void FrequencyShifter::rotate(DSPCOMPLEX* samples, int32_t sampleCount)
{
    if (sampleCount <= 0)
        return;
    const std::size_t count = sampleCount;
    // std::complex<float> is layout compatible with float[2]
    float* iq = reinterpret_cast<float*>(samples);
    // (re, im) is the phasor of the previous sample
    float re = phasorRe, im = phasorIm;
    const float sr = stepRe[0], si = stepIm[0];
    std::size_t i = 0;

#if defined(WELLE_SHIFTER_NEON) || defined(WELLE_SHIFTER_SSE2)
    if (count >= 4) {
        // One phasor per sample is a chain of dependent multiplications,
        // which leaves an in-order core mostly idle. Four phasors for the
        // next four samples run in parallel instead and advance by step^4
        // for every group of four samples.
        float lr[4], li[4];
        for (int k = 0; k < 4; k++) {
            lr[k] = re * stepRe[k] - im * stepIm[k];
            li[k] = re * stepIm[k] + im * stepRe[k];
        }
        const float s4r = stepRe[3], s4i = stepIm[3];
#if defined(WELLE_SHIFTER_NEON)
        const float32x4_t vs4r = vdupq_n_f32(s4r);
        const float32x4_t vs4i = vdupq_n_f32(s4i);
        float32x4_t vr = vld1q_f32(lr), vi = vld1q_f32(li);
        for (; i + 4 <= count; i += 4) {
            // de-interleave: val[0] = 4 x re, val[1] = 4 x im
            const float32x4x2_t x = vld2q_f32(iq + 2 * i);
            float32x4x2_t y;
            y.val[0] = vmlsq_f32(vmulq_f32(x.val[0], vr), x.val[1], vi);
            y.val[1] = vmlaq_f32(vmulq_f32(x.val[0], vi), x.val[1], vr);
            vst2q_f32(iq + 2 * i, y);
            const float32x4_t nr = vmlsq_f32(vmulq_f32(vr, vs4r), vi, vs4i);
            vi = vmlaq_f32(vmulq_f32(vr, vs4i), vi, vs4r);
            vr = nr;
            if (((i + 4) & (normalizeInterval - 1)) == 0) {
                const float32x4_t mag2 = vaddq_f32(vmulq_f32(vr, vr),
                                                   vmulq_f32(vi, vi));
                const float32x4_t gain = vsubq_f32(
                        vdupq_n_f32(1.5f),
                        vmulq_f32(vdupq_n_f32(0.5f), mag2));
                vr = vmulq_f32(vr, gain);
                vi = vmulq_f32(vi, gain);
            }
        }
        // Lane 0 is the phasor of the next sample: step back by one
        const float a = vgetq_lane_f32(vr, 0), b = vgetq_lane_f32(vi, 0);
#else
        const __m128 step4 = _mm_set_ps(s4i, s4r, s4i, s4r);
        __m128 p0 = _mm_set_ps(li[1], lr[1], li[0], lr[0]);
        __m128 p1 = _mm_set_ps(li[3], lr[3], li[2], lr[2]);
        for (; i + 4 <= count; i += 4) {
            const __m128 x0 = _mm_loadu_ps(iq + 2 * i);
            const __m128 x1 = _mm_loadu_ps(iq + 2 * i + 4);
            _mm_storeu_ps(iq + 2 * i, cmul2(x0, p0));
            _mm_storeu_ps(iq + 2 * i + 4, cmul2(x1, p1));
            p0 = cmul2(p0, step4);
            p1 = cmul2(p1, step4);
            if (((i + 4) & (normalizeInterval - 1)) == 0) {
                p0 = normalize2(p0);
                p1 = normalize2(p1);
            }
        }
        // Lane 0 is the phasor of the next sample: step back by one
        const float a = _mm_cvtss_f32(p0);
        const float b = _mm_cvtss_f32(
                _mm_shuffle_ps(p0, p0, _MM_SHUFFLE(1, 1, 1, 1)));
#endif
        // multiply with the conjugate of the step
        re = a * sr + b * si;
        im = b * sr - a * si;
    }
#endif

    rotatePlain(iq, i, count, re, im, sr, si);

    // Pull the magnitude back to 1 (one Newton step of 1 / sqrt), so that
    // rounding errors don't add up over minutes of samples
    normalizePhasor(re, im);
    phasorRe = re;
    phasorIm = im;
}

void FrequencyShifter::rotateScalar(DSPCOMPLEX* samples, int32_t count)
{
    if (count <= 0)
        return;
    float* iq = reinterpret_cast<float*>(samples);
    float re = phasorRe, im = phasorIm;
    rotatePlain(iq, 0, count, re, im, stepRe[0], stepIm[0]);
    normalizePhasor(re, im);
    phasorRe = re;
    phasorIm = im;
}

// Sum of |re| + |im| of count samples
static float sumAbs(const float* f, std::size_t total)
{
    std::size_t k = 0;
    float sum = 0.0f;
#if defined(WELLE_SHIFTER_NEON)
    float32x4_t acc = vdupq_n_f32(0.0f);
    for (; k + 4 <= total; k += 4)
        acc = vaddq_f32(acc, vabsq_f32(vld1q_f32(f + k)));
    sum = vaddvq_f32(acc);
#elif defined(WELLE_SHIFTER_SSE2)
    const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
    __m128 acc = _mm_setzero_ps();
    for (; k + 4 <= total; k += 4)
        acc = _mm_add_ps(acc, _mm_and_ps(_mm_loadu_ps(f + k), absMask));
    __m128 tmp = _mm_add_ps(acc, _mm_shuffle_ps(acc, acc, _MM_SHUFFLE(1, 0, 3, 2)));
    tmp = _mm_add_ps(tmp, _mm_shuffle_ps(tmp, tmp, _MM_SHUFFLE(2, 3, 0, 1)));
    sum = _mm_cvtss_f32(tmp);
#endif
    for (; k < total; k++)
        sum += std::abs(f[k]);
    return sum;
}

float updateSignalLevel(float level, const DSPCOMPLEX* samples, int32_t count)
{
    if (count <= 0)
        return level;
    const double weight = 0.00001;
    const float sum = sumAbs(reinterpret_cast<const float*>(samples),
                             2 * static_cast<std::size_t>(count));
    // keep = (1 - weight)^count, computed in double precision
    const double keep = std::exp(count * std::log1p(-weight));
    return float(keep * level + (1.0 - keep) * (double(sum) / count));
}
