/*
 *    Copyright (C) 2018
 *    Matthias P. Braendli (matthias.braendli@mpb.li)
 *
 *    Copyright (C) 2017
 *    Albrecht Lohofener (albrechtloh@gmx.de)
 *
 *    This file is based on SDR-J
 *    Copyright (C) 2010, 2011, 2012, 2013
 *    Jan van Katwijk (J.vanKatwijk@gmail.com)
 *
 *    This file is part of the welle.io.
 *    Many of the ideas as implemented in welle.io are derived from
 *    other work, made available through the GNU general Public License.
 *    All copyrights of the original authors are recognized.
 *
 *    welle.io is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    welle.io is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with welle.io; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#include <cmath>
#include <cstddef>
#if (defined(__ARM_NEON) && defined(__aarch64__))
#  include <arm_neon.h>
#  define WELLE_HAVE_NEON 1
#elif defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_X64))
#  include <emmintrin.h>
#  define WELLE_HAVE_SSE2 1
#endif
#include "ofdm-processor.h"
#include "various/profiling.h"
#include <iostream>
//
#define SEARCH_RANGE        (2 * 36)
#define CORRELATION_LENGTH  24

/**
  * \brief OFDMProcessor
  * The OFDMProcessor class is the driver of the processing
  * of the samplestream.
  * It takes as parameter (a.o) the handler for the
  * input device as well as the interpreters for
  * FIC symbols and for MSC symbols.
  * Local is a class ofdmDecoder that will - as the name suggests -
  * map samples to bits and that will pass on the bits
  * to the interpreters for FIC and MSC
  */


OFDMProcessor::OFDMProcessor(
        InputInterface& inputInterface,
        const DABParams& params,
        RadioControllerInterface& ri,
        MscHandler& msc,
        FicHandler& fic,
        RadioReceiverOptions rro) :
    receiver_options(rro),
    radioInterface(ri),
    input(inputInterface),
    params(params),
    ficHandler(fic),
    tiiDecoder(params, ri),
    T_null(params.T_null),
    T_u(params.T_u),
    T_s(params.T_s),
    T_F(params.T_F),
    phaseRef(params, rro.fftPlacementMethod),
    ofdmDecoder(params, ri, fic, msc),
    fft_handler(params.T_u),
    fft_buffer(fft_handler.getVector())
{
    /**
     * the class phaseReference will take a number of samples
     * and indicate - using some threshold - whether there is
     * a strong correlation or not.
     * It is used to decide on the first non-null sample
     * of the frame.
     * The size of the symbols handed over for inspection
     * is T_u
     */
    /**
     * the ofdmDecoder takes time domain samples, will do an FFT,
     * map the result on (soft) bits and hand over control for handling
     * the decoded symbols
     */

    //  and for the correlation
    refArg.resize(CORRELATION_LENGTH);
    for (int i = 0; i < CORRELATION_LENGTH; i ++)  {
        refArg[i] = arg(phaseRef[(T_u + i) % T_u] *
                conj(phaseRef[(T_u + i + 1) % T_u]));
    }

    correlationVector.resize(SEARCH_RANGE + CORRELATION_LENGTH);
}

OFDMProcessor::~OFDMProcessor()
{
    running = false;

    if (threadHandle.joinable()) {
        threadHandle.join();
    }
}

void OFDMProcessor::restart()
{
    std::clog << "OFDM-processor:restart" << std::endl;

    running = false;
    if (threadHandle.joinable()) {
        threadHandle.join();
    }

    coarseCorrector    = 0;
    fineCorrector      = 0;
    syncBufferIndex    = 0;
    sLevel             = 0;
    oscRe              = 1.0f;
    oscIm              = 0.0f;
    input.restart();
    running            = true;
    threadHandle       = std::thread(&OFDMProcessor::run, this);
}

class InputFailure { };
class NotRunningAnymore { };

