/*
 *    This file is part of the welle.io.
 *    This file was generated with the help of an AI assistant
 *    (Oh my Pi with DeepSeek V4.1 Flash).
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

// unit.frequency_shifter: the frequency shifter of the OFDM processor
// (FrequencyShifter) against the table of 2 048 000 complex values it
// replaced, which the OFDM processor used to index with a running phase, and
// the block-wise update of the signal level next to it.

#include <QtTest>

#include <cmath>
#include <limits>
#include <random>
#include <vector>

#include "frequency-shifter.h"

namespace {

// The shifter that FrequencyShifter replaced, as it was in OFDMProcessor
class TableShifter {
public:
    TableShifter() : table(INPUT_RATE)
    {
        for (int i = 0; i < INPUT_RATE; i++)
            table[i] = DSPCOMPLEX(cos(2.0 * M_PI * i / INPUT_RATE),
                                  sin(2.0 * M_PI * i / INPUT_RATE));
    }

    void rotate(DSPCOMPLEX* v, int n, int32_t phase)
    {
        for (int i = 0; i < n; i++) {
            localPhase -= phase;
            localPhase = (localPhase + INPUT_RATE) % INPUT_RATE;
            v[i] *= table[localPhase];
        }
    }

private:
    std::vector<DSPCOMPLEX> table;
    int32_t localPhase = 0;
};

// Samples of magnitude 1 with random phase: the error of a sample is then
// its phase error in rad
std::vector<DSPCOMPLEX> unitNoise(size_t n, unsigned seed)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> angle(0.0f, 2.0f * float(M_PI));
    std::vector<DSPCOMPLEX> v(n);
    for (auto& s : v)
        s = std::polar(1.0f, angle(rng));
    return v;
}

// std::max(previous, NaN) keeps previous and would hide a broken SIMD lane.
double checkedMagnitude(DSPCOMPLEX sample)
{
    const double magnitude = std::abs(sample);
    return std::isfinite(magnitude) ? magnitude : std::numeric_limits<double>::infinity();
}

}

class FrequencyShifterTests : public QObject {
    Q_OBJECT

private slots:
    // Every shift, with block sizes that exercise the groups of four
    // samples, the remainder and single samples (getSample())
    void matchesTable_data()
    {
        QTest::addColumn<int>("hz");
        for (int hz : {0, 1, -1, 17, -1000, 12345, -12345, 70000, -250000, 1000000})
            QTest::newRow(qPrintable(QString::number(hz) + " Hz")) << hz;
    }

    void matchesTable()
    {
        QFETCH(int, hz);

        const size_t total = 200000;
        const std::vector<DSPCOMPLEX> input = unitNoise(total, 1);
        std::vector<DSPCOMPLEX> expected = input;
        TableShifter table;
        table.rotate(expected.data(), int(total), hz);

        std::vector<DSPCOMPLEX> actual = input;
        FrequencyShifter shifter;
        shifter.setShift(hz);
        std::mt19937 rng(2);
        const int sizes[] = {1, 2, 3, 4, 5, 7, 8, 9, 255, 256, 2552, 2656};
        size_t pos = 0;
        double maxError = 0;
        while (pos < total) {
            const int n = int(std::min<size_t>(
                    total - pos, sizes[rng() % (sizeof(sizes) / sizeof(sizes[0]))]));
            shifter.rotate(actual.data() + pos, n);
            pos += n;
        }
        for (size_t i = 0; i < total; i++)
            maxError = std::max(maxError, checkedMagnitude(actual[i] - expected[i]));
        qInfo("%d Hz: largest difference to the table %.2e in %zu samples", hz, maxError, total);
        // Error of the step: well below 1e-7 rad per sample
        QVERIFY2(maxError < 5e-3, qPrintable(QString("difference %1").arg(maxError)));
    }

    // Long run with changing shifts, as the frequency correction does:
    // the phase continues when the shift changes, the magnitude stays 1 and
    // the effective frequency is within 0.01 Hz of the exact one
    void longRunWithChangingShift()
    {
        const int32_t shifts[] = {5000, 5003, -2200, -2201, 123456, 0, 777};
        const size_t perShift = INPUT_RATE / 2; // 0.5 s
        const size_t block = 2552;

        TableShifter table;
        FrequencyShifter shifter;
        std::vector<DSPCOMPLEX> input(block, DSPCOMPLEX(1.0f, 0.0f));
        std::vector<DSPCOMPLEX> a, b;
        double worstMagnitude = 0;
        double worstDriftHz = 0;
        double phaseAtStart = 0;
        for (int32_t hz : shifts) {
            shifter.setShift(hz);
            double first = 0, last = 0;
            for (size_t done = 0; done < perShift; done += block) {
                a = input;
                b = input;
                const size_t n = std::min(block, perShift - done);
                table.rotate(a.data(), int(n), hz);
                shifter.rotate(b.data(), int(n));
                for (size_t i = 0; i < n; i++)
                    worstMagnitude = std::max(worstMagnitude,
                                              std::abs(checkedMagnitude(b[i]) - 1.0));
                last = std::arg(b[n - 1] * std::conj(a[n - 1]));
                if (done == 0)
                    first = std::arg(b[0] * std::conj(a[0]));
            }
            // The phase error of the previous shift is carried over
            const double drift = last - first;
            const double seconds = double(perShift - 1) / INPUT_RATE;
            const double driftHz = std::abs(drift) / (2 * M_PI * seconds);
            worstDriftHz = std::max(worstDriftHz, driftHz);
            // The phase errors have to be continuous across the change
            if (hz != shifts[0])
                QVERIFY2(std::abs(first - phaseAtStart) < 1e-2,
                         qPrintable(QString("phase jump %1 rad at %2 Hz")
                                    .arg(first - phaseAtStart).arg(hz)));
            phaseAtStart = last;
        }
        qInfo("largest magnitude error %.2e, largest frequency error %.4f Hz",
              worstMagnitude, worstDriftHz);
        QVERIFY2(worstMagnitude < 1e-4, qPrintable(QString::number(worstMagnitude)));
        QVERIFY2(worstDriftHz < 0.01, qPrintable(QString::number(worstDriftHz)));
    }

    // The result hardly depends on how the samples are cut into blocks:
    // rotate() pulls the phasor magnitude back to 1 every 256 samples, also
    // within one long call. The phase of the scalar loop (step) and of the
    // vector loops (step^4) differs slightly, about 1e-5 rad at -31337 Hz but
    // up to 1e-3 rad at 250 kHz; matchesTable() covers that.
    void blockSizeDoesNotMatter()
    {
        const size_t total = 50000;
        const std::vector<DSPCOMPLEX> input = unitNoise(total, 3);

        std::vector<DSPCOMPLEX> whole = input;
        FrequencyShifter one;
        one.setShift(-31337);
        one.rotate(whole.data(), int(total));

        for (int block : {1, 3, 4, 13, 2552}) {
            std::vector<DSPCOMPLEX> cut = input;
            FrequencyShifter other;
            other.setShift(-31337);
            for (size_t pos = 0; pos < total; pos += block)
                other.rotate(cut.data() + pos, int(std::min<size_t>(block, total - pos)));
            double maxError = 0;
            for (size_t i = 0; i < total; i++)
                maxError = std::max(maxError, checkedMagnitude(cut[i] - whole[i]));
            QVERIFY2(maxError < 1e-4, qPrintable(QString("block size %1: %2")
                                                 .arg(block).arg(maxError)));
        }
    }

    // rotateScalar() runs the plain C++ loop on every build, so targets that
    // compile SSE2/NEON still test it. It must match the table and keep its
    // magnitude at 1 over one long unbroken call: the Windows ARM64 CI ran
    // only the scalar path and its phasor drifted to 0.99854 over 50 000
    // samples, which no test on a vector path could see.
    void scalarPathIsCheckedOnEveryBuild()
    {
        const size_t total = 50000;
        const std::vector<DSPCOMPLEX> input = unitNoise(total, 10);

        for (int32_t hz : {-250000, -12345, 0, 12345, 70000}) {
            std::vector<DSPCOMPLEX> expected = input;
            TableShifter table;
            table.rotate(expected.data(), int(total), hz);

            std::vector<DSPCOMPLEX> actual = input;
            FrequencyShifter shifter;
            shifter.setShift(hz);
            shifter.rotateScalar(actual.data(), int(total));

            double maxError = 0, maxMagnitude = 0;
            for (size_t i = 0; i < total; i++) {
                maxError = std::max(maxError, checkedMagnitude(actual[i] - expected[i]));
                maxMagnitude = std::max(maxMagnitude,
                                        std::abs(checkedMagnitude(actual[i]) - 1.0));
            }
            QVERIFY2(maxError < 5e-3, qPrintable(QString("%1 Hz: difference %2")
                                                 .arg(hz).arg(maxError)));
            QVERIFY2(maxMagnitude < 1e-4, qPrintable(QString("%1 Hz: magnitude error %2")
                                                     .arg(hz).arg(maxMagnitude)));
        }
    }

    // An empty input read must preserve the exact phase for the next sample.
    void emptyBlockPreservesState()
    {
        for (int n = 1; n <= 16; ++n) {
            std::vector<DSPCOMPLEX> prefix(n);
            FrequencyShifter shifter;
            shifter.setShift(12345);
            shifter.rotate(prefix.data(), n);
            FrequencyShifter withEmptyBlock = shifter;
            withEmptyBlock.rotate(nullptr, 0);
            withEmptyBlock.rotateScalar(nullptr, 0);

            DSPCOMPLEX expected(1, 0), actual(1, 0);
            shifter.rotate(&expected, 1);
            withEmptyBlock.rotate(&actual, 1);
            QVERIFY(actual == expected);
        }
    }

    // reset() starts again at phase 0, like a new shifter and like
    // OFDMProcessor::restart() did with the running table index
    void resetStartsAtPhaseZero()
    {
        const std::vector<DSPCOMPLEX> input = unitNoise(1000, 4);
        FrequencyShifter fresh;
        fresh.setShift(4321);
        std::vector<DSPCOMPLEX> expected = input;
        fresh.rotate(expected.data(), 1000);

        FrequencyShifter used;
        used.setShift(4321);
        std::vector<DSPCOMPLEX> scratch = unitNoise(777, 5);
        used.rotate(scratch.data(), 777);
        used.reset();
        scratch = input;
        used.rotate(scratch.data(), int(scratch.size()));
        QVERIFY(scratch == input);
        used.setShift(4321);
        std::vector<DSPCOMPLEX> actual = input;
        used.rotate(actual.data(), 1000);
        for (size_t i = 0; i < actual.size(); i++)
            QVERIFY(std::abs(actual[i] - expected[i]) < 1e-5);
    }

    // The sign: a positive shift lowers the frequency of the signal, as the
    // table did (a tone at +hz becomes DC)
    void positiveShiftLowersFrequency()
    {
        const int hz = 20000;
        std::vector<DSPCOMPLEX> tone(4096);
        for (size_t i = 0; i < tone.size(); i++)
            tone[i] = std::polar(1.0f, float(std::fmod(2.0 * M_PI * hz * i / INPUT_RATE, 2.0 * M_PI)));
        FrequencyShifter shifter;
        shifter.setShift(hz);
        shifter.rotate(tone.data(), int(tone.size()));
        // All samples have the same phase now (the first one is advanced by
        // one step, which is a constant offset)
        const float ref = std::arg(tone[0]);
        for (const DSPCOMPLEX& s : tone)
            QVERIFY(std::abs(std::remainder(std::arg(s) - ref, 2.0f * float(M_PI))) < 1e-2f);
    }

    // The signal level: the block-wise update against the per-sample
    // running average it replaces (weight 1e-5 per sample, as in
    // OFDMProcessor::getSample())
    void signalLevelMatchesPerSampleAverage_data()
    {
        QTest::addColumn<int>("block");
        for (int block : {1, 3, 4, 5, 255, 2048, 2552, 2656})
            QTest::newRow(qPrintable(QString::number(block))) << block;
    }

    void signalLevelMatchesPerSampleAverage()
    {
        QFETCH(int, block);

        // 0.5 s at level 0.3, then a jump to 1.2 (a retune or a gain step
        // changes the level by a large factor), then 1 s of noise
        std::mt19937 rng(6);
        std::uniform_real_distribution<float> amp(0.5f, 1.5f);
        std::vector<DSPCOMPLEX> signal;
        for (int i = 0; i < INPUT_RATE / 2; i++)
            signal.push_back(std::polar(0.3f * amp(rng), float(i)));
        for (int i = 0; i < INPUT_RATE; i++)
            signal.push_back(std::polar(1.2f * amp(rng), float(i)));

        double perSample = 0;
        float blockwise = 0;
        double worst = 0;
        for (size_t pos = 0; pos < signal.size();) {
            const int n = int(std::min<size_t>(block, signal.size() - pos));
            for (int i = 0; i < n; i++)
                perSample = 0.00001 * (std::abs(signal[pos + i].real())
                                       + std::abs(signal[pos + i].imag()))
                            + (1 - 0.00001) * perSample;
            blockwise = updateSignalLevel(blockwise, &signal[pos], n);
            pos += n;
            // The error is a fraction of what the level moved: the weights
            // inside a block differ by up to 2.5 %, and the average has
            // moved 100 * 1e-5 * block of the way after block samples
            worst = std::max(worst, std::abs(blockwise - perSample) / std::max(perSample, 1e-3));
        }
        qInfo("block %d: largest relative difference to the per-sample average %.3f %%",
              block, 100 * worst);
        // The level is a threshold of the null symbol detection, 3 % is
        // far below the margins (0.5 and 0.75 of the level)
        QVERIFY2(worst < 0.03, qPrintable(QString::number(worst)));
        QVERIFY(std::abs(blockwise - perSample) / perSample < 0.01);
    }

    // A constant signal keeps its level exactly, whatever the block size
    void signalLevelOfConstantSignalIsExact()
    {
        const std::vector<DSPCOMPLEX> v(2552, DSPCOMPLEX(0.5f, -0.25f));
        float level = 0.75f; // |0.5| + |-0.25|
        for (int i = 0; i < 1000; i++)
            level = updateSignalLevel(level, v.data(), int(v.size()));
        QVERIFY(std::abs(level - 0.75f) < 1e-5f);
        // no samples: unchanged
        QCOMPARE(updateSignalLevel(0.4f, v.data(), 0), 0.4f);
    }

    // The sum of the SIMD loop, also for lengths that are not a multiple of 4
    void signalLevelSumIsRight()
    {
        const std::vector<DSPCOMPLEX> v = unitNoise(41, 7);
        for (int n : {1, 2, 3, 4, 5, 7, 8, 9, 41}) {
            double sum = 0;
            for (int i = 0; i < n; i++)
                sum += std::abs(v[i].real()) + std::abs(v[i].imag());
            // level 0 and one sample group: result = (1 - keep) * mean
            const double keep = std::pow(1 - 0.00001, n);
            const double expected = (1 - keep) * sum / n;
            const float actual = updateSignalLevel(0.0f, v.data(), n);
            QVERIFY2(std::abs(actual - expected) < 1e-9 + 1e-6 * expected,
                     qPrintable(QString("n = %1: %2 instead of %3").arg(n).arg(actual).arg(expected)));
        }
    }
};

QTEST_GUILESS_MAIN(FrequencyShifterTests)
#include "tst_frequency_shifter.moc"
