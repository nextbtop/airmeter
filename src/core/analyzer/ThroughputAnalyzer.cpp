// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/analyzer/ThroughputAnalyzer.hpp"

#include "core/oui/OuiDatabase.hpp"

#include <algorithm>
#include <cmath>

namespace airmeter {

WindowPeakResult computeBestWindow(const std::vector<double>& series, int width) {
    WindowPeakResult res;
    if (series.empty() || width <= 0) {
        return res;
    }
    const auto n = static_cast<int>(series.size());
    if (n < width) {
        double sum = 0.0;
        for (double v : series) {
            sum += v;
        }
        res.mbps = sum / static_cast<double>(n);
        res.startSec = 0;
        res.endSec = n - 1;
        return res;
    }

    double windowSum = 0.0;
    for (int i = 0; i < width; ++i) {
        windowSum += series[static_cast<std::size_t>(i)];
    }
    double bestVal = windowSum / static_cast<double>(width);
    int bestStart = 0;

    for (int i = width; i < n; ++i) {
        windowSum += series[static_cast<std::size_t>(i)] -
                     series[static_cast<std::size_t>(i - width)];
        const double val = windowSum / static_cast<double>(width);
        if (val > bestVal) {
            bestVal = val;
            bestStart = i - width + 1;
        }
    }

    res.mbps = bestVal;
    res.startSec = bestStart;
    res.endSec = bestStart + width - 1;
    return res;
}

ActiveAvgResult computeActiveAvg(const std::vector<double>& series, double minFloorMbps,
                                 double peakFraction) {
    ActiveAvgResult res;
    res.thresholdMbps = minFloorMbps;
    if (series.empty()) {
        return res;
    }

    const double peak = *std::max_element(series.cbegin(), series.cend());
    const double threshold = std::max(minFloorMbps, peak * peakFraction);
    res.thresholdMbps = threshold;

    double sum = 0.0;
    int count = 0;
    for (double v : series) {
        if (v >= threshold) {
            sum += v;
            ++count;
        }
    }
    res.activeSeconds = count;
    res.avgMbps = count > 0 ? (sum / static_cast<double>(count)) : 0.0;
    return res;
}

SecondBucket& ThroughputAnalyzer::ClientState::bucket(int sec) {
    auto [it, inserted] = buckets.try_emplace(sec);
    if (inserted) {
        it->second.sec = sec;
    }
    return it->second;
}

ThroughputAnalyzer::ThroughputAnalyzer(const QString& targetBssid, const QString& targetSsid,
                                       const QString& clientMode, double activeMinMbps,
                                       const OuiDatabase* ouiDb)
    : m_ouiDb(ouiDb), m_activeMinMbps(activeMinMbps) {
    reset(targetBssid, targetSsid, clientMode);
}

void ThroughputAnalyzer::reset(const QString& targetBssid, const QString& targetSsid,
                               const QString& clientMode) {
    std::scoped_lock lock(m_mutex);
    const QString normBssid = OuiDatabase::normalizeMac(targetBssid);
    m_targetBssid = normBssid.isEmpty() ? targetBssid.trimmed().toUpper() : normBssid;
    m_targetSsid = targetSsid.trimmed();

    const QString trimmedMode = clientMode.trimmed();
    if (trimmedMode.isEmpty() || trimmedMode.compare(u"auto", Qt::CaseInsensitive) == 0) {
        m_clientMode = QStringLiteral("auto");
    } else if (trimmedMode.compare(u"all", Qt::CaseInsensitive) == 0) {
        m_clientMode = QStringLiteral("all");
    } else {
        const QString normClient = OuiDatabase::normalizeMac(trimmedMode);
        m_clientMode = normClient.isEmpty() ? trimmedMode.toUpper() : normClient;
    }

    m_t0.reset();
    m_maxSec = 0;
    m_beacons = 0;
    m_bcnRssiSum = 0.0;
    m_bcnRssiCount = 0;
    m_latestBssLoad.reset();
    m_bssLoadBySec.clear();
    m_totalFramesParsed = 0;
    m_badFcsDropped = 0;
    m_eapolDropped = 0;
    m_clients.clear();
    m_combined = ClientState{};
    m_combined.mac = QStringLiteral("ALL");
}

void ThroughputAnalyzer::setClientMode(const QString& mode) {
    std::scoped_lock lock(m_mutex);
    const QString trimmed = mode.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(u"auto", Qt::CaseInsensitive) == 0) {
        m_clientMode = QStringLiteral("auto");
    } else if (trimmed.compare(u"all", Qt::CaseInsensitive) == 0) {
        m_clientMode = QStringLiteral("all");
    } else {
        const QString norm = OuiDatabase::normalizeMac(trimmed);
        m_clientMode = norm.isEmpty() ? trimmed.toUpper() : norm;
    }
}

