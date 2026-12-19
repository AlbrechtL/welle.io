/*
 * RTL-TCP byte conservation, reset and live-overload recovery tests.
 * This file is part of welle.io and was generated with the help of an AI
 * assistant (OpenAI Codex).
 *
 * welle.io is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * welle.io is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with welle.io; if not, write to the Free Software Foundation,
 * Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA.
 */

#include <QtTest>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <thread>
#include "input/rtl_tcp.h"
#include "null_radio_controller.h"
#include "expectations.h"

namespace {
using Clock = std::chrono::steady_clock;
uint8_t sampleByte(uint64_t index) {
    uint32_t x = uint32_t(index / 2) * 2654435761u;
    x ^= x >> 16;
    return uint8_t(x >> ((index & 1) * 8));
}
// A native loopback peer avoids Qt's blocking waitFor* functions, which are
// documented to fail intermittently on Windows. Own handles until all workers
// have joined. Nonblocking send/recv loops check cancellation: shutdown alone
// does not reliably release a blocked Windows send to an unread peer.
struct NativeSocket {
    using Handle = decltype(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    Handle handle = INVALID_SOCKET;
    NativeSocket() = default;
    NativeSocket(const NativeSocket&) = delete;
    NativeSocket& operator=(const NativeSocket&) = delete;
    ~NativeSocket() { close(); }
    bool valid() const { return handle != INVALID_SOCKET; }
    bool nonblocking() {
#ifdef _WIN32
        u_long enabled = 1;
        return ::ioctlsocket(handle, FIONBIO, &enabled) == 0;
#else
        const int flags = ::fcntl(handle, F_GETFL, 0);
        return flags >= 0 && ::fcntl(handle, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
    }
    void shutdown() {
        if (!valid()) return;
#ifdef _WIN32
        ::shutdown(handle, SD_BOTH);
#else
        ::shutdown(handle, SHUT_RDWR);
#endif
    }
    void close() {
        if (!valid()) return;
#ifdef _WIN32
        ::closesocket(handle);
#else
        ::close(handle);
#endif
        handle = INVALID_SOCKET;
    }
};

struct Listener {
    NativeSocket socket;
    uint16_t port = 0;
    bool open() {
        socket.handle = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (!socket.valid()) return false;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        // Port zero gives every parallel scenario a distinct ephemeral port.
        if (::bind(socket.handle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
            return false;
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        if (::getsockname(socket.handle, reinterpret_cast<sockaddr*>(&address), &length) != 0 ||
                ::listen(socket.handle, 4) != 0)
            return false;
        port = ntohs(address.sin_port);
        return true;
    }
};

bool retrySocketIO() {
#ifdef _WIN32
    const int error = ::WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

bool sendAll(NativeSocket& socket, const void* data, size_t size,
             const std::atomic<bool>* running = nullptr) {
    const auto* bytes = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < size) {
        if (running && !running->load()) return false;
        const auto count = ::send(socket.handle, bytes + sent, int(size - sent), MSG_NOSIGNAL);
        if (count < 0 && retrySocketIO()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (count <= 0) return false;
        sent += size_t(count);
    }
    return true;
}

class Source {
public:
    std::atomic<bool> running{true};
    std::atomic<bool> failed{false};
    std::atomic<bool> commandsSeen{false};
    uint16_t port = 0;
    std::atomic<uint64_t> bytesSent{0};
    std::atomic<bool> loud{false};
    std::atomic<int> gainTenths{250};
    std::atomic<unsigned> gainCommands{0};
    ~Source() {
        running = false;
        // Wake accept even if a test failed before connecting its client.
        if (thread.joinable()) {
            Socket wake;
            try { wake.connect("127.0.0.1", port, 1); }
            catch (...) { /* The CTest deadline still bounds a failed wakeup. */ }
        }
        {
            std::lock_guard<std::mutex> lock(peerMutex);
            peer.shutdown();
        }
        if (thread.joinable()) thread.join();
        if (commandThread.joinable()) commandThread.join();
    }
    void start(uint64_t byteLimit = 0, bool withHeader = true, double speed = 1.0, int pattern = 0, bool bursts = false) {
        if (!listener.open()) { failed = true; return; }
        port = listener.port;
        thread = std::thread([this, byteLimit, withHeader, speed, pattern, bursts] {
            const auto accepted = ::accept(listener.socket.handle, nullptr, nullptr);
            {
                std::lock_guard<std::mutex> lock(peerMutex);
                peer.handle = accepted;
            }
            if (!running) return;
            if (!peer.valid() || !peer.nonblocking()) { failed = true; return; }
#ifdef SO_NOSIGPIPE
            int noSigpipe = 1;
            ::setsockopt(peer.handle, SOL_SOCKET, SO_NOSIGPIPE, &noSigpipe, sizeof(noSigpipe));
#endif
            commandThread = std::thread([this] {
                char commands[256];
                std::vector<uint8_t> pending;
                while (running) {
                    const auto count = ::recv(peer.handle, commands, sizeof(commands), 0);
                    if (count < 0 && retrySocketIO()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        continue;
                    }
                    if (count <= 0) break;
                    commandsSeen = true;
                    pending.insert(pending.end(), commands, commands + count);
                    while (pending.size() >= 5) {
                        if (pending[0] == 4) {
                            uint32_t value = 0;
                            for (int i = 1; i < 5; ++i) value = (value << 8) | pending[i];
                            gainTenths = int32_t(value);
                            ++gainCommands;
                        }
                        pending.erase(pending.begin(), pending.begin() + 5);
                    }
                }
            });
            // Deliberately split RTL0 metadata across writes.
            const char header[12] = {'R','T','L','0',0,0,0,5,0,0,0,29};
            if (withHeader) {
                if (!sendAll(peer, header, 5, &running)) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                if (!sendAll(peer, header + 5, 7, &running)) return;
            }
            uint64_t sent = 0;
            const auto start = Clock::now();
            const double rate = 2.0 * INPUT_RATE * speed;
            int appliedGain = gainTenths;
            int pendingGain = appliedGain;
            auto applyAt = start;
            std::vector<uint8_t> bytes(8192);
            while (running) {
                if (byteLimit && sent >= byteLimit) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    continue;
                }
                const auto now = Clock::now();
                if (now >= applyAt) appliedGain = pendingGain;
                if (gainTenths != pendingGain) {
                    pendingGain = gainTenths;
                    applyAt = now + std::chrono::milliseconds(150);
                }
                const int amplitude = std::clamp(int(std::lround((loud ? 50 : 10) *
                        std::pow(10.0, (appliedGain / 10.0 - 25.0) / 20.0))), 1, 120);
                for (size_t i = 0; i < bytes.size(); ++i) {
                    const uint64_t index = sent + i;
                    // Four bytes encode their sequence group, allowing age and
                    // discontinuities to be measured at the real client output.
                    if (pattern == 1) bytes[i] = uint8_t((index / 4) >> ((index % 4) * 8));
                    else if (pattern == 2) bytes[i] = uint8_t(128 + ((index / 2) % 2 ? amplitude : -amplitude));
                    else bytes[i] = sampleByte(index);
                }
                if (!sendAll(peer, bytes.data(), bytes.size(), &running)) break;
                sent += bytes.size();
                bytesSent = sent;
                // Optional quarter-second batches model a server catching up
                // after network scheduling delays, without changing mean rate.
                if (!bursts || sent % (128 * bytes.size()) == 0)
                    std::this_thread::sleep_until(start + std::chrono::duration_cast<Clock::duration>(
                        std::chrono::duration<double>(sent / rate)));
            }
        });
    }
private:
    Listener listener;
    NativeSocket peer;
    std::mutex peerMutex;
    std::thread thread;
    std::thread commandThread;
};
}

class RtlTcpFlowTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { hideDebugOutput(); }

    void sourceCleanup_data() {
        QTest::addColumn<bool>("connectPeer");
        QTest::newRow("without-client") << false;
        QTest::newRow("unread-peer") << true;
    }
    void sourceCleanup() {
        QFETCH(bool, connectPeer);
        // Keep the peer open until after the source has been destroyed.
        Socket client;
        Clock::time_point cleanupStarted;
        {
            Source server;
            server.start();
            QVERIFY(server.port != 0);
            if (connectPeer) {
                QVERIFY(client.connect("127.0.0.1", server.port, 2));
                // Leave the peer unread so the sender encounters backpressure.
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
            cleanupStarted = Clock::now();
        }
        QVERIFY(Clock::now() - cleanupStarted < std::chrono::seconds(2));
    }

    void fullDecoderPreservesBytes() {
        RingBuffer<uint8_t> source(128), destination(16);
        uint8_t bytes[128], scratch[32], read[16];
        for (int i = 0; i < 128; ++i) bytes[i] = uint8_t(i);
        QCOMPARE(source.putDataIntoBuffer(bytes, 128), 128);
        QCOMPARE(CRTL_TCP_Client::transferIQ(source, destination, scratch, 32), 16);
        for (int i = 0; i < 100; ++i)
            QCOMPARE(CRTL_TCP_Client::transferIQ(source, destination, scratch, 32), 0);
        QCOMPARE(source.GetRingBufferReadAvailable(), 112);
        int consumed = 0;
        while (consumed < 128) {
            const int count = destination.getDataFromBuffer(read, 16);
            QVERIFY(count > 0);
            for (int i = 0; i < count; ++i) QCOMPARE(read[i], bytes[consumed + i]);
            consumed += count;
            CRTL_TCP_Client::transferIQ(source, destination, scratch, 32);
        }
        QCOMPARE(source.GetRingBufferReadAvailable(), 0);
    }

    void completePairsOnly() {
        RingBuffer<uint8_t> source(8), destination(8);
        uint8_t data[8] = {}, scratch[8];
        source.putDataIntoBuffer(data, 8);
        destination.putDataIntoBuffer(data, 7);
        QCOMPARE(CRTL_TCP_Client::transferIQ(source, destination, scratch, 8), 0);
        QCOMPARE(source.GetRingBufferReadAvailable(), 8);
        destination.FlushRingBuffer();
        QCOMPARE(CRTL_TCP_Client::transferIQ(source, destination, scratch, 3), 2);
        QCOMPARE(source.GetRingBufferReadAvailable(), 6);
    }

    void pendingReceiveCanBeCancelled_data() {
        QTest::addColumn<bool>("reset");
        QTest::newRow("reset") << true;
        QTest::newRow("stop") << false;
    }

    void pendingReceiveCanBeCancelled() {
        QFETCH(bool, reset);
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        input.setAgc(false);
        input.connected = true;
        input.rtlsdrRunning = true;
        const uint64_t generation = input.bufferGeneration;
        const std::vector<uint8_t> block(8192, 0x7e);
        if (reset) input.reset();
        else input.stop();
        // Exercise the same publication function as receiveData: this block
        // began before the reset/stop and must not enter the cleared queues.
        input.publishSamples(block, generation);
        QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), 0);
        QCOMPARE(input.getSamplesToRead(), 0);
        // Cancellation must not discard a block from the new generation.
        if (reset) {
            input.publishSamples(block, input.bufferGeneration);
            QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), int(block.size()));
        }
        input.stop();
    }