#if defined(WELLE_HAVE_SSE2)
//  Multiply two interleaved complex samples by two phasors:
//  value = [re0, im0, re1, im1], phasor = [pr0, pi0, pr1, pi1].
static inline __m128 cmul2(__m128 value, __m128 phasor)
{
    const __m128 pr = _mm_shuffle_ps(phasor, phasor, _MM_SHUFFLE(2, 2, 0, 0));
    const __m128 pi = _mm_shuffle_ps(phasor, phasor, _MM_SHUFFLE(3, 3, 1, 1));
    const __m128 swapped = _mm_shuffle_ps(value, value, _MM_SHUFFLE(2, 3, 0, 1));
    const __m128 cross = _mm_mul_ps(swapped, pi);
    const __m128 sign = _mm_castsi128_ps(_mm_set_epi32(
            static_cast<int>(0x80000000u), 0,
            static_cast<int>(0x80000000u), 0));
    return _mm_add_ps(_mm_mul_ps(value, pr), _mm_xor_ps(cross, sign));
}
#endif

void OFDMProcessor::setShift(int32_t phase)
{
    if (phase == stepPhase)
        return;
    const double angle = -2.0 * M_PI * phase / INPUT_RATE;
    stepRe = static_cast<float>(cos(angle));
    stepIm = static_cast<float>(sin(angle));
    stepPhase = phase;
}

//  Multiply count interleaved I/Q floats by the running phasor, advancing it
//  by one step per sample, then pull its magnitude back to 1.
void OFDMProcessor::rotate(float *iq, int32_t count)
{
    //  (re, im) is the phasor applied to the previous sample.
    float re = oscRe, im = oscIm;
    const float sr = stepRe, si = stepIm;
    int32_t i = 0;
#if defined(WELLE_HAVE_NEON) || defined(WELLE_HAVE_SSE2)
    if (count >= 4) {
        //  The one-sample recurrence is a serial dependency chain, which
        //  leaves an in-order core mostly idle. Run four phasors in parallel
        //  (samples n+1 .. n+4 ahead of the last one) and advance them by
        //  step^4 per group of four samples.
        float lr[4], li[4];
        float pr = re, pi = im;
        for (int k = 0; k < 4; k ++) {
            const float nr = pr * sr - pi * si;
            pi = pr * si + pi * sr;
            pr = nr;
            lr[k] = pr;
            li[k] = pi;
        }
        const float s2r = sr * sr - si * si, s2i = 2.0f * sr * si;
#if defined(WELLE_HAVE_NEON)
        const float32x4_t s4r = vdupq_n_f32(s2r * s2r - s2i * s2i);
        const float32x4_t s4i = vdupq_n_f32(2.0f * s2r * s2i);
        float32x4_t vr = vld1q_f32(lr), vi = vld1q_f32(li);
        for (; i + 4 <= count; i += 4) {
            const float32x4x2_t x = vld2q_f32(iq + 2 * i);
            float32x4x2_t y;
            y.val[0] = vmlsq_f32(vmulq_f32(x.val[0], vr), x.val[1], vi);
            y.val[1] = vmlaq_f32(vmulq_f32(x.val[0], vi), x.val[1], vr);
            vst2q_f32(iq + 2 * i, y);
            const float32x4_t nr = vmlsq_f32(vmulq_f32(vr, s4r), vi, s4i);
            vi = vmlaq_f32(vmulq_f32(vr, s4i), vi, s4r);
            vr = nr;
        }
        //  Lane 0 now holds the phasor of the next sample; step back one.
        const float a = vgetq_lane_f32(vr, 0), b = vgetq_lane_f32(vi, 0);
        re = a * sr + b * si;
        im = b * sr - a * si;
#else
        const float s4r = s2r * s2r - s2i * s2i;
        const float s4i = 2.0f * s2r * s2i;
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
        }
        //  Lane 0 now holds the phasor of the next sample; step back one.
        const float a = _mm_cvtss_f32(p0);
        const float b = _mm_cvtss_f32(
                _mm_shuffle_ps(p0, p0, _MM_SHUFFLE(1, 1, 1, 1)));
        re = a * sr + b * si;
        im = b * sr - a * si;
#endif
    }
#endif
    for (; i < count; i ++) {
        const float nr = re * sr - im * si;
        im = re * si + im * sr;
        re = nr;
        const float x = iq[2 * i], y = iq[2 * i + 1];
        iq[2 * i]     = x * re - y * im;
        iq[2 * i + 1] = x * im + y * re;
    }
    const float gain = 1.5f - 0.5f * (re * re + im * im);
    oscRe = re * gain;
    oscIm = im * gain;
}

