/*
 *    Copyright (C) 2013
 *    Jan van Katwijk (J.vanKatwijk@gmail.com)
 *    Lazy Chair Computing
 *
 *    This file is part of the Qt-DAB
 *    Qt-DAB is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    Qt-DAB is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with Qt-DAB; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#include    <stdio.h>
#include    <stdlib.h>
#include    "viterbi.h"
#include    <cstring>
// MSVC does not define __aarch64__ / __ARM_NEON, but it has the AArch64
// NEON intrinsics on ARM64
#if (defined(__ARM_NEON) && defined(__aarch64__)) || defined(_M_ARM64)
#  include <arm_neon.h>
#  define WELLE_HAVE_NEON 1
#elif defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_X64))
#  include <emmintrin.h>
#  define WELLE_HAVE_SSE2 1
#endif

#ifdef _WIN32
#  include <intrin.h>
#  include <malloc.h>
#  include <windows.h>
#endif

//  It took a while to discover that the polynomes we used
//  in our own "straightforward" implementation was bitreversed!!
//  The official one is on top.
#define K 7
#define POLYS { 0155, 0117, 0123, 0155}
//#define   POLYS   {109, 79, 83, 109}
// In the reversed form the polys look:
//#define POLYS { 0133, 0171, 0145, 0133 }
//#define POLYS { 91, 121, 101, 91 }

#define METRICSHIFT 0
#define PRECISIONSHIFT  0
#define RENORMALIZE_THRESHOLD   137

/* ADDSHIFT and SUBSHIFT make sure that the thing returned is a byte. */
#if (K-1<8)
#define ADDSHIFT (8-(K-1))
#define SUBSHIFT 0
#elif (K-1>8)
#define ADDSHIFT 0
#define SUBSHIFT ((K-1)-8)
#else
#define ADDSHIFT 0
#define SUBSHIFT 0
#endif


static uint8_t Partab[] =
{ 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1,
  0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0};

//  One could create the table above, i.e. a 256 entry
//  odd-parity lookup table by the following function
//  It is now precomputed
void Viterbi::partab_init()
{
    int16_t i,cnt,ti;

    for (i = 0; i < 256; i++){
        cnt = 0;
        ti = i;
        while (ti != 0) {
            if (ti & 1) cnt++;
            ti >>= 1;
        }
        Partab[i] = cnt & 1;
    }
}

int Viterbi::parity(int x)
{
    /* Fold down to one byte */
    x ^= (x >> 16);
    x ^= (x >> 8);
    return Partab[x];
    //  return parityb(x);
}

static inline
void renormalize(COMPUTETYPE* X, COMPUTETYPE threshold)
{
    int32_t i;

    if (X[0] > threshold) {
        COMPUTETYPE min = X[0];
        for (i = 0; i < NUMSTATES; i++) {
            if (min > X[i])
                min = X[i];
        }

        for (i = 0; i < NUMSTATES; i++) {
            X[i] -= min;
        }
    }
}

//  The main use of the viterbi decoder is in handling the FIC blocks
//  There are (in mode 1) 3 ofdm blocks, giving 4 FIC blocks
//  There all have a predefined length. In that case we use the
//  "fast" (i.e. spiral) code, otherwise we use the generic code
Viterbi::Viterbi(int16_t wordlength)
{
    int polys[RATE] = POLYS;
    int16_t i, state;
#ifdef _WIN32
    uint32_t    size;
#endif

    frameBits = wordlength;
    //  partab_init ();

    // B I G N O T E    The spiral code uses (wordLength + (K - 1) * sizeof ...
    // However, the application then crashes, so something is not OK
    // By doubling the size, the problem disappears. It is not solved though
    // and not further investigation.
#ifdef _WIN32
    size    = 2 * ((wordlength + (K - 1)) / 8 + 1 + 16) & ~0xF;
    data    = (uint8_t *)_aligned_malloc (size, 16);
    size    = 2 * (RATE * (wordlength + (K - 1)) * sizeof(COMPUTETYPE) + 16) & ~0xF;
    symbols = (COMPUTETYPE *)_aligned_malloc (size, 16);
    size    = 2 * (wordlength + (K - 1)) * sizeof (decision_t);
    size    = (size + 16) & ~0xF;
    vp. decisions = (decision_t  *)_aligned_malloc (size, DECISIONALIGN);
#else
    if (posix_memalign ((void**)&data, 16,
                (wordlength + (K - 1))/ 8 + 1)){
        printf("Allocation of data array failed\n");
    }
        if (posix_memalign ((void**)&symbols, 16,
                RATE * (wordlength + (K - 1)) * sizeof(COMPUTETYPE))){
        printf("Allocation of symbols array failed\n");
    }
    if (posix_memalign ((void**)&(vp. decisions),
                DECISIONALIGN,
                2 * (wordlength + (K - 1)) * sizeof (decision_t))){
        printf ("Allocation of vp decisions failed\n");
    }
#endif

    for (state = 0; state < NUMSTATES / 2; state++) {
        for (i = 0; i < RATE; i++) {
            Branchtab[i * NUMSTATES / 2 + state] =
                (polys[i] < 0) ^
                parity((2 * state) & abs (polys[i])) ? 255 : 0;
        }
    }

    init_viterbi (&vp, 0);
}


