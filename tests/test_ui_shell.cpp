// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/export/ReportExporter.hpp"
#include "ui/DiagnosticsDrawer.hpp"
#include "ui/DirectionCardWidget.hpp"
#include "ui/MainWindow.hpp"
#include "ui/NoticeBanner.hpp"
#include "ui/RouterFilterProxyModel.hpp"
#include "ui/RouterTableModel.hpp"
#include "ui/ThemeManager.hpp"
#include "ui/ThroughputGraphWidget.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QSpinBox>
#include <QTableView>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace airmeter;

class TestUiShell : public QObject {
    Q_OBJECT

  private slots:
    void testRouterPickerSelectionAndCompatibilityBanner() {
        MainWindow win(nullptr, /*persistSettings=*/false, /*autoRefreshHardware=*/false);

        InterfaceInfo intel;
        intel.ifIndex = 3;
        intel.name = QStringLiteral("wlan0");
        intel.driver = QStringLiteral("iwlwifi");
        intel.hardwareModel = QStringLiteral("Intel Corporation Wi-Fi 6E AX210");
        intel.busType = QStringLiteral("PCIe");
        intel.supportsMonitorMode = true;
        intel.supports24GHz = true;
        intel.supports5GHz = true;
        intel.supports6GHz = true;

        AccessPoint ap24;
        ap24.ssid = QStringLiteral("DLINKAP");
        ap24.bssid = QStringLiteral("34:0A:33:52:78:48");
        ap24.band = WifiBand::Band24GHz;
        ap24.frequencyMHz = 2462;
        ap24.centerFreq1MHz = 2462;
        ap24.channel = 11;
        ap24.channelWidth = ChannelWidth::Width20MHz;
        ap24.standard = WifiStandard::Wifi4_80211n;
        ap24.signalDbm = -47.0;
        ap24.routerModel = QStringLiteral("DAP-1665");

        AccessPoint ap5;
        ap5.ssid = QStringLiteral("newbtop");
        ap5.bssid = QStringLiteral("FE:3F:FC:48:B8:74");
        ap5.band = WifiBand::Band5GHz;
        ap5.frequencyMHz = 5320;
        ap5.centerFreq1MHz = 5290;
        ap5.channel = 64;
        ap5.channelWidth = ChannelWidth::Width80MHz;
        ap5.standard = WifiStandard::Wifi6_80211ax;
        ap5.signalDbm = -43.0;
        ap5.hasHeBeamformer = true;

        win.setSimulatedEnvironment({intel}, {ap24, ap5});

        QVERIFY(win.adapterModelLabel()->text().contains(u"AX210"));
        QVERIFY(win.adapterMonitorBadge()->text().contains(u"Supported"));
        QCOMPARE(win.routerFilterProxy()->rowCount(), 2);

        win.routerTableView()->selectRow(0);
        QCOMPARE(win.ssidEdit()->text(), QStringLiteral("newbtop"));
        QCOMPARE(win.bssidEdit()->text(), QStringLiteral("FE:3F:FC:48:B8:74"));
        QCOMPARE(win.channelSpin()->value(), 64);
        QCOMPARE(win.widthCombo()->currentData().toString(), QStringLiteral("80"));
        QCOMPARE(win.noticeBanner()->severity(), NoticeSeverity::Warning);
        QVERIFY(win.noticeBanner()->message().contains(u"iwlwifi"));

        win.routerFilterProxy()->setBandFilter(WifiBand::Band24GHz);
        QCOMPARE(win.routerFilterProxy()->rowCount(), 1);
        win.routerTableView()->selectRow(0);
        QCOMPARE(win.ssidEdit()->text(), QStringLiteral("DLINKAP"));
        QCOMPARE(win.channelSpin()->value(), 11);
        QCOMPARE(win.noticeBanner()->severity(), NoticeSeverity::Info);

        win.applyAppTheme(AppTheme::Dark);
        QCOMPARE(currentTheme(), AppTheme::Dark);
        win.applyAppTheme(AppTheme::Light);
        QCOMPARE(currentTheme(), AppTheme::Light);
        win.applyAppTheme(AppTheme::System);
        QCOMPARE(currentTheme(), AppTheme::System);
    }

