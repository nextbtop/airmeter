// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/CaptureController.hpp"

#include "airmeter/Version.hpp"
#include "backend/CaptureProtocol.hpp"
#include "backend/DbusScanTrigger.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <span>

namespace airmeter {

CaptureController::CaptureController(const OuiDatabase* ouiDb, QObject* parent)
    : QObject(parent), m_ouiDb(ouiDb), m_tickTimer(new QTimer(this)) {
    m_tickTimer->setInterval(1000);
    connect(m_tickTimer, &QTimer::timeout, this, &CaptureController::emitLiveSnapshot);
}

CaptureController::~CaptureController() {
    if (m_helperProc != nullptr) {
        m_stopRequested = true;
        m_helperProc->disconnect(this);
        m_helperProc->closeWriteChannel();
        if (!m_helperProc->waitForFinished(5000)) {
            m_helperProc->terminate();
            m_helperProc->waitForFinished(2000);
        }
        delete m_helperProc;
        m_helperProc = nullptr;
    }
    if (m_nmUnmanaged && !m_activeIface.isEmpty()) {
        DbusScanTrigger::setNetworkManagerManaged(m_activeIface, true);
        m_nmUnmanaged = false;
    }
}

bool CaptureController::isRunning() const noexcept {
    return m_running;
}

SessionSnapshot CaptureController::currentSnapshot() const {
    if (!m_analyzer) {
        return {};
    }
    if (m_running && m_elapsedTimer.isValid()) {
        return m_analyzer->snapshot(static_cast<int>(m_elapsedTimer.elapsed() / 1000));
    }
    return m_analyzer->snapshot();
}

SessionMetadata CaptureController::currentMetadata() const {
    return m_metadata;
}

void CaptureController::setClientMode(const QString& mode) {
    if (m_analyzer) {
        m_analyzer->setClientMode(mode);
        emit snapshotUpdated(currentSnapshot());
    }
}

QString CaptureController::findHelperPath() {
    // 1) Local build-tree sibling paths (supports running directly from build/debug or build/release)
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QDir(appDir).filePath(QString::fromLatin1(kHelperBinaryName)),
        QDir(appDir).filePath(QStringLiteral("src/helper/%1").arg(QLatin1String(kHelperBinaryName))),
        QDir(appDir).filePath(QStringLiteral("../src/helper/%1").arg(QLatin1String(kHelperBinaryName))),
#ifdef AIRMETER_HELPER_INSTALL_PATH
        QStringLiteral(AIRMETER_HELPER_INSTALL_PATH),
#endif
        QStringLiteral("/usr/lib/airmeter/%1").arg(QLatin1String(kHelperBinaryName)),
        QStringLiteral("/usr/libexec/airmeter/%1").arg(QLatin1String(kHelperBinaryName)),
    };
    for (const QString& path : candidates) {
        const QFileInfo fi(path);
        if (fi.exists() && fi.isExecutable()) {
            return fi.canonicalFilePath();
        }
    }
    return {};
}