QString ThroughputAnalyzer::clientMode() const {
    std::scoped_lock lock(m_mutex);
    return m_clientMode;
}

void ThroughputAnalyzer::ingestPacket(const ParsedPacket& pkt) {
    std::scoped_lock lock(m_mutex);
    ingestPacketUnlocked(pkt);
}

void ThroughputAnalyzer::ingestRawRadiotapFrame(double timestampSec, std::uint32_t wireLen,
                                                std::span<const std::uint8_t> capturedBytes) {
    const ParsedPacket pkt = parseRadiotapDot11Frame(timestampSec, wireLen, capturedBytes);
    std::scoped_lock lock(m_mutex);
    ingestPacketUnlocked(pkt);
}

ThroughputAnalyzer::ClientState& ThroughputAnalyzer::getClientUnlocked(const QString& mac) {
    auto [it, inserted] = m_clients.try_emplace(mac);
    if (inserted) {
        it->second.mac = mac;
    }
    return it->second;
}

void ThroughputAnalyzer::recordFrame(ClientState& cs, int sec, bool isDownlink, std::uint8_t tid,
                                     std::int32_t seq, std::uint32_t airBytes,
                                     std::uint32_t estBytes, std::optional<double> phyRate,
                                     std::optional<double> rssi) {
    SecondBucket& b = cs.bucket(sec);
    SeqTracker& tracker = isDownlink ? cs.dlSeq : cs.ulSeq;
    const bool isNew = tracker.observe(tid, seq);

    if (isDownlink) {
        if (isNew) {
            ++b.dlFrames;
            b.dlAirBytes += airBytes;
            b.dlEstBytes += estBytes;
            cs.totalBytes += airBytes;
            ++cs.totalFrames;
            cs.dlBytes += estBytes;
            ++cs.dlFrames;
            if (airBytes < 160U) {
                ++b.dlSmallAcks;
            }
        } else {
            ++b.dlDups;
        }
        if (phyRate.has_value()) {
            b.dlPhySum += *phyRate;
            ++b.dlPhyCount;
        }
        if (rssi.has_value()) {
            b.dlRssiSum += *rssi;
            ++b.dlRssiCount;
        }
    } else {
        if (isNew) {
            ++b.ulFrames;
            b.ulAirBytes += airBytes;
            b.ulEstBytes += estBytes;
            cs.totalBytes += airBytes;
            ++cs.totalFrames;
            cs.ulBytes += estBytes;
            ++cs.ulFrames;
            if (airBytes < 160U) {
                ++b.ulSmallAcks;
            }
        } else {
            ++b.ulDups;
        }
        if (phyRate.has_value()) {
            b.ulPhySum += *phyRate;
            ++b.ulPhyCount;
        }
        if (rssi.has_value()) {
            b.ulRssiSum += *rssi;
            ++b.ulRssiCount;
        }
    }
}

