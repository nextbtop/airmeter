// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/oui/OuiDatabase.hpp"
#include "core/parser/IeParser.hpp"

#include <QtTest/QtTest>

using namespace airmeter;

namespace {

void appendIe(QByteArray& blob, std::uint8_t id, const QByteArray& payload) {
    blob.append(static_cast<char>(id));
    blob.append(static_cast<char>(payload.size()));
    blob.append(payload);
}

void appendWpsAttr(QByteArray& wps, std::uint16_t type, const QByteArray& val) {
    wps.append(static_cast<char>((type >> 8U) & 0xFFU));
    wps.append(static_cast<char>(type & 0xFFU));
    wps.append(static_cast<char>((val.size() >> 8U) & 0xFFU));
    wps.append(static_cast<char>(val.size() & 0xFFU));
    wps.append(val);
}

} // namespace

class TestIeOui : public QObject {
    Q_OBJECT

  private slots:
    void testOuiDatabaseResourceAndMacHelpers() {
        const OuiDatabase& db = OuiDatabase::instance();
        QVERIFY2(db.size() > 30000U, "Embedded IEEE OUI database should load >30k entries");

        // D-Link prefix (34:0A:33)
        const QString dlink = db.lookup(u"34:0a:33:52:78:48");
        QVERIFY2(dlink.contains(u"D-Link", Qt::CaseInsensitive), qPrintable(dlink));

        QCOMPARE(OuiDatabase::normalizeMac(u"34-0a-33-52-78-48"),
                 QStringLiteral("34:0A:33:52:78:48"));
        QVERIFY(!OuiDatabase::isLocallyAdministered(u"34:0A:33:52:78:48"));
        QVERIFY(OuiDatabase::isLocallyAdministered(u"FE:3F:FC:48:B8:74"));
        QVERIFY(OuiDatabase::isUnicastMac(u"34:0A:33:52:78:48"));
        QVERIFY(!OuiDatabase::isUnicastMac(u"FF:FF:FF:FF:FF:FF"));
        QVERIFY(!OuiDatabase::isUnicastMac(u"01:00:5E:00:00:01"));

        const QString anon1 = OuiDatabase::anonymizeMacPreservingOui(u"34:0A:33:52:78:48");
        const QString anon2 = OuiDatabase::anonymizeMacPreservingOui(u"34:0a:33:52:78:48");
        QCOMPARE(anon1, anon2);
        QVERIFY(anon1.startsWith(u"34:0A:33:"));
        QVERIFY(anon1 != u"34:0A:33:52:78:48");
    }

    void testIeParserBeamformingBssLoadAndWps() {
        QByteArray ies;
        appendIe(ies, 0U, QByteArrayLiteral("DLINK5G"));

        // BSS Load: stations=2, CU=51/255 (20.0%)
        QByteArray bssLoad(5, '\0');
        bssLoad[0] = 2;
        bssLoad[2] = 51;
        appendIe(ies, 11U, bssLoad);

        // HT Operation: Ch 44, secondary channel ABOVE (HT40+)
        QByteArray htOp(22, '\0');
        htOp[0] = 44;
        htOp[1] = static_cast<char>(0x05); // staChanWidth=1 (bit 2), secondaryOffset=1 (above)
        appendIe(ies, 61U, htOp);

        // VHT Capabilities: SU Beamformer (bit 11 = 0x0800) + 2 streams
        QByteArray vhtCap(12, '\0');
        vhtCap[1] = static_cast<char>(0x08); // bit 11
        vhtCap[4] = static_cast<char>(0xFA); // 2 streams supported (bits 0..3 != 3, bits 4..7 = 3)
        vhtCap[5] = static_cast<char>(0xFF);
        appendIe(ies, 191U, vhtCap);

        // WPS Vendor Specific IE: Model = DAP-1665
        QByteArray wps;
        wps.append("\x00\x50\xF2\x04", 4);
        appendWpsAttr(wps, 0x1023U, QByteArrayLiteral("DAP-1665"));
        appendIe(ies, 221U, wps);

        RawBssInput in;
        in.bssid = QStringLiteral("34:0a:33:52:78:4c");
        in.frequencyMHz = 5220;
        in.signalDbm = -57.0;
        in.capabilityInfo = 0x0431;
        in.rawIes = ies;

        const AccessPoint ap = parseBss(in, &OuiDatabase::instance());
        QCOMPARE(ap.ssid, QStringLiteral("DLINK5G"));
        QCOMPARE(ap.channel, 44);
        QCOMPARE(ap.band, WifiBand::Band5GHz);
        QCOMPARE(ap.standard, WifiStandard::Wifi5_80211ac);
        QCOMPARE(ap.channelWidth, ChannelWidth::Width40MHz);
        QCOMPARE(ap.monitorWidthCode(), QStringLiteral("HT40+"));
        QCOMPARE(ap.routerModel, QStringLiteral("DAP-1665"));
        QVERIFY(ap.hasVhtBeamformer);
        QVERIFY(!ap.hasHeBeamformer);
        QVERIFY(ap.usesAdvancedBeamforming());
        QVERIFY(ap.bssLoad.present);
        QCOMPARE(ap.bssLoad.stationCount, std::uint16_t{2});
        QVERIFY(qAbs(ap.bssLoad.channelUtilizationPercent() - 20.0) < 0.1);
    }

    void testIeParserHeBeamformingAnd80MHz() {
        QByteArray ies;
        appendIe(ies, 0U, QByteArrayLiteral("newbtop"));

        // VHT Operation: 80 MHz, ccfs0 = 58 (5290 MHz)
        QByteArray vhtOp(5, '\0');
        vhtOp[0] = 1;
        vhtOp[1] = 58;
        appendIe(ies, 192U, vhtOp);

        // HE Capabilities (Ext ID 35): 1 byte extId + 21 bytes payload
        QByteArray heCap(22, '\0');
        heCap[0] = 35;
        heCap[1 + 9] = static_cast<char>(0x80); // SU Beamformer bit 31
        heCap[1 + 17] = static_cast<char>(0xFA); // 2 streams
        heCap[1 + 18] = static_cast<char>(0xFF);
        appendIe(ies, 255U, heCap);

        RawBssInput in;
        in.bssid = QStringLiteral("fe:3f:fc:48:b8:74");
        in.frequencyMHz = 5320;
        in.signalDbm = -44.0;
        in.rawIes = ies;

        const AccessPoint ap = parseBss(in, &OuiDatabase::instance());
        QCOMPARE(ap.standard, WifiStandard::Wifi6_80211ax);
        QCOMPARE(ap.channel, 64);
        QCOMPARE(ap.channelWidth, ChannelWidth::Width80MHz);
        QCOMPARE(ap.centerFreq1MHz, 5290);
        QCOMPARE(ap.monitorWidthCode(), QStringLiteral("80"));
        QVERIFY(ap.hasHeBeamformer);
        QVERIFY(ap.usesAdvancedBeamforming());
    }
};

QTEST_MAIN(TestIeOui)
#include "test_ie_oui.moc"
