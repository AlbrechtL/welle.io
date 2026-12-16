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

// unit.viterbi: the Viterbi decoder of the DAB convolutional code (rate 1/4,
// constraint length 7), whichever implementation the platform uses (NEON on
// AArch64, SSE2 on x86, portable C++ elsewhere).
//
// roundTrip: encoded data is decoded again, without and with noise.
// sameAsPortableCode: every implementation has to decide exactly like the
// portable C++ code, also with unreliable and saturated soft bits and with
// ties between paths. The decoded bits of fixed pseudo random soft bits
// (std::mt19937 is the same everywhere) are summed up in a checksum, which
// was computed with the portable code (an AArch64 build without NEON).

#include <QtTest>

#include <cstdint>
#include <random>
#include <vector>

#include "viterbi.h"

namespace {

// Polynomials of the DAB mother code (EN 300 401, 11.1.1); the register
// shifts to the right, the newest bit is the most significant one
const int encoderPolynomials[RATE] = {0133, 0171, 0145, 0133};

int parity(unsigned x)
{
    int p = 0;
    for (; x; x >>= 1)
        p ^= int(x & 1);
    return p;
}

// Encodes the data bits and the six tail bits (zero), a positive soft bit
// is a 1
std::vector<softbit_t> encode(const std::vector<uint8_t>& bits)
{
    std::vector<softbit_t> soft;
    soft.reserve((bits.size() + 6) * RATE);
    unsigned reg = 0;
    for (size_t i = 0; i < bits.size() + 6; i++) {
        const unsigned in = i < bits.size() ? bits[i] : 0;
        reg = ((reg >> 1) | (in << 6)) & 0x7f;
        for (int p = 0; p < RATE; p++)
            soft.push_back(parity(reg & encoderPolynomials[p]) ? 127 : -127);
    }
    return soft;
}

}

class ViterbiTests : public QObject {
    Q_OBJECT

private slots:
    void roundTrip_data()
    {
        QTest::addColumn<int>("frameBits");
        QTest::addColumn<int>("noise");   // standard deviation of the noise, 127 = signal
        QTest::addColumn<double>("maxErrorRate");
        for (int bits : {768, 3072, 6144, 12288}) {
            QTest::newRow(qPrintable(QString("%1 bits, no noise").arg(bits)))
                    << bits << 0 << 0.0;
            QTest::newRow(qPrintable(QString("%1 bits, noise 150").arg(bits)))
                    << bits << 150 << 0.03;
        }
    }

    void roundTrip()
    {
        QFETCH(int, frameBits);
        QFETCH(int, noise);
        QFETCH(double, maxErrorRate);

        std::mt19937 rng(frameBits + noise);
        std::vector<uint8_t> data(frameBits);
        for (auto& b : data)
            b = rng() & 1;
        std::vector<softbit_t> soft = encode(data);
        if (noise > 0) {
            std::normal_distribution<float> n(0.0f, float(noise));
            for (auto& s : soft)
                s = softbit_t(std::max(-127.0f, std::min(127.0f, s + n(rng))));
        }

        Viterbi viterbi(frameBits);
        std::vector<uint8_t> decoded(frameBits, 2);
        viterbi.deconvolve(soft.data(), decoded.data());

        int errors = 0;
        for (int i = 0; i < frameBits; i++)
            errors += decoded[i] != data[i];
        qInfo("%d bits, noise %d: %d errors", frameBits, noise, errors);
        QVERIFY2(errors <= maxErrorRate * frameBits,
                 qPrintable(QString("%1 errors").arg(errors)));
    }

    void sameAsPortableCode()
    {
        uint64_t checksum = 1469598103934665603ULL; // FNV-1a
        long decodedBits = 0;
        for (int frameBits : {768, 3072, 6144, 12288}) {
            for (int kind = 0; kind < 4; kind++) {
                for (unsigned seed = 1; seed <= 20; seed++) {
                    std::mt19937 rng(seed * 7 + kind);
                    const int n = (frameBits + 6) * RATE;
                    std::vector<softbit_t> in(n + 16);
                    for (int i = 0; i < n; i++) {
                        int v;
                        switch (kind) {
                        case 0:  v = int(rng() % 255) - 127; break;   // random
                        case 1:  v = (rng() & 1) ? 127 : -127; break; // saturated
                        case 2:  v = (i / 4) % 2 ? 127 : -127; break; // structured
                        default: v = int(rng() % 21) - 10; break;     // near zero
                        }
                        in[i] = softbit_t(v);
                    }
                    Viterbi viterbi(frameBits);
                    std::vector<uint8_t> out(frameBits + 16, 0);
                    viterbi.deconvolve(in.data(), out.data());
                    for (int i = 0; i < frameBits; i++) {
                        checksum = (checksum ^ out[i]) * 1099511628211ULL;
                        decodedBits++;
                    }
                }
            }
        }
        qInfo("%ld decoded bits, checksum %016llx", decodedBits,
              static_cast<unsigned long long>(checksum));
        QCOMPARE(decodedBits, 1781760L);
        QCOMPARE(static_cast<unsigned long long>(checksum), 0x1d6bb1601a8148d4ULL);
    }
};

QTEST_GUILESS_MAIN(ViterbiTests)
#include "tst_viterbi.moc"
