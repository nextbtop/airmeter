// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/parser/Dot11Parser.hpp"
#include "core/parser/RadiotapParser.hpp"

#include <QtTest/QtTest>
#include <array>
#include <vector>

using namespace airmeter;

namespace {

void pushLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
}

void pushLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

std::vector<std::uint8_t> buildRadiotapWithFlagsRssiMcs(std::uint8_t flags, std::int8_t rssiDbm,
                                                        std::uint8_t mcs, bool is40, bool sgi) {
    // Present: bit 1 (FLAGS), bit 5 (DBM_ANTSIGNAL), bit 19 (MCS)
    std::vector<std::uint8_t> rt;
    rt.push_back(0); // ver
    rt.push_back(0); // pad
    pushLe16(rt, 13); // 8 + 1 + 1 + 3 = 13 bytes
    pushLe32(rt, (1U << 1U) | (1U << 5U) | (1U << 19U));
    rt.push_back(flags);
    rt.push_back(static_cast<std::uint8_t>(rssiDbm));
    rt.push_back(0x07); // HAVE_BW | HAVE_MCS | HAVE_GI
    rt.push_back(static_cast<std::uint8_t>((is40 ? 1U : 0U) | (sgi ? 0x04U : 0U)));
    rt.push_back(mcs);
    return rt;
}

} // namespace

class TestRadiotapDot11 : public QObject {
    Q_OBJECT

  private slots:
    void testPhyRateFormulas() {
        // HT 20 MHz 1SS MCS 7 SGI = 72.22 Mbps
        QVERIFY(qAbs(computeHtRateMbps(7, false, true) - 72.222) < 0.05);
        // HT 20 MHz 2SS MCS 15 SGI = 144.44 Mbps
        QVERIFY(qAbs(computeHtRateMbps(15, false, true) - 144.444) < 0.05);
        // VHT 40 MHz 2SS MCS 9 SGI = 400.0 Mbps
        QVERIFY(qAbs(computeVhtRateMbps(9, 2, 40, true) - 400.0) < 0.05);
        // VHT 80 MHz 2SS MCS 9 SGI = 866.67 Mbps
        QVERIFY(qAbs(computeVhtRateMbps(9, 2, 80, true) - 866.667) < 0.05);
        // HE 80 MHz 2SS MCS 11 GI 0.8 us = 1200.98 Mbps
        QVERIFY(qAbs(computeHeRateMbps(11, 2, 80, 0) - 1200.98) < 0.1);
        // HE 160 MHz 2SS MCS 11 GI 0.8 us = 2401.96 Mbps
        QVERIFY(qAbs(computeHeRateMbps(11, 2, 160, 0) - 2401.96) < 0.1);
    }

    void testQosDataDownlinkHeaderOnlySliceAndBadFcs() {
        const std::array<std::uint8_t, 6> bssid = {0x34, 0x0A, 0x33, 0x52, 0x78, 0x48};
        const std::array<std::uint8_t, 6> client = {0x04, 0xEC, 0xD8, 0x8F, 0x1D, 0xD5};

        auto frame = buildRadiotapWithFlagsRssiMcs(0x10 /* HAS_FCS */, -48, 7, false, true);
        // QoS Data (type 2, subtype 8 -> 0x88), FromDS=1 | Protected=1 -> 0x42
        frame.push_back(0x88);
        frame.push_back(0x42);
        pushLe16(frame, 0); // duration
        frame.insert(frame.end(), client.begin(), client.end()); // Addr1 = RA/Client
        frame.insert(frame.end(), bssid.begin(), bssid.end());   // Addr2 = TA/BSSID
        frame.insert(frame.end(), bssid.begin(), bssid.end());   // Addr3 = SA
        pushLe16(frame, static_cast<std::uint16_t>(123U << 4U)); // seq = 123
        pushLe16(frame, 0x0003);                                 // QoS TID = 3

        // Simulate header-only capture (only 39 bytes captured, but full wireLen = 1517 bytes!)
        // airBytes = 1517 - 13 = 1504; overhead = 26 MAC + 4 FCS + 64 = 94; estBytes = 1410.
        const ParsedPacket pkt = parseRadiotapDot11Frame(1700000000.25, 1517U, frame);
        QVERIFY(pkt.valid);
        QVERIFY(!pkt.badFcs);
        QVERIFY(!pkt.isEapol);
        QCOMPARE(pkt.kind, FrameKind::DataDownlink);
        QCOMPARE(pkt.bssid, QStringLiteral("34:0A:33:52:78:48"));
        QCOMPARE(pkt.clientMac, QStringLiteral("04:EC:D8:8F:1D:D5"));
        QCOMPARE(pkt.seq, std::uint16_t{123});
        QCOMPARE(pkt.tid, std::uint8_t{3});
        QCOMPARE(pkt.airBytes, std::uint32_t{1504});
        QCOMPARE(pkt.estBytes, std::uint32_t{1410});
        QVERIFY(pkt.rssiDbm.has_value());
        QCOMPARE(*pkt.rssiDbm, -48.0);
        QVERIFY(pkt.phyRateMbps.has_value());
        QVERIFY(qAbs(*pkt.phyRateMbps - 72.222) < 0.05);

        // Now mark BADFCS (0x40) in Radiotap flags: must be flagged badFcs!
        frame[8] |= 0x40U;
        const ParsedPacket bad = parseRadiotapDot11Frame(1700000000.5, 1517U, frame);
        QVERIFY(bad.valid);
        QVERIFY(bad.badFcs);
        QCOMPARE(bad.kind, FrameKind::Ignored);
    }

