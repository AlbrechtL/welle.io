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

// unit.soft_bits: scaling of the phase differences to soft bits
// (OfdmDecoder::scaleSoftBits(), NEON on AArch64, SSE2 on x86-64) against the plain formula that
// OfdmDecoder::decodeDifferential() used before.

#include <QtTest>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "ofdm-decoder.h"

namespace {

// The formula of OfdmDecoder::decodeDifferential() in single precision, i.e.
// the scalar fallback of scaleSoftBits() unchanged
void referenceFloat(const std::vector<DSPCOMPLEX>& d, float meanNorm,
                    std::vector<int>& re, std::vector<int>& im)
{
    re.resize(d.size());
    im.resize(d.size());
    for (size_t i = 0; i < d.size(); i++) {
        const float norm = (std::abs(d[i].real()) + std::abs(d[i].imag())) * meanNorm;
        const float scale = norm > 0 ? 127.0f / std::sqrt(norm) : 0;
        re[i] = int(std::max(-127.0f, std::min(127.0f, -d[i].real() * scale)));
        im[i] = int(std::max(-127.0f, std::min(127.0f, -d[i].imag() * scale)));
    }
}

// The formula of OfdmDecoder::decodeDifferential(), double precision
void reference(const std::vector<DSPCOMPLEX>& d, float meanNorm,
               std::vector<double>& re, std::vector<double>& im)
{
    re.resize(d.size());
    im.resize(d.size());
    for (size_t i = 0; i < d.size(); i++) {
        const double norm = (std::abs(double(d[i].real())) + std::abs(double(d[i].imag())))
                            * double(meanNorm);
        const double scale = norm > 0 ? 127.0 / std::sqrt(norm) : 0;
        re[i] = std::max(-127.0, std::min(127.0, -d[i].real() * scale));
        im[i] = std::max(-127.0, std::min(127.0, -d[i].imag() * scale));
    }
}

// Phase differences like a symbol: amplitudes over a wide range (carriers in
// a notch of the channel are far below the mean), some exactly zero
std::vector<DSPCOMPLEX> carriers(int count, unsigned seed, float& meanNorm)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> phase(0.0f, 2.0f * float(M_PI));
    std::uniform_real_distribution<float> exponent(-4.0f, 1.0f);
    std::vector<DSPCOMPLEX> v(count);
    double sum = 0;
    for (int i = 0; i < count; i++) {
        if (i % 37 == 5) {
            v[i] = DSPCOMPLEX(0.0f, 0.0f);
        }
        else {
            v[i] = std::polar(std::pow(10.0f, exponent(rng)), phase(rng));
        }
        sum += std::abs(v[i].real()) + std::abs(v[i].imag());
    }
    meanNorm = float(sum / count);
    return v;
}

}

class SoftBitsTests : public QObject {
    Q_OBJECT

private slots:
    void matchesFormula_data()
    {
        QTest::addColumn<int>("count");
        // 1536 carriers of mode I, the other modes, and lengths that are not
        // a multiple of 4
        for (int n : {1, 2, 3, 4, 5, 7, 8, 9, 384, 768, 192, 1536, 1537})
            QTest::newRow(qPrintable(QString::number(n))) << n;
    }

    void matchesFormula()
    {
        QFETCH(int, count);
        float meanNorm;
        const std::vector<DSPCOMPLEX> d = carriers(count, 11, meanNorm);
        std::vector<softbit_t> re(count + 8, 55), im(count + 8, 55);
        OfdmDecoder::scaleSoftBits(d.data(), count, meanNorm, re.data(), im.data());

        std::vector<double> expectedRe, expectedIm;
        reference(d, meanNorm, expectedRe, expectedIm);
        // The single precision formula is what the code must match exactly,
        // on every path: the NEON version computes the same operations per
        // carrier, only four at a time.
        std::vector<int> exactRe, exactIm;
        referenceFloat(d, meanNorm, exactRe, exactIm);
        int worst = 0;
        int differing = 0;
        for (int i = 0; i < count; i++) {
            // the double precision reference may sit on the other side of a
            // rounding step; it is only used as a sanity check below
            const int dr = std::abs(int(re[i]) - int(std::trunc(expectedRe[i])));
            const int di = std::abs(int(im[i]) - int(std::trunc(expectedIm[i])));
            worst = std::max({worst, dr, di});
            differing += (dr != 0) + (di != 0);
            QCOMPARE(int(re[i]), exactRe[i]);
            QCOMPARE(int(im[i]), exactIm[i]);
        }
        qInfo("%d carriers: largest difference to the double precision reference %d, %d of %d soft bits differ",
              count, worst, differing, 2 * count);
        QVERIFY(worst <= 1);
        // nothing is written behind the last carrier
        for (int i = count; i < count + 8; i++) {
            QCOMPARE(int(re[i]), 55);
            QCOMPARE(int(im[i]), 55);
        }
    }

    // A carrier without amplitude, and one in a deep notch, as in the
    // formula: no soft bit, and soft bits clamp at +-127
    void edgeCases()
    {
        // the mean norm is 1; carriers 0, 4: zero; 1: very small; 2, 3: large
        std::vector<DSPCOMPLEX> d = {
            {0.0f, 0.0f}, {1e-6f, -1e-6f}, {5.0f, 0.0f}, {0.0f, -9.0f},
            {0.0f, 0.0f}, {0.3f, 0.3f}, {-0.3f, 0.3f}, {100.0f, 100.0f}};
        std::vector<softbit_t> re(d.size()), im(d.size());
        OfdmDecoder::scaleSoftBits(d.data(), int(d.size()), 1.0f, re.data(), im.data());
        QCOMPARE(int(re[0]), 0);
        QCOMPARE(int(im[0]), 0);
        QCOMPARE(int(re[4]), 0);
        QCOMPARE(int(im[4]), 0);
        // positive real part -> negative soft bit (a positive soft bit is bit 1)
        QVERIFY(re[2] < 0 && re[2] >= -127);
        QVERIFY(im[3] > 0 && im[3] <= 127);
        // |re| + |im| = 0.6, scale = 127 / sqrt(0.6) = 164: -0.3 * 164 = -49
        QVERIFY(std::abs(int(re[5]) - (-49)) <= 1);
        QVERIFY(std::abs(int(im[5]) - (-49)) <= 1);
        QVERIFY(std::abs(int(re[6]) - 49) <= 1);
        // the amplitude of the last carrier is above the mean by far: the
        // soft bits get smaller, the sign stays
        QVERIFY(re[7] < 0 && im[7] < 0);
    }

    // The soft bit grows with the square root of the amplitude: a carrier
    // with 4 times the amplitude of the others only gets twice the soft bit
    void amplitudeWeighting()
    {
        std::vector<DSPCOMPLEX> d(8, DSPCOMPLEX(0.1f, 0.1f));
        d[3] = DSPCOMPLEX(0.4f, 0.4f);
        float mean = 0;
        for (const auto& s : d)
            mean += std::abs(s.real()) + std::abs(s.imag());
        mean /= d.size();
        std::vector<softbit_t> re(d.size()), im(d.size());
        OfdmDecoder::scaleSoftBits(d.data(), int(d.size()), mean, re.data(), im.data());
        const double ratio = double(re[3]) / double(re[0]);
        QVERIFY2(std::abs(ratio - 2.0) < 0.1, qPrintable(QString::number(ratio)));
        QCOMPARE(int(re[0]), int(im[0]));
    }
};

QTEST_GUILESS_MAIN(SoftBitsTests)
#include "tst_soft_bits.moc"
