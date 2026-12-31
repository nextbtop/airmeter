// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/analyzer/SeqTracker.hpp"
#include "core/analyzer/ThroughputAnalyzer.hpp"
#include "core/export/ReportExporter.hpp"
#include "core/oui/OuiDatabase.hpp"

#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace airmeter;

namespace {

ParsedPacket makeDataPkt(double ts, const QString& bssid, const QString& client, bool isDl,
                         std::uint16_t seq, std::uint32_t airBytes = 1504U,
                         std::uint32_t estBytes = 1410U, double phy = 72.2, double rssi = -48.0) {
    ParsedPacket p;
    p.valid = true;
    p.timestampSec = ts;
    p.kind = isDl ? FrameKind::DataDownlink : FrameKind::DataUplink;
    p.bssid = bssid;
    p.clientMac = client;
    p.subtype = 8;
    p.seq = seq;
    p.tid = 0;
    p.hasSeq = true;
    p.airBytes = airBytes;
    p.estBytes = estBytes;
    p.phyRateMbps = phy;
    p.rssiDbm = rssi;
    return p;
}

} // namespace

class TestAnalyzerExport : public QObject {
    Q_OBJECT

  private slots:
    void testSeqTrackerDedupGapsWraparound() {
        SeqTracker st;
        QVERIFY(st.observe(0, 10));
        QVERIFY(st.observe(0, 11));
        QVERIFY(!st.observe(0, 11)); // retry deduped
        QVERIFY(st.observe(0, 14));  // missed 12 & 13
        QCOMPARE(st.uniqueFrames(), std::uint64_t{3});
        QCOMPARE(st.duplicateFrames(), std::uint64_t{1});
        QCOMPARE(st.missedFrames(), std::uint64_t{2});
        QVERIFY(st.observe(0, 12)); // late out-of-order recovery
        QCOMPARE(st.uniqueFrames(), std::uint64_t{4});
        QCOMPARE(st.missedFrames(), std::uint64_t{1});

        SeqTracker wrap;
        QVERIFY(wrap.observe(0, 4094));
        QVERIFY(wrap.observe(0, 4095));
        QVERIFY(wrap.observe(0, 0));
        QVERIFY(wrap.observe(0, 2)); // missed 1
        QCOMPARE(wrap.uniqueFrames(), std::uint64_t{4});
        QCOMPARE(wrap.missedFrames(), std::uint64_t{1});
    }

    void testSsidResolutionAutoBusiestAndExports() {
        ThroughputAnalyzer an(QString(), QStringLiteral("DLINKAP"), QStringLiteral("auto"), 0.5,
                              &OuiDatabase::instance());
        const double t0 = 1700000000.0;
        const QString bssid = QStringLiteral("34:0A:33:52:78:48");
        const QString clientA = QStringLiteral("04:EC:D8:8F:1D:D5");
        const QString clientB = QStringLiteral("AA:BB:CC:DD:EE:02");

        // Beacon resolves BSSID automatically from SSID.
        ParsedPacket bcn;
        bcn.valid = true;
        bcn.timestampSec = t0;
        bcn.kind = FrameKind::Beacon;
        bcn.bssid = bssid;
        bcn.ssid = QStringLiteral("DLINKAP");
        bcn.rssiDbm = -47.0;
        bcn.bssLoadPct = 10.0;
        an.ingestPacket(bcn);

        std::uint16_t seq = 0;
        for (int s = 0; s < 6; ++s) {
            for (int i = 0; i < 1000; ++i) {
                const double ts = t0 + static_cast<double>(s) + (static_cast<double>(i) * 0.0009);
                an.ingestPacket(makeDataPkt(ts, bssid, clientA, true, seq));
                if ((i % 10) == 0) {
                    // Retransmission must NOT double-count.
                    an.ingestPacket(makeDataPkt(ts + 0.0001, bssid, clientA, true, seq));
                }
                seq = static_cast<std::uint16_t>((seq + 1U) & 0x0FFFU);
            }
        }
        for (int i = 0; i < 10; ++i) {
            an.ingestPacket(
                makeDataPkt(t0 + 1.0 + static_cast<double>(i) * 0.01, bssid, clientB, true,
                            static_cast<std::uint16_t>(i)));
        }

        const SessionSnapshot snap = an.snapshot();
        QCOMPARE(snap.resolvedBssid, bssid);
        QCOMPARE(snap.resolvedSsid, QStringLiteral("DLINKAP"));
        QCOMPARE(snap.activeClientMac, clientA);
        // 1410 B * 1000 * 8 / 1e6 = 11.28 Mbps
        QVERIFY(qAbs(snap.dlStats.best5sMbps - 11.28) < 0.15);
        QCOMPARE(snap.dlStats.reliability, ReliabilityLevel::Good);
        QCOMPARE(snap.dlStats.missedFrames, std::uint64_t{0});
        QCOMPARE(snap.clients.size(), std::size_t{2});
        QCOMPARE(snap.clients[0].mac, clientA);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        SessionMetadata meta;
        meta.interfaceName = QStringLiteral("wlan0");
        meta.driverName = QStringLiteral("iwlwifi");
        meta.channel = 11;
        meta.frequencyMHz = 2462;
        meta.widthDisplay = QStringLiteral("20 MHz");
        meta.configuredDurationSec = 60;
        meta.captureMode = QStringLiteral("Unit Test");

        const QString txtPath = dir.filePath(QStringLiteral("report.txt"));
        const QString csvPath = dir.filePath(QStringLiteral("report.csv"));
        const QString jsonPath = dir.filePath(QStringLiteral("session.json"));
        const QString anonJsonPath = dir.filePath(QStringLiteral("session_anon.json"));

        QString err;
        QVERIFY2(ReportExporter::writeTextReport(txtPath, snap, meta, false, &err),
                 qPrintable(err));
        QVERIFY2(ReportExporter::writeCsvReport(csvPath, snap, meta, false, &err), qPrintable(err));
        QVERIFY2(ReportExporter::writeSessionJson(jsonPath, snap, meta, false, &err),
                 qPrintable(err));
        QVERIFY2(ReportExporter::writeSessionJson(anonJsonPath, snap, meta, true, &err),
                 qPrintable(err));

        QFile txtFile(txtPath);
        QVERIFY(txtFile.open(QIODevice::ReadOnly));
        const QString txt = QString::fromUtf8(txtFile.readAll());
        QVERIFY(txt.contains(u"Best 3-second"));
        QVERIFY(txt.contains(u"PER-SECOND TIMELINE"));
        QVERIFY(txt.contains(u"DLINKAP"));

        LoadedSession reloaded;
        QVERIFY2(ReportExporter::loadSessionJson(jsonPath, reloaded, &err), qPrintable(err));
        QCOMPARE(reloaded.snapshot.resolvedBssid, bssid);
        QCOMPARE(reloaded.snapshot.times.size(), snap.times.size());
        QVERIFY(qAbs(reloaded.snapshot.dlStats.best5sMbps - snap.dlStats.best5sMbps) < 0.01);
        QCOMPARE(reloaded.metadata.channel, 11);

        LoadedSession anonLoaded;
        QVERIFY2(ReportExporter::loadSessionJson(anonJsonPath, anonLoaded, &err), qPrintable(err));
        QVERIFY(anonLoaded.snapshot.resolvedBssid.startsWith(u"34:0A:33:"));
        QVERIFY(anonLoaded.snapshot.resolvedBssid != bssid);
    }