Viterbi::~Viterbi()
{
#ifdef _WIN32
    _aligned_free (vp. decisions);
    _aligned_free (data);
    _aligned_free (symbols);
#else
    free (vp. decisions);
    free (data);
    free (symbols);
#endif
}

static int maskTable[] = {128, 64, 32, 16, 8, 4, 2, 1};

static inline
uint8_t getbit (uint8_t v, int32_t o)
{
    return  (v & maskTable[o]) ? 1 : 0;
}

//static
//uint8_t getbit (uint8_t v, int32_t o) {
//uint8_t   mask    = 1 << (7 - o);
//  return  (v & mask) ? 1 : 0;
//}

// depends: POLYS, RATE, COMPUTETYPE
//  encode was only used for testing purposes
//void encode (/*const*/ unsigned char *bytes, COMPUTETYPE *symbols, int nbits) {
//int   i, k;
//int   polys[RATE] = POLYS;
//int   sr = 0;
//
//// FIXME: this is slowish
//// -- remember about the padding!
//  for (i = 0; i < nbits + (K - 1); i++) {
//     int b = bytes[i/8];
//     int j = i % 8;
//     int bit = (b >> (7-j)) & 1;
//
//     sr = (sr << 1) | bit;
//     for (k = 0; k < RATE; k++)
//        *(symbols++) = parity(sr & polys[k]);
//  }
//}

//  Note that our DAB environment maps the softbits to -127 .. 127
//  we have to map that onto 0 .. 255

void Viterbi::deconvolve(softbit_t *input, uint8_t *output)
{
    uint32_t    i;

    init_viterbi (&vp, 0);
    for (i = 0; i < (uint16_t)(frameBits + (K - 1)) * RATE; i ++) {
        int16_t temp = ((int16_t)input[i]) + 127;
        if (temp < 0) temp = 0;
        if (temp > 255) temp = 255;
        symbols[i] = temp;
    }

#if defined(WELLE_HAVE_NEON)
    update_viterbi_blk_NEON (&vp, symbols, frameBits + (K - 1));
#elif defined(WELLE_HAVE_SSE2)
    update_viterbi_blk_SSE2 (&vp, symbols, frameBits + (K - 1));
#else
    update_viterbi_blk_GENERIC (&vp, symbols, frameBits + (K - 1));
#endif

    chainback_viterbi (&vp, data, frameBits, 0);

    for (i = 0; i < (uint16_t)frameBits; i ++)
        output[i] = getbit (data[i >> 3], i & 07);
}

