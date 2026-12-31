// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/export/ReportExporter.hpp"

#include "core/AppInfo.hpp"
#include "core/oui/OuiDatabase.hpp"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>

namespace airmeter {

namespace {

QString maybeAnonMac(const QString& mac, bool anonymize) {
    if (!anonymize || mac.isEmpty()) {
        return mac;
    }
    const QString anon = OuiDatabase::anonymizeMacPreservingOui(mac);
    return anon.isEmpty() ? mac : anon;
}

QString maybeAnonClientLabel(const SessionSnapshot& snap, bool anonymize) {
    if (!anonymize || snap.activeClientMac.isEmpty()) {
        return snap.activeClientLabel;
    }
    QString label = snap.activeClientLabel;
    label.replace(snap.activeClientMac, maybeAnonMac(snap.activeClientMac, true),
                  Qt::CaseInsensitive);
    return label;
}

QString csvEscape(const QString& value) {
    if (!value.contains(u',') && !value.contains(u'"') && !value.contains(u'\n') &&
        !value.contains(u'\r')) {
        return value;
    }
    QString escaped = value;
    escaped.replace(u'"', QStringLiteral("\"\""));
    return QStringLiteral("\"%1\"").arg(escaped);
}

QString csvRow(const QStringList& cells) {
    QStringList out;
    out.reserve(cells.size());
    for (const QString& c : cells) {
        out.append(csvEscape(c));
    }
    return out.join(u',');
}

bool atomicWriteUtf8(const QString& path, const QByteArray& bytes, QString* errorOut) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Failed to open %1 for writing: %2")
                            .arg(path, file.errorString());
        }
        return false;
    }
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Failed while writing %1: %2")
                            .arg(path, file.errorString());
        }
        return false;
    }
    if (!file.commit()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Failed to commit %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

QJsonObject directionStatsToJson(const DirectionStats& st) {
    QJsonObject obj;
    obj.insert(QStringLiteral("liveMbps"), st.liveMbps);
    obj.insert(QStringLiteral("peak1sMbps"), st.peak1sMbps);
    obj.insert(QStringLiteral("peak1sSec"), st.peak1sSec);
    obj.insert(QStringLiteral("best3sMbps"), st.best3sMbps);
    obj.insert(QStringLiteral("best3sStartSec"), st.best3sStartSec);
    obj.insert(QStringLiteral("best3sEndSec"), st.best3sEndSec);
    obj.insert(QStringLiteral("best5sMbps"), st.best5sMbps);
    obj.insert(QStringLiteral("best5sStartSec"), st.best5sStartSec);
    obj.insert(QStringLiteral("best5sEndSec"), st.best5sEndSec);
    obj.insert(QStringLiteral("activeAvgMbps"), st.activeAvgMbps);
    obj.insert(QStringLiteral("activeSeconds"), st.activeSeconds);
    obj.insert(QStringLiteral("activeThresholdMbps"), st.activeThresholdMbps);
    obj.insert(QStringLiteral("peakAirMbps"), st.peakAirMbps);
    obj.insert(QStringLiteral("uniqueFrames"), static_cast<qint64>(st.uniqueFrames));
    obj.insert(QStringLiteral("dupFrames"), static_cast<qint64>(st.dupFrames));
    obj.insert(QStringLiteral("missedFrames"), static_cast<qint64>(st.missedFrames));
    obj.insert(QStringLiteral("missedPct"), st.missedPct);
    obj.insert(QStringLiteral("largeJumps"), static_cast<qint64>(st.largeJumps));
    if (st.avgRssi.has_value()) {
        obj.insert(QStringLiteral("avgRssiDbm"), *st.avgRssi);
    }
    if (st.avgPhy.has_value()) {
        obj.insert(QStringLiteral("avgPhyMbps"), *st.avgPhy);
    }
    obj.insert(QStringLiteral("reliability"), reliabilityToString(st.reliability));
    if (!st.warning.isEmpty()) {
        obj.insert(QStringLiteral("warning"), st.warning);
    }
    return obj;
}

ReliabilityLevel reliabilityFromString(QStringView text) {
    if (text == u"Good") {
        return ReliabilityLevel::Good;
    }
    if (text == u"Moderate") {
        return ReliabilityLevel::Moderate;
    }
    if (text == u"UNRELIABLE") {
        return ReliabilityLevel::Unreliable;
    }
    return ReliabilityLevel::NoTraffic;
}

DirectionStats directionStatsFromJson(const QJsonObject& obj) {
    DirectionStats st;
    st.liveMbps = obj.value(QStringLiteral("liveMbps")).toDouble();
    st.peak1sMbps = obj.value(QStringLiteral("peak1sMbps")).toDouble();
    st.peak1sSec = obj.value(QStringLiteral("peak1sSec")).toInt();
    st.best3sMbps = obj.value(QStringLiteral("best3sMbps")).toDouble();
    st.best3sStartSec = obj.value(QStringLiteral("best3sStartSec")).toInt();
    st.best3sEndSec = obj.value(QStringLiteral("best3sEndSec")).toInt();
    st.best5sMbps = obj.value(QStringLiteral("best5sMbps")).toDouble();
    st.best5sStartSec = obj.value(QStringLiteral("best5sStartSec")).toInt();
    st.best5sEndSec = obj.value(QStringLiteral("best5sEndSec")).toInt();
    st.activeAvgMbps = obj.value(QStringLiteral("activeAvgMbps")).toDouble();
    st.activeSeconds = obj.value(QStringLiteral("activeSeconds")).toInt();
    st.activeThresholdMbps = obj.value(QStringLiteral("activeThresholdMbps")).toDouble(0.5);
    st.peakAirMbps = obj.value(QStringLiteral("peakAirMbps")).toDouble();
    st.uniqueFrames =
        static_cast<std::uint64_t>(std::max<qint64>(0, obj.value(QStringLiteral("uniqueFrames")).toInteger()));
    st.dupFrames =
        static_cast<std::uint64_t>(std::max<qint64>(0, obj.value(QStringLiteral("dupFrames")).toInteger()));
    st.missedFrames =
        static_cast<std::uint64_t>(std::max<qint64>(0, obj.value(QStringLiteral("missedFrames")).toInteger()));
    st.missedPct = obj.value(QStringLiteral("missedPct")).toDouble();
    st.largeJumps =
        static_cast<std::uint64_t>(std::max<qint64>(0, obj.value(QStringLiteral("largeJumps")).toInteger()));
    if (obj.contains(QStringLiteral("avgRssiDbm")) && obj.value(QStringLiteral("avgRssiDbm")).isDouble()) {
        st.avgRssi = obj.value(QStringLiteral("avgRssiDbm")).toDouble();
    }
    if (obj.contains(QStringLiteral("avgPhyMbps")) && obj.value(QStringLiteral("avgPhyMbps")).isDouble()) {
        st.avgPhy = obj.value(QStringLiteral("avgPhyMbps")).toDouble();
    }
    st.reliability = reliabilityFromString(obj.value(QStringLiteral("reliability")).toString());
    st.warning = obj.value(QStringLiteral("warning")).toString();
    return st;
}

} // namespace

