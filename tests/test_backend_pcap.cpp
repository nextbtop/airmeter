// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/AdapterDiagnostics.hpp"
#include "backend/CaptureController.hpp"
#include "backend/CaptureProtocol.hpp"
#include "backend/PcapReader.hpp"
#include "backend/ReplayController.hpp"
#include "core/oui/OuiDatabase.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <array>
#include <pcap/pcap.h>
#include <sys/stat.h>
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

std::vector<std::uint8_t> makeRtQosData(bool badFcs, bool eapol, bool isDl, std::uint16_t seq,
                                        std::uint32_t payloadLen) {
    const std::array<std::uint8_t, 6> bssid = {0x34, 0x0A, 0x33, 0x52, 0x78, 0x48};
    const std::array<std::uint8_t, 6> client = {0x04, 0xEC, 0xD8, 0x8F, 0x1D, 0xD5};

    std::vector<std::uint8_t> pkt;
    pkt.push_back(0);
    pkt.push_back(0);
    pushLe16(pkt, 13);
    pushLe32(pkt, (1U << 1U) | (1U << 5U) | (1U << 19U));
    pkt.push_back(static_cast<std::uint8_t>(0x10U | (badFcs ? 0x40U : 0x00U)));
    pkt.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(-48)));
    pkt.push_back(0x07);
    pkt.push_back(0x04); // 20 MHz SGI
    pkt.push_back(7);    // MCS 7 -> 72.22 Mbps

    pkt.push_back(0x88); // QoS Data
    const std::uint8_t fc1 =
        static_cast<std::uint8_t>((isDl ? 0x02U : 0x01U) | (eapol ? 0x00U : 0x40U));
    pkt.push_back(fc1);
    pushLe16(pkt, 0);
    if (isDl) {
        pkt.insert(pkt.end(), client.begin(), client.end());
        pkt.insert(pkt.end(), bssid.begin(), bssid.end());
        pkt.insert(pkt.end(), bssid.begin(), bssid.end());
    } else {
        pkt.insert(pkt.end(), bssid.begin(), bssid.end());
        pkt.insert(pkt.end(), client.begin(), client.end());
        pkt.insert(pkt.end(), bssid.begin(), bssid.end());
    }
    pushLe16(pkt, static_cast<std::uint16_t>(seq << 4U));
    pushLe16(pkt, 0); // TID 0

    if (eapol) {
        const std::array<std::uint8_t, 8> llc = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E};
        pkt.insert(pkt.end(), llc.begin(), llc.end());
    }
    pkt.insert(pkt.end(), payloadLen, 0xAA);
    return pkt;
}

std::vector<std::uint8_t> makeRtBeacon(const char* ssid) {
    const std::array<std::uint8_t, 6> bssid = {0x34, 0x0A, 0x33, 0x52, 0x78, 0x48};
    std::vector<std::uint8_t> pkt;
    pkt.push_back(0);
    pkt.push_back(0);
    pushLe16(pkt, 10);
    pushLe32(pkt, (1U << 1U) | (1U << 5U));
    pkt.push_back(0x00);
    pkt.push_back(static_cast<std::uint8_t>(static_cast<std::int8_t>(-47)));

    pkt.push_back(0x80); // Beacon
    pkt.push_back(0x00);
    pushLe16(pkt, 0);
    for (int i = 0; i < 6; ++i) {
        pkt.push_back(0xFF);
    }
    pkt.insert(pkt.end(), bssid.begin(), bssid.end());
    pkt.insert(pkt.end(), bssid.begin(), bssid.end());
    pushLe16(pkt, 0);
    pkt.insert(pkt.end(), 12, 0x00);

    const std::size_t slen = std::strlen(ssid);
    pkt.push_back(0);
    pkt.push_back(static_cast<std::uint8_t>(slen));
    for (std::size_t i = 0; i < slen; ++i) {
        pkt.push_back(static_cast<std::uint8_t>(ssid[i]));
    }
    // BSS Load = 51/255 (20%)
    pkt.push_back(11);
    pkt.push_back(5);
    pkt.push_back(1);
    pkt.push_back(0);
    pkt.push_back(51);
    pkt.push_back(0);
    pkt.push_back(0);
    return pkt;
}