/* C-language butterfly */
void Viterbi::BFLY(
        int i,
        int s,
        COMPUTETYPE * syms,
        struct v * vp,
        decision_t * d)
{
    int32_t j, decision0, decision1;
    COMPUTETYPE metric,m0,m1,m2,m3;

    metric =0;
    for (j = 0; j < RATE;j++)
        metric += (Branchtab[i + j * NUMSTATES/2] ^ syms[s*RATE+j]) >>
            METRICSHIFT ;
    metric = metric >> PRECISIONSHIFT;
    const COMPUTETYPE max =
        ((RATE * ((256 - 1) >> METRICSHIFT)) >> PRECISIONSHIFT);

    m0 = vp->old_metrics->t[i] + metric;
    m1 = vp->old_metrics->t[i + NUMSTATES / 2] + (max - metric);
    m2 = vp->old_metrics->t[i] + (max - metric);
    m3 = vp->old_metrics->t[i + NUMSTATES / 2] + metric;

    decision0 = ((int32_t)(m0 - m1)) > 0;
    decision1 = ((int32_t)(m2 - m3)) > 0;

    vp->new_metrics->t[2 * i] = decision0 ? m1 : m0;
    vp->new_metrics->t[2 * i + 1] =  decision1 ? m3 : m2;

    d->w[i/(sizeof(uint32_t)*8/2)+s*(sizeof(decision_t)/sizeof(uint32_t))] |=
        (decision0|decision1<<1) << ((2*i)&(sizeof(uint32_t)*8-1));
}

/* Update decoder with a block of demodulated symbols
 * Note that nbits is the number of decoded data bits, not the number
 * of symbols!
 */
void Viterbi::update_viterbi_blk_GENERIC(
        struct v *vp,
        COMPUTETYPE *syms,
        int16_t nbits)
{
    decision_t *d = (decision_t *)vp->decisions;
    int32_t  s, i;

    for (s = 0; s < nbits; s++) {
        memset (&d[s], 0, sizeof (decision_t));
    }

    for (s = 0; s < nbits; s++) {
        void *tmp;
        for (i = 0; i < NUMSTATES / 2; i++) {
            BFLY (i, s, syms, vp, vp->decisions);
        }

        renormalize (vp->new_metrics -> t, RENORMALIZE_THRESHOLD);
        //     Swap pointers to old and new metrics
        tmp = vp->old_metrics;
        vp->old_metrics = vp -> new_metrics;
        vp->new_metrics = (metric_t *)tmp;
    }
}

#if defined(WELLE_HAVE_NEON)
/* NEON version of update_viterbi_blk_GENERIC. Bit exact with it: the same
 * 32 butterflies per step are computed eight at a time on 16 bit lanes.
 * The decision bits of eight butterflies are gathered without a movemask by
 * zipping the two decision vectors (bit order 2i, 2i+1), narrowing them to
 * bytes, weighting each byte by its bit position and summing horizontally.
 */