/**
 * \brief getSample
 * Profiling shows that getting a sample, together
 * with the frequency shift, is a real performance killer.
 * we therefore distinguish between getting a single sample
 * and getting a vector full of samples
 */

DSPCOMPLEX OFDMProcessor::getSample(int32_t phase)
{
    DSPCOMPLEX temp;
    if (!running)
        throw NotRunningAnymore();
    /// bufferContent is an indicator for the value of ...->Samples ()
    if (bufferContent == 0) {
        bufferContent = input.getSamplesToRead ();
        while ((bufferContent == 0) && running) {
            if (not input.is_ok()) {
                throw InputFailure();
            }
            std::this_thread::sleep_for(std::chrono::microseconds(10));
            bufferContent = input.getSamplesToRead ();
        }
    }

    if (!running)
        throw NotRunningAnymore();
    //
    //  so here, bufferContent > 0
    input.getSamples (&temp, 1);
    bufferContent --;

    //
    //  OK, we have a sample!!
    //  first: adjust frequency. We need Hz accuracy
    setShift(phase);
    rotate(reinterpret_cast<float *>(&temp), 1);
    sLevel      = 0.00001 * l1_norm(temp) + (1 - 0.00001) * sLevel;
#define N   5
    sampleCnt   ++;
    if (++ sampleCnt > INPUT_RATE / N) {
        radioInterface.onFrequencyCorrectorChange(
                fineCorrector, coarseCorrector);
        sampleCnt = 0;
    }
    return temp;
}

void OFDMProcessor::getSamples(DSPCOMPLEX *v, int16_t n, int32_t phase)
{
    if (!running)
        throw NotRunningAnymore();
    if (n > bufferContent) {
        bufferContent = input.getSamplesToRead ();
        while ((bufferContent < n) && running) {
            if (not input.is_ok()) {
                throw InputFailure();
            }
            std::this_thread::sleep_for(std::chrono::microseconds(10));
            bufferContent = input.getSamplesToRead();
        }
    }
    if (!running)
        throw NotRunningAnymore();
    //
    //  so here, bufferContent >= n
    n = input.getSamples (v, n);
    bufferContent -= n;

    //  OK, we have samples!!
    //  first: adjust frequency. We need Hz accuracy
    setShift(phase);
    rotate(reinterpret_cast<float *>(v), n);
    //  sLevel is a very slow (1e-5 per sample) running average of |I|+|Q|.
    //  Over one block of at most a few thousand samples the decay weights are
    //  all within ~3 % of 1, so fold the block in at once; this is a plain
    //  vectorisable sum instead of a per-sample dependent update.
    {
        const float *f = reinterpret_cast<const float *>(v);
        const int32_t total = 2 * n;
        int32_t k = 0;
        float sum = 0.0f;
#if defined(WELLE_HAVE_NEON)
        float32x4_t acc = vdupq_n_f32(0.0f);
        for (; k + 4 <= total; k += 4)
            acc = vaddq_f32(acc, vabsq_f32(vld1q_f32(f + k)));
        sum = vaddvq_f32(acc);
#elif defined(WELLE_HAVE_SSE2)
        const __m128 absMask = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
        __m128 acc = _mm_setzero_ps();
        for (; k + 4 <= total; k += 4)
            acc = _mm_add_ps(acc,
                    _mm_and_ps(_mm_loadu_ps(f + k), absMask));
        __m128 tmp = _mm_add_ps(acc,
                _mm_shuffle_ps(acc, acc, _MM_SHUFFLE(1, 0, 3, 2)));
        tmp = _mm_add_ps(tmp,
                _mm_shuffle_ps(tmp, tmp, _MM_SHUFFLE(2, 3, 0, 1)));
        sum = _mm_cvtss_f32(tmp);
#endif
        for (; k < total; k ++)
            sum += std::abs(f[k]);
        sLevel = (1.0f - 0.00001f * n) * sLevel + 0.00001f * sum;
    }

    sampleCnt += n;
    if (sampleCnt > INPUT_RATE / N) {
        radioInterface.onFrequencyCorrectorChange(
                fineCorrector, coarseCorrector);
        sampleCnt = 0;
    }
}


