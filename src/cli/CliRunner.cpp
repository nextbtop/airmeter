// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli/CliRunner.hpp"

#include "backend/AdapterDiagnostics.hpp"
#include "backend/CaptureController.hpp"
#include "backend/DbusScanTrigger.hpp"
#include "backend/Nl80211Reader.hpp"
#include "backend/ReplayController.hpp"
#include "core/AppInfo.hpp"
#include "core/export/ReportExporter.hpp"
#include "core/models/ChannelMath.hpp"
#include "core/oui/OuiDatabase.hpp"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

namespace airmeter {

namespace {

int g_sigPipe[2] = {-1, -1};

void unixSignalHandler(int /*sig*/) noexcept {
    if (g_sigPipe[0] >= 0) {
        const char b = 1;
        const ssize_t ignored = ::write(g_sigPipe[0], &b, 1);
        (void)ignored;
    }
}

void printSummary(QTextStream& out, const SessionSnapshot& snap) {
    out << "\n================ SESSION SUMMARY ================\n";
    out << "Router : "
        << (snap.resolvedSsid.isEmpty() ? QStringLiteral("<unknown>") : snap.resolvedSsid)
        << " (" << (snap.resolvedBssid.isEmpty() ? QStringLiteral("unresolved") : snap.resolvedBssid)
        << ") | Beacons: " << snap.beacons << "\n";
    out << "Device : " << snap.activeClientLabel << "\n";
    out << QStringLiteral("Download: Peak 1s = %1 Mbps (@%2s) | Best 3s = %3 Mbps | Best 5s = %4 "
                          "Mbps | Active Avg = %5 Mbps (%6s >= %7 Mbps) | Missed = %8% [%9]\n")
               .arg(snap.dlStats.peak1sMbps, 0, 'f', 2)
               .arg(snap.dlStats.peak1sSec)
               .arg(snap.dlStats.best3sMbps, 0, 'f', 2)
               .arg(snap.dlStats.best5sMbps, 0, 'f', 2)
               .arg(snap.dlStats.activeAvgMbps, 0, 'f', 2)
               .arg(snap.dlStats.activeSeconds)
               .arg(snap.dlStats.activeThresholdMbps, 0, 'f', 2)
               .arg(snap.dlStats.missedPct, 0, 'f', 1)
               .arg(reliabilityToString(snap.dlStats.reliability));
    out << QStringLiteral("Upload  : Peak 1s = %1 Mbps (@%2s) | Best 3s = %3 Mbps | Best 5s = %4 "
                          "Mbps | Active Avg = %5 Mbps (%6s >= %7 Mbps) | Missed = %8% [%9]\n")
               .arg(snap.ulStats.peak1sMbps, 0, 'f', 2)
               .arg(snap.ulStats.peak1sSec)
               .arg(snap.ulStats.best3sMbps, 0, 'f', 2)
               .arg(snap.ulStats.best5sMbps, 0, 'f', 2)
               .arg(snap.ulStats.activeAvgMbps, 0, 'f', 2)
               .arg(snap.ulStats.activeSeconds)
               .arg(snap.ulStats.activeThresholdMbps, 0, 'f', 2)
               .arg(snap.ulStats.missedPct, 0, 'f', 1)
               .arg(reliabilityToString(snap.ulStats.reliability));
    out << "Active avg rule: seconds >= max(0.5 Mbps, 10% of Peak 1s).\n";
    for (const QString& w : snap.warnings) {
        out << "WARNING: " << w << "\n";
    }
    out.flush();
}

bool exportReportByExtension(const QString& path, const SessionSnapshot& snap,
                             const SessionMetadata& meta, bool anonymize, QString* errorOut) {
    if (path.endsWith(u".csv", Qt::CaseInsensitive)) {
        return ReportExporter::writeCsvReport(path, snap, meta, anonymize, errorOut);
    }
    if (path.endsWith(u".json", Qt::CaseInsensitive)) {
        return ReportExporter::writeSessionJson(path, snap, meta, anonymize, errorOut);
    }
    return ReportExporter::writeTextReport(path, snap, meta, anonymize, errorOut);
}

int cmdListInterfaces(QTextStream& out, QTextStream& err) {
    Nl80211Reader reader(&OuiDatabase::instance());
    QString initErr;
    if (!reader.initialize(&initErr)) {
        err << "Error: " << initErr << "\n";
        return 1;
    }

    const RfkillState rf = checkWifiRfkillState();
    const QString rfWarn = rfkillWarningMessage(rf);
    if (!rfWarn.isEmpty()) {
        out << "Notice: " << rfWarn << "\n";
    }

    const auto ifaces = reader.listInterfaces(&initErr);
    if (ifaces.empty()) {
        out << "No nl80211 wireless interfaces found.\n";
        return 0;
    }

    for (const InterfaceInfo& iface : ifaces) {
        QStringList bands;
        if (iface.supports24GHz) {
            bands.append(QStringLiteral("2.4 GHz"));
        }
        if (iface.supports5GHz) {
            bands.append(QStringLiteral("5 GHz"));
        }
        if (iface.supports6GHz) {
            bands.append(QStringLiteral("6 GHz"));
        }
        out << iface.name << " | Model: "
            << (iface.hardwareModel.isEmpty() ? QStringLiteral("Unknown") : iface.hardwareModel)
            << " | Driver: "
            << (iface.driver.isEmpty() ? QStringLiteral("unknown") : iface.driver)
            << " | Monitor: " << (iface.supportsMonitorMode ? "Supported" : "Not Supported")
            << " | Bands: " << (bands.isEmpty() ? QStringLiteral("?") : bands.join(u"/"))
            << " | MAC: " << iface.macAddress << "\n";
    }
    return 0;
}

int cmdScanOnce(const QString& requestedIface, QTextStream& out, QTextStream& err) {
    Nl80211Reader reader(&OuiDatabase::instance());
    QString nlErr;
    if (!reader.initialize(&nlErr)) {
        err << "Error: " << nlErr << "\n";
        return 1;
    }
    const auto ifaces = reader.listInterfaces(&nlErr);
    if (ifaces.empty()) {
        err << "Error: no wireless interfaces found.\n";
        return 1;
    }

    const InterfaceInfo* selected = &ifaces.front();
    if (!requestedIface.isEmpty()) {
        selected = nullptr;
        for (const InterfaceInfo& info : ifaces) {
            if (info.name == requestedIface) {
                selected = &info;
                break;
            }
        }
        if (selected == nullptr) {
            err << "Error: wireless interface '" << requestedIface << "' not found.\n";
            return 1;
        }
    }

    auto snap =
        reader.readScanCache(selected->ifIndex, selected->name, QStringLiteral("nl80211"), &nlErr);
    if (snap.has_value() && snap->accessPoints.empty()) {
        DbusScanTrigger trigger;
        if (trigger.detectDaemon() != DbusScanTrigger::DbusDaemon::None) {
            QEventLoop waitLoop;
            QTimer timeout;
            timeout.setSingleShot(true);
            QObject::connect(&timeout, &QTimer::timeout, &waitLoop, &QEventLoop::quit);
            QObject::connect(&reader, &Nl80211Reader::scanResultsAvailable, &waitLoop,
                             [&](std::uint32_t idx) {
                                 if (idx == selected->ifIndex) {
                                     waitLoop.quit();
                                 }
                             });
            QObject::connect(&trigger, &DbusScanTrigger::triggerError, &waitLoop,
                             &QEventLoop::quit);
            trigger.requestScan(selected->name);
            timeout.start(4500);
            waitLoop.exec();
            snap = reader.readScanCache(selected->ifIndex, selected->name,
                                        QStringLiteral("nl80211"), &nlErr);
        }
    }
    if (!snap.has_value()) {
        err << "Error reading scan cache: " << nlErr << "\n";
        return 1;
    }

    out << "Interface: " << selected->name << " ("
        << (selected->hardwareModel.isEmpty() ? selected->driver : selected->hardwareModel)
        << ", driver=" << selected->driver
        << ", monitor=" << (selected->supportsMonitorMode ? "yes" : "no") << ")\n";
    out << "Cached Access Points: " << snap->accessPoints.size() << "\n";

    for (const AccessPoint& ap : snap->accessPoints) {
        const auto compat = evaluateCaptureCompatibility(*selected, ap);
        out << QStringLiteral("  %1  (%2) | Ch %3 (%4) | %5 | %6 dBm | %7")
                   .arg(ap.displaySsid(), -24)
                   .arg(ap.bssid)
                   .arg(ap.channel, 3)
                   .arg(monitorWidthDisplay(ap.monitorWidthCode()), -10)
                   .arg(wifiStandardToString(ap.standard), -8)
                   .arg(ap.signalDbm, 4, 'f', 0)
                   .arg(compat.shortBadge);
        if (!ap.routerModel.isEmpty()) {
            out << " | Model: " << ap.routerModel;
        }
        if (ap.bssLoad.present) {
            out << QStringLiteral(" | BSS Load: %1% (%2 sta)")
                       .arg(ap.bssLoad.channelUtilizationPercent(), 0, 'f', 0)
                       .arg(ap.bssLoad.stationCount);
        }
        out << "\n";
    }
    return 0;
}

int cmdReplay(const CliOptions& opts, QTextStream& out, QTextStream& err) {
    PcapLoadOptions pcapOpts;
    pcapOpts.targetBssid = opts.bssid;
    pcapOpts.targetSsid = opts.ssid;
    pcapOpts.clientMode = opts.clientMode;
    pcapOpts.activeMinMbps = opts.activeMinMbps;

    LoadedSession loaded;
    QString loadErr;
    if (!ReplayController::loadReplayFile(opts.replayPath, pcapOpts, loaded,
                                          &OuiDatabase::instance(), &loadErr)) {
        err << "Error: " << loadErr << "\n";
        return 1;
    }

    out << appDisplayTitle() << " " << appVersionString() << " — Offline Replay: " << opts.replayPath
        << "\n";
    printSummary(out, loaded.snapshot);

    if (!opts.outPath.isEmpty()) {
        QString writeErr;
        if (!exportReportByExtension(opts.outPath, loaded.snapshot, loaded.metadata, opts.anonymize,
                                     &writeErr)) {
            err << "Error saving report: " << writeErr << "\n";
            return 1;
        }
        out << "Report saved to: " << opts.outPath << "\n";
    }
    return 0;
}

int cmdLiveCapture(const CliOptions& opts, QTextStream& out, QTextStream& err) {
    QString iface = opts.iface.trimmed();
    QString driver;
    Nl80211Reader reader(&OuiDatabase::instance());
    if (reader.initialize()) {
        const auto ifaces = reader.listInterfaces();
        if (iface.isEmpty() && !ifaces.empty()) {
            iface = ifaces.front().name;
        }
        for (const InterfaceInfo& info : ifaces) {
            if (info.name == iface) {
                driver = info.driver;
                if (!info.supportsMonitorMode) {
                    err << "Warning: adapter '" << iface
                        << "' does not advertise NL80211_IFTYPE_MONITOR.\n";
                }
                break;
            }
        }
    }
    if (iface.isEmpty()) {
        err << "Error: no wireless interface found (specify --iface).\n";
        return 2;
    }

    QString normBssid;
    if (!opts.bssid.trimmed().isEmpty()) {
        normBssid = OuiDatabase::normalizeMac(opts.bssid);
        if (normBssid.isEmpty()) {
            err << "Error: invalid BSSID MAC address '" << opts.bssid << "'.\n";
            return 2;
        }
    }
    if (normBssid.isEmpty() && opts.ssid.trimmed().isEmpty()) {
        err << "Error: specify at least --ssid or --bssid.\n";
        return 2;
    }

    WifiBand bandHint = WifiBand::Unknown;
    if (!opts.band.isEmpty()) {
        bandHint = bandFromString(opts.band);
        if (opts.band == u"2.4") {
            bandHint = WifiBand::Band24GHz;
        } else if (opts.band == u"5") {
            bandHint = WifiBand::Band5GHz;
        } else if (opts.band == u"6") {
            bandHint = WifiBand::Band6GHz;
        }
    }

    const MonitorChannelConfig chCfg = computeMonitorConfig(opts.channel, opts.width, bandHint);
    if (!chCfg.valid) {
        err << "Error: " << chCfg.errorMessage << "\n";
        return 2;
    }

    CaptureRequest req;
    req.interfaceName = iface;
    req.driverName = driver;
    req.targetSsid = opts.ssid.trimmed();
    req.targetBssid = normBssid;
    req.channelConfig = chCfg;
    req.durationSec = std::max(0, opts.durationSec);
    req.clientMode = opts.clientMode;
    req.activeMinMbps = opts.activeMinMbps;

    CaptureController controller(&OuiDatabase::instance());
    QEventLoop loop;
    QString finalError;
    int lastPrintedSec = -1;

    QObject::connect(&controller, &CaptureController::statusChanged, [&](const QString& msg) {
        out << "[status] " << msg << "\n";
        out.flush();
    });
    QObject::connect(&controller, &CaptureController::snapshotUpdated,
                     [&](const SessionSnapshot& snap) {
                         if (snap.times.empty()) {
                             return;
                         }
                         const int sec = snap.times.back();
                         if (sec == lastPrintedSec) {
                             return;
                         }
                         lastPrintedSec = sec;
                         const double dl = snap.dlSeries.back();
                         const double ul = snap.ulSeries.back();
                         QString bssPart;
                         if (snap.latestBssLoadPct.has_value()) {
                             bssPart =
                                 QStringLiteral(" | BSS %1%").arg(*snap.latestBssLoadPct, 0, 'f', 0);
                         }
                         out << QStringLiteral(
                                    "t=%1s | DL %2 Mbps (miss %3%) | UL %4 Mbps (miss %5%) | %6%7\n")
                                    .arg(sec, 3)
                                    .arg(dl, 6, 'f', 2)
                                    .arg(snap.dlStats.missedPct, 4, 'f', 1)
                                    .arg(ul, 6, 'f', 2)
                                    .arg(snap.ulStats.missedPct, 4, 'f', 1)
                                    .arg(snap.activeClientLabel, bssPart);
                         out.flush();
                     });
    QObject::connect(&controller, &CaptureController::captureFinished, [&](const QString& errMsg) {
        finalError = errMsg;
        loop.quit();
    });

    // Wire SIGINT / SIGTERM cleanly into Qt event loop so Ctrl+C stops capture & restores Wi-Fi.
    QSocketNotifier* sigNotifier = nullptr;
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, g_sigPipe) == 0) {
        struct sigaction sa{};
        sa.sa_handler = unixSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGTERM, &sa, nullptr);

