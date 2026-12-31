// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/ThroughputModels.hpp"

#include <QByteArray>
#include <QString>

namespace airmeter {

struct LoadedSession {
    SessionSnapshot snapshot;
    SessionMetadata metadata;
};

class ReportExporter {
  public:
    [[nodiscard]] static QString formatTextReport(const SessionSnapshot& snap,
                                                  const SessionMetadata& meta = {},
                                                  bool anonymizeMacs = false);
    [[nodiscard]] static QString formatCsvReport(const SessionSnapshot& snap,
                                                 const SessionMetadata& meta = {},
                                                 bool anonymizeMacs = false);
    [[nodiscard]] static QByteArray serializeSessionJson(const SessionSnapshot& snap,
                                                         const SessionMetadata& meta = {},
                                                         bool anonymizeMacs = false);

    static bool writeTextReport(const QString& path, const SessionSnapshot& snap,
                                const SessionMetadata& meta = {}, bool anonymizeMacs = false,
                                QString* errorOut = nullptr);
    static bool writeCsvReport(const QString& path, const SessionSnapshot& snap,
                               const SessionMetadata& meta = {}, bool anonymizeMacs = false,
                               QString* errorOut = nullptr);
    static bool writeSessionJson(const QString& path, const SessionSnapshot& snap,
                                 const SessionMetadata& meta = {}, bool anonymizeMacs = false,
                                 QString* errorOut = nullptr);

    static bool loadSessionJson(const QString& path, LoadedSession& out,
                                QString* errorOut = nullptr);
    static bool parseSessionJsonBytes(const QByteArray& bytes, LoadedSession& out,
                                      QString* errorOut = nullptr);
};

} // namespace airmeter