QString ReportExporter::formatTextReport(const SessionSnapshot& snap, const SessionMetadata& meta,
                                         bool anonymizeMacs) {
    QStringList lines;
    lines.append(QStringLiteral("=========================================================================="));
    lines.append(QStringLiteral("  %1 %2 — PASSIVE WI-FI THROUGHPUT REPORT (EXPERIMENTAL)")
                     .arg(appDisplayTitle().toUpper(), appVersionString()));
    lines.append(QStringLiteral("=========================================================================="));
    lines.append(QStringLiteral("Note: Passively counts 802.11 data frame headers & lengths only (no decryption)."));
    lines.append(QStringLiteral("      Measures over-the-air Wi-Fi traffic, NOT the internet link directly."));
    lines.append(QStringLiteral("Active Avg rule: averages only seconds >= max(0.5 Mbps, 10% of Peak 1s)."));
    lines.append(QString());

    lines.append(QStringLiteral("Generated At    : %1")
                     .arg(QDateTime::currentDateTime().toString(Qt::ISODate)));
    lines.append(QStringLiteral("Router SSID     : %1")
                     .arg(snap.resolvedSsid.isEmpty() ? QStringLiteral("<unknown>")
                                                      : snap.resolvedSsid));
    lines.append(QStringLiteral("Router BSSID    : %1")
                     .arg(snap.resolvedBssid.isEmpty()
                              ? QStringLiteral("<unresolved>")
                              : maybeAnonMac(snap.resolvedBssid, anonymizeMacs)));
    lines.append(
        QStringLiteral("Tracked Device  : %1").arg(maybeAnonClientLabel(snap, anonymizeMacs)));

    QString beaconLine = QStringLiteral("Beacons Seen    : %1").arg(snap.beacons);
    if (snap.apBeaconRssi.has_value()) {
        beaconLine += QStringLiteral("  (AP RSSI avg %1 dBm)")
                          .arg(*snap.apBeaconRssi, 0, 'f', 0);
    }
    lines.append(beaconLine);

    if (!meta.interfaceName.isEmpty()) {
        QString ifaceLine = QStringLiteral("Interface       : %1").arg(meta.interfaceName);
        if (!meta.driverName.isEmpty()) {
            ifaceLine += QStringLiteral("  (driver: %1)").arg(meta.driverName);
        }
        lines.append(ifaceLine);
    }
    if (meta.channel > 0) {
        QString chanLine = QStringLiteral("Channel         : %1").arg(meta.channel);
        if (meta.frequencyMHz > 0) {
            chanLine += QStringLiteral(" (%1 MHz)").arg(meta.frequencyMHz);
        }
        lines.append(chanLine);
    }
    if (!meta.widthDisplay.isEmpty()) {
        lines.append(QStringLiteral("Width           : %1").arg(meta.widthDisplay));
    }
    if (meta.configuredDurationSec > 0) {
        lines.append(QStringLiteral("Duration (s)    : %1").arg(meta.configuredDurationSec));
    }
    if (!meta.captureMode.isEmpty()) {
        lines.append(QStringLiteral("Capture Mode    : %1").arg(meta.captureMode));
    }

    auto appendDir = [&lines](const QString& title, const DirectionStats& st) {
        const QString rssi =
            st.avgRssi.has_value() ? QStringLiteral("%1 dBm").arg(*st.avgRssi, 0, 'f', 0)
                                   : QStringLiteral("N/A");
        const QString phy =
            st.avgPhy.has_value() ? QStringLiteral("%1 Mbps").arg(*st.avgPhy, 0, 'f', 0)
                                  : QStringLiteral("N/A");
        lines.append(QString());
        lines.append(title + QStringLiteral(":"));
        lines.append(QStringLiteral("  Peak 1-second : %1 Mbps  (at t=%2s; raw 802.11 air peak: %3 Mbps)")
                         .arg(st.peak1sMbps, 6, 'f', 2)
                         .arg(st.peak1sSec)
                         .arg(st.peakAirMbps, 0, 'f', 2));
        lines.append(QStringLiteral("  Best 3-second : %1 Mbps  (window %2s-%3s)")
                         .arg(st.best3sMbps, 6, 'f', 2)
                         .arg(st.best3sStartSec)
                         .arg(st.best3sEndSec));
        lines.append(QStringLiteral("  Best 5-second : %1 Mbps  (window %2s-%3s)")
                         .arg(st.best5sMbps, 6, 'f', 2)
                         .arg(st.best5sStartSec)
                         .arg(st.best5sEndSec));
        lines.append(QStringLiteral("  Active Average: %1 Mbps  (%2 active seconds >= %3 Mbps)")
                         .arg(st.activeAvgMbps, 6, 'f', 2)
                         .arg(st.activeSeconds)
                         .arg(st.activeThresholdMbps, 0, 'f', 2));
        lines.append(QStringLiteral("  Missed Frames : %1%  (%2 seq gaps, %3 unique, %4 retries deduped)")
                         .arg(st.missedPct, 5, 'f', 1)
                         .arg(st.missedFrames)
                         .arg(st.uniqueFrames)
                         .arg(st.dupFrames));
        lines.append(QStringLiteral("  Signal / PHY  : %1  |  avg PHY %2  |  Reliability: %3")
                         .arg(rssi, phy, reliabilityToString(st.reliability)));
    };

    appendDir(QStringLiteral("DOWNLOAD (Router -> Device)"), snap.dlStats);
    appendDir(QStringLiteral("UPLOAD (Device -> Router)"), snap.ulStats);

    if (!snap.warnings.empty()) {
        lines.append(QString());
        lines.append(QStringLiteral("WARNINGS:"));
        for (const QString& w : snap.warnings) {
            lines.append(QStringLiteral("  ! %1").arg(w));
        }
    }

    lines.append(QString());
    lines.append(QStringLiteral("--------------------------------------------------------------------------"));
    lines.append(QStringLiteral("  PER-SECOND TIMELINE"));
    lines.append(QStringLiteral("--------------------------------------------------------------------------"));
    lines.append(QStringLiteral(" Sec |    DL Est |    DL Air |    UL Est |    UL Air |  DL PHY |  UL PHY |  BSS%"));
    lines.append(QStringLiteral("--------------------------------------------------------------------------"));

    for (std::size_t idx = 0; idx < snap.times.size(); ++idx) {
        const int s = snap.times[idx];
        const auto bIt = snap.selectedBuckets.find(s);
        const std::optional<double> bss =
            idx < snap.bssLoadSeries.size() ? snap.bssLoadSeries[idx] : std::nullopt;
        const QString bssStr =
            bss.has_value() ? QStringLiteral("%1%").arg(*bss, 4, 'f', 0) : QStringLiteral("  N/A");

        if (bIt == snap.selectedBuckets.end()) {
            lines.append(QStringLiteral("%1 |    0.00 M |    0.00 M |    0.00 M |    0.00 M |       - |       - | %2")
                             .arg(s, 4)
                             .arg(bssStr));
        } else {
            const SecondBucket& b = bIt->second;
            const auto dlPhyOpt = b.avgDlPhy();
            const auto ulPhyOpt = b.avgUlPhy();
            const QString dlPhy = dlPhyOpt.has_value()
                                      ? QStringLiteral("%1 M").arg(*dlPhyOpt, 5, 'f', 0)
                                      : QStringLiteral("      -");
            const QString ulPhy = ulPhyOpt.has_value()
                                      ? QStringLiteral("%1 M").arg(*ulPhyOpt, 5, 'f', 0)
                                      : QStringLiteral("      -");
            lines.append(QStringLiteral("%1 | %2 M | %3 M | %4 M | %5 M | %6 | %7 | %8")
                             .arg(s, 4)
                             .arg(b.dlEstMbps(), 7, 'f', 2)
                             .arg(b.dlAirMbps(), 7, 'f', 2)
                             .arg(b.ulEstMbps(), 7, 'f', 2)
                             .arg(b.ulAirMbps(), 7, 'f', 2)
                             .arg(dlPhy, ulPhy, bssStr));
        }
    }

    return lines.join(u'\n') + u'\n';
}

