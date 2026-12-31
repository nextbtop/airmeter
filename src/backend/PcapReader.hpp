// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/analyzer/ThroughputAnalyzer.hpp"
#include "core/models/ThroughputModels.hpp"

#include <QString>

namespace airmeter {

class OuiDatabase;

struct PcapLoadOptions {
    QString targetBssid;
    QString targetSsid;
    QString clientMode = QStringLiteral("auto");
    double activeMinMbps = 0.5;
};

struct PcapLoadResult {
    SessionSnapshot snapshot;
    SessionMetadata metadata;
    std::uint64_t totalPcapPackets = 0;
};

class PcapReader {
  public:
    static bool loadFile(const QString& path, const PcapLoadOptions& options, PcapLoadResult& out,
                         const OuiDatabase* ouiDb = nullptr, QString* errorOut = nullptr);
};

} // namespace airmeter