    void testShort3sBurstIn120sSession() {
        const QString bssid = QStringLiteral("34:0A:33:52:78:48");
        const QString client = QStringLiteral("04:EC:D8:8F:1D:D5");
        ThroughputAnalyzer an(bssid, {}, QStringLiteral("auto"));
        const double t0 = 1700000000.0;
        std::uint16_t seq = 0;

        for (int s = 0; s < 120; ++s) {
            const int count = (s >= 60 && s <= 62) ? 2000 : 18;
            for (int i = 0; i < count; ++i) {
                const double ts = t0 + static_cast<double>(s) +
                                  (static_cast<double>(i) * (0.9 / static_cast<double>(count)));
                an.ingestPacket(makeDataPkt(ts, bssid, client, true, seq));
                seq = static_cast<std::uint16_t>((seq + 1U) & 0x0FFFU);
            }
        }

        const SessionSnapshot snap = an.snapshot();
        QVERIFY(snap.dlStats.peak1sMbps > 20.0);
        QVERIFY(snap.dlStats.peak1sSec >= 60 && snap.dlStats.peak1sSec <= 62);
        QVERIFY(snap.dlStats.best3sMbps > 20.0);
        QCOMPARE(snap.dlStats.best3sStartSec, 60);
        QCOMPARE(snap.dlStats.best3sEndSec, 62);
        QCOMPARE(snap.dlStats.activeSeconds, 3);
        QVERIFY(snap.dlStats.activeAvgMbps > 20.0);
    }

    void testHiddenDownloadWarning() {
        const QString bssid = QStringLiteral("FE:3F:FC:48:B8:74");
        const QString client = QStringLiteral("04:EC:D8:8F:1D:D5");
        ThroughputAnalyzer an(bssid, {}, QStringLiteral("auto"));
        const double t0 = 1700000000.0;
        std::uint16_t seq = 0;

        // 5 seconds of 80 tiny UL TCP ACKs/sec (airBytes = 100 < 160) with 0 DL frames.
        for (int s = 0; s < 5; ++s) {
            for (int i = 0; i < 80; ++i) {
                const double ts = t0 + static_cast<double>(s) + static_cast<double>(i) * 0.01;
                an.ingestPacket(makeDataPkt(ts, bssid, client, false, seq, 100U, 6U));
                seq = static_cast<std::uint16_t>((seq + 1U) & 0x0FFFU);
            }
        }

        const SessionSnapshot snap = an.snapshot();
        QCOMPARE(snap.dlStats.reliability, ReliabilityLevel::Unreliable);
        bool foundAckWarn = false;
        for (const QString& w : snap.warnings) {
            if (w.contains(u"TCP ACKs")) {
                foundAckWarn = true;
            }
        }
        QVERIFY(foundAckWarn);
    }
};

QTEST_MAIN(TestAnalyzerExport)
#include "test_analyzer_export.moc"