QString ReportExporter::formatCsvReport(const SessionSnapshot& snap, const SessionMetadata& meta,
                                        bool anonymizeMacs) {
    QStringList lines;
    lines.append(csvRow({QStringLiteral("# %1 %2 (Experimental — Header-Only, No Decryption)")
                             .arg(appDisplayTitle(), appVersionString())}));
    lines.append(csvRow({QStringLiteral("# Note: Measures over-the-air Wi-Fi frames, NOT the internet link directly.")}));
    lines.append(csvRow({QStringLiteral("# Active Avg Definition: seconds >= max(0.5 Mbps, 10% of Peak 1s)")}));
    if (!meta.interfaceName.isEmpty()) {
        lines.append(csvRow({QStringLiteral("# Interface"), meta.interfaceName}));
    }
    if (meta.channel > 0) {
        lines.append(csvRow({QStringLiteral("# Channel"), QString::number(meta.channel)}));
    }
    if (!meta.widthDisplay.isEmpty()) {
        lines.append(csvRow({QStringLiteral("# Width"), meta.widthDisplay}));
    }
    lines.append(csvRow({QStringLiteral("# Resolved SSID"), snap.resolvedSsid}));
    lines.append(csvRow({QStringLiteral("# Resolved BSSID"),
                         maybeAnonMac(snap.resolvedBssid, anonymizeMacs)}));
    lines.append(csvRow({QStringLiteral("# Tracked Device"),
                         maybeAnonClientLabel(snap, anonymizeMacs)}));
    lines.append(csvRow({
        QStringLiteral("# Download Summary"),
        QStringLiteral("Peak 1s=%1 Mbps").arg(snap.dlStats.peak1sMbps, 0, 'f', 2),
        QStringLiteral("Best 3s=%1 Mbps").arg(snap.dlStats.best3sMbps, 0, 'f', 2),
        QStringLiteral("Best 5s=%1 Mbps").arg(snap.dlStats.best5sMbps, 0, 'f', 2),
        QStringLiteral("Active Avg=%1 Mbps").arg(snap.dlStats.activeAvgMbps, 0, 'f', 2),
        QStringLiteral("Missed=%1%").arg(snap.dlStats.missedPct, 0, 'f', 1),
        QStringLiteral("Reliability=%1").arg(reliabilityToString(snap.dlStats.reliability)),
    }));
    lines.append(csvRow({
        QStringLiteral("# Upload Summary"),
        QStringLiteral("Peak 1s=%1 Mbps").arg(snap.ulStats.peak1sMbps, 0, 'f', 2),
        QStringLiteral("Best 3s=%1 Mbps").arg(snap.ulStats.best3sMbps, 0, 'f', 2),
        QStringLiteral("Best 5s=%1 Mbps").arg(snap.ulStats.best5sMbps, 0, 'f', 2),
        QStringLiteral("Active Avg=%1 Mbps").arg(snap.ulStats.activeAvgMbps, 0, 'f', 2),
        QStringLiteral("Missed=%1%").arg(snap.ulStats.missedPct, 0, 'f', 1),
        QStringLiteral("Reliability=%1").arg(reliabilityToString(snap.ulStats.reliability)),
    }));
    lines.append(QString());
    lines.append(csvRow({
        QStringLiteral("second"),
        QStringLiteral("dl_est_mbps"),
        QStringLiteral("dl_air_mbps"),
        QStringLiteral("dl_frames"),
        QStringLiteral("dl_dups"),
        QStringLiteral("dl_phy_mbps"),
        QStringLiteral("dl_rssi_dbm"),
        QStringLiteral("ul_est_mbps"),
        QStringLiteral("ul_air_mbps"),
        QStringLiteral("ul_frames"),
        QStringLiteral("ul_dups"),
        QStringLiteral("ul_phy_mbps"),
        QStringLiteral("ul_rssi_dbm"),
        QStringLiteral("bss_load_pct"),
    }));

    for (std::size_t idx = 0; idx < snap.times.size(); ++idx) {
        const int s = snap.times[idx];
        const auto bIt = snap.selectedBuckets.find(s);
        const std::optional<double> bss =
            idx < snap.bssLoadSeries.size() ? snap.bssLoadSeries[idx] : std::nullopt;
        const QString bssStr =
            bss.has_value() ? QString::number(*bss, 'f', 1) : QString();

        if (bIt == snap.selectedBuckets.end()) {
            lines.append(csvRow({
                QString::number(s), QStringLiteral("0.000"), QStringLiteral("0.000"),
                QStringLiteral("0"), QStringLiteral("0"), QString(), QString(),
                QStringLiteral("0.000"), QStringLiteral("0.000"), QStringLiteral("0"),
                QStringLiteral("0"), QString(), QString(), bssStr,
            }));
        } else {
            const SecondBucket& b = bIt->second;
            const auto dlPhy = b.avgDlPhy();
            const auto dlRssi = b.avgDlRssi();
            const auto ulPhy = b.avgUlPhy();
            const auto ulRssi = b.avgUlRssi();
            lines.append(csvRow({
                QString::number(s),
                QString::number(b.dlEstMbps(), 'f', 3),
                QString::number(b.dlAirMbps(), 'f', 3),
                QString::number(b.dlFrames),
                QString::number(b.dlDups),
                dlPhy.has_value() ? QString::number(*dlPhy, 'f', 1) : QString(),
                dlRssi.has_value() ? QString::number(*dlRssi, 'f', 1) : QString(),
                QString::number(b.ulEstMbps(), 'f', 3),
                QString::number(b.ulAirMbps(), 'f', 3),
                QString::number(b.ulFrames),
                QString::number(b.ulDups),
                ulPhy.has_value() ? QString::number(*ulPhy, 'f', 1) : QString(),
                ulRssi.has_value() ? QString::number(*ulRssi, 'f', 1) : QString(),
                bssStr,
            }));
        }
    }

    return lines.join(u'\n') + u'\n';
}