bool CaptureController::startCapture(const CaptureRequest& request, QString* errorOut) {
    if (m_running) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("A capture session is already running.");
        }
        return false;
    }
    if (request.interfaceName.trimmed().isEmpty()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("No wireless interface selected.");
        }
        return false;
    }
    if (!request.channelConfig.valid) {
        if (errorOut != nullptr) {
            *errorOut = request.channelConfig.errorMessage.isEmpty()
                            ? QStringLiteral("Invalid channel or channel width configuration.")
                            : request.channelConfig.errorMessage;
        }
        return false;
    }
    if (request.targetBssid.trimmed().isEmpty() && request.targetSsid.trimmed().isEmpty()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral("Specify at least the target router SSID or BSSID.");
        }
        return false;
    }

    const QString helperPath = findHelperPath();
    if (helperPath.isEmpty()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral(
                "Could not locate '%1'. Ensure AirMeter is built/installed with the capture helper.")
                            .arg(QLatin1String(kHelperBinaryName));
        }
        return false;
    }

    const QString pkexecPath = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    if (pkexecPath.isEmpty()) {
        if (errorOut != nullptr) {
            *errorOut = QStringLiteral(
                "'pkexec' (Polkit) was not found. Install polkit to authorize temporary monitor "
                "mode.");
        }
        return false;
    }

    m_analyzer = std::make_unique<ThroughputAnalyzer>(
        request.targetBssid, request.targetSsid, request.clientMode, request.activeMinMbps, m_ouiDb);
    m_metadata = SessionMetadata{
        .interfaceName = request.interfaceName.trimmed(),
        .driverName = request.driverName.trimmed(),
        .channel = request.channelConfig.channel,
        .frequencyMHz = request.channelConfig.primaryFreqMHz,
        .centerFreq1MHz = request.channelConfig.centerFreq1MHz,
        .widthDisplay = request.channelConfig.displayWidth,
        .configuredDurationSec = std::max(0, request.durationSec),
        .captureMode = QStringLiteral("Live (native libnl3 + libpcap)"),
    };

    m_activeIface = request.interfaceName.trimmed();
    m_stdoutBuffer.clear();
    m_stderrBuffer.clear();
    m_stderrLines.clear();
    m_pcapRecv = 0;
    m_pcapDrop = 0;
    m_stopRequested = false;
    m_running = true;

    emit statusChanged(
        QStringLiteral("Releasing %1 from NetworkManager...").arg(m_activeIface));
    if (DbusScanTrigger::setNetworkManagerManaged(m_activeIface, false)) {
        m_nmUnmanaged = true;
    }

    delete m_helperProc;
    m_helperProc = new QProcess(this);
    connect(m_helperProc, &QProcess::readyReadStandardOutput, this,
            &CaptureController::handleHelperReadyReadStdout);
    connect(m_helperProc, &QProcess::readyReadStandardError, this,
            &CaptureController::handleHelperReadyReadStderr);
    connect(m_helperProc,
            qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            &CaptureController::handleHelperFinished);
    connect(m_helperProc, &QProcess::errorOccurred, this, &CaptureController::handleHelperError);

    const QStringList args = {
        QStringLiteral("--disable-internal-agent"),
        helperPath,
        QStringLiteral("capture"),
        m_activeIface,
        QString::number(request.channelConfig.primaryFreqMHz),
        request.channelConfig.widthCode,
        QString::number(request.channelConfig.centerFreq1MHz),
        QString::number(std::max(0, request.durationSec)),
    };

    emit statusChanged(
        QStringLiteral("Waiting for Polkit authentication to start passive monitor capture..."));
    m_elapsedTimer.start();
    m_tickTimer->start();
    m_helperProc->start(pkexecPath, args, QIODevice::ReadWrite);
    return true;
}

void CaptureController::stopCapture() {
    if (!m_running || m_helperProc == nullptr) {
        return;
    }
    m_stopRequested = true;
    emit statusChanged(QStringLiteral("Stopping capture and restoring %1 to managed mode...")
                           .arg(m_activeIface));
    // Closing stdin wakes helper's poll() loop immediately -> zero extra Polkit prompts!
    m_helperProc->closeWriteChannel();
}

void CaptureController::handleHelperReadyReadStdout() {
    if (m_helperProc == nullptr || !m_analyzer) {
        return;
    }
    m_stdoutBuffer.append(m_helperProc->readAllStandardOutput());

    qsizetype offset = 0;
    const auto totalSize = m_stdoutBuffer.size();
    const auto* raw = reinterpret_cast<const std::uint8_t*>(m_stdoutBuffer.constData());

    while (offset + static_cast<qsizetype>(kCaptureFrameHeaderSize) <= totalSize) {
        CaptureFrameHeader hdr;
        if (!decodeCaptureFrameHeader(raw + offset, hdr)) {
            // Resync by advancing 1 byte if unexpected noise ever appeared.
            ++offset;
            continue;
        }
        const qsizetype recordLen =
            static_cast<qsizetype>(kCaptureFrameHeaderSize) + static_cast<qsizetype>(hdr.capLen);
        if (offset + recordLen > totalSize) {
            break; // Wait for rest of record
        }

        const std::uint8_t* payloadPtr = raw + offset + kCaptureFrameHeaderSize;
        if (hdr.flags == kCaptureFlagStats && hdr.capLen >= kCaptureStatsPayloadSize) {
            const CaptureStatsPayload st = decodeCaptureStatsPayload(payloadPtr);
            m_pcapRecv = st.packetsReceived;
            m_pcapDrop = st.packetsDropped;
            emit kernelStatsUpdated(m_pcapRecv, m_pcapDrop);
        } else if (hdr.flags == kCaptureFlagPacket && hdr.capLen > 0U) {
            const double ts =
                static_cast<double>(hdr.tvSec) + (static_cast<double>(hdr.tvUsec) / 1e6);
            m_analyzer->ingestRawRadiotapFrame(
                ts, hdr.wireLen, std::span<const std::uint8_t>(payloadPtr, hdr.capLen));
        }

        offset += recordLen;
    }

    if (offset > 0) {
        m_stdoutBuffer.remove(0, offset);
    }
}

