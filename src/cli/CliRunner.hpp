// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCommandLineParser>
#include <QStringList>

namespace airmeter {

struct CliOptions {
    bool listInterfaces = false;
    bool scanOnce = false;
    bool cliCapture = false;
    bool restoreWifi = false;
    bool anonymize = false;

    QString replayPath;
    QString iface;
    QString ssid;
    QString bssid;
    int channel = 11;
    QString width = QStringLiteral("HT20");
    QString band; // optional "2.4", "5", "6"
    int durationSec = 60;
    QString clientMode = QStringLiteral("auto");
    double activeMinMbps = 0.5;
    QString outPath;
};

[[nodiscard]] bool isHeadlessInvocation(const QStringList& args);
int runHeadlessCli(const QStringList& args);

} // namespace airmeter
