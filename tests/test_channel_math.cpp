// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/models/ChannelMath.hpp"

#include <QtTest/QtTest>

using namespace airmeter;

class TestChannelMath : public QObject {
    Q_OBJECT

  private slots:
    void testBandAndFrequencyConversions() {
        QCOMPARE(bandFromFrequency(2462), WifiBand::Band24GHz);
        QCOMPARE(bandFromFrequency(5320), WifiBand::Band5GHz);
        QCOMPARE(bandFromFrequency(5935), WifiBand::Band6GHz);
        QCOMPARE(bandFromFrequency(6135), WifiBand::Band6GHz);

        QCOMPARE(frequencyToChannel(2462), 11);
        QCOMPARE(frequencyToChannel(2484), 14);
        QCOMPARE(frequencyToChannel(5220), 44);
        QCOMPARE(frequencyToChannel(5320), 64);
        QCOMPARE(frequencyToChannel(5935), 2);
        QCOMPARE(frequencyToChannel(6135), 37);

        QCOMPARE(channelToFrequency(WifiBand::Band24GHz, 11), 2462);
        QCOMPARE(channelToFrequency(WifiBand::Band5GHz, 64), 5320);
        QCOMPARE(channelToFrequency(WifiBand::Band6GHz, 2), 5935);
        QCOMPARE(channelToFrequency(WifiBand::Band6GHz, 37), 6135);

        QVERIFY(isDfsChannel(WifiBand::Band5GHz, 64));
        QVERIFY(!isDfsChannel(WifiBand::Band5GHz, 44));
        QVERIFY(is6GHzPscChannel(37));
        QVERIFY(!is6GHzPscChannel(33));
    }

    void testMonitorConfigAndHt40AutoBonding() {
        const auto ch11 = computeMonitorConfig(11, u"HT20");
        QVERIFY(ch11.valid);
        QCOMPARE(ch11.primaryFreqMHz, 2462);
        QCOMPARE(ch11.centerFreq1MHz, 2462);
        QCOMPARE(ch11.widthCode, QStringLiteral("HT20"));

        // Channel 44 MUST bond above (HT40+) even if HT40 or HT40- requested.
        const auto ch44Auto = computeMonitorConfig(44, u"HT40");
        QVERIFY(ch44Auto.valid);
        QCOMPARE(ch44Auto.primaryFreqMHz, 5220);
        QCOMPARE(ch44Auto.centerFreq1MHz, 5230);
        QCOMPARE(ch44Auto.widthCode, QStringLiteral("HT40+"));

        const auto ch44Forced = computeMonitorConfig(44, u"HT40-");
        QVERIFY(ch44Forced.valid);
        QCOMPARE(ch44Forced.widthCode, QStringLiteral("HT40+"));
        QCOMPARE(ch44Forced.centerFreq1MHz, 5230);

        const auto ch48Forced = computeMonitorConfig(48, u"HT40+");
        QVERIFY(ch48Forced.valid);
        QCOMPARE(ch48Forced.widthCode, QStringLiteral("HT40-"));
        QCOMPARE(ch48Forced.centerFreq1MHz, 5230);

        // 5 GHz 80 MHz and 160 MHz center frequencies.
        const auto ch64 = computeMonitorConfig(64, u"80");
        QVERIFY(ch64.valid);
        QCOMPARE(ch64.primaryFreqMHz, 5320);
        QCOMPARE(ch64.centerFreq1MHz, 5290);
        QCOMPARE(ch64.width, ChannelWidth::Width80MHz);

        const auto ch56 = computeMonitorConfig(56, u"160");
        QVERIFY(ch56.valid);
        QCOMPARE(ch56.primaryFreqMHz, 5280);
        QCOMPARE(ch56.centerFreq1MHz, 5250);
        QCOMPARE(ch56.width, ChannelWidth::Width160MHz);

        // 6 GHz 160 MHz and 320 MHz.
        const auto ch37 = computeMonitorConfig(37, u"160", WifiBand::Band6GHz);
        QVERIFY(ch37.valid);
        QCOMPARE(ch37.primaryFreqMHz, 6135);
        QCOMPARE(ch37.centerFreq1MHz, 6185);

        // Invalid: 80 MHz on 2.4 GHz must be rejected.
        const auto bad24 = computeMonitorConfig(11, u"80");
        QVERIFY(!bad24.valid);
        QVERIFY(!bad24.errorMessage.isEmpty());
    }
};

QTEST_MAIN(TestChannelMath)
#include "test_channel_math.moc"