QByteArray ReportExporter::serializeSessionJson(const SessionSnapshot& snap,
                                                const SessionMetadata& meta, bool anonymizeMacs) {
    QJsonObject root;
    root.insert(QStringLiteral("format"), QStringLiteral("airmeter-session"));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("appVersion"), appVersionString());
    root.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    root.insert(QStringLiteral("anonymized"), anonymizeMacs);

    QJsonObject metaObj;
    metaObj.insert(QStringLiteral("interfaceName"), meta.interfaceName);
    metaObj.insert(QStringLiteral("driverName"), meta.driverName);
    metaObj.insert(QStringLiteral("channel"), meta.channel);
    metaObj.insert(QStringLiteral("frequencyMHz"), meta.frequencyMHz);
    metaObj.insert(QStringLiteral("centerFreq1MHz"), meta.centerFreq1MHz);
    metaObj.insert(QStringLiteral("widthDisplay"), meta.widthDisplay);
    metaObj.insert(QStringLiteral("configuredDurationSec"), meta.configuredDurationSec);
    metaObj.insert(QStringLiteral("captureMode"), meta.captureMode);
    root.insert(QStringLiteral("metadata"), metaObj);

    QJsonObject snapObj;
    snapObj.insert(QStringLiteral("elapsedSec"), snap.elapsedSec);
    snapObj.insert(QStringLiteral("resolvedSsid"), snap.resolvedSsid);
    snapObj.insert(QStringLiteral("resolvedBssid"),
                   maybeAnonMac(snap.resolvedBssid, anonymizeMacs));
    snapObj.insert(QStringLiteral("activeClientLabel"),
                   maybeAnonClientLabel(snap, anonymizeMacs));
    snapObj.insert(QStringLiteral("activeClientMac"),
                   maybeAnonMac(snap.activeClientMac, anonymizeMacs));
    snapObj.insert(QStringLiteral("beacons"), static_cast<qint64>(snap.beacons));
    if (snap.latestBssLoadPct.has_value()) {
        snapObj.insert(QStringLiteral("latestBssLoadPct"), *snap.latestBssLoadPct);
    }
    if (snap.apBeaconRssi.has_value()) {
        snapObj.insert(QStringLiteral("apBeaconRssiDbm"), *snap.apBeaconRssi);
    }
    snapObj.insert(QStringLiteral("totalFramesParsed"),
                   static_cast<qint64>(snap.totalFramesParsed));
    snapObj.insert(QStringLiteral("badFcsDropped"), static_cast<qint64>(snap.badFcsDropped));
    snapObj.insert(QStringLiteral("eapolDropped"), static_cast<qint64>(snap.eapolDropped));
    snapObj.insert(QStringLiteral("dlStats"), directionStatsToJson(snap.dlStats));
    snapObj.insert(QStringLiteral("ulStats"), directionStatsToJson(snap.ulStats));

    QJsonArray warnArr;
    for (const QString& w : snap.warnings) {
        warnArr.append(w);
    }
    snapObj.insert(QStringLiteral("warnings"), warnArr);

    QJsonArray clientArr;
    for (const ClientSummary& c : snap.clients) {
        QJsonObject co;
        co.insert(QStringLiteral("mac"), maybeAnonMac(c.mac, anonymizeMacs));
        co.insert(QStringLiteral("vendor"), c.vendor);
        co.insert(QStringLiteral("isRandomizedMac"), c.isRandomizedMac);
        co.insert(QStringLiteral("dlBytes"), static_cast<qint64>(c.dlBytes));
        co.insert(QStringLiteral("ulBytes"), static_cast<qint64>(c.ulBytes));
        co.insert(QStringLiteral("dlFrames"), static_cast<qint64>(c.dlFrames));
        co.insert(QStringLiteral("ulFrames"), static_cast<qint64>(c.ulFrames));
        if (c.avgDlRssi.has_value()) {
            co.insert(QStringLiteral("avgDlRssiDbm"), *c.avgDlRssi);
        }
        if (c.avgUlRssi.has_value()) {
            co.insert(QStringLiteral("avgUlRssiDbm"), *c.avgUlRssi);
        }
        co.insert(QStringLiteral("dlMissedPct"), c.dlMissedPct);
        co.insert(QStringLiteral("ulMissedPct"), c.ulMissedPct);
        clientArr.append(co);
    }
    snapObj.insert(QStringLiteral("clients"), clientArr);

    QJsonArray timelineArr;
    for (std::size_t idx = 0; idx < snap.times.size(); ++idx) {
        const int s = snap.times[idx];
        QJsonObject row;
        row.insert(QStringLiteral("sec"), s);
        row.insert(QStringLiteral("dlEstMbps"), snap.dlSeries[idx]);
        row.insert(QStringLiteral("ulEstMbps"), snap.ulSeries[idx]);
        row.insert(QStringLiteral("dlAirMbps"), snap.dlAirSeries[idx]);
        row.insert(QStringLiteral("ulAirMbps"), snap.ulAirSeries[idx]);
        if (idx < snap.bssLoadSeries.size() && snap.bssLoadSeries[idx].has_value()) {
            row.insert(QStringLiteral("bssLoadPct"), *snap.bssLoadSeries[idx]);
        }
        const auto bIt = snap.selectedBuckets.find(s);
        if (bIt != snap.selectedBuckets.end()) {
            const SecondBucket& b = bIt->second;
            row.insert(QStringLiteral("dlEstBytes"), static_cast<qint64>(b.dlEstBytes));
            row.insert(QStringLiteral("dlAirBytes"), static_cast<qint64>(b.dlAirBytes));
            row.insert(QStringLiteral("dlFrames"), static_cast<qint64>(b.dlFrames));
            row.insert(QStringLiteral("dlDups"), static_cast<qint64>(b.dlDups));
            row.insert(QStringLiteral("ulEstBytes"), static_cast<qint64>(b.ulEstBytes));
            row.insert(QStringLiteral("ulAirBytes"), static_cast<qint64>(b.ulAirBytes));
            row.insert(QStringLiteral("ulFrames"), static_cast<qint64>(b.ulFrames));
            row.insert(QStringLiteral("ulDups"), static_cast<qint64>(b.ulDups));
            if (const auto phy = b.avgDlPhy(); phy.has_value()) {
                row.insert(QStringLiteral("dlPhyMbps"), *phy);
            }
            if (const auto rssi = b.avgDlRssi(); rssi.has_value()) {
                row.insert(QStringLiteral("dlRssiDbm"), *rssi);
            }
            if (const auto phy = b.avgUlPhy(); phy.has_value()) {
                row.insert(QStringLiteral("ulPhyMbps"), *phy);
            }
            if (const auto rssi = b.avgUlRssi(); rssi.has_value()) {
                row.insert(QStringLiteral("ulRssiDbm"), *rssi);
            }
        }
        timelineArr.append(row);
    }
    snapObj.insert(QStringLiteral("timeline"), timelineArr);

    root.insert(QStringLiteral("snapshot"), snapObj);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool ReportExporter::writeTextReport(const QString& path, const SessionSnapshot& snap,
                                     const SessionMetadata& meta, bool anonymizeMacs,
                                     QString* errorOut) {
    return atomicWriteUtf8(path, formatTextReport(snap, meta, anonymizeMacs).toUtf8(), errorOut);
}

