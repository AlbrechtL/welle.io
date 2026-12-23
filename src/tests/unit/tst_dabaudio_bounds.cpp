/*
 * DabAudio input bounds and large-subchannel regression tests.
 * This file was generated with the help of an AI assistant (OpenAI Codex).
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
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>
#include "dab-audio.h"
#include "dab-processor.h"
#include "fib-processor.h"
#include "msc-handler.h"
#include "null_radio_controller.h"
#include "radio-receiver.h"
#include "raw_file.h"

namespace {
class CountFrames : public DabProcessor {
public:
    explicit CountFrames(std::atomic<int>& count) : count(count) {}
    void addtoFrame(uint8_t*) override { ++count; }
private:
    std::atomic<int>& count;
};

class Handlers : public ProgrammeHandlerInterface, public DataServiceHandlerInterface {
public:
    void onFrameErrors(int) override {}
    void onNewAudio(std::vector<int16_t>&&, int, const std::string&) override {}
    void onRsErrors(bool, int) override {}
    void onAacErrors(int) override {}
    void onNewDynamicLabel(const std::string&) override {}
    void onMOT(const mot_file_t&) override {}
    void onPADLengthError(size_t, size_t) override {}
    void onServiceLogo(const service_logo_t&) override {}
};

// Real FIG 0/1 decoding, without a radio or a CRC calculation: processFIB is
// called after the FIC has checked CRC. Bits are represented by one byte each.
std::vector<uint8_t> subchannelAnnouncement(int start, int length)
{
    std::vector<uint8_t> bits(256, 1);
    auto put = [&](int offset, int width, int value) {
        for (int i = 0; i < width; ++i)
            bits[offset + i] = (value >> (width - 1 - i)) & 1;
    };
    put(0, 3, 0); put(3, 5, 5); // FIG 0, five following bytes
    put(8, 8, 1);              // current configuration, extension 1
    put(16, 6, 3); put(22, 10, start);
    put(32, 1, 1); put(33, 3, 0); put(36, 2, 2); // EEP-A level 3
    put(38, 10, length);
    return bits;
}

Subchannel announcedSubchannel(int start, int length)
{
    auto bits = subchannelAnnouncement(start, length);
    NullRadioController rc;
    FIBProcessor fib(rc);
    fib.processFIB(bits.data(), 0);
    ServiceComponent component;
    component.subchannelId = 3;
    return fib.getSubchannel(component);
}
}

class TestDabAudioBounds : public QObject {
    Q_OBJECT
private slots:
    void invalidFragment_data() {
        QTest::addColumn<int>("fragment");
        QTest::newRow("zero") << 0;
        QTest::newRow("negative") << -1;
        QTest::newRow("beyond-CIF") << (864 * 64 + 1);
    }
    void invalidFragment() {
        QFETCH(int, fragment);
        std::atomic<int> frames{0};
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
            DabAudio(fragment, 8, ProtectionSettings{},
                std::make_unique<CountFrames>(frames)));
    }
    void largeLegalFragment() {
        constexpr int fragment = 576 * 64;
        ProtectionSettings settings;
        settings.eepLevel = EEPProtectionLevel::EEP_1;
        std::atomic<int> frames{0};
        DabAudio audio(fragment, 384, settings, std::make_unique<CountFrames>(frames));
        DabVirtual& input = audio; // Also cover the widened virtual interface.
        const std::vector<softbit_t> bits(fragment, 32);
        // A complete large fragment is consumed without an extra soft bit,
        // and the widened virtual interface returns the exact accepted count.
        for (int i = 0; i < 17; ++i) QCOMPARE(input.process(bits.data(), fragment), fragment);
        QTRY_COMPARE_WITH_TIMEOUT(frames.load(), 1, 5000);
    }
    void invalidSubmission_data() {
        QTest::addColumn<int>("count");
        QTest::addColumn<bool>("nullPointer");
        QTest::newRow("oversized-count") << (864 * 64 + 1) << false;
        QTest::newRow("negative-count") << -1 << false;
        QTest::newRow("minimum-count") << std::numeric_limits<int32_t>::min() << false;
        QTest::newRow("null-data") << 1 << true;
        QTest::newRow("empty-null-data") << 0 << true;
    }
    void invalidSubmission() {
        QFETCH(int, count);
        QFETCH(bool, nullPointer);
        constexpr int fragment = 384;
        std::atomic<int> frames{0};
        DabAudio audio(fragment, 8, ProtectionSettings{}, std::make_unique<CountFrames>(frames));
        std::vector<softbit_t> bits(fragment, 32);
        QCOMPARE(audio.process(nullPointer ? nullptr : bits.data(), count), 0);
        // Rejection must leave the decoder usable for valid input.
        for (int i = 0; i < 17; ++i) QCOMPARE(audio.process(bits.data(), fragment), fragment);
        QTRY_COMPARE_WITH_TIMEOUT(frames.load(), 1, 2000);
    }
    void subchannelBounds_data() {
        QTest::addColumn<int>("start");
        QTest::addColumn<int>("length");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("zero") << 0 << 0 << false;
        QTest::newRow("beyond-CIF") << 0 << 865 << false;
        QTest::newRow("maximum-field") << 0 << 1023 << false;
        QTest::newRow("crosses-end") << 859 << 6 << false;
        QTest::newRow("start-outside") << 1023 << 6 << false;
        QTest::newRow("first-slot") << 0 << 6 << true;
        QTest::newRow("last-slot") << 858 << 6 << true;
        QTest::newRow("large-legal") << 0 << 576 << true;
        QTest::newRow("full-CIF") << 0 << 864 << true;
    }
    void subchannelBounds() {
        QFETCH(int, start); QFETCH(int, length); QFETCH(bool, accepted);
        const auto sub = announcedSubchannel(start, length);
        QCOMPARE(sub.startAddr, start);
        QCOMPARE(sub.length, length);
        Handlers handlers;
        const DABParams params(2);
        MscHandler audio(params, false), data(params, false);
        QCOMPARE(audio.addSubchannel(handlers, AudioServiceComponentType::DABPlus, "", sub), accepted);
        QCOMPARE(data.addDataSubchannel(handlers, 1, true, "", sub), accepted);
        QCOMPARE(audio.streams.size(), accepted ? size_t(1) : size_t(0));
        QCOMPARE(data.streams.size(), accepted ? size_t(1) : size_t(0));
    }
    void receiverSelection_data() { subchannelBounds_data(); }
    void receiverSelection() {
        QFETCH(int, start); QFETCH(int, length); QFETCH(bool, accepted);
        for (bool unique : {false, true}) {
            NullRadioController controller;
            Handlers handlers;
            CRAWFile input(controller); // No file opened or reception started.
            RadioReceiver receiver(controller, input, RadioReceiverOptions{}, 1);
            auto& fib = receiver.ficHandler.fibProcessor;
            auto subchannel = subchannelAnnouncement(start, length);
            fib.processFIB(subchannel.data(), 0);

            // FIG 0/2 associates the actual service with subchannel 3. Feed it
            // twice, as the FIB processor confirms the service on repetition.
            std::vector<uint8_t> serviceBits(256, 1);
            auto put = [&](int offset, int width, int value) {
                for (int i = 0; i < width; ++i)
                    serviceBits[offset + i] = (value >> (width - 1 - i)) & 1;
            };
            put(0, 3, 0); put(3, 5, 6); put(8, 8, 2);
            put(16, 16, 0x4D00); put(32, 4, 0); put(36, 4, 1);
            put(40, 2, 0); put(42, 6, 63); // MSC audio, DAB+
            put(48, 6, 3); put(54, 1, 1); put(55, 1, 0);
            fib.processFIB(serviceBits.data(), 0);
            fib.processFIB(serviceBits.data(), 0);
            const auto service = receiver.getService(0x4D00);
            const auto components = receiver.getComponents(service);
            QCOMPARE(components.size(), size_t(1));
            QCOMPARE(components.front().subchannelId, 3);

            const bool selected = unique
                ? receiver.playSingleProgramme(handlers, "", service)
                : receiver.addServiceToDecode(handlers, "", service);
            QCOMPARE(selected, accepted);
            QCOMPARE(receiver.mscHandler.streams.size(), accepted ? size_t(1) : size_t(0));
        }
    }
    void reconfigurationBounds_data() { subchannelBounds_data(); }
    void reconfigurationBounds() {
        QFETCH(int, start); QFETCH(int, length); QFETCH(bool, accepted);
        Handlers handlers;
        const DABParams params(2);
        for (bool isAudio : {true, false}) {
            MscHandler msc(params, false);
            auto original = announcedSubchannel(12, 12);
            QVERIFY(isAudio ? msc.addSubchannel(handlers, AudioServiceComponentType::DABPlus, "", original)
                            : msc.addDataSubchannel(handlers, 1, true, "", original));
            const auto before = msc.streams.front().dabHandler;
            const auto update = announcedSubchannel(start, length);
            msc.reconfigure(0, {update});
            std::vector<softbit_t> bits(2 * params.K, 32);
            // Process a full real CIF so applyReconfiguration and the subsequent
            // CIF slice/decoder submission run on the production path.
            for (int block = 4; block < 76; ++block)
                msc.processMscBlock(bits.data(), block);
            QCOMPARE(msc.streams.front().subCh.length, accepted ? length : original.length);
            QCOMPARE(msc.streams.front().subCh.startAddr, accepted ? start : original.startAddr);
            if (!accepted) QCOMPARE(msc.streams.front().dabHandler, before);
            // A malformed announcement must not prevent a later valid update.
            msc.reconfigure(0, {announcedSubchannel(24, 6)});
            for (int block = 4; block < 76; ++block)
                msc.processMscBlock(bits.data(), block);
            QCOMPARE(msc.streams.front().subCh.startAddr, 24);
            QCOMPARE(msc.streams.front().subCh.length, 6);
        }
    }
};

QTEST_GUILESS_MAIN(TestDabAudioBounds)
#include "tst_dabaudio_bounds.moc"