void ThroughputAnalyzer::ingestPacketUnlocked(const ParsedPacket& pkt) {
    if (!pkt.valid) {
        return;
    }
    if (pkt.badFcs) {
        ++m_badFcsDropped;
        return;
    }
    if (pkt.isEapol) {
        ++m_eapolDropped;
        return;
    }
    if (pkt.kind == FrameKind::Ignored || pkt.bssid.isEmpty()) {
        return;
    }

    // Auto-resolve BSSID from Beacons / Probe Responses if only SSID was specified.
    if (m_targetBssid.isEmpty() && !m_targetSsid.isEmpty()) {
        if ((pkt.kind == FrameKind::Beacon || pkt.kind == FrameKind::ProbeResponse) &&
            pkt.ssid == m_targetSsid) {
            m_targetBssid = pkt.bssid;
        }
    }
    if (m_targetBssid.isEmpty() || pkt.bssid != m_targetBssid) {
        return;
    }

    // Record SSID from Beacons / Probe Responses if user specified BSSID only.
    if (m_targetSsid.isEmpty() &&
        (pkt.kind == FrameKind::Beacon || pkt.kind == FrameKind::ProbeResponse) &&
        !pkt.ssid.isEmpty()) {
        m_targetSsid = pkt.ssid;
    }

    if (!m_t0.has_value()) {
        m_t0 = pkt.timestampSec;
    }
    const int sec = std::max(0, static_cast<int>(std::floor(pkt.timestampSec - *m_t0)));
    if (sec > m_maxSec) {
        m_maxSec = sec;
    }
    ++m_totalFramesParsed;

    if (pkt.bssLoadPct.has_value()) {
        m_latestBssLoad = *pkt.bssLoadPct;
        m_bssLoadBySec[sec].push_back(*pkt.bssLoadPct);
    }

    if (pkt.kind == FrameKind::Beacon) {
        ++m_beacons;
        if (pkt.rssiDbm.has_value()) {
            m_bcnRssiSum += *pkt.rssiDbm;
            ++m_bcnRssiCount;
        }
        return;
    }
    if (pkt.kind == FrameKind::ProbeResponse) {
        return;
    }

    if (pkt.clientMac.isEmpty() || pkt.clientMac == m_targetBssid) {
        return;
    }

    const bool isDownlink = (pkt.kind == FrameKind::DataDownlink);
    const std::int32_t seqVal = pkt.hasSeq ? static_cast<std::int32_t>(pkt.seq) : -1;
    ClientState& cs = getClientUnlocked(pkt.clientMac);
    recordFrame(cs, sec, isDownlink, pkt.tid, seqVal, pkt.airBytes, pkt.estBytes, pkt.phyRateMbps,
                pkt.rssiDbm);
    recordFrame(m_combined, sec, isDownlink, pkt.tid, seqVal, pkt.airBytes, pkt.estBytes,
                pkt.phyRateMbps, pkt.rssiDbm);
}

DirectionStats ThroughputAnalyzer::buildDirStats(
    const ClientState& cs, bool isDownlink, const std::vector<double>& series,
    const std::vector<double>& airSeries,
    const std::vector<std::uint64_t>& reverseAcksPerSec) const {
    DirectionStats st;
    const SeqTracker& tracker = isDownlink ? cs.dlSeq : cs.ulSeq;

    if (!series.empty()) {
        const auto maxIt = std::max_element(series.cbegin(), series.cend());
        st.peak1sMbps = *maxIt;
        st.peak1sSec = static_cast<int>(std::distance(series.cbegin(), maxIt));
        st.liveMbps = series.back();
    }
    if (!airSeries.empty()) {
        st.peakAirMbps = *std::max_element(airSeries.cbegin(), airSeries.cend());
    }

    const WindowPeakResult w3 = computeBestWindow(series, 3);
    st.best3sMbps = w3.mbps;
    st.best3sStartSec = w3.startSec;
    st.best3sEndSec = w3.endSec;

    const WindowPeakResult w5 = computeBestWindow(series, 5);
    st.best5sMbps = w5.mbps;
    st.best5sStartSec = w5.startSec;
    st.best5sEndSec = w5.endSec;

    const ActiveAvgResult act = computeActiveAvg(series, m_activeMinMbps, 0.10);
    st.activeAvgMbps = act.avgMbps;
    st.activeSeconds = act.activeSeconds;
    st.activeThresholdMbps = act.thresholdMbps;

    double rssiSum = 0.0;
    std::uint64_t rssiN = 0;
    double phySum = 0.0;
    std::uint64_t phyN = 0;
    for (const auto& [sec, b] : cs.buckets) {
        (void)sec;
        if (isDownlink) {
            rssiSum += b.dlRssiSum;
            rssiN += b.dlRssiCount;
            phySum += b.dlPhySum;
            phyN += b.dlPhyCount;
        } else {
            rssiSum += b.ulRssiSum;
            rssiN += b.ulRssiCount;
            phySum += b.ulPhySum;
            phyN += b.ulPhyCount;
        }
    }
    if (rssiN > 0U) {
        st.avgRssi = rssiSum / static_cast<double>(rssiN);
    }
    if (phyN > 0U) {
        st.avgPhy = phySum / static_cast<double>(phyN);
    }

    st.uniqueFrames = tracker.uniqueFrames();
    st.dupFrames = tracker.duplicateFrames();
    st.missedFrames = tracker.missedFrames();
    st.missedPct = tracker.lossPct();
    st.largeJumps = tracker.largeJumps();

    const QString dirName = isDownlink ? QStringLiteral("Download") : QStringLiteral("Upload");
    const QString revName = isDownlink ? QStringLiteral("Upload") : QStringLiteral("Download");

    // Hidden-traffic cross-check: >= 3 seconds with >= 40 tiny reverse TCP ACKs/sec
    // while this direction reads near 0 (< 0.5 Mbps).
    int heavyRevAckSecs = 0;
    for (std::uint64_t a : reverseAcksPerSec) {
        if (a >= 40U) {
            ++heavyRevAckSecs;
        }
    }
    const bool hiddenTraffic = (st.peak1sMbps < 0.5 && heavyRevAckSecs >= 3);

    if (hiddenTraffic) {
        st.reliability = ReliabilityLevel::Unreliable;
        st.warning = QStringLiteral(
                         "%1 frames appear heavily missed (%2% seq gaps, %3 frames decoded), "
                         "yet %4s of heavy %5 TCP ACKs were observed — likely Wi-Fi 5/6 "
                         "beamforming/OFDMA or weak router signal dropping %1 frames on this "
                         "adapter.")
                         .arg(dirName)
                         .arg(st.missedPct, 0, 'f', 1)
                         .arg(st.uniqueFrames)
                         .arg(heavyRevAckSecs)
                         .arg(revName);
    } else if (st.uniqueFrames == 0U) {
        st.reliability = ReliabilityLevel::NoTraffic;
    } else if (st.missedPct > 15.0) {
        st.reliability = ReliabilityLevel::Unreliable;
        st.warning = QStringLiteral(
                         "%1 missed ~%2% of frames (%3 sequence gaps) — throughput is likely "
                         "under-reported.")
                         .arg(dirName)
                         .arg(st.missedPct, 0, 'f', 1)
                         .arg(st.missedFrames);
    } else if (st.missedPct > 5.0) {
        st.reliability = ReliabilityLevel::Moderate;
        st.warning =
            QStringLiteral("%1 missed ~%2% of frames — slight under-reporting possible.")
                .arg(dirName)
                .arg(st.missedPct, 0, 'f', 1);
    } else {
        st.reliability = ReliabilityLevel::Good;
    }

    return st;
}