void Viterbi::update_viterbi_blk_NEON(
        struct v *vp,
        COMPUTETYPE *syms,
        int16_t nbits)
{
    static const uint8_t weights[16] =
        {1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    const uint8x16_t bitWeights = vld1q_u8(weights);
    const uint16x8_t maxMetric = vdupq_n_u16(RATE * 255);
    uint16x8_t branch[RATE][NUMSTATES / 16];
    for (int j = 0; j < RATE; j++)
        for (int c = 0; c < NUMSTATES / 16; c++)
            branch[j][c] = vld1q_u16(&Branchtab[j * NUMSTATES / 2 + 8 * c]);

    decision_t *d = (decision_t *)vp->decisions;
    for (int32_t s = 0; s < nbits; s++) {
        const uint16x8_t sym0 = vdupq_n_u16(syms[s * RATE + 0]);
        const uint16x8_t sym1 = vdupq_n_u16(syms[s * RATE + 1]);
        const uint16x8_t sym2 = vdupq_n_u16(syms[s * RATE + 2]);
        const uint16x8_t sym3 = vdupq_n_u16(syms[s * RATE + 3]);
        const COMPUTETYPE *oldm = vp->old_metrics->t;
        COMPUTETYPE *newm = vp->new_metrics->t;
        DECISIONTYPE words[NUMSTATES / 32] = {0, 0};

        for (int c = 0; c < NUMSTATES / 16; c++) {
            uint16x8_t metric = vaddq_u16(
                    vaddq_u16(veorq_u16(branch[0][c], sym0), veorq_u16(branch[1][c], sym1)),
                    vaddq_u16(veorq_u16(branch[2][c], sym2), veorq_u16(branch[3][c], sym3)));
            const uint16x8_t inverse = vsubq_u16(maxMetric, metric);
            const uint16x8_t lo = vld1q_u16(oldm + 8 * c);
            const uint16x8_t hi = vld1q_u16(oldm + NUMSTATES / 2 + 8 * c);
            const uint16x8_t m0 = vaddq_u16(lo, metric);
            const uint16x8_t m1 = vaddq_u16(hi, inverse);
            const uint16x8_t m2 = vaddq_u16(lo, inverse);
            const uint16x8_t m3 = vaddq_u16(hi, metric);

            const uint16x8x2_t next = vzipq_u16(vminq_u16(m0, m1), vminq_u16(m2, m3));
            vst1q_u16(newm + 16 * c, next.val[0]);
            vst1q_u16(newm + 16 * c + 8, next.val[1]);

            const uint16x8x2_t chosen = vzipq_u16(vcgtq_u16(m0, m1), vcgtq_u16(m2, m3));
            const uint8x16_t bytes = vandq_u8(
                    vcombine_u8(vmovn_u16(chosen.val[0]), vmovn_u16(chosen.val[1])),
                    bitWeights);
            const uint32_t half = vaddv_u8(vget_low_u8(bytes)) |
                                  (uint32_t)vaddv_u8(vget_high_u8(bytes)) << 8;
            words[c >> 1] |= half << (16 * (c & 1));
        }
        d[s].w[0] = words[0];
        d[s].w[1] = words[1];

        if (newm[0] > RENORMALIZE_THRESHOLD) {
            uint16x8_t low = vld1q_u16(newm);
            for (int c = 1; c < NUMSTATES / 8; c++)
                low = vminq_u16(low, vld1q_u16(newm + 8 * c));
            const uint16x8_t floor = vdupq_n_u16(vminvq_u16(low));
            for (int c = 0; c < NUMSTATES / 8; c++)
                vst1q_u16(newm + 8 * c, vsubq_u16(vld1q_u16(newm + 8 * c), floor));
        }
        metric_t *tmp = vp->old_metrics;
        vp->old_metrics = vp->new_metrics;
        vp->new_metrics = tmp;
    }
}
#endif

#if defined(WELLE_HAVE_SSE2)
/* SSE2 version of update_viterbi_blk_GENERIC, the same algorithm as the NEON
 * version. SSE2 has only signed 16 bit min and compare, but they decide like
 * the unsigned ones of the portable code: the renormalization keeps newm[0]
 * at or below 137 and the spread of the path metrics is bounded by the code
 * memory (6 * 1020), so all metrics stay far below 32768.
 * _mm_movemask_epi8 gathers the decision bits in the order 2i, 2i+1.
 */
void Viterbi::update_viterbi_blk_SSE2(
        struct v *vp,
        COMPUTETYPE *syms,
        int16_t nbits)
{
    const __m128i maxMetric = _mm_set1_epi16(RATE * 255);
    __m128i branch[RATE][NUMSTATES / 16];
    for (int j = 0; j < RATE; j++)
        for (int c = 0; c < NUMSTATES / 16; c++)
            branch[j][c] = _mm_load_si128(
                    (const __m128i *)&Branchtab[j * NUMSTATES / 2 + 8 * c]);

    decision_t *d = (decision_t *)vp->decisions;
    for (int32_t s = 0; s < nbits; s++) {
        const __m128i sym0 = _mm_set1_epi16((short)syms[s * RATE + 0]);
        const __m128i sym1 = _mm_set1_epi16((short)syms[s * RATE + 1]);
        const __m128i sym2 = _mm_set1_epi16((short)syms[s * RATE + 2]);
        const __m128i sym3 = _mm_set1_epi16((short)syms[s * RATE + 3]);
        const COMPUTETYPE *oldm = vp->old_metrics->t;
        COMPUTETYPE *newm = vp->new_metrics->t;
        DECISIONTYPE words[NUMSTATES / 32] = {0, 0};

        for (int c = 0; c < NUMSTATES / 16; c++) {
            const __m128i metric = _mm_add_epi16(
                    _mm_add_epi16(_mm_xor_si128(branch[0][c], sym0), _mm_xor_si128(branch[1][c], sym1)),
                    _mm_add_epi16(_mm_xor_si128(branch[2][c], sym2), _mm_xor_si128(branch[3][c], sym3)));
            const __m128i inverse = _mm_sub_epi16(maxMetric, metric);
            const __m128i lo = _mm_load_si128((const __m128i *)(oldm + 8 * c));
            const __m128i hi = _mm_load_si128((const __m128i *)(oldm + NUMSTATES / 2 + 8 * c));
            const __m128i m0 = _mm_add_epi16(lo, metric);
            const __m128i m1 = _mm_add_epi16(hi, inverse);
            const __m128i m2 = _mm_add_epi16(lo, inverse);
            const __m128i m3 = _mm_add_epi16(hi, metric);

            const __m128i a = _mm_min_epi16(m0, m1);
            const __m128i b = _mm_min_epi16(m2, m3);
            _mm_store_si128((__m128i *)(newm + 16 * c), _mm_unpacklo_epi16(a, b));
            _mm_store_si128((__m128i *)(newm + 16 * c + 8), _mm_unpackhi_epi16(a, b));

            const __m128i d0 = _mm_cmpgt_epi16(m0, m1);
            const __m128i d1 = _mm_cmpgt_epi16(m2, m3);
            const uint32_t half = (uint32_t)_mm_movemask_epi8(_mm_packs_epi16(
                    _mm_unpacklo_epi16(d0, d1), _mm_unpackhi_epi16(d0, d1)));
            words[c >> 1] |= half << (16 * (c & 1));
        }
        d[s].w[0] = words[0];
        d[s].w[1] = words[1];

        if (newm[0] > RENORMALIZE_THRESHOLD) {
            __m128i low = _mm_load_si128((const __m128i *)newm);
            for (int c = 1; c < NUMSTATES / 8; c++)
                low = _mm_min_epi16(low, _mm_load_si128((const __m128i *)(newm + 8 * c)));
            low = _mm_min_epi16(low, _mm_shuffle_epi32(low, _MM_SHUFFLE(1, 0, 3, 2)));
            low = _mm_min_epi16(low, _mm_shuffle_epi32(low, _MM_SHUFFLE(2, 3, 0, 1)));
            low = _mm_min_epi16(low, _mm_shufflelo_epi16(low, _MM_SHUFFLE(2, 3, 0, 1)));
            const __m128i floor = _mm_shuffle_epi32(low, _MM_SHUFFLE(0, 0, 0, 0));
            for (int c = 0; c < NUMSTATES / 8; c++)
                _mm_store_si128((__m128i *)(newm + 8 * c), _mm_sub_epi16(
                        _mm_load_si128((const __m128i *)(newm + 8 * c)), floor));
        }
        metric_t *tmp = vp->old_metrics;
        vp->old_metrics = vp->new_metrics;
        vp->new_metrics = tmp;
    }
}
#endif

//
/* Viterbi chainback */
void Viterbi::chainback_viterbi(
        struct v *vp,
        uint8_t *data, /* Decoded output data */
        int16_t nbits, /* Number of data bits */
        uint16_t endstate) /*Terminal encoder state */
{
    decision_t *d = vp->decisions;

    /* Make room beyond the end of the encoder register so we can
     * accumulate a full byte of decoded data
     */
    endstate = (endstate % NUMSTATES) << ADDSHIFT;
    /* The store into data[] only needs to be done every 8 bits.
     * But this avoids a conditional branch, and the writes will
     * combine in the cache anyway
     */
    d += (K - 1); /* Look past tail */
    while (nbits-- != 0){
        int k;
        //     int l    = (endstate >> ADDSHIFT) / 32;
        //     int m    = (endstate >> ADDSHIFT) % 32;
        k = (d[nbits].w[(endstate >> ADDSHIFT) / 32] >>
                ((endstate>>ADDSHIFT) % 32)) & 1;
        endstate = (endstate >> 1) | (k << (K - 2 + ADDSHIFT));
        data[nbits >> 3] = endstate >> SUBSHIFT;
    }
}

/* Initialize Viterbi decoder for start of new frame */
void Viterbi::init_viterbi(struct v *p, int16_t starting_state)
{
    struct v *vp = p;
    int32_t i;

    for (i = 0; i < NUMSTATES; i++)
        vp->metrics1.t[i] = 63;

    vp->old_metrics = &vp -> metrics1;
    vp->new_metrics = &vp -> metrics2;
    /* Bias known start state */
    vp->old_metrics-> t[starting_state & (NUMSTATES-1)] = 0;
}

