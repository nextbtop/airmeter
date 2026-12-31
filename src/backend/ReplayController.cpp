// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/ReplayController.hpp"

namespace airmeter {

bool ReplayController::loadReplayFile(const QString& path, const PcapLoadOptions& pcapOptions,
                                      LoadedSession& out, const OuiDatabase* ouiDb,
                                      QString* errorOut) {
    if (path.endsWith(u".json", Qt::CaseInsensitive)) {
        return ReportExporter::loadSessionJson(path, out, errorOut);
    }

    PcapLoadResult pcapRes;
    if (!PcapReader::loadFile(path, pcapOptions, pcapRes, ouiDb, errorOut)) {
        return false;
    }
    out.snapshot = std::move(pcapRes.snapshot);
    out.metadata = std::move(pcapRes.metadata);
    return true;
}

} // namespace airmeter