void CaptureController::handleHelperReadyReadStderr() {
    if (m_helperProc == nullptr) {
        return;
    }
    m_stderrBuffer.append(QString::fromUtf8(m_helperProc->readAllStandardError()));
    qsizetype nl = -1;
    while ((nl = m_stderrBuffer.indexOf(u'\n')) >= 0) {
        const QString line = m_stderrBuffer.left(nl).trimmed();
        m_stderrBuffer.remove(0, nl + 1);
        if (line.isEmpty()) {
            continue;
        }
        m_stderrLines.append(line);
        if (line.startsWith(u"STATUS:READY")) {
            emit statusChanged(QStringLiteral("Capturing passively (%1, Ch %2, %3)...")
                                   .arg(m_metadata.interfaceName)
                                   .arg(m_metadata.channel)
                                   .arg(m_metadata.widthDisplay));
            m_elapsedTimer.restart();
        } else if (line.startsWith(u"ERROR:")) {
            emit statusChanged(line);
        }
    }
}

void CaptureController::handleHelperFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    handleHelperReadyReadStdout();
    handleHelperReadyReadStderr();

    QString errMsg;
    if (!m_stopRequested && (exitStatus != QProcess::NormalExit || exitCode != 0)) {
        if (exitCode == 126 || exitCode == 127) {
            errMsg = QStringLiteral("Polkit authentication was cancelled or denied.");
        } else {
            QString tail;
            for (auto it = m_stderrLines.crbegin(); it != m_stderrLines.crend(); ++it) {
                if (it->startsWith(u"ERROR:")) {
                    tail = *it;
                    break;
                }
            }
            if (tail.isEmpty() && !m_stderrLines.isEmpty()) {
                tail = m_stderrLines.last();
            }
            errMsg = tail.isEmpty()
                         ? QStringLiteral("Capture helper exited unexpectedly (code %1).")
                               .arg(exitCode)
                         : tail;
        }
    }
    cleanupAfterExit(errMsg);
}

void CaptureController::handleHelperError(QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) {
        cleanupAfterExit(QStringLiteral("Failed to launch Polkit / capture helper."));
    }
}

void CaptureController::emitLiveSnapshot() {
    if (!m_analyzer) {
        return;
    }
    emit snapshotUpdated(currentSnapshot());
}

void CaptureController::cleanupAfterExit(const QString& errorMsg) {
    if (!m_running) {
        return;
    }
    m_tickTimer->stop();
    m_running = false;

    if (m_helperProc != nullptr) {
        m_helperProc->deleteLater();
        m_helperProc = nullptr;
    }

    if (m_nmUnmanaged && !m_activeIface.isEmpty()) {
        emit statusChanged(
            QStringLiteral("Restoring NetworkManager control on %1...").arg(m_activeIface));
        DbusScanTrigger::setNetworkManagerManaged(m_activeIface, true);
        m_nmUnmanaged = false;
    }

    if (m_analyzer) {
        emit snapshotUpdated(m_analyzer->snapshot());
    }

    if (!errorMsg.isEmpty()) {
        emit statusChanged(errorMsg);
    } else {
        emit statusChanged(
            QStringLiteral("Capture finished — %1 restored to managed mode.").arg(m_activeIface));
    }
    emit captureFinished(errorMsg);
}

bool CaptureController::forceRestoreWifi(const QString& interfaceName, QString* messageOut) {
    const QString iface = interfaceName.trimmed();
    if (iface.isEmpty()) {
        if (messageOut != nullptr) {
            *messageOut = QStringLiteral("No interface specified.");
        }
        return false;
    }

    const QString helperPath = findHelperPath();
    const QString pkexecPath = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
    if (helperPath.isEmpty() || pkexecPath.isEmpty()) {
        DbusScanTrigger::setNetworkManagerManaged(iface, true);
        if (messageOut != nullptr) {
            *messageOut = QStringLiteral("Re-enabled NetworkManager on %1 (helper/pkexec missing).")
                              .arg(iface);
        }
        return false;
    }

    QProcess proc;
    proc.start(pkexecPath,
               {QStringLiteral("--disable-internal-agent"), helperPath, QStringLiteral("restore"),
                iface});
    const bool finished = proc.waitForFinished(60000);
    DbusScanTrigger::setNetworkManagerManaged(iface, true);

    if (finished && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
        if (messageOut != nullptr) {
            *messageOut =
                QStringLiteral("Restored %1 to normal managed mode and re-enabled NetworkManager.")
                    .arg(iface);
        }
        return true;
    }

    if (messageOut != nullptr) {
        const QString err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        *messageOut =
            err.isEmpty()
                ? QStringLiteral("Restore command exited with code %1.").arg(proc.exitCode())
                : err;
    }
    return false;
}

} // namespace airmeter