SessionSnapshot ThroughputAnalyzer::snapshot(std::optional<int> liveElapsedSec) const {
    std::scoped_lock lock(m_mutex);
    SessionSnapshot snap;
    snap.resolvedBssid = m_targetBssid;
    snap.resolvedSsid = m_targetSsid;
    snap.beacons = m_beacons;
    snap.latestBssLoadPct = m_latestBssLoad;
    if (m_bcnRssiCount > 0U) {
        snap.apBeaconRssi = m_bcnRssiSum / static_cast<double>(m_bcnRssiCount);
    }
    snap.totalFramesParsed = m_totalFramesParsed;
    snap.badFcsDropped = m_badFcsDropped;
    snap.eapolDropped = m_eapolDropped;

    // Build sorted observed client list (busiest first).
    std::vector<const ClientState*> sortedPtrs;
    sortedPtrs.reserve(m_clients.size());
    for (const auto& [mac, cs] : m_clients) {
        (void)mac;
        sortedPtrs.push_back(&cs);
    }
    std::sort(sortedPtrs.begin(), sortedPtrs.end(),
              [](const ClientState* a, const ClientState* b) {
                  if (a->totalBytes != b->totalBytes) {
                      return a->totalBytes > b->totalBytes;
                  }
                  return a->totalFrames > b->totalFrames;
              });

    snap.clients.reserve(sortedPtrs.size());
    for (const ClientState* cs : sortedPtrs) {
        ClientSummary item;
        item.mac = cs->mac;
        item.isRandomizedMac = OuiDatabase::isLocallyAdministered(cs->mac);
        if (m_ouiDb != nullptr && !item.isRandomizedMac) {
            item.vendor = m_ouiDb->lookup(cs->mac);
        }
        item.dlBytes = cs->dlBytes;
        item.ulBytes = cs->ulBytes;
        item.dlFrames = cs->dlFrames;
        item.ulFrames = cs->ulFrames;
        item.dlMissedPct = cs->dlSeq.lossPct();
        item.ulMissedPct = cs->ulSeq.lossPct();

        double dlRssiSum = 0.0;
        std::uint64_t dlRssiN = 0;
        double ulRssiSum = 0.0;
        std::uint64_t ulRssiN = 0;
        for (const auto& [sec, b] : cs->buckets) {
            (void)sec;
            dlRssiSum += b.dlRssiSum;
            dlRssiN += b.dlRssiCount;
            ulRssiSum += b.ulRssiSum;
            ulRssiN += b.ulRssiCount;
        }
        if (dlRssiN > 0U) {
            item.avgDlRssi = dlRssiSum / static_cast<double>(dlRssiN);
        }
        if (ulRssiN > 0U) {
            item.avgUlRssi = ulRssiSum / static_cast<double>(ulRssiN);
        }
        snap.clients.push_back(std::move(item));
    }

    // Select active client state according to clientMode.
    const ClientState emptyClient;
    const ClientState* selected = &m_combined;
    if (m_clientMode == u"all") {
        selected = &m_combined;
        snap.activeClientLabel =
            QStringLiteral("All devices (%1 seen)").arg(m_clients.size());
    } else if (m_clientMode == u"auto") {
        if (sortedPtrs.empty()) {
            selected = &m_combined;
            snap.activeClientLabel = QStringLiteral("Auto — waiting for active device...");
        } else {
            selected = sortedPtrs.front();
            snap.activeClientMac = selected->mac;
            snap.activeClientLabel =
                QStringLiteral("Auto — busiest device (%1)").arg(selected->mac);
        }
    } else {
        const auto it = m_clients.find(m_clientMode);
        if (it != m_clients.end()) {
            selected = &it->second;
            snap.activeClientMac = selected->mac;
            snap.activeClientLabel = QStringLiteral("Pinned device (%1)").arg(selected->mac);
        } else {
            selected = &emptyClient;
            snap.activeClientMac = m_clientMode;
            snap.activeClientLabel = QStringLiteral("Waiting for %1...").arg(m_clientMode);
        }
    }

    int span = 0;
    if (m_t0.has_value()) {
        span = m_maxSec;
        if (liveElapsedSec.has_value() && *liveElapsedSec > span) {
            span = std::min(*liveElapsedSec, m_maxSec + 1);
        }
        snap.elapsedSec = span;

        const auto count = static_cast<std::size_t>(span + 1);
        snap.times.reserve(count);
        snap.dlSeries.reserve(count);
        snap.ulSeries.reserve(count);
        snap.dlAirSeries.reserve(count);
        snap.ulAirSeries.reserve(count);
        snap.bssLoadSeries.reserve(count);

        std::vector<std::uint64_t> dlAcks;
        std::vector<std::uint64_t> ulAcks;
        dlAcks.reserve(count);
        ulAcks.reserve(count);

        for (int s = 0; s <= span; ++s) {
            snap.times.push_back(s);
            const auto bIt = selected->buckets.find(s);
            if (bIt == selected->buckets.end()) {
                snap.dlSeries.push_back(0.0);
                snap.ulSeries.push_back(0.0);
                snap.dlAirSeries.push_back(0.0);
                snap.ulAirSeries.push_back(0.0);
                dlAcks.push_back(0U);
                ulAcks.push_back(0U);
            } else {
                const SecondBucket& b = bIt->second;
                snap.dlSeries.push_back(b.dlEstMbps());
                snap.ulSeries.push_back(b.ulEstMbps());
                snap.dlAirSeries.push_back(b.dlAirMbps());
                snap.ulAirSeries.push_back(b.ulAirMbps());
                dlAcks.push_back(b.dlSmallAcks);
                ulAcks.push_back(b.ulSmallAcks);
            }

            const auto bssIt = m_bssLoadBySec.find(s);
            if (bssIt != m_bssLoadBySec.end() && !bssIt->second.empty()) {
                double sum = 0.0;
                for (double v : bssIt->second) {
                    sum += v;
                }
                snap.bssLoadSeries.emplace_back(sum / static_cast<double>(bssIt->second.size()));
            } else {
                snap.bssLoadSeries.emplace_back(std::nullopt);
            }
        }

        snap.selectedBuckets = selected->buckets;
        snap.dlStats = buildDirStats(*selected, true, snap.dlSeries, snap.dlAirSeries, ulAcks);
        snap.ulStats = buildDirStats(*selected, false, snap.ulSeries, snap.ulAirSeries, dlAcks);
    } else {
        snap.elapsedSec = liveElapsedSec.value_or(0);
        snap.dlStats = buildDirStats(*selected, true, {}, {}, {});
        snap.ulStats = buildDirStats(*selected, false, {}, {}, {});
    }

    if (!snap.dlStats.warning.isEmpty()) {
        snap.warnings.push_back(snap.dlStats.warning);
    }
    if (!snap.ulStats.warning.isEmpty()) {
        snap.warnings.push_back(snap.ulStats.warning);
    }

    return snap;
}

} // namespace airmeter