void writeFileText(const QString& path, const QByteArray& content) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(content), content.size());
}

} // namespace

class TestBackendPcap : public QObject {
    Q_OBJECT

  private slots:
    void testCaptureProtocolRoundTrip() {
        CaptureFrameHeader hdr;
        hdr.tvSec = 1700000123;
        hdr.tvUsec = 456789;
        hdr.wireLen = 1560;
        hdr.capLen = 96;
        hdr.flags = kCaptureFlagPacket;

        std::array<std::uint8_t, kCaptureFrameHeaderSize> raw{};
        encodeCaptureFrameHeader(hdr, raw.data());

        CaptureFrameHeader decoded;
        QVERIFY(decodeCaptureFrameHeader(raw.data(), decoded));
        QCOMPARE(decoded.magic, kCaptureFrameMagic);
        QCOMPARE(decoded.tvSec, hdr.tvSec);
        QCOMPARE(decoded.tvUsec, hdr.tvUsec);
        QCOMPARE(decoded.wireLen, hdr.wireLen);
        QCOMPARE(decoded.capLen, hdr.capLen);
        QCOMPARE(decoded.flags, hdr.flags);

        // Corrupt magic must fail cleanly.
        raw[0] = 0x00;
        QVERIFY(!decodeCaptureFrameHeader(raw.data(), decoded));

        // Stats payload round-trip.
        CaptureStatsPayload st;
        st.packetsReceived = 98765;
        st.packetsDropped = 12;
        std::array<std::uint8_t, kCaptureStatsPayloadSize> sraw{};
        encodeCaptureStatsPayload(st, sraw.data());
        const CaptureStatsPayload sdec = decodeCaptureStatsPayload(sraw.data());
        QCOMPARE(sdec.packetsReceived, st.packetsReceived);
        QCOMPARE(sdec.packetsDropped, st.packetsDropped);
    }

    void testAdapterHardwareLookupAndCompatibility() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString pciIdsPath = dir.filePath(QStringLiteral("pci.ids"));
        writeFileText(
            pciIdsPath,
            QByteArrayLiteral("# Test PCI IDs\n"
                              "8086  Intel Corporation\n"
                              "\t2725  Wi-Fi 6E(802.11ax) AX210/AX1675* 2x2 [Typhoon Peak]\n"));

        const QString netRoot = dir.filePath(QStringLiteral("net"));
        QVERIFY(QDir().mkpath(netRoot + QStringLiteral("/wlan0/device")));
        writeFileText(netRoot + QStringLiteral("/wlan0/device/vendor"), QByteArrayLiteral("0x8086\n"));
        writeFileText(netRoot + QStringLiteral("/wlan0/device/device"), QByteArrayLiteral("0x2725\n"));

        const AdapterHardwareInfo pciHw =
            resolveAdapterHardware(QStringLiteral("wlan0"), netRoot, {pciIdsPath}, {});
        QCOMPARE(pciHw.busType, QStringLiteral("PCIe"));
        QVERIFY2(pciHw.model.contains(u"AX210"), qPrintable(pciHw.model));

        // USB adapter via sysfs manufacturer/product
        QVERIFY(QDir().mkpath(netRoot + QStringLiteral("/wlxusb0/device")));
        writeFileText(netRoot + QStringLiteral("/wlxusb0/manufacturer"),
                      QByteArrayLiteral("MediaTek Inc.\n"));
        writeFileText(netRoot + QStringLiteral("/wlxusb0/product"),
                      QByteArrayLiteral("MT7921AU Wireless Adapter\n"));
        // Note: resolveAdapterHardware checks device/ and device/.. (which is wlxusb0/)
        const AdapterHardwareInfo usbHw =
            resolveAdapterHardware(QStringLiteral("wlxusb0"), netRoot, {}, {});
        QCOMPARE(usbHw.busType, QStringLiteral("USB"));
        QVERIFY2(usbHw.model.contains(u"MT7921AU"), qPrintable(usbHw.model));

