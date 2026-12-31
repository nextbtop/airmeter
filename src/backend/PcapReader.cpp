// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/PcapReader.hpp"

#include "core/oui/OuiDatabase.hpp"
#include "core/parser/Dot11Parser.hpp"

#include <QFileInfo>
#include <QHash>
#include <memory>
#include <pcap/pcap.h>
#include <span>

namespace airmeter {

namespace {

struct PcapOfflineDeleter {
    void operator()(pcap_t* p) const noexcept {
        if (p != nullptr) {
            pcap_close(p);
        }
    }
};

using PcapOfflinePtr = std::unique_ptr<pcap_t, PcapOfflineDeleter>;

QString autoDetectBusiestBssid(const QString& path) {
    char errbuf[PCAP_ERRBUF_SIZE]{};
    PcapOfflinePtr pcap(pcap_open_offline(path.toLocal8Bit().constData(), errbuf));
    if (!pcap || pcap_datalink(pcap.get()) != DLT_IEEE802_11_RADIO) {
        return {};
    }

    QHash<QString, std::uint64_t> dataCount;
    QHash<QString, std::uint64_t> beaconCount;
    const u_char* data = nullptr;
    struct pcap_pkthdr* hdr = nullptr;
    while (pcap_next_ex(pcap.get(), &hdr, &data) == 1) {
        if (hdr == nullptr || data == nullptr || hdr->caplen == 0U) {
            continue;
        }
        const double ts = static_cast<double>(hdr->ts.tv_sec) +
                          (static_cast<double>(hdr->ts.tv_usec) / 1e6);
        const ParsedPacket pkt = parseRadiotapDot11Frame(
            ts, static_cast<std::uint32_t>(hdr->len),
            std::span<const std::uint8_t>(data, hdr->caplen));
        if (!pkt.valid || pkt.badFcs || pkt.isEapol || pkt.bssid.isEmpty()) {
            continue;
        }
        if (pkt.kind == FrameKind::DataDownlink || pkt.kind == FrameKind::DataUplink) {
            dataCount[pkt.bssid] += pkt.airBytes;
        } else if (pkt.kind == FrameKind::Beacon || pkt.kind == FrameKind::ProbeResponse) {
            beaconCount[pkt.bssid] += 1U;
        }
    }

    QString bestBssid;
    std::uint64_t bestScore = 0;
    for (auto it = dataCount.cbegin(); it != dataCount.cend(); ++it) {
        if (it.value() > bestScore) {
            bestScore = it.value();
            bestBssid = it.key();
        }
    }
    if (!bestBssid.isEmpty()) {
        return bestBssid;
    }
    for (auto it = beaconCount.cbegin(); it != beaconCount.cend(); ++it) {
        if (it.value() > bestScore) {
            bestScore = it.value();
            bestBssid = it.key();
        }
    }
    return bestBssid;
}

} // namespace

bool PcapReader::loadFile(const QString& path, const PcapLoadOptions& options, PcapLoadResult& out,
                          const OuiDatabase* ouiDb, QString* errorOut) {
    char errbuf[PCAP_ERRBUF_SIZE]{};
    PcapOfflinePtr pcap(pcap_open_offline(path.toLocal8Bit().constData(), errbuf));
    if (!pcap) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Failed to open PCAP file '%1': %2")
                            .arg(path, QString::fromLocal8Bit(errbuf));
        }
        return false;
    }

    const int dlt = pcap_datalink(pcap.get());
    if (dlt != DLT_IEEE802_11_RADIO) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral(
                            "Unsupported PCAP link-layer type %1 (expected 127 / Radiotap "
                            "802.11 monitor capture).")
                            .arg(dlt);
        }
        return false;
    }

    QString targetBssid = options.targetBssid.trimmed();
    const QString targetSsid = options.targetSsid.trimmed();
    if (targetBssid.isEmpty() && targetSsid.isEmpty()) {
        targetBssid = autoDetectBusiestBssid(path);
    }

    ThroughputAnalyzer analyzer(targetBssid, targetSsid, options.clientMode, options.activeMinMbps,
                                ouiDb);

    std::uint64_t totalPackets = 0;
    const u_char* data = nullptr;
    struct pcap_pkthdr* hdr = nullptr;
    int rc = 0;
    while ((rc = pcap_next_ex(pcap.get(), &hdr, &data)) == 1) {
        if (hdr == nullptr || data == nullptr || hdr->caplen == 0U) {
            continue;
        }
        ++totalPackets;
        const double ts = static_cast<double>(hdr->ts.tv_sec) +
                          (static_cast<double>(hdr->ts.tv_usec) / 1e6);
        analyzer.ingestRawRadiotapFrame(ts, static_cast<std::uint32_t>(hdr->len),
                                        std::span<const std::uint8_t>(data, hdr->caplen));
    }

    if (rc == PCAP_ERROR) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Error reading PCAP file: %1")
                            .arg(QString::fromLocal8Bit(pcap_geterr(pcap.get())));
        }
        return false;
    }

    out.totalPcapPackets = totalPackets;
    out.snapshot = analyzer.snapshot();
    out.metadata = SessionMetadata{};
    out.metadata.captureMode =
        QStringLiteral("Offline PCAP Replay (%1)").arg(QFileInfo(path).fileName());
    return true;
}

} // namespace airmeter
