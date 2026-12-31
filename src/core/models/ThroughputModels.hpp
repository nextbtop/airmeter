// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace airmeter {

enum class ReliabilityLevel : std::uint8_t {
    NoTraffic = 0,
    Good,
    Moderate,
    Unreliable,
};

[[nodiscard]] inline QString reliabilityToString(ReliabilityLevel level) {
    switch (level) {
    case ReliabilityLevel::Good:
        return QStringLiteral("Good");
    case ReliabilityLevel::Moderate:
        return QStringLiteral("Moderate");
    case ReliabilityLevel::Unreliable:
        return QStringLiteral("UNRELIABLE");
    case ReliabilityLevel::NoTraffic:
        return QStringLiteral("No traffic");
    }
    return QStringLiteral("No traffic");
}

struct SecondBucket {
    int sec = 0;

    std::uint64_t dlEstBytes = 0;
    std::uint64_t dlAirBytes = 0;
    std::uint64_t dlFrames = 0;
    std::uint64_t dlDups = 0;
    std::uint64_t dlSmallAcks = 0;
    double dlPhySum = 0.0;
    std::uint64_t dlPhyCount = 0;
    double dlRssiSum = 0.0;
    std::uint64_t dlRssiCount = 0;

    std::uint64_t ulEstBytes = 0;
    std::uint64_t ulAirBytes = 0;
    std::uint64_t ulFrames = 0;
    std::uint64_t ulDups = 0;
    std::uint64_t ulSmallAcks = 0;
    double ulPhySum = 0.0;
    std::uint64_t ulPhyCount = 0;
    double ulRssiSum = 0.0;
    std::uint64_t ulRssiCount = 0;

    [[nodiscard]] double dlEstMbps() const noexcept {
        return static_cast<double>(dlEstBytes) * 8.0 / 1e6;
    }
    [[nodiscard]] double dlAirMbps() const noexcept {
        return static_cast<double>(dlAirBytes) * 8.0 / 1e6;
    }
    [[nodiscard]] double ulEstMbps() const noexcept {
        return static_cast<double>(ulEstBytes) * 8.0 / 1e6;
    }
    [[nodiscard]] double ulAirMbps() const noexcept {
        return static_cast<double>(ulAirBytes) * 8.0 / 1e6;
    }
    [[nodiscard]] std::optional<double> avgDlPhy() const noexcept {
        return dlPhyCount > 0 ? std::optional<double>(dlPhySum / static_cast<double>(dlPhyCount))
                              : std::nullopt;
    }
    [[nodiscard]] std::optional<double> avgUlPhy() const noexcept {
        return ulPhyCount > 0 ? std::optional<double>(ulPhySum / static_cast<double>(ulPhyCount))
                              : std::nullopt;
    }
    [[nodiscard]] std::optional<double> avgDlRssi() const noexcept {
        return dlRssiCount > 0
                   ? std::optional<double>(dlRssiSum / static_cast<double>(dlRssiCount))
                   : std::nullopt;
    }
    [[nodiscard]] std::optional<double> avgUlRssi() const noexcept {
        return ulRssiCount > 0
                   ? std::optional<double>(ulRssiSum / static_cast<double>(ulRssiCount))
                   : std::nullopt;
    }
};

struct DirectionStats {
    double liveMbps = 0.0;
    double peak1sMbps = 0.0;
    int peak1sSec = 0;
    double best3sMbps = 0.0;
    int best3sStartSec = 0;
    int best3sEndSec = 0;
    double best5sMbps = 0.0;
    int best5sStartSec = 0;
    int best5sEndSec = 0;
    double activeAvgMbps = 0.0;
    int activeSeconds = 0;
    double activeThresholdMbps = 0.5;
    double peakAirMbps = 0.0;

    std::uint64_t uniqueFrames = 0;
    std::uint64_t dupFrames = 0;
    std::uint64_t missedFrames = 0;
    double missedPct = 0.0;
    std::uint64_t largeJumps = 0;

    std::optional<double> avgRssi;
    std::optional<double> avgPhy;

    ReliabilityLevel reliability = ReliabilityLevel::NoTraffic;
    QString warning;
};

struct ClientSummary {
    QString mac;
    QString vendor;
    bool isRandomizedMac = false;
    std::uint64_t dlBytes = 0;
    std::uint64_t ulBytes = 0;
    std::uint64_t dlFrames = 0;
    std::uint64_t ulFrames = 0;
    std::optional<double> avgDlRssi;
    std::optional<double> avgUlRssi;
    double dlMissedPct = 0.0;
    double ulMissedPct = 0.0;
};

struct SessionMetadata {
    QString interfaceName;
    QString driverName;
    int channel = 0;
    int frequencyMHz = 0;
    int centerFreq1MHz = 0;
    QString widthDisplay;
    int configuredDurationSec = 0;
    QString captureMode; // e.g., "Live (native libpcap)" or "Offline Replay"
};

struct SessionSnapshot {
    int elapsedSec = 0;
    QString resolvedBssid;
    QString resolvedSsid;
    QString activeClientLabel;
    QString activeClientMac; // Empty if "All devices" or none seen yet
    std::vector<ClientSummary> clients;

    std::uint64_t beacons = 0;
    std::optional<double> latestBssLoadPct;
    std::optional<double> apBeaconRssi;
    std::uint64_t totalFramesParsed = 0;
    std::uint64_t badFcsDropped = 0;
    std::uint64_t eapolDropped = 0;

    std::vector<int> times;
    std::vector<double> dlSeries;
    std::vector<double> ulSeries;
    std::vector<double> dlAirSeries;
    std::vector<double> ulAirSeries;
    std::vector<std::optional<double>> bssLoadSeries;

    std::map<int, SecondBucket> selectedBuckets;

    DirectionStats dlStats;
    DirectionStats ulStats;
    std::vector<QString> warnings;
};

} // namespace airmeter