    void testReplayRendersGraphCardsAndDrawer() {
        MainWindow win(nullptr, /*persistSettings=*/false, /*autoRefreshHardware=*/false);
        win.resize(1200, 800);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        SessionSnapshot snap;
        snap.elapsedSec = 10;
        snap.resolvedSsid = QStringLiteral("DLINKAP");
        snap.resolvedBssid = QStringLiteral("34:0A:33:52:78:48");
        snap.activeClientMac = QStringLiteral("04:EC:D8:8F:1D:D5");
        snap.activeClientLabel = QStringLiteral("Auto — busiest device (04:EC:D8:8F:1D:D5)");
        snap.beacons = 98;
        snap.apBeaconRssi = -47.0;
        snap.latestBssLoadPct = 24.0;
        ClientSummary client;
        client.mac = QStringLiteral("04:EC:D8:8F:1D:D5");
        client.vendor = QStringLiteral("Intel Corporate");
        client.isRandomizedMac = false;
        client.dlBytes = 18'000'000;
        client.ulBytes = 10'000'000;
        client.dlFrames = 14000;
        client.ulFrames = 8500;
        snap.clients.push_back(client);
        for (int s = 0; s <= 10; ++s) {
            snap.times.push_back(s);
            const double dl = (s >= 2 && s <= 5) ? 26.5 : 0.2;
            const double ul = (s >= 7 && s <= 9) ? 17.8 : 0.1;
            snap.dlSeries.push_back(dl);
            snap.ulSeries.push_back(ul);
            snap.dlAirSeries.push_back(dl * 1.07);
            snap.ulAirSeries.push_back(ul * 1.07);
            snap.bssLoadSeries.emplace_back(12.0 + static_cast<double>(s));
        }
        snap.dlStats.liveMbps = 0.2;
        snap.dlStats.peak1sMbps = 26.5;
        snap.dlStats.peak1sSec = 3;
        snap.dlStats.best3sMbps = 26.5;
        snap.dlStats.best5sMbps = 21.2;
        snap.dlStats.activeAvgMbps = 26.5;
        snap.dlStats.activeSeconds = 4;
        snap.dlStats.peakAirMbps = 28.3;
        snap.dlStats.uniqueFrames = 14000;
        snap.dlStats.reliability = ReliabilityLevel::Good;

        snap.ulStats.liveMbps = 17.8;
        snap.ulStats.peak1sMbps = 17.8;
        snap.ulStats.peak1sSec = 8;
        snap.ulStats.best3sMbps = 17.8;
        snap.ulStats.best5sMbps = 10.7;
        snap.ulStats.activeAvgMbps = 17.8;
        snap.ulStats.activeSeconds = 3;
        snap.ulStats.peakAirMbps = 19.0;
        snap.ulStats.uniqueFrames = 8500;
        snap.ulStats.reliability = ReliabilityLevel::Good;

        SessionMetadata meta;
        meta.interfaceName = QStringLiteral("wlan0");
        meta.driverName = QStringLiteral("iwlwifi");
        meta.channel = 11;
        meta.frequencyMHz = 2462;
        meta.widthDisplay = QStringLiteral("20 MHz");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString jsonPath = dir.filePath(QStringLiteral("sample_session.json"));
        QString err;
        QVERIFY2(ReportExporter::writeSessionJson(jsonPath, snap, meta, false, &err),
                 qPrintable(err));

        QVERIFY2(win.loadReplayFile(jsonPath, &err), qPrintable(err));
        QCOMPARE(win.downloadCard()->reliabilityBadgeText(), QStringLiteral("Reliable"));
        QCOMPARE(win.uploadCard()->reliabilityBadgeText(), QStringLiteral("Reliable"));
        QVERIFY(win.uploadCard()->liveValueText().contains(u"17.80"));

        // Toggle Diagnostics Drawer & verify observed device row rendered
        QVERIFY(!win.isDiagnosticsVisible());
        win.setDiagnosticsVisible(true);
        QVERIFY(win.isDiagnosticsVisible());
        QCOMPARE(win.diagnosticsDrawer()->observedDeviceRowCount(), 1);

        // Render full window & throughput graph offscreen in both Dark and Light themes
        win.applyAppTheme(AppTheme::Dark);
        const QPixmap darkPix = win.grab();
        QVERIFY(!darkPix.isNull() && darkPix.width() >= 980);

        win.applyAppTheme(AppTheme::Light);
        const QPixmap lightPix = win.grab();
        QVERIFY(!lightPix.isNull() && lightPix.width() >= 980);
    }

