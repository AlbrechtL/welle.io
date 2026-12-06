/*
 *    This file is part of the welle.io.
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
// replaced, which the OFDM processor used to index with a running phase.

#include <QtTest>

#include <cmath>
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
            maxError = std::max(maxError, double(std::abs(actual[i] - expected[i])));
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
                table.rotate(a.data(), int(block), hz);
                shifter.rotate(b.data(), int(block));
                for (size_t i = 0; i < block; i++)
                    worstMagnitude = std::max(worstMagnitude,
                                              double(std::abs(std::abs(b[i]) - 1.0f)));
                // Phase error of the last sample of the block
                last = std::arg(b[block - 1] * std::conj(a[block - 1]));
                if (done == 0)
                    first = last;
            }
            // The phase error of the previous shift is carried over
            const double drift = last - first;
            const double seconds = double(perShift - block) / INPUT_RATE;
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

    // The result does not depend on how the samples are cut into blocks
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
                maxError = std::max(maxError, double(std::abs(cut[i] - whole[i])));
            QVERIFY2(maxError < 1e-3, qPrintable(QString("block size %1: %2")
                                                 .arg(block).arg(maxError)));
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
        used.setShift(-999);
        std::vector<DSPCOMPLEX> scratch = unitNoise(777, 5);
        used.rotate(scratch.data(), 777);
        used.reset();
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
};

QTEST_GUILESS_MAIN(FrequencyShifterTests)
#include "tst_frequency_shifter.moc"