bool ReportExporter::writeCsvReport(const QString& path, const SessionSnapshot& snap,
                                    const SessionMetadata& meta, bool anonymizeMacs,
                                    QString* errorOut) {
    return atomicWriteUtf8(path, formatCsvReport(snap, meta, anonymizeMacs).toUtf8(), errorOut);
}

bool ReportExporter::writeSessionJson(const QString& path, const SessionSnapshot& snap,
                                      const SessionMetadata& meta, bool anonymizeMacs,
                                      QString* errorOut) {
    return atomicWriteUtf8(path, serializeSessionJson(snap, meta, anonymizeMacs), errorOut);
}

bool ReportExporter::loadSessionJson(const QString& path, LoadedSession& out, QString* errorOut) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut != nullptr) {
            *errorOut =
                QStringLiteral("Failed to open %1: %2").arg(path, file.errorString());
        }
        return false;
    }
    return parseSessionJsonBytes(file.readAll(), out, errorOut);
}

bool ReportExporter::parseSessionJsonBytes(const QByteArray& bytes, LoadedSession& out,
                                           QString* errorOut) {
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Invalid JSON session file: %1").arg(parseErr.errorString());
        }
        return false;
    }

    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("format")).toString() != u"airmeter-session") {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Unrecognized session format (expected 'airmeter-session').");
        }
        return false;
    }

    LoadedSession loaded;
    const QJsonObject metaObj = root.value(QStringLiteral("metadata")).toObject();
    loaded.metadata.interfaceName = metaObj.value(QStringLiteral("interfaceName")).toString();
    loaded.metadata.driverName = metaObj.value(QStringLiteral("driverName")).toString();
    loaded.metadata.channel = metaObj.value(QStringLiteral("channel")).toInt();
    loaded.metadata.frequencyMHz = metaObj.value(QStringLiteral("frequencyMHz")).toInt();
    loaded.metadata.centerFreq1MHz = metaObj.value(QStringLiteral("centerFreq1MHz")).toInt();
    loaded.metadata.widthDisplay = metaObj.value(QStringLiteral("widthDisplay")).toString();
    loaded.metadata.configuredDurationSec =
        metaObj.value(QStringLiteral("configuredDurationSec")).toInt();
    loaded.metadata.captureMode = metaObj.value(QStringLiteral("captureMode")).toString();

    const QJsonObject snapObj = root.value(QStringLiteral("snapshot")).toObject();
    SessionSnapshot& snap = loaded.snapshot;
    snap.elapsedSec = snapObj.value(QStringLiteral("elapsedSec")).toInt();
    snap.resolvedSsid = snapObj.value(QStringLiteral("resolvedSsid")).toString();
    snap.resolvedBssid = snapObj.value(QStringLiteral("resolvedBssid")).toString();
    snap.activeClientLabel = snapObj.value(QStringLiteral("activeClientLabel")).toString();
    snap.activeClientMac = snapObj.value(QStringLiteral("activeClientMac")).toString();
    snap.beacons = static_cast<std::uint64_t>(
        std::max<qint64>(0, snapObj.value(QStringLiteral("beacons")).toInteger()));
    if (snapObj.contains(QStringLiteral("latestBssLoadPct"))) {
        snap.latestBssLoadPct = snapObj.value(QStringLiteral("latestBssLoadPct")).toDouble();
    }
    if (snapObj.contains(QStringLiteral("apBeaconRssiDbm"))) {
        snap.apBeaconRssi = snapObj.value(QStringLiteral("apBeaconRssiDbm")).toDouble();
    }
    snap.totalFramesParsed = static_cast<std::uint64_t>(
        std::max<qint64>(0, snapObj.value(QStringLiteral("totalFramesParsed")).toInteger()));
    snap.badFcsDropped = static_cast<std::uint64_t>(
        std::max<qint64>(0, snapObj.value(QStringLiteral("badFcsDropped")).toInteger()));
    snap.eapolDropped = static_cast<std::uint64_t>(
        std::max<qint64>(0, snapObj.value(QStringLiteral("eapolDropped")).toInteger()));
    snap.dlStats = directionStatsFromJson(snapObj.value(QStringLiteral("dlStats")).toObject());
    snap.ulStats = directionStatsFromJson(snapObj.value(QStringLiteral("ulStats")).toObject());

    for (const QJsonValue& wv : snapObj.value(QStringLiteral("warnings")).toArray()) {
        const QString w = wv.toString();
        if (!w.isEmpty()) {
            snap.warnings.push_back(w);
        }
    }

    for (const QJsonValue& cv : snapObj.value(QStringLiteral("clients")).toArray()) {
        const QJsonObject co = cv.toObject();
        ClientSummary c;
        c.mac = co.value(QStringLiteral("mac")).toString();
        c.vendor = co.value(QStringLiteral("vendor")).toString();
        c.isRandomizedMac = co.value(QStringLiteral("isRandomizedMac")).toBool();
        c.dlBytes = static_cast<std::uint64_t>(
            std::max<qint64>(0, co.value(QStringLiteral("dlBytes")).toInteger()));
        c.ulBytes = static_cast<std::uint64_t>(
            std::max<qint64>(0, co.value(QStringLiteral("ulBytes")).toInteger()));
        c.dlFrames = static_cast<std::uint64_t>(
            std::max<qint64>(0, co.value(QStringLiteral("dlFrames")).toInteger()));
        c.ulFrames = static_cast<std::uint64_t>(
            std::max<qint64>(0, co.value(QStringLiteral("ulFrames")).toInteger()));
        if (co.contains(QStringLiteral("avgDlRssiDbm"))) {
            c.avgDlRssi = co.value(QStringLiteral("avgDlRssiDbm")).toDouble();
        }
        if (co.contains(QStringLiteral("avgUlRssiDbm"))) {
            c.avgUlRssi = co.value(QStringLiteral("avgUlRssiDbm")).toDouble();
        }
        c.dlMissedPct = co.value(QStringLiteral("dlMissedPct")).toDouble();
        c.ulMissedPct = co.value(QStringLiteral("ulMissedPct")).toDouble();
        snap.clients.push_back(std::move(c));
    }

    for (const QJsonValue& tv : snapObj.value(QStringLiteral("timeline")).toArray()) {
        const QJsonObject row = tv.toObject();
        const int s = row.value(QStringLiteral("sec")).toInt();
        const double dlEst = row.value(QStringLiteral("dlEstMbps")).toDouble();
        const double ulEst = row.value(QStringLiteral("ulEstMbps")).toDouble();
        const double dlAir = row.value(QStringLiteral("dlAirMbps")).toDouble();
        const double ulAir = row.value(QStringLiteral("ulAirMbps")).toDouble();
        snap.times.push_back(s);
        snap.dlSeries.push_back(dlEst);
        snap.ulSeries.push_back(ulEst);
        snap.dlAirSeries.push_back(dlAir);
        snap.ulAirSeries.push_back(ulAir);
        if (row.contains(QStringLiteral("bssLoadPct"))) {
            snap.bssLoadSeries.emplace_back(row.value(QStringLiteral("bssLoadPct")).toDouble());
        } else {
            snap.bssLoadSeries.emplace_back(std::nullopt);
        }

        SecondBucket b;
        b.sec = s;
        b.dlEstBytes = static_cast<std::uint64_t>(std::max<qint64>(
            0, row.value(QStringLiteral("dlEstBytes"))
                   .toInteger(static_cast<qint64>(dlEst * 1e6 / 8.0))));
        b.dlAirBytes = static_cast<std::uint64_t>(std::max<qint64>(
            0, row.value(QStringLiteral("dlAirBytes"))
                   .toInteger(static_cast<qint64>(dlAir * 1e6 / 8.0))));
        b.dlFrames = static_cast<std::uint64_t>(
            std::max<qint64>(0, row.value(QStringLiteral("dlFrames")).toInteger()));
        b.dlDups = static_cast<std::uint64_t>(
            std::max<qint64>(0, row.value(QStringLiteral("dlDups")).toInteger()));
        b.ulEstBytes = static_cast<std::uint64_t>(std::max<qint64>(
            0, row.value(QStringLiteral("ulEstBytes"))
                   .toInteger(static_cast<qint64>(ulEst * 1e6 / 8.0))));
        b.ulAirBytes = static_cast<std::uint64_t>(std::max<qint64>(
            0, row.value(QStringLiteral("ulAirBytes"))
                   .toInteger(static_cast<qint64>(ulAir * 1e6 / 8.0))));
        b.ulFrames = static_cast<std::uint64_t>(
            std::max<qint64>(0, row.value(QStringLiteral("ulFrames")).toInteger()));
        b.ulDups = static_cast<std::uint64_t>(
            std::max<qint64>(0, row.value(QStringLiteral("ulDups")).toInteger()));
        if (row.contains(QStringLiteral("dlPhyMbps"))) {
            b.dlPhySum = row.value(QStringLiteral("dlPhyMbps")).toDouble();
            b.dlPhyCount = 1U;
        }
        if (row.contains(QStringLiteral("dlRssiDbm"))) {
            b.dlRssiSum = row.value(QStringLiteral("dlRssiDbm")).toDouble();
            b.dlRssiCount = 1U;
        }
        if (row.contains(QStringLiteral("ulPhyMbps"))) {
            b.ulPhySum = row.value(QStringLiteral("ulPhyMbps")).toDouble();
            b.ulPhyCount = 1U;
        }
        if (row.contains(QStringLiteral("ulRssiDbm"))) {
            b.ulRssiSum = row.value(QStringLiteral("ulRssiDbm")).toDouble();
            b.ulRssiCount = 1U;
        }
        snap.selectedBuckets.emplace(s, b);
    }

    out = std::move(loaded);
    return true;
}

} // namespace airmeter
