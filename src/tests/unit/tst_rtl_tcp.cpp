/*
 *    This file is part of the welle.io.
 *    This file was generated with the help of an AI assistant (Claude Code).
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

// unit.rtl_tcp: the rtl_tcp client against a minimal rtl_tcp server on
// localhost. Like a real server (buffers of tuner, server and network), the
// server sends samples of the old frequency for another 100 ms after a
// retune. The client must not pass them on: a much stronger previous channel
// made the channel scan miss a weak one (10A after 9D).
// The gain the AGC sets is reported by getGainIndex() (shown by the GUI).

#include <QtTest>

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include "expectations.h"
#include "null_radio_controller.h"
#include "rtl_tcp.h"
#include "various/Socket.h"

namespace {

using Clock = std::chrono::steady_clock;

constexpr int oldFrequency = 208064000;  // 9D
constexpr int newFrequency = 209936000;  // 10A
constexpr uint8_t oldValue = 200;
constexpr uint8_t newValue = 60;
constexpr auto staleTime = std::chrono::milliseconds(100);

class FakeRtlTcpServer {
public:
    bool start()
    {
        for (port = 41234; port < 41334; port++) {
            if (listener.bind(port) && listener.listen()) {
                thread = std::thread(&FakeRtlTcpServer::run, this);
                return true;
            }
            listener.close();
        }
        return false;
    }

    ~FakeRtlTcpServer()
    {
        running = false;
        listener.shutdown();
        client.shutdown();
        if (thread.joinable())
            thread.join();
        if (commandThread.joinable())
            commandThread.join();
    }

    // The server received the command for the new frequency
    bool retuned() const { return retunedAt.load() != Clock::time_point(); }

    int port = 0;
    // Alternate the old value with its mirror around 128: a signal of about
    // -5 dBFS for the AGC, which measures the level without DC
    bool alternate = false;

private:
    void run()
    {
        client = listener.accept();
        if (!client.valid())
            return;
        commandThread = std::thread(&FakeRtlTcpServer::readCommands, this);

        // Dongle info: magic, tuner type R820T, 29 gains (network byte order)
        const uint8_t header[12] = { 'R', 'T', 'L', '0', 0, 0, 0, 5, 0, 0, 0, 29 };
        client.send(header, sizeof(header), MSG_NOSIGNAL);

        // 8 bit I/Q in real time
        std::vector<uint8_t> chunk(8192);
        const auto start = Clock::now();
        uint64_t sent = 0;
        while (running) {
            const bool retuned = retunedAt.load() != Clock::time_point() &&
                Clock::now() - retunedAt.load() > staleTime;
            std::fill(chunk.begin(), chunk.end(), retuned ? newValue : oldValue);
            if (alternate) {
                for (size_t i = 0; i < chunk.size(); i += 4) {
                    chunk[i + 2] = 256 - chunk[i];
                    chunk[i + 3] = 256 - chunk[i + 1];
                }
            }
            if (client.send(chunk.data(), chunk.size(), MSG_NOSIGNAL) <= 0)
                break;
            sent += chunk.size();
            std::this_thread::sleep_until(start + std::chrono::microseconds(
                    sent * 1000000 / (2 * INPUT_RATE)));
        }
    }

    void readCommands()
    {
        uint8_t command[5];
        size_t have = 0;
        while (running) {
            const ssize_t ret = client.recv(command + have, sizeof(command) - have, 0);
            if (ret <= 0)
                break;
            have += ret;
            if (have < sizeof(command))
                continue;
            have = 0;
            const uint32_t param = (uint32_t(command[1]) << 24) | (command[2] << 16) |
                                   (command[3] << 8) | command[4];
            if (command[0] == 0x01 && param == uint32_t(newFrequency) &&
                    retunedAt.load() == Clock::time_point())
                retunedAt = Clock::now();
        }
    }

    Socket listener;
    Socket client;
    std::thread thread;
    std::thread commandThread;
    std::atomic<bool> running{true};
    std::atomic<Clock::time_point> retunedAt{Clock::time_point()};
};

} // namespace

class RtlTcpTests : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { hideDebugOutput(); }
    void dropsSamplesOfOldFrequency_data();
    void dropsSamplesOfOldFrequency();
    void reportsGainOfAgc();
};

void RtlTcpTests::dropsSamplesOfOldFrequency_data()
{
    QTest::addColumn<bool>("scan");
    QTest::addColumn<int>("bufferedMs");
    QTest::newRow("reset-first-samples") << false << 0;
    QTest::newRow("reset-buffered-50ms") << false << 50;
    QTest::newRow("reset-buffered-200ms") << false << 200;
    QTest::newRow("scan-first-samples") << true << 0;
    QTest::newRow("scan-buffered-50ms") << true << 50;
    QTest::newRow("scan-buffered-200ms") << true << 200;
}

void RtlTcpTests::dropsSamplesOfOldFrequency()
{
    QFETCH(bool, scan);
    QFETCH(int, bufferedMs);
    FakeRtlTcpServer server;
    QVERIFY2(server.start(), "No free port for the rtl_tcp server");

    NullRadioController rc;
    CRTL_TCP_Client input(rc);
    input.setServerAddress("127.0.0.1");
    input.setPort(server.port);
    input.setFrequency(oldFrequency);
    QVERIFY2(input.restart(), "No connection to the rtl_tcp server");

    // Samples of the old frequency arrive (after the network buffer is
    // filled)
    std::vector<DSPCOMPLEX> buffer(8192);
    const float oldSample = (float(oldValue) - 128) / 128;
    const float newSample = (float(newValue) - 128) / 128;
    bool oldSeen = false;
    for (auto t = Clock::now(); !oldSeen && Clock::now() - t < std::chrono::seconds(5); ) {
        const int32_t n = input.getSamples(buffer.data(), buffer.size());
        for (int32_t i = 0; i < n; i++)
            oldSeen |= buffer[i].real() == oldSample;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    QVERIFY2(oldSeen, "No samples received");

    // Retune at different buffer levels while receive/copy threads remain
    // active. Every case must discard all samples of the previous channel.
    std::this_thread::sleep_for(std::chrono::milliseconds(bufferedMs));

    // Retune like CRadioController::setChannel()
    input.setFrequency(newFrequency);
    if (scan)
        input.resetForScan();
    else
        input.reset();

    // Read everything that arrives, like the receiver: a reader slower than
    // the sample rate would fall behind the stream
    const auto retuned = Clock::now();
    auto firstNew = Clock::time_point();
    int64_t oldSamples = 0;
    int64_t newSamples = 0;
    int64_t samples = 0;
    for (auto t = Clock::now(); newSamples < INPUT_RATE / 2 &&
            Clock::now() - t < std::chrono::seconds(5); ) {
        int32_t n;
        while ((n = input.getSamples(buffer.data(), buffer.size())) > 0) {
            samples += n;
            for (int32_t i = 0; i < n; i++) {
                oldSamples += buffer[i].real() == oldSample;
                newSamples += buffer[i].real() == newSample;
            }
        }
        if (newSamples > 0 && firstNew == Clock::time_point())
            firstNew = Clock::now();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    QVERIFY2(newSamples >= INPUT_RATE / 2,
             qPrintable(QString("Not enough samples of the new frequency: %1 of %2 read samples "
                                "(%3 of the old frequency), the server %4 the retune command")
                        .arg(newSamples).arg(samples).arg(oldSamples)
                        .arg(server.retuned() ? "received" : "did not receive")));
    QVERIFY2(oldSamples == 0,
             qPrintable(QString("%1 ms of the old frequency after the retune")
                        .arg(1000.0 * oldSamples / INPUT_RATE)));

    // 500 ms are discarded after the retune; reset() then waits about 1 s
    // more for the network buffer, resetForScan() must not
    const auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(
            firstNew - retuned).count();
    if (scan)
        QVERIFY2(delay < 1000, qPrintable(QString("First new sample after %1 ms").arg(delay)));
}

void RtlTcpTests::reportsGainOfAgc()
{
    // R820T gain table of the client
    const std::vector<float> gains = { 0.0, 0.9, 1.4, 2.7, 3.7, 7.7, 8.7,
        12.5, 14.4, 15.7, 16.6, 19.7, 20.7, 22.9, 25.4, 28.0, 29.7, 32.8,
        33.8, 36.4, 37.2, 38.6, 40.2, 42.1, 43.4, 43.9, 44.5, 48.0, 49.6 };
    const int maxIndex = int(gains.size()) - 1;

    FakeRtlTcpServer server;
    server.alternate = true;
    QVERIFY2(server.start(), "No free port for the rtl_tcp server");

    NullRadioController rc;
    CRTL_TCP_Client input(rc);
    input.setServerAddress("127.0.0.1");
    input.setPort(server.port);
    input.setFrequency(oldFrequency);
    // Manual gain: the client doesn't set a gain of its own after connecting
    input.setAgc(false);
    QVERIFY2(input.restart(), "No connection to the rtl_tcp server");

    // Unknown until the server has told the tuner type
    std::vector<DSPCOMPLEX> buffer(8192);
    for (auto t = Clock::now(); input.getGainIndex() == -1 &&
            Clock::now() - t < std::chrono::seconds(5); )
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    QCOMPARE(input.getGainIndex(), 0);

    input.setGain(maxIndex);
    QCOMPARE(input.getGainIndex(), maxIndex);
    QCOMPARE(input.getGain(), gains[maxIndex]);

    // The samples are too strong for the AGC: it reduces the gain, and the
    // index tells which one
    input.setAgc(true);
    for (auto t = Clock::now(); input.getGainIndex() == maxIndex &&
            Clock::now() - t < std::chrono::seconds(5); ) {
        input.getSamples(buffer.data(), buffer.size());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    // setGain publishes the index before sending the command and the dB
    // value afterwards; the two getters are not an atomic snapshot. Stop
    // further AGC decisions and allow an in-flight update to finish.
    input.setAgc(false);
    const auto reportsReducedGain = [&] {
        const int index = input.getGainIndex();
        return index >= 0 && index < maxIndex &&
               qFuzzyCompare(input.getGain(), gains[index]);
    };
    QTRY_VERIFY_WITH_TIMEOUT(reportsReducedGain(), 2000);
}

QTEST_GUILESS_MAIN(RtlTcpTests)
#include "tst_rtl_tcp.moc"