    void testSampleFixtureReplayAndOptionalScreenshots() {
        const QString fixturePath =
            QStringLiteral(QT_TESTCASE_SOURCEDIR "/fixtures/sample_dlinkap_session.json");
        QVERIFY2(QFile::exists(fixturePath), qPrintable(fixturePath));

        MainWindow win(nullptr, /*persistSettings=*/false, /*autoRefreshHardware=*/false);
        win.resize(1320, 860);

        InterfaceInfo intel;
        intel.ifIndex = 3;
        intel.name = QStringLiteral("wlan0");
        intel.driver = QStringLiteral("iwlwifi");
        intel.hardwareModel = QStringLiteral("Intel Corporation Wi-Fi 6E(802.11ax) AX210");
        intel.busType = QStringLiteral("PCIe");
        intel.macAddress = QStringLiteral("66:BD:0F:C5:0E:DB");
        intel.supportsMonitorMode = true;
        intel.supports24GHz = true;
        intel.supports5GHz = true;
        intel.supports6GHz = true;

        AccessPoint dlink24;
        dlink24.ssid = QStringLiteral("DLINKAP");
        dlink24.bssid = QStringLiteral("34:0A:33:52:78:48");
        dlink24.vendor = QStringLiteral("D-Link International");
        dlink24.routerModel = QStringLiteral("DAP-1665");
        dlink24.band = WifiBand::Band24GHz;
        dlink24.frequencyMHz = 2462;
        dlink24.centerFreq1MHz = 2462;
        dlink24.channel = 11;
        dlink24.channelWidth = ChannelWidth::Width20MHz;
        dlink24.standard = WifiStandard::Wifi4_80211n;
        dlink24.signalDbm = -47.0;
        dlink24.bssLoad.present = true;
        dlink24.bssLoad.stationCount = 2;
        dlink24.bssLoad.channelUtilizationRaw = 36;

        AccessPoint ap5;
        ap5.ssid = QStringLiteral("newbtop");
        ap5.bssid = QStringLiteral("FE:3F:FC:48:B8:74");
        ap5.band = WifiBand::Band5GHz;
        ap5.frequencyMHz = 5320;
        ap5.centerFreq1MHz = 5290;
        ap5.channel = 64;
        ap5.channelWidth = ChannelWidth::Width80MHz;
        ap5.standard = WifiStandard::Wifi6_80211ax;
        ap5.isDfs = true;
        ap5.signalDbm = -44.0;
        ap5.hasHeBeamformer = true;
        ap5.bssLoad.present = true;
        ap5.bssLoad.stationCount = 1;
        ap5.bssLoad.channelUtilizationRaw = 51;

        AccessPoint dlink5;
        dlink5.ssid = QStringLiteral("DLINK5G");
        dlink5.bssid = QStringLiteral("34:0A:33:52:78:4C");
        dlink5.vendor = QStringLiteral("D-Link International");
        dlink5.routerModel = QStringLiteral("DAP-1665");
        dlink5.band = WifiBand::Band5GHz;
        dlink5.frequencyMHz = 5220;
        dlink5.centerFreq1MHz = 5230;
        dlink5.htSecondaryOffset = +1;
        dlink5.channel = 44;
        dlink5.channelWidth = ChannelWidth::Width40MHz;
        dlink5.standard = WifiStandard::Wifi5_80211ac;
        dlink5.signalDbm = -57.0;
        dlink5.hasVhtBeamformer = true;

        win.setSimulatedEnvironment({intel}, {dlink24, ap5, dlink5});
        win.routerTableView()->selectRow(1); // DLINKAP (-47 dBm, second after newbtop -44 dBm)

        QString err;
        QVERIFY2(win.loadReplayFile(fixturePath, &err), qPrintable(err));
        win.diagnosticsDrawer()->setKernelStats(82410, 0);

        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        const QString saveDir = qEnvironmentVariable("AIRMETER_SAVE_SCREENSHOTS");
        if (!saveDir.isEmpty()) {
            QDir().mkpath(saveDir);

            win.setDiagnosticsVisible(false);
            win.applyAppTheme(AppTheme::Light);
            QApplication::processEvents();
            QTest::qWait(50);
            QVERIFY(win.grab().save(QDir(saveDir).filePath(QStringLiteral("airmeter.png"))));

            win.setDiagnosticsVisible(true);
            win.applyAppTheme(AppTheme::Light);
            QApplication::processEvents();
            QTest::qWait(50);
            QVERIFY(win.grab().save(
                QDir(saveDir).filePath(QStringLiteral("airmeter-diagnostics.png"))));
        }
    }
};

QTEST_MAIN(TestUiShell)
#include "test_ui_shell.moc"