        sigNotifier = new QSocketNotifier(g_sigPipe[1], QSocketNotifier::Read, &controller);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, [&]() {
            char tmp = 0;
            const ssize_t ignored = ::read(g_sigPipe[1], &tmp, 1);
            (void)ignored;
            out << "\n[status] Interrupt received — stopping capture and restoring managed mode...\n";
            out.flush();
            controller.stopCapture();
        });
    }

    out << appDisplayTitle() << " " << appVersionString()
        << " (CLI — header-only passive Wi-Fi meter, no decryption)\n";
    out << "Note: Measures over-the-air Wi-Fi traffic, NOT the internet link directly.\n";
    out.flush();

    QString startErr;
    if (!controller.startCapture(req, &startErr)) {
        err << "Error: " << startErr << "\n";
        if (g_sigPipe[0] >= 0) {
            ::close(g_sigPipe[0]);
            ::close(g_sigPipe[1]);
            g_sigPipe[0] = g_sigPipe[1] = -1;
        }
        return 1;
    }

    loop.exec();

    if (g_sigPipe[0] >= 0) {
        ::close(g_sigPipe[0]);
        ::close(g_sigPipe[1]);
        g_sigPipe[0] = g_sigPipe[1] = -1;
    }

    const SessionSnapshot finalSnap = controller.currentSnapshot();
    printSummary(out, finalSnap);

    if (!opts.outPath.isEmpty()) {
        QString writeErr;
        if (!exportReportByExtension(opts.outPath, finalSnap, controller.currentMetadata(),
                                     opts.anonymize, &writeErr)) {
            err << "Error saving report: " << writeErr << "\n";
            return 1;
        }
        out << "Report saved to: " << opts.outPath << "\n";
    }
    return finalError.isEmpty() ? 0 : 1;
}

} // namespace

