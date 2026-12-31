// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/analyzer/ThroughputAnalyzer.hpp"
#include "core/models/ChannelMath.hpp"
#include "core/models/ThroughputModels.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdint>
#include <memory>

namespace airmeter {

class OuiDatabase;

struct CaptureRequest {
    QString interfaceName;
    QString driverName;
    QString targetSsid;
    QString targetBssid;
    MonitorChannelConfig channelConfig;
    int durationSec = 60;
    QString clientMode = QStringLiteral("auto");
    double activeMinMbps = 0.5;
};

struct PreparedHelper {
    QString executablePath;
    std::unique_ptr<QTemporaryDir> stagingDir;
};

class CaptureController : public QObject {
    Q_OBJECT

  public:
    explicit CaptureController(const OuiDatabase* ouiDb = nullptr, QObject* parent = nullptr);
    ~CaptureController() override;

    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] SessionSnapshot currentSnapshot() const;
    [[nodiscard]] SessionMetadata currentMetadata() const;
    [[nodiscard]] std::uint32_t kernelPacketsReceived() const noexcept {
        return m_pcapRecv;
    }
    [[nodiscard]] std::uint32_t kernelPacketsDropped() const noexcept {
        return m_pcapDrop;
    }

    void setClientMode(const QString& mode);

    bool startCapture(const CaptureRequest& request, QString* errorOut = nullptr);
    void stopCapture();

    [[nodiscard]] static QString findHelperPath();
    [[nodiscard]] static bool isAppImageFusePath(const QString& path);
    [[nodiscard]] static bool prepareHelperForPkexec(const QString& sourceHelperPath,
                                                     PreparedHelper& out,
                                                     QString* errorOut = nullptr,
                                                     bool forceStage = false);
    static bool forceRestoreWifi(const QString& interfaceName, QString* messageOut = nullptr);

  signals:
    void statusChanged(const QString& message);
    void snapshotUpdated(const airmeter::SessionSnapshot& snapshot);
    void kernelStatsUpdated(std::uint32_t received, std::uint32_t dropped);
    void captureFinished(const QString& errorMessage);

  private:
    void handleHelperReadyReadStdout();
    void handleHelperReadyReadStderr();
    void handleHelperFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleHelperError(QProcess::ProcessError error);
    void emitLiveSnapshot();
    void cleanupAfterExit(const QString& errorMsg);

    const OuiDatabase* m_ouiDb = nullptr;
    std::unique_ptr<ThroughputAnalyzer> m_analyzer;
    SessionMetadata m_metadata;

    QProcess* m_helperProc = nullptr;
    std::unique_ptr<QTemporaryDir> m_stagedHelperDir;
    QTimer* m_tickTimer = nullptr;
    QElapsedTimer m_elapsedTimer;

    QByteArray m_stdoutBuffer;
    QString m_stderrBuffer;
    QStringList m_stderrLines;

    bool m_running = false;
    bool m_stopRequested = false;
    bool m_nmUnmanaged = false;
    QString m_activeIface;
    std::uint32_t m_pcapRecv = 0;
    std::uint32_t m_pcapDrop = 0;
};

} // namespace airmeter