        // Compatibility checks
        InterfaceInfo intel;
        intel.name = QStringLiteral("wlan0");
        intel.driver = QStringLiteral("iwlwifi");
        intel.hardwareModel = pciHw.model;
        intel.supportsMonitorMode = true;
        intel.supports24GHz = true;
        intel.supports5GHz = true;
        intel.supports6GHz = true;

        AccessPoint ap24;
        ap24.ssid = QStringLiteral("DLINKAP");
        ap24.band = WifiBand::Band24GHz;
        ap24.standard = WifiStandard::Wifi4_80211n;
        ap24.channel = 11;
        ap24.signalDbm = -48.0;
        QCOMPARE(evaluateCaptureCompatibility(intel, ap24).level, CompatibilityLevel::Good);

        AccessPoint ap5;
        ap5.ssid = QStringLiteral("newbtop");
        ap5.band = WifiBand::Band5GHz;
        ap5.standard = WifiStandard::Wifi6_80211ax;
        ap5.channel = 64;
        ap5.signalDbm = -44.0;
        ap5.hasHeBeamformer = true;
        QCOMPARE(evaluateCaptureCompatibility(intel, ap5).level, CompatibilityLevel::Warning);

        InterfaceInfo mt76 = intel;
        mt76.driver = QStringLiteral("mt7921u");
        QCOMPARE(evaluateCaptureCompatibility(mt76, ap5).level, CompatibilityLevel::Good);