/***
 *    \brief run
 *    The main thread, reading samples,
 *    time synchronization and frequency synchronization
 *    Identifying symbols in the DAB frame
 *    and sending them to the ofdmDecoder who will transfer the results
 *    Finally, estimating the small frequency error
 */
void OFDMProcessor::run()
{
    int32_t startIndex;
    int32_t i;
    int32_t counter;
    float currentStrength;
    constexpr int32_t syncBufferSize  = 32768;
    constexpr int32_t syncBufferMask  = syncBufferSize - 1;
    float envBuffer[syncBufferSize];

    std::vector<DSPCOMPLEX> ofdmBuffer(params.L * params.T_s);
    std::vector<std::vector<DSPCOMPLEX> > allSymbols;

    try {

        //Initing:
        /// first, we need samples to get a reasonable sLevel
        sLevel   = 0;
        for (i = 0; i < T_F / 2; i ++) {
            l1_norm(getSample (0));
        }
notSynced:
        PROFILE(NotSynced);
        if (scanMode && ++attempts > 5) {
            radioInterface.onSignalPresence(false);
            scanMode  = false;
            attempts  = 0;
        }
        syncBufferIndex  = 0;
        currentStrength  = 0;

        //  read in T_s samples for a next attempt;
        syncBufferIndex = 0;
        currentStrength  = 0;
        for (i = 0; i < 50; i ++) {
            DSPCOMPLEX sample         = getSample (0);
            envBuffer [syncBufferIndex]   = l1_norm(sample);
            currentStrength           += envBuffer [syncBufferIndex];
            syncBufferIndex ++;
        }
        /**
         * We now have initial values for currentStrength (i.e. the sum
         * over the last 50 samples) and sLevel, the long term average.
         */
        //SyncOnNull:
        /**
         * here we start looking for the null level, i.e. a dip
         */
        counter  = 0;
        radioInterface.onSyncChange(false);
        while (currentStrength / 50  > 0.50 * sLevel) {
            DSPCOMPLEX sample =
                getSample (coarseCorrector + fineCorrector);
            envBuffer [syncBufferIndex] = l1_norm(sample);
            //  update the levels
            currentStrength += envBuffer [syncBufferIndex] -
                envBuffer [(syncBufferIndex - 50) & syncBufferMask];
            syncBufferIndex = (syncBufferIndex + 1) & syncBufferMask;
            counter ++;
            if (counter > T_F) { // hopeless
                //           fprintf (stderr, "%f %f\n", currentStrength / 50, sLevel);
                goto notSynced;
            }
        }
        /**
         * It seemed we found a dip that started app 65/100 * 50 samples earlier.
         * We now start looking for the end of the null period.
         */
        counter  = 0;
        //SyncOnEndNull:
        PROFILE(SyncOnEndNull);
        while (currentStrength / 50 < 0.75 * sLevel) {
            DSPCOMPLEX sample = getSample (coarseCorrector + fineCorrector);
            envBuffer [syncBufferIndex] = l1_norm(sample);
            //  update the levels
            currentStrength += envBuffer [syncBufferIndex] -
                envBuffer [(syncBufferIndex - 50) & syncBufferMask];
            syncBufferIndex = (syncBufferIndex + 1) & syncBufferMask;
            counter   ++;
            //
            if (counter > T_null + 50) { // hopeless
                std::clog << "ofdm-processor: " << "SyncOnEndNull failed" << std::endl;
                goto notSynced;
            }
        }
        /**
         * The end of the null period is identified, probably about 40
         * samples earlier.
         */
SyncOnPhase:
        PROFILE(SyncOnPhase);
        /**
         * We now have to find the exact first sample of the non-null period.
         * We use a correlation that will find the first sample after the
         * cyclic prefix.
         * When in "sync", i.e. pretty sure that we know were we are,
         * we skip the "dip" identification and come here right away.
         *
         * now read in Tu samples. The precise number is not really important
         * as long as we can be sure that the first sample to be identified
         * is part of the samples read.
         */
        getSamples(ofdmBuffer.data(), T_u, coarseCorrector + fineCorrector);
        //
        /// and then, call upon the phase synchronizer to verify/compute
        /// the real "first" sample
        startIndex = phaseRef.findIndex(ofdmBuffer.data(),
                impulseResponseBuffer);
        PROFILE(FindIndex);
        radioInterface.onNewImpulseResponse(std::move(impulseResponseBuffer));
        impulseResponseBuffer.clear();

        if (startIndex < 0) { // no sync, try again
            std::clog << "ofdm-processor: " << "SyncOnPhase failed" << std::endl;
            goto notSynced;
        }
        if (scanMode) {
            radioInterface.onSignalPresence(true);
            scanMode  = false;
            attempts  = 0;
        }

        /**
         * Once here, we are synchronized, we need to copy the data we
         * used for synchronization for the PRS */
        memmove(ofdmBuffer.data(), &ofdmBuffer[startIndex],
                (params.T_u - startIndex) * sizeof (DSPCOMPLEX));
        ofdmBufferIndex  = params.T_u - startIndex;

        //Symbol 0: Phase reference symbol symbol
        /**
         * Symbol 0 is special in that it is used for fine time synchronization
         * and its content is used as a reference for decoding the
         * first data symbol.
         * We read the missing samples in the ofdm buffer
         */
        radioInterface.onSyncChange(true);
        getSamples(&ofdmBuffer[ofdmBufferIndex],
                T_u - ofdmBufferIndex,
                coarseCorrector + fineCorrector);

        RadioReceiverOptions rro;
        {
            std::lock_guard<std::mutex> lock(receiver_options_mutex);
            rro = receiver_options;
        }

        std::vector<complexf> prs;
        if (rro.decodeTII) {
            prs.resize(T_u);
            std::copy(ofdmBuffer.begin(), ofdmBuffer.begin() + T_u, prs.begin());
        }

        //  Here we look only at the PRS when we need a coarse
        //  frequency synchronization.
        //  The width is limited to 2 * 35 kHz (i.e. positive and negative)
        //
        //  We inhibit touching the coarse corrector if more than 50% of
        //  FICs had correct CRC, because enabling the coarse corrector during a short
        //  reception glitch might provoke a long delay until it resyncs properly.
        //  As long as some FICs have correct CRC, we assume the coarse corrector cannot
        //  be off.
        if (!rro.disableCoarseCorrector and ficHandler.getFicDecodeRatioPercent() < 50) {
            if (!coarseSyncCounter) {
                std::clog << "ofdm-processor: " << "Lost coarse sync (coarseCorrector: " << lastValidCoarseCorrector << "; fineCorrector: " <<  lastValidFineCorrector << ")" << std::endl;
            }

            coarseSyncCounter++;
            int correction = processPRS(ofdmBuffer.data(), rro.freqsyncMethod);
            if (correction != 100) {
                coarseCorrector += correction * params.carrierDiff;
                if (abs (coarseCorrector) > kHz(35))
                    coarseCorrector = 0;
            }
        }
        else {
            if (coarseSyncCounter) {
                 std::clog << "ofdm-processor: " << "Found sync (coarseCorrector: " << lastValidCoarseCorrector << "; fineCorrector: " <<  lastValidFineCorrector << " after " << coarseSyncCounter << " frames)" << std::endl;
            }
            coarseSyncCounter = 0;

            lastValidFineCorrector = fineCorrector;
            lastValidCoarseCorrector = coarseCorrector;
        }

        allSymbols.resize(params.L);
        allSymbols[0] = move(ofdmBuffer);
        ofdmBuffer.resize(params.L * params.T_s);

        /**
         * after symbol 0, we will just read in the other (params.L - 1) symbols
         */
        //Data_symbols:
        PROFILE(DataSymbols);
        /**
         * The first ones are the FIC symbols, followed by all MSC
         * symbols.  We immediately start with building up an average of the
         * phase difference between the samples in the cyclic prefix and the
         * corresponding samples in the datapart.
         */
        DSPCOMPLEX FreqCorr = DSPCOMPLEX(0, 0);
        for (int sym = 1; sym < params.L; sym ++) {
            auto& buf = allSymbols[sym];
            buf.resize(T_s);
            getSamples(buf.data(), T_s, coarseCorrector + fineCorrector);
            for (int i = T_u; i < T_s; i ++)
                FreqCorr += buf[i] * conj(buf[i - T_u]);
        }

        PROFILE(PushAllSymbols);
        ofdmDecoder.pushAllSymbols(move(allSymbols));

        //NewOffset:
        /// we integrate the newly found frequency error with the
        /// existing frequency error.
        fineCorrector += 0.1 * arg(FreqCorr) / M_PI *
            (params.carrierDiff / 2);
        //
        /**
         * OK,  here we are at the end of the frame
         * Assume everything went well and skip T_null samples
         */
        syncBufferIndex  = 0;
        currentStrength  = 0;

        PROFILE(DecodeTII);
        // The NULL is interesting to save because it carries the TII.
        std::vector<DSPCOMPLEX> nullSymbol(T_null);
        getSamples(nullSymbol.data(), T_null, coarseCorrector + fineCorrector);
        if (rro.decodeTII) {
            tiiDecoder.pushSymbols(nullSymbol, prs);
        }

        PROFILE(OnNewNull);
        radioInterface.onNewNullSymbol(std::move(nullSymbol));

        /**
         * The first sample to be found for the next frame should be T_g
         * samples ahead
         * Here we just check the fineCorrector
         */
        counter  = 0;

        if (fineCorrector > params.carrierDiff / 2) {
            coarseCorrector += params.carrierDiff;
            fineCorrector -= params.carrierDiff;
        }
        else
            if (fineCorrector < -params.carrierDiff / 2) {
                coarseCorrector -= params.carrierDiff;
                fineCorrector += params.carrierDiff;
            }
        //ReadyForNewFrame:
        /// and off we go, up to the next frame
        PROFILE_FRAME_DECODED();
        goto SyncOnPhase;
    }
    catch (const NotRunningAnymore&) {
        std::clog << "OFDM-processor: closing down" << std::endl;
    }
    catch (const InputFailure&) {
        std::clog << "OFDM-processor: input not ok, closing down" << std::endl;
        running = false; //Needed before onInputFailure, because subsequent calls will call OFDMProcessor::stop()
        radioInterface.onInputFailure();
    }
    running = false;
}