    void incompleteHeaderDisconnect_data() {
        QTest::addColumn<int>("length");
        for (int length : {0, 1, 3, 5, 11})
            QTest::newRow(qPrintable(QString::number(length))) << length;
    }
    void incompleteHeaderDisconnect() {
        QFETCH(int, length);
        Listener server;
        QVERIFY(server.open());
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        input.connected = input.sock.connect("127.0.0.1", server.port, 2);
        QVERIFY(input.connected);
        NativeSocket peer;
        peer.handle = ::accept(server.socket.handle, nullptr, nullptr);
        QVERIFY(peer.valid());
        const QByteArray header = QByteArray::fromHex("52544c30000000050000001d");
        QVERIFY(sendAll(peer, header.constData(), size_t(length)));
        peer.close();
        input.rtlsdrRunning = true;
        std::atomic<bool> finished{false}, failed{false};
        input.receiveThread = std::thread([&] {
            try { input.receiveData(); } catch (...) { failed = true; }
            finished = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 2000);
        input.stop();
        QVERIFY(!failed);
        QVERIFY(!input.connected);
        QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), 0);
        QCOMPARE(input.sampleBuffer.GetRingBufferReadAvailable(), 0);
    }

    void pausedDecoderPreservesBytes_data() {
        QTest::addColumn<bool>("withHeader");
        QTest::addColumn<bool>("bursts");
        QTest::newRow("rtl0-header") << true << false;
        QTest::newRow("headerless") << false << false;
        QTest::newRow("bursty-server") << true << true;
    }
    void pausedDecoderPreservesBytes() {
        QFETCH(bool, withHeader);
        QFETCH(bool, bursts);
        Source server; server.start(0, withHeader, 1.0, 0, bursts);
        QVERIFY(server.port != 0);
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        input.setServerAddress("127.0.0.1"); input.setPort(server.port);
        input.setAgc(false);
        QVERIFY(input.restart());
        // A short pause fits inside the reservoir and must preserve every byte.
        std::this_thread::sleep_for(std::chrono::milliseconds(750));
        uint64_t consumed = 0;
        std::vector<DSPCOMPLEX> samples(32768);
        const auto until = Clock::now() + std::chrono::seconds(5);
        while (Clock::now() < until) {
            const int count = input.getSamples(samples.data(), samples.size());
            for (int i = 0; i < count; ++i) {
                const float re = (float(sampleByte(consumed)) - 128) / 128;
                const float im = (float(sampleByte(consumed + 1)) - 128) / 128;
                if (samples[i].real() != re || samples[i].imag() != im)
                    QFAIL(qPrintable(QString("IQ mismatch at byte %1").arg(consumed)));
                consumed += 2;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        QVERIFY(consumed > 2 * INPUT_RATE);
        QVERIFY(!server.failed);
    }
    void sustainedOverload_data() {
        QTest::addColumn<double>("sourceSpeed");
        QTest::addColumn<int>("consumerPercent");
        QTest::newRow("slow-decoder") << 1.0 << 25;
        QTest::newRow("stopped-decoder") << 1.0 << 0;
        QTest::newRow("fast-source-2-percent") << 1.02 << 100;
        QTest::newRow("fast-source-25-percent") << 1.25 << 100;
        QTest::newRow("fast-source-double") << 2.0 << 100;
    }
    void sustainedOverload() {
        QFETCH(double, sourceSpeed);
        QFETCH(int, consumerPercent);
        Source server; server.start(0, true, sourceSpeed, 1);
        NullRadioController controller;
        // 256 KiB keeps the +2% case short: after the half-full start,
        // the remaining 128 KiB fills in about 1.6 s at 81,920 excess B/s.
        // Only this test constructor changes capacity; production keeps 8 MiB.
        CRTL_TCP_Client input(controller, 256 * 1024);
        input.setAgc(false);
        input.setServerAddress("127.0.0.1"); input.setPort(server.port);
        QVERIFY(input.restart());
        uint64_t generation;
        { std::lock_guard<std::mutex> lock(input.sampleMutex); generation = input.bufferGeneration; }
        uint64_t previousEnd = 0;
        uint64_t resets = 0;
        unsigned discontinuities = 0;
        double maxAge = 0;
        std::vector<DSPCOMPLEX> samples(8192);
        const auto start = Clock::now();
        auto next = start;
        // Stop once repeated recovery is observed, with a deadline for a
        // broken client. Fast overloads need not stream for the +2% deadline.
        while (Clock::now() - start < std::chrono::seconds(10)) {
            const int count = consumerPercent ? input.getSamples(samples.data(), samples.size()) : 0;
            if (count) {
                QVERIFY(count % 2 == 0);
                const auto sequence = [&](int pos) {
                    uint32_t value = 0;
                    for (int j = 0; j < 4; ++j) {
                        const float part = j % 2 ? samples[pos + j/2].imag() : samples[pos + j/2].real();
                        value |= uint32_t(std::lround(part * 128 + 128)) << (8*j);
                    }
                    return uint64_t(value) * 4;
                };
                const uint64_t first = sequence(0);
                const uint64_t last = sequence(count - 2);
                QCOMPARE(last - first, uint64_t(count * 2 - 4));
                if (previousEnd && first != previousEnd) {
                    QVERIFY(first > previousEnd);
                    ++discontinuities;
                }
                previousEnd = last + 4;
                // bytesSent is published immediately after send; allow one
                // in-flight chunk if the receiving thread wins that race.
                const uint64_t sent = server.bytesSent;
                const double age = double(sent > first ? sent - first : 0) / (2 * INPUT_RATE * sourceSpeed);
                maxAge = std::max(maxAge, age);
                QVERIFY2(age < 3.5, qPrintable(QString("Output lag %1 seconds").arg(age)));
            }
            { std::lock_guard<std::mutex> lock(input.sampleMutex); resets = input.bufferGeneration - generation; }
            if (resets >= 2 && (!consumerPercent || discontinuities >= 2)) break;
            next += std::chrono::microseconds(consumerPercent ?
                    int64_t(8192.0 / INPUT_RATE * 100 / consumerPercent * 1e6) : 10000);
            std::this_thread::sleep_until(next);
        }
        QVERIFY(resets >= 2);
        if (consumerPercent) QVERIFY(discontinuities >= 2);
        // The socket reader must still track the source even with no decoder.
        const double sentSeconds = double(server.bytesSent) / (2 * INPUT_RATE * sourceSpeed);
        const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
        QVERIFY2(sentSeconds > seconds - 0.5, qPrintable(QString("Sender stalled at %1 seconds").arg(sentSeconds)));
        qInfo("source=%.2f consumer=%d resets=%llu gaps=%u maximumAge=%.3f sentSeconds=%.3f",
              sourceSpeed, consumerPercent, (unsigned long long)resets, discontinuities, maxAge, sentSeconds);
        input.stop();
        QVERIFY(!server.failed);
    }

    void agcWithStoppedDecoder_data() {
        QTest::addColumn<double>("sourceSpeed");
        QTest::newRow("nominal") << 1.0;
        QTest::newRow("double-rate") << 2.0;
    }
    void agcWithStoppedDecoder() {
        QFETCH(double, sourceSpeed);
        Source server; server.start(0, true, sourceSpeed, 2);
        NullRadioController controller;
        CRTL_TCP_Client input(controller, 256 * 1024);
        input.setServerAddress("127.0.0.1"); input.setPort(server.port);
        input.setAgc(true);
        QVERIFY(input.restart());
        uint64_t generation;
        { std::lock_guard<std::mutex> lock(input.sampleMutex); generation = input.bufferGeneration; }
        // Never consume decoder samples. The first upward gain step can
        // precede the source's delayed response. Wait for a measured level
        // in the AGC band before using the gain as the next phase's baseline.
        const auto levelInBand = [&] {
            const float level = input.agc.lastLevelDb();
            return level >= input.agc.highLevelDb() - 6 &&
                   level <= input.agc.highLevelDb();
        };
        QTRY_VERIFY_WITH_TIMEOUT(input.getGain() > 25 && levelInBand(), 4500);
        const auto overrunOccurred = [&] {
            std::lock_guard<std::mutex> lock(input.sampleMutex);
            return input.bufferGeneration > generation;
        };
        QTRY_VERIFY_WITH_TIMEOUT(overrunOccurred(), 2000);
        const float quietGain = input.getGain();
        QVERIFY(quietGain > 25);
        qInfo("Weak signal baseline: gain=%.1f level=%.1f dBFS",
              quietGain, input.agc.lastLevelDb());
        const unsigned before = server.gainCommands;
        server.loud = true;
        QTRY_VERIFY_WITH_TIMEOUT(input.getGain() < quietGain - 6, 2500);
        // Client gain and server command reception are asynchronous. Verify
        // the command at the peer, not just the client's cached gain value.
        QTRY_VERIFY_WITH_TIMEOUT(server.gainCommands > before &&
                server.gainTenths / 10.0f < quietGain - 6, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(levelInBand(), 4500);
        const float loudGain = input.getGain();
        qInfo("Strong signal baseline: gain=%.1f level=%.1f dBFS",
              loudGain, input.agc.lastLevelDb());
        server.loud = false;
        QTRY_VERIFY_WITH_TIMEOUT(input.getGain() > loudGain + 6, 4500);
        QTRY_VERIFY_WITH_TIMEOUT(server.gainTenths / 10.0f > loudGain + 6, 2000);
        QVERIFY(input.isConnected());
        QVERIFY(!server.failed);
        input.stop();
    }

    void overrunDiscardsOldSamples() {
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        QCOMPARE(input.sampleNetworkBuffer.GetBufferSize(), 8 * 1024 * 1024);
        input.connected = true; input.rtlsdrRunning = true;
        input.setAgc(false);
        // A full network reservoir alone triggers recovery, even when the
        // decoder still has free space. All old local samples must disappear.
        const std::vector<uint8_t> old(1024, 128), fresh(8192, 130);
        input.sampleBuffer.putDataIntoBuffer(old.data(), old.size());
        input.spectrumSampleBuffer.putDataIntoBuffer(old.data(), old.size());
        const std::vector<uint8_t> full(input.sampleNetworkBuffer.GetBufferSize(), 128);
        input.sampleNetworkBuffer.putDataIntoBuffer(full.data(), full.size());
        const auto generation = input.bufferGeneration;
        input.publishSamples(fresh, generation);
        QCOMPARE(input.bufferGeneration, generation + 1);
        QCOMPARE(input.sampleBuffer.GetRingBufferReadAvailable(), 0);
        QCOMPARE(input.spectrumSampleBuffer.GetRingBufferReadAvailable(), 0);
        QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), int(fresh.size()));
        // A pre-overrun block may not reintroduce stale data afterwards.
        input.publishSamples(old, generation);
        QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), int(fresh.size()));
        std::vector<uint8_t> received(fresh.size());
        QCOMPARE(input.sampleNetworkBuffer.getDataFromBuffer(received.data(), received.size()), int(fresh.size()));
        QVERIFY(received == fresh);
        input.stop();
    }

    void initialTuneDiscardsSettlingSamples() {
        Source server; server.start();
        QVERIFY(server.port != 0);
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        input.setServerAddress("127.0.0.1"); input.setPort(server.port);
        input.setAgc(false); input.setFrequency(174928000);
        const size_t discarded = size_t(input.settleMs) * INPUT_RATE * 2 / 1000;
        QVERIFY(input.restart());
        QTRY_VERIFY_WITH_TIMEOUT(input.getSamplesToRead() >= 1024, 4000);
        std::vector<DSPCOMPLEX> samples(1024);
        QCOMPARE(input.getSamples(samples.data(), samples.size()), int(samples.size()));
        for (size_t i=0; i<samples.size(); ++i) {
            QCOMPARE(samples[i].real(), (float(sampleByte(discarded+2*i))-128)/128);
            QCOMPARE(samples[i].imag(), (float(sampleByte(discarded+2*i+1))-128)/128);
        }
        QVERIFY(!server.failed);
    }
    void connectedRetune_data() {
        QTest::addColumn<bool>("blocked");
        QTest::newRow("active") << false;
        QTest::newRow("decoder-blocked") << true;
    }
    void connectedRetune() {
        QFETCH(bool, blocked);
        Source server; server.start();
        QVERIFY(server.port != 0);
        std::atomic<bool> finished{false}, failed{false};
        NullRadioController controller;
        CRTL_TCP_Client input(controller);
        input.setAgc(false);
        input.connected = input.sock.connect("127.0.0.1", server.port, 2);
        QVERIFY(input.connected);
        input.rtlsdrRunning = true;
        if (blocked) {
            std::vector<uint8_t> full(input.sampleNetworkBuffer.GetBufferSize(), 0x7e);
            QCOMPARE(input.sampleNetworkBuffer.putDataIntoBuffer(full.data(), full.size()), int(full.size()));
        }
        input.receiveThread = std::thread([&] {
            try { input.receiveData(); } catch (...) { failed = true; }
            finished = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(server.commandsSeen.load(), 2000);
        {
            QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 2000);
            QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), 8192-12);
        }
        input.setFrequency(229072000); input.reset();
        QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 2000);
        input.receiveThread.join();
        QVERIFY(!failed);
        QCOMPARE(input.sampleNetworkBuffer.GetRingBufferReadAvailable(), 0);
        const size_t discarded = size_t(input.settleMs) * INPUT_RATE * 2 / 1000;
        QCOMPARE(input.discardBytes.load(), discarded);
        finished = false;
        input.receiveThread = std::thread([&] {
            try {
                while (input.rtlsdrRunning) {
                    input.receiveData();
                    std::lock_guard<std::mutex> lock(input.sampleMutex);
                    if (input.sampleNetworkBuffer.GetRingBufferReadAvailable() > 0) break;
                }
            } catch (...) { failed = true; }
            finished = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(finished.load(), 3000);
        input.receiveThread.join();
        QVERIFY(!failed);
        QCOMPARE(input.discardBytes.load(), size_t(0));
        uint8_t scratch[8192];
        const int bytes = CRTL_TCP_Client::transferIQ(input.sampleNetworkBuffer, input.sampleBuffer, scratch, sizeof(scratch));
        QVERIFY(bytes > 0);
        std::vector<DSPCOMPLEX> samples(bytes/2);
        QCOMPARE(input.getSamples(samples.data(), samples.size()), int(samples.size()));
        // One block was consumed before the reset, including its 12-byte header.
        const size_t first = 8192-12+discarded;
        for (size_t i=0; i<samples.size(); ++i) {
            QCOMPARE(samples[i].real(), (float(sampleByte(first+2*i))-128)/128);
            QCOMPARE(samples[i].imag(), (float(sampleByte(first+2*i+1))-128)/128);
        }
        QVERIFY(!server.failed);
    }
};
QTEST_GUILESS_MAIN(RtlTcpFlowTests)
#include "tst_rtl_tcp_flow.moc"