        InterfaceInfo noMon = intel;
        noMon.supportsMonitorMode = false;
        QCOMPARE(evaluateCaptureCompatibility(noMon, ap24).level, CompatibilityLevel::Unsupported);
    }

    void testOfflinePcapReplayPipeline() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pcapPath = dir.filePath(QStringLiteral("sample.pcap"));

        pcap_t* dead = pcap_open_dead(DLT_IEEE802_11_RADIO, 65535);
        QVERIFY(dead != nullptr);
        pcap_dumper_t* dumper = pcap_dump_open(dead, pcapPath.toLocal8Bit().constData());
        QVERIFY(dumper != nullptr);

        auto writePkt = [&](std::int64_t sec, std::int64_t usec,
                            const std::vector<std::uint8_t>& bytes, std::uint32_t wireLen = 0) {
            struct pcap_pkthdr h{};
            h.ts.tv_sec = sec;
            h.ts.tv_usec = usec;
            h.caplen = static_cast<bpf_u_int32>(bytes.size());
            h.len = wireLen > 0U ? wireLen : static_cast<bpf_u_int32>(bytes.size());
            pcap_dump(reinterpret_cast<u_char*>(dumper), &h, bytes.data());
        };

        const std::int64_t t0 = 1700000000;
        writePkt(t0, 0, makeRtBeacon("DLINKAP"));

        // 3 seconds of 500 DL frames/sec (wireLen=1517 -> air=1504, est=1410 -> ~5.64 Mbps)
        // Plus bad-FCS frame and EAPOL frame that must be ignored!
        std::uint16_t seq = 0;
        for (int s = 0; s < 3; ++s) {
            for (int i = 0; i < 500; ++i) {
                const auto pkt = makeRtQosData(false, false, true, seq, 40U);
                writePkt(t0 + s, i * 1800, pkt, 1517U);
                if (i == 10) {
                    // Retransmission duplicate must NOT double-count
                    writePkt(t0 + s, i * 1800 + 100, pkt, 1517U);
                }
                seq = static_cast<std::uint16_t>((seq + 1U) & 0x0FFFU);
            }
            writePkt(t0 + s, 950000, makeRtQosData(true, false, true, 999, 40U), 1517U);
            writePkt(t0 + s, 960000, makeRtQosData(false, true, true, 998, 40U), 200U);
        }

        pcap_dump_close(dumper);
        pcap_close(dead);

        LoadedSession loaded;
        QString err;
        PcapLoadOptions opts; // Auto-detect BSSID + auto busiest client!
        QVERIFY2(ReplayController::loadReplayFile(pcapPath, opts, loaded, &OuiDatabase::instance(),
                                                  &err),
                 qPrintable(err));

        QCOMPARE(loaded.snapshot.resolvedBssid, QStringLiteral("34:0A:33:52:78:48"));
        QCOMPARE(loaded.snapshot.resolvedSsid, QStringLiteral("DLINKAP"));
        QCOMPARE(loaded.snapshot.activeClientMac, QStringLiteral("04:EC:D8:8F:1D:D5"));
        QCOMPARE(loaded.snapshot.beacons, std::uint64_t{1});
        QCOMPARE(loaded.snapshot.badFcsDropped, std::uint64_t{3});
        QCOMPARE(loaded.snapshot.eapolDropped, std::uint64_t{3});
        QCOMPARE(loaded.snapshot.dlStats.uniqueFrames, std::uint64_t{1500});
        QCOMPARE(loaded.snapshot.dlStats.dupFrames, std::uint64_t{3});
        QCOMPARE(loaded.snapshot.dlStats.missedFrames, std::uint64_t{0});
        // 500 frames * 1410 B * 8 / 1e6 = 5.64 Mbps
        QVERIFY(qAbs(loaded.snapshot.dlStats.best3sMbps - 5.64) < 0.1);
        QCOMPARE(loaded.snapshot.dlStats.reliability, ReliabilityLevel::Good);
    }

    void testHelperCliValidation() {
#ifdef AIRMETER_TEST_HELPER_BIN
        QProcess proc;
        proc.start(QStringLiteral(AIRMETER_TEST_HELPER_BIN), {QStringLiteral("--version")});
        QVERIFY(proc.waitForFinished(5000));
        QCOMPARE(proc.exitCode(), 0);
        const QString out = QString::fromUtf8(proc.readAllStandardOutput());
        QVERIFY2(out.contains(u"airmeter-capture-helper"), qPrintable(out));

        // Invalid interface name must be rejected cleanly with non-zero exit code.
        QProcess bad;
        bad.start(QStringLiteral(AIRMETER_TEST_HELPER_BIN),
                  {QStringLiteral("restore"), QStringLiteral("../bad;name")});
        QVERIFY(bad.waitForFinished(5000));
        QVERIFY(bad.exitCode() != 0);
#endif
    }

    void testAppImageHelperStagingAndCleanup() {
        QVERIFY(CaptureController::isAppImageFusePath(
            QStringLiteral("/tmp/.mount_AirMet123/usr/lib/airmeter/airmeter-capture-helper")));
        QVERIFY(!CaptureController::isAppImageFusePath(
            QStringLiteral("/usr/lib/airmeter/airmeter-capture-helper")));

        QTemporaryDir fakeBundle;
        QVERIFY(fakeBundle.isValid());
        QVERIFY(QDir().mkpath(fakeBundle.filePath(QStringLiteral("libs"))));
        const QString fakeBin = fakeBundle.filePath(QStringLiteral("airmeter-capture-helper"));
        const QString fakeLib = fakeBundle.filePath(QStringLiteral("libs/libpcap.so.0.8"));
        writeFileText(fakeBin, QByteArrayLiteral("#!/bin/sh\necho ok\n"));
        writeFileText(fakeLib, QByteArrayLiteral("FAKE_ELF_LIB"));

        QString stagedDirPath;
        {
            PreparedHelper prepared;
            QString err;
            QVERIFY2(CaptureController::prepareHelperForPkexec(fakeBin, prepared, &err, true),
                     qPrintable(err));
            QVERIFY(prepared.stagingDir != nullptr);
            stagedDirPath = prepared.stagingDir->path();
            QVERIFY(QFileInfo::exists(prepared.executablePath));
            QVERIFY(QFileInfo(prepared.executablePath).isExecutable());
            QVERIFY(QFileInfo::exists(
                QDir(stagedDirPath).filePath(QStringLiteral("libs/libpcap.so.0.8"))));

            struct stat st{};
            QCOMPARE(::stat(stagedDirPath.toLocal8Bit().constData(), &st), 0);
            QCOMPARE(st.st_mode & 0777U, 0700U);
        }
        // RAII cleanup must remove the temporary staging directory automatically.
        QVERIFY(!QFileInfo::exists(stagedDirPath));
    }
};

QTEST_MAIN(TestBackendPcap)
#include "test_backend_pcap.moc"
