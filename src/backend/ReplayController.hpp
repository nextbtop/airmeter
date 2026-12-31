// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/PcapReader.hpp"
#include "core/export/ReportExporter.hpp"

#include <QString>

namespace airmeter {

class OuiDatabase;

class ReplayController {
  public:
    // Loads either an AirMeter JSON session (.json) or a Radiotap PCAP capture (.pcap / .pcapng).
    static bool loadReplayFile(const QString& path, const PcapLoadOptions& pcapOptions,
                               LoadedSession& out, const OuiDatabase* ouiDb = nullptr,
                               QString* errorOut = nullptr);
};

} // namespace airmeter