    void testEapolExclusionAndBeaconParsing() {
        const std::array<std::uint8_t, 6> bssid = {0x34, 0x0A, 0x33, 0x52, 0x78, 0x48};
        const std::array<std::uint8_t, 6> client = {0x04, 0xEC, 0xD8, 0x8F, 0x1D, 0xD5};

        // 1) Unencrypted EAPOL QoS Data frame must be excluded!
        auto eapol = buildRadiotapWithFlagsRssiMcs(0x00, -50, 0, false, false);
        eapol.push_back(0x88);
        eapol.push_back(0x02); // FromDS=1, Protected=0
        pushLe16(eapol, 0);
        eapol.insert(eapol.end(), client.begin(), client.end());
        eapol.insert(eapol.end(), bssid.begin(), bssid.end());
        eapol.insert(eapol.end(), bssid.begin(), bssid.end());
        pushLe16(eapol, 16);
        pushLe16(eapol, 0);
        const std::array<std::uint8_t, 8> llcEapol = {0xAA, 0xAA, 0x03, 0x00,
                                                      0x00, 0x00, 0x88, 0x8E};
        eapol.insert(eapol.end(), llcEapol.begin(), llcEapol.end());

        const ParsedPacket eapolPkt =
            parseRadiotapDot11Frame(1700000001.0, static_cast<std::uint32_t>(eapol.size()), eapol);
        QVERIFY(eapolPkt.valid);
        QVERIFY(eapolPkt.isEapol);
        QCOMPARE(eapolPkt.kind, FrameKind::Ignored);

        // 2) Beacon frame with SSID "DLINKAP" + BSS Load 51/255 (20%)
        auto bcn = buildRadiotapWithFlagsRssiMcs(0x00, -47, 0, false, false);
        bcn.push_back(0x80); // Type 0, Subtype 8 (Beacon)
        bcn.push_back(0x00);
        pushLe16(bcn, 0);
        for (int i = 0; i < 6; ++i) {
            bcn.push_back(0xFF); // Broadcast DA
        }
        bcn.insert(bcn.end(), bssid.begin(), bssid.end()); // SA
        bcn.insert(bcn.end(), bssid.begin(), bssid.end()); // BSSID
        pushLe16(bcn, 0);
        for (int i = 0; i < 12; ++i) {
            bcn.push_back(0x00); // Fixed beacon params
        }
        // IE 0: SSID "DLINKAP"
        bcn.push_back(0);
        bcn.push_back(7);
        const char* ssid = "DLINKAP";
        for (int i = 0; i < 7; ++i) {
            bcn.push_back(static_cast<std::uint8_t>(ssid[i]));
        }
        // IE 11: BSS Load (CU = 51/255 = 20%)
        bcn.push_back(11);
        bcn.push_back(5);
        bcn.push_back(2);
        bcn.push_back(0);
        bcn.push_back(51);
        bcn.push_back(0);
        bcn.push_back(0);

        const ParsedPacket bcnPkt =
            parseRadiotapDot11Frame(1700000002.0, static_cast<std::uint32_t>(bcn.size()), bcn);
        QVERIFY(bcnPkt.valid);
        QCOMPARE(bcnPkt.kind, FrameKind::Beacon);
        QCOMPARE(bcnPkt.bssid, QStringLiteral("34:0A:33:52:78:48"));
        QCOMPARE(bcnPkt.ssid, QStringLiteral("DLINKAP"));
        QVERIFY(bcnPkt.bssLoadPct.has_value());
        QVERIFY(qAbs(*bcnPkt.bssLoadPct - 20.0) < 0.1);

        // 3) Truncated/malformed buffer must safely return invalid without UB
        const std::array<std::uint8_t, 5> tiny = {0, 0, 50, 0, 0};
        const ParsedPacket badRt = parseRadiotapDot11Frame(0.0, 5U, tiny);
        QVERIFY(!badRt.valid);
    }
};

QTEST_MAIN(TestRadiotapDot11)
#include "test_radiotap_dot11.moc"