void OFDMProcessor::stop()
{
    if (running) {
        running = false;
        if (threadHandle.joinable()) {
            threadHandle.join();
        }
    }
}

void OFDMProcessor::resetCoarseCorrector()
{
    coarseCorrector = 0;
}

void OFDMProcessor::setReceiverOptions(const RadioReceiverOptions rro)
{
    std::unique_lock<std::mutex> lock(receiver_options_mutex);
    bool need_reset = (receiver_options.disableCoarseCorrector != rro.disableCoarseCorrector);
    receiver_options = rro;
    phaseRef.selectFFTWindowPlacement(rro.fftPlacementMethod);
    lock.unlock();

    if (need_reset) {
        restart();
    }
}

void OFDMProcessor::set_scanMode(bool b)
{
    scanMode = b;
}

#define RANGE 36
int16_t OFDMProcessor::processPRS(DSPCOMPLEX *v, const FreqsyncMethod& freqsyncMethod)
{
    int16_t i, j, index = 100;

    memcpy(fft_buffer, v, T_u * sizeof(DSPCOMPLEX));
    fft_handler.do_FFT();

    switch (freqsyncMethod) {
        case FreqsyncMethod::GetMiddle:
            return getMiddle(fft_buffer);
        case FreqsyncMethod::CorrelatePRS:
        {
            //  The "best" approach for computing the coarse frequency
            //  offset is to look at the spectrum of symbol 0 and relate that
            //  with the spectrum as it should be, i.e. the refTable
            //  However, since there might be
            //  a pretty large phase offset between the incoming data and
            //  the reference table data, we correlate the
            //  phase differences between the subsequent carriers rather
            //  than the values in the segments themselves.
            //  It seems to work pretty well
            //
            //  The phase differences are computed once
            for (i = 0; i < SEARCH_RANGE + CORRELATION_LENGTH; i ++) {
                int16_t baseIndex = T_u - SEARCH_RANGE / 2 + i;
                correlationVector[i] =
                    arg(fft_buffer[baseIndex % T_u] *
                    conj(fft_buffer[(baseIndex + 1) % T_u]));
            }

            float    MMax    = 0;
            for (i = 0; i < SEARCH_RANGE; i ++) {
                float sum = 0;
                for (j = 0; j < CORRELATION_LENGTH; j ++) {
                    sum += abs(refArg [j] * correlationVector[i + j]);
                    if (sum > MMax) {
                        MMax = sum;
                        index = i;
                    }
                }
            }

            //  Now map the index back to the right carrier
            return T_u - SEARCH_RANGE / 2 + index - T_u;
        }
        case FreqsyncMethod::PatternOfZeros:
        {
            //  An alternative way is to look at a special pattern consisting
            //  of zeros in the row of args between successive carriers.
            float Mmin   = 1000;
            for (i = T_u - SEARCH_RANGE / 2; i < T_u + SEARCH_RANGE / 2; i ++) {
                float a1  =  abs (abs (arg (fft_buffer [(i + 1) % T_u] *
                                conj (fft_buffer [(i + 2) % T_u])) / M_PI) - 1);
                float a2  =  abs (abs (arg (fft_buffer [(i + 2) % T_u] *
                                conj (fft_buffer [(i + 3) % T_u])) / M_PI) - 1);
                float a3   = abs (arg (fft_buffer [(i + 3) % T_u] *
                            conj (fft_buffer [(i + 4) % T_u])));
                float a4   = abs (arg (fft_buffer [(i + 4) % T_u] *
                            conj (fft_buffer [(i + 5) % T_u])));
                float a5   = abs (arg (fft_buffer [(i + 5) % T_u] *
                            conj (fft_buffer [(i + 6) % T_u])));
                float b1   = abs (abs (arg (fft_buffer [(i + 16 + 1) % T_u] *
                                conj (fft_buffer [(i + 16 + 3) % T_u])) / M_PI) - 1);
                float b2   = abs (arg (fft_buffer [(i + 16 + 3) % T_u] *
                            conj (fft_buffer [(i + 16 + 4) % T_u])));
                float b3   = abs (arg (fft_buffer [(i + 16 + 4) % T_u] *
                            conj (fft_buffer [(i + 16 + 5) % T_u])));
                float b4   = abs (arg (fft_buffer [(i + 16 + 5) % T_u] *
                            conj (fft_buffer [(i + 16 + 6) % T_u])));
                float sum = a1 + a2 + a3 + a4 + a5 + b1 + b2 + b3 + b4;
                if (sum < Mmin) {
                    Mmin = sum;
                    index = i;
                }
            }
            return index - T_u;
        }
    }
    throw std::logic_error("Unimplemented freqsyncMethod");
}

int16_t OFDMProcessor::getMiddle (DSPCOMPLEX *v)
{
    int16_t     i;
    DSPFLOAT    sum = 0;
    int16_t     maxIndex = 0;
    DSPFLOAT    oldMax  = 0;
    //
    //  basic sum over K carriers that are - most likely -
    //  in the range
    //  The range in which the carrier should be is
    //  T_u / 2 - K / 2 .. T_u / 2 + K / 2
    //  We first determine an initial sum over params.K carriers
    for (i = 40; i < params.K + 40; i ++)
        sum += abs (v [(T_u / 2 + i) % T_u]);
    //
    //  Now a moving sum, look for a maximum within a reasonable
    //  range (around (T_u - K) / 2, the start of the useful frequencies)
    for (i = 40; i < T_u - (params.K - 40); i ++) {
        sum -= abs (v [(T_u / 2 + i) % T_u]);
        sum += abs (v [(T_u / 2 + i + params.K) % T_u]);
        if (sum > oldMax) {
            sum = oldMax;
            maxIndex = i;
        }
    }
    return maxIndex - (T_u - params.K) / 2;
}