bool isHeadlessInvocation(const QStringList& args) {
    for (int i = 1; i < args.size(); ++i) {
        const QString& a = args[i];
        if (a == u"--cli" || a == u"--list-interfaces" || a == u"--scan-once" ||
            a == u"--restore" || a == u"--version" || a == u"-v" || a == u"--help" || a == u"-h") {
            return true;
        }
        // --replay in combination with --out or --cli runs headless; standalone --replay opens GUI.
        if (a == u"--out" || a.startsWith(u"--out=")) {
            return true;
        }
    }
    return false;
}

int runHeadlessCli(const QStringList& args) {
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("AirMeter — Passive 802.11 header-only Wi-Fi throughput meter for Linux."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption optListIfaces(
        QStringLiteral("list-interfaces"),
        QStringLiteral("List detected Wi-Fi adapters, hardware models, drivers, and monitor-mode "
                       "support."));
    const QCommandLineOption optScanOnce(
        QStringLiteral("scan-once"),
        QStringLiteral("Dump cached nl80211 router scan results (unprivileged)."));
    const QCommandLineOption optCli(
        QStringLiteral("cli"), QStringLiteral("Run headless live passive monitor capture."));
    const QCommandLineOption optRestore(
        QStringLiteral("restore"),
        QStringLiteral("Emergency restore: remove airmon0 and return interface to managed mode."));
    const QCommandLineOption optReplay(
        QStringLiteral("replay"),
        QStringLiteral("Analyze an offline Radiotap .pcap or AirMeter .json session file."),
        QStringLiteral("file"));
    const QCommandLineOption optIface(QStringLiteral("iface"),
                                      QStringLiteral("Wireless interface name (e.g. wlan0, wlp2s0)."),
                                      QStringLiteral("name"));
    const QCommandLineOption optSsid(QStringLiteral("ssid"),
                                     QStringLiteral("Target router SSID (auto-resolves BSSID)."),
                                     QStringLiteral("ssid"));
    const QCommandLineOption optBssid(QStringLiteral("bssid"),
                                      QStringLiteral("Target router BSSID MAC address (optional)."),
                                      QStringLiteral("mac"));
    const QCommandLineOption optChannel(QStringLiteral("channel"),
                                        QStringLiteral("Wi-Fi channel number (default: 11)."),
                                        QStringLiteral("num"), QStringLiteral("11"));
    const QCommandLineOption optWidth(
        QStringLiteral("width"),
        QStringLiteral("Channel width: HT20, HT40, HT40+, HT40-, 80, 160, 320 (default: HT20)."),
        QStringLiteral("code"), QStringLiteral("HT20"));
    const QCommandLineOption optBand(QStringLiteral("band"),
                                     QStringLiteral("Optional band hint: 2.4, 5, or 6."),
                                     QStringLiteral("ghz"));
    const QCommandLineOption optDuration(
        QStringLiteral("duration"),
        QStringLiteral("Capture duration in seconds, 0 = manual Ctrl+C stop (default: 60)."),
        QStringLiteral("sec"), QStringLiteral("60"));
    const QCommandLineOption optClientMode(
        QStringLiteral("client-mode"),
        QStringLiteral("Client tracking: auto (busiest), all, or specific MAC (default: auto)."),
        QStringLiteral("mode"), QStringLiteral("auto"));
    const QCommandLineOption optActiveMin(
        QStringLiteral("active-min"),
        QStringLiteral("Minimum active threshold in Mbps (default: 0.5)."), QStringLiteral("mbps"),
        QStringLiteral("0.5"));
    const QCommandLineOption optOut(
        QStringLiteral("out"),
        QStringLiteral("Save report path (.txt, .csv, or .json)."), QStringLiteral("file"));
    const QCommandLineOption optAnonymize(
        QStringLiteral("anonymize"),
        QStringLiteral("Anonymize BSSID/client MAC host bytes while preserving OUI in exported "
                       "reports."));

    parser.addOptions({optListIfaces, optScanOnce, optCli, optRestore, optReplay, optIface, optSsid,
                       optBssid, optChannel, optWidth, optBand, optDuration, optClientMode,
                       optActiveMin, optOut, optAnonymize});

    parser.process(args);

    QTextStream out(stdout);
    QTextStream err(stderr);

    if (parser.isSet(optListIfaces)) {
        return cmdListInterfaces(out, err);
    }
    if (parser.isSet(optScanOnce)) {
        QString iface = parser.value(optIface);
        if (iface.isEmpty() && !parser.positionalArguments().isEmpty()) {
            iface = parser.positionalArguments().first();
        }
        return cmdScanOnce(iface, out, err);
    }
    if (parser.isSet(optRestore)) {
        QString iface = parser.value(optIface);
        if (iface.isEmpty() && !parser.positionalArguments().isEmpty()) {
            iface = parser.positionalArguments().first();
        }
        if (iface.isEmpty()) {
            err << "Error: specify --iface <name> for --restore.\n";
            return 2;
        }
        QString msg;
        const bool ok = CaptureController::forceRestoreWifi(iface, &msg);
        (ok ? out : err) << msg << "\n";
        return ok ? 0 : 1;
    }

    CliOptions opts;
    opts.replayPath = parser.value(optReplay);
    opts.iface = parser.value(optIface);
    opts.ssid = parser.value(optSsid);
    opts.bssid = parser.value(optBssid);
    opts.channel = parser.value(optChannel).toInt();
    opts.width = parser.value(optWidth);
    opts.band = parser.value(optBand);
    opts.durationSec = parser.value(optDuration).toInt();
    opts.clientMode = parser.value(optClientMode);
    opts.activeMinMbps = parser.value(optActiveMin).toDouble();
    opts.outPath = parser.value(optOut);
    opts.anonymize = parser.isSet(optAnonymize);

    if (!opts.replayPath.isEmpty()) {
        return cmdReplay(opts, out, err);
    }
    if (parser.isSet(optCli)) {
        return cmdLiveCapture(opts, out, err);
    }

    parser.showHelp(0);
    return 0;
}

} // namespace airmeter
