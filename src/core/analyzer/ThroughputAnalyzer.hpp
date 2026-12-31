// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/analyzer/SeqTracker.hpp"
#include "core/models/ThroughputModels.hpp"
#include "core/parser/Dot11Parser.hpp"

#include <QString>
#include <QStringView>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

namespace airmeter {

class OuiDatabase;

struct WindowPeakResult {
    double mbps = 0.0;
    int startSec = 0;
    int endSec = 0;
};

struct ActiveAvgResult {
    double avgMbps = 0.0;
    int activeSeconds = 0;
    double thresholdMbps = 0.5;
};

[[nodiscard]] WindowPeakResult computeBestWindow(const std::vector<double>& series, int width);
[[nodiscard]] ActiveAvgResult computeActiveAvg(const std::vector<double>& series,
                                               double minFloorMbps = 0.5,
                                               double peakFraction = 0.10);

class ThroughputAnalyzer {
  public:
    explicit ThroughputAnalyzer(const QString& targetBssid = {}, const QString& targetSsid = {},
                                const QString& clientMode = QStringLiteral("auto"),
                                double activeMinMbps = 0.5, const OuiDatabase* ouiDb = nullptr);

    void reset(const QString& targetBssid, const QString& targetSsid,
               const QString& clientMode = QStringLiteral("auto"));
    void setClientMode(const QString& mode);
    [[nodiscard]] QString clientMode() const;

    void ingestPacket(const ParsedPacket& pkt);
    void ingestRawRadiotapFrame(double timestampSec, std::uint32_t wireLen,
                                std::span<const std::uint8_t> capturedBytes);

    // liveElapsedSec: pass elapsed capture seconds in live mode to keep timeline ticking
    // even during quiet seconds; omit for deterministic offline/test snapshots.
    [[nodiscard]] SessionSnapshot snapshot(std::optional<int> liveElapsedSec = std::nullopt) const;

  private:
    struct ClientState {
        QString mac;
        SeqTracker dlSeq;
        SeqTracker ulSeq;
        std::map<int, SecondBucket> buckets;
        std::uint64_t totalBytes = 0;
        std::uint64_t totalFrames = 0;
        std::uint64_t dlBytes = 0;
        std::uint64_t ulBytes = 0;
        std::uint64_t dlFrames = 0;
        std::uint64_t ulFrames = 0;

        SecondBucket& bucket(int sec);
    };

    void ingestPacketUnlocked(const ParsedPacket& pkt);
    ClientState& getClientUnlocked(const QString& mac);
    static void recordFrame(ClientState& cs, int sec, bool isDownlink, std::uint8_t tid,
                            std::int32_t seq, std::uint32_t airBytes, std::uint32_t estBytes,
                            std::optional<double> phyRate, std::optional<double> rssi);
    [[nodiscard]] DirectionStats
    buildDirStats(const ClientState& cs, bool isDownlink, const std::vector<double>& series,
                  const std::vector<double>& airSeries,
                  const std::vector<std::uint64_t>& reverseAcksPerSec) const;

    mutable std::mutex m_mutex;
    const OuiDatabase* m_ouiDb = nullptr;

    QString m_targetBssid;
    QString m_targetSsid;
    QString m_clientMode; // "auto", "all", or normalized uppercase MAC
    double m_activeMinMbps = 0.5;

    std::optional<double> m_t0;
    int m_maxSec = 0;

    std::uint64_t m_beacons = 0;
    double m_bcnRssiSum = 0.0;
    std::uint64_t m_bcnRssiCount = 0;
    std::optional<double> m_latestBssLoad;
    std::map<int, std::vector<double>> m_bssLoadBySec;

    std::uint64_t m_totalFramesParsed = 0;
    std::uint64_t m_badFcsDropped = 0;
    std::uint64_t m_eapolDropped = 0;

    std::map<QString, ClientState> m_clients;
    ClientState m_combined;
};

} // namespace airmeter
