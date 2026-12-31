// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/AdapterDiagnostics.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

namespace airmeter {

namespace {

QString readTrimmedFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readAll()).trimmed();
}

QString normalizeHex4(const QString& raw) {
    QString s = raw.trimmed().toLower();
    if (s.startsWith(u"0x")) {
        s = s.mid(2);
    }
    if (s.isEmpty() || s.size() > 4) {
        return {};
    }
    while (s.size() < 4) {
        s.prepend(u'0');
    }
    for (QChar ch : s) {
        const ushort c = ch.unicode();
        const bool ok = (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f');
        if (!ok) {
            return {};
        }
    }
    return s;
}

QStringList defaultPciIdsPaths() {
    return {
        QStringLiteral("/usr/share/hwdata/pci.ids"),
        QStringLiteral("/usr/share/misc/pci.ids"),
        QStringLiteral("/usr/share/pci.ids"),
    };
}

QStringList defaultUsbIdsPaths() {
    return {
        QStringLiteral("/usr/share/hwdata/usb.ids"),
        QStringLiteral("/usr/share/misc/usb.ids"),
        QStringLiteral("/usr/share/usb.ids"),
    };
}

QString lookupAcrossFiles(const QStringList& paths, const QString& vendorHex,
                          const QString& deviceHex) {
    for (const QString& p : paths) {
        if (!QFileInfo::exists(p)) {
            continue;
        }
        const QString found = lookupHardwareIdName(p, vendorHex, deviceHex);
        if (!found.isEmpty()) {
            return found;
        }
    }
    return {};
}

} // namespace

RfkillState checkWifiRfkillState(const QString& sysfsDir) {
    const QDir root(sysfsDir);
    if (!root.exists()) {
        return RfkillState::Unknown;
    }

    const QStringList entries =
        root.entryList({QStringLiteral("rfkill*")}, QDir::Dirs | QDir::NoDotAndDotDot);

    bool foundWlan = false;
    bool anyUnblocked = false;
    bool anyHardBlocked = false;

    for (const QString& name : entries) {
        const QDir entryDir(root.filePath(name));
        const QString type = readTrimmedFile(entryDir.filePath(QStringLiteral("type")));
        if (type != QLatin1String("wlan")) {
            continue;
        }
        foundWlan = true;
        const bool soft = (readTrimmedFile(entryDir.filePath(QStringLiteral("soft"))) == u"1");
        const bool hard = (readTrimmedFile(entryDir.filePath(QStringLiteral("hard"))) == u"1");
        if (!soft && !hard) {
            anyUnblocked = true;
        } else if (hard) {
            anyHardBlocked = true;
        }
    }

    if (!foundWlan) {
        return RfkillState::Unknown;
    }
    if (anyUnblocked) {
        return RfkillState::Unblocked;
    }
    if (anyHardBlocked) {
        return RfkillState::HardBlocked;
    }
    return RfkillState::SoftBlocked;
}

QString rfkillWarningMessage(RfkillState state) {
    switch (state) {
    case RfkillState::HardBlocked:
        return QStringLiteral(
            "Wi-Fi radio is hardware-blocked (rfkill). Check your laptop's physical Wi-Fi switch.");
    case RfkillState::SoftBlocked:
        return QStringLiteral(
            "Wi-Fi radio is disabled by software (rfkill). Re-enable Wi-Fi or run 'rfkill unblock "
            "wifi'.");
    case RfkillState::Unblocked:
    case RfkillState::Unknown:
        return {};
    }
    return {};
}

QString lookupHardwareIdName(const QString& idsFilePath, const QString& vendorHex4,
                             const QString& deviceHex4) {
    const QString targetVendor = normalizeHex4(vendorHex4);
    const QString targetDevice = normalizeHex4(deviceHex4);
    if (targetVendor.isEmpty() || targetDevice.isEmpty()) {
        return {};
    }

    QFile file(idsFilePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }

    bool inVendor = false;
    QString vendorName;
    QString deviceName;

    while (!file.atEnd()) {
        const QByteArray rawLine = file.readLine();
        if (rawLine.isEmpty() || rawLine[0] == '#' || rawLine[0] == '\n' || rawLine[0] == '\r') {
            continue;
        }

        if (rawLine[0] != '\t') {
            // Stop once we enter class list ('C ') or leave our vendor block.
            if (inVendor) {
                break;
            }
            if (rawLine.size() >= 6 && rawLine[4] == ' ') {
                const QString vid = QString::fromLatin1(rawLine.constData(), 4).toLower();
                if (vid == targetVendor) {
                    inVendor = true;
                    vendorName = QString::fromUtf8(rawLine.mid(4)).trimmed();
                }
            }
        } else if (inVendor && rawLine.size() >= 7 && rawLine[1] != '\t' && rawLine[5] == ' ') {
            const QString did = QString::fromLatin1(rawLine.constData() + 1, 4).toLower();
            if (did == targetDevice) {
                deviceName = QString::fromUtf8(rawLine.mid(5)).trimmed();
                break;
            }
        }
    }

    if (!vendorName.isEmpty() && !deviceName.isEmpty()) {
        if (deviceName.startsWith(vendorName, Qt::CaseInsensitive)) {
            return deviceName;
        }
        return QStringLiteral("%1 %2").arg(vendorName, deviceName);
    }
    if (!deviceName.isEmpty()) {
        return deviceName;
    }
    if (!vendorName.isEmpty()) {
        return QStringLiteral("%1 [%2:%3]").arg(vendorName, targetVendor, targetDevice);
    }
    return {};
}

AdapterHardwareInfo resolveAdapterHardware(const QString& ifName, const QString& sysfsNetDir,
                                           const QStringList& pciIdsCandidates,
                                           const QStringList& usbIdsCandidates) {
    AdapterHardwareInfo info;
    if (ifName.isEmpty()) {
        return info;
    }

    const QDir devDir(QDir(sysfsNetDir).filePath(QStringLiteral("%1/device").arg(ifName)));
    if (!devDir.exists()) {
        return info;
    }

    const QStringList pciPaths =
        pciIdsCandidates.isEmpty() ? defaultPciIdsPaths() : pciIdsCandidates;
    const QStringList usbPaths =
        usbIdsCandidates.isEmpty() ? defaultUsbIdsPaths() : usbIdsCandidates;

    // 1) PCIe adapter: device/vendor + device/device
    const QString pciVendor = normalizeHex4(readTrimmedFile(devDir.filePath(QStringLiteral("vendor"))));
    const QString pciDevice = normalizeHex4(readTrimmedFile(devDir.filePath(QStringLiteral("device"))));
    if (!pciVendor.isEmpty() && !pciDevice.isEmpty()) {
        info.busType = QStringLiteral("PCIe");
        info.model = lookupAcrossFiles(pciPaths, pciVendor, pciDevice);
        if (info.model.isEmpty()) {
            info.model = QStringLiteral("PCI Wi-Fi [%1:%2]").arg(pciVendor, pciDevice);
        }
        return info;
    }

    // 2) USB adapter: check device/ and device/.. for manufacturer/product or idVendor/idProduct
    const QDir usbParent(devDir.filePath(QStringLiteral("..")));
    const QString usbVendor = normalizeHex4(
        readTrimmedFile(devDir.filePath(QStringLiteral("idVendor"))).isEmpty()
            ? readTrimmedFile(usbParent.filePath(QStringLiteral("idVendor")))
            : readTrimmedFile(devDir.filePath(QStringLiteral("idVendor"))));
    const QString usbProduct = normalizeHex4(
        readTrimmedFile(devDir.filePath(QStringLiteral("idProduct"))).isEmpty()
            ? readTrimmedFile(usbParent.filePath(QStringLiteral("idProduct")))
            : readTrimmedFile(devDir.filePath(QStringLiteral("idProduct"))));

    const QString sysMfg =
        readTrimmedFile(devDir.filePath(QStringLiteral("manufacturer"))).isEmpty()
            ? readTrimmedFile(usbParent.filePath(QStringLiteral("manufacturer")))
            : readTrimmedFile(devDir.filePath(QStringLiteral("manufacturer")));
    const QString sysProd =
        readTrimmedFile(devDir.filePath(QStringLiteral("product"))).isEmpty()
            ? readTrimmedFile(usbParent.filePath(QStringLiteral("product")))
            : readTrimmedFile(devDir.filePath(QStringLiteral("product")));

    if (!usbVendor.isEmpty() || !sysProd.isEmpty()) {
        info.busType = QStringLiteral("USB");
        if (!usbVendor.isEmpty() && !usbProduct.isEmpty()) {
            info.model = lookupAcrossFiles(usbPaths, usbVendor, usbProduct);
        }
        if (info.model.isEmpty()) {
            if (!sysMfg.isEmpty() && !sysProd.isEmpty()) {
                info.model = sysProd.startsWith(sysMfg, Qt::CaseInsensitive)
                                 ? sysProd
                                 : QStringLiteral("%1 %2").arg(sysMfg, sysProd);
            } else if (!sysProd.isEmpty()) {
                info.model = sysProd;
            } else if (!usbVendor.isEmpty() && !usbProduct.isEmpty()) {
                info.model = QStringLiteral("USB Wi-Fi [%1:%2]").arg(usbVendor, usbProduct);
            }
        }
    }

    return info;
}

bool isIntelIwlwifiDriver(const QString& driverName) noexcept {
    return driverName.compare(u"iwlwifi", Qt::CaseInsensitive) == 0 ||
           driverName.startsWith(u"iwl", Qt::CaseInsensitive);
}

bool isOpenMonitorFriendlyDriver(const QString& driverName) noexcept {
    return driverName.startsWith(u"mt76", Qt::CaseInsensitive) ||
           driverName.startsWith(u"mt79", Qt::CaseInsensitive) ||
           driverName.startsWith(u"ath9k", Qt::CaseInsensitive) ||
           driverName.startsWith(u"ath10k", Qt::CaseInsensitive) ||
           driverName.startsWith(u"ath11k", Qt::CaseInsensitive) ||
           driverName.startsWith(u"ath12k", Qt::CaseInsensitive);
}

CompatibilityAssessment evaluateCaptureCompatibility(const InterfaceInfo& iface,
                                                     const AccessPoint& ap) {
    CompatibilityAssessment res;

    if (!iface.name.isEmpty() && !iface.supportsMonitorMode) {
        res.level = CompatibilityLevel::Unsupported;
        res.shortBadge = QStringLiteral("No Monitor");
        res.message = QStringLiteral(
                          "Adapter '%1' (%2) does not advertise Linux monitor-mode support "
                          "(NL80211_IFTYPE_MONITOR). Connect a monitor-capable USB Wi-Fi adapter "
                          "such as MediaTek mt76.")
                          .arg(iface.name,
                               iface.hardwareModel.isEmpty() ? iface.driver : iface.hardwareModel);
        return res;
    }

    if (ap.band == WifiBand::Band6GHz && !iface.name.isEmpty() && !iface.supports6GHz) {
        res.level = CompatibilityLevel::Unsupported;
        res.shortBadge = QStringLiteral("No 6 GHz");
        res.message =
            QStringLiteral("Adapter '%1' does not support the 6 GHz band required by '%2'.")
                .arg(iface.name, ap.displaySsid());
        return res;
    }

    if (ap.band == WifiBand::Band5GHz && !iface.name.isEmpty() && !iface.supports5GHz) {
        res.level = CompatibilityLevel::Unsupported;
        res.shortBadge = QStringLiteral("No 5 GHz");
        res.message =
            QStringLiteral("Adapter '%1' does not support the 5 GHz band required by '%2'.")
                .arg(iface.name, ap.displaySsid());
        return res;
    }

    QStringList notes;
    const bool is5Or6GHz = (ap.band == WifiBand::Band5GHz || ap.band == WifiBand::Band6GHz);
    const bool isWifi5Plus = (ap.standard == WifiStandard::Wifi5_80211ac ||
                              ap.standard == WifiStandard::Wifi6_80211ax ||
                              ap.standard == WifiStandard::Wifi6E_80211ax ||
                              ap.standard == WifiStandard::Wifi7_80211be);

    if (isIntelIwlwifiDriver(iface.driver) && (is5Or6GHz || isWifi5Plus)) {
        res.level = CompatibilityLevel::Warning;
        res.shortBadge = QStringLiteral("iwlwifi 5/6G Limit");
        QString detail =
            ap.usesAdvancedBeamforming()
                ? QStringLiteral("advertises VHT/HE beamforming")
                : QStringLiteral("uses %1").arg(wifiStandardDetailedString(ap.standard));
        notes.append(
            QStringLiteral(
                "Heads-up: '%1' (%2) %3 — Intel 'iwlwifi' monitor firmware frequently drops "
                "5/6 GHz VHT/HE beamformed or high-MCS 2x2 frames (AirMeter will flag real-time "
                "loss via sequence gaps). 2.4 GHz Wi-Fi 4 works reliably on Intel; for 5/6 GHz "
                "use a Linux mt76 USB adapter (e.g., MediaTek MT7921AU).")
                .arg(ap.displaySsid(), bandToString(ap.band), detail));
    }

    if (ap.signalDbm < -68.0) {
        if (res.level == CompatibilityLevel::Good) {
            res.level = CompatibilityLevel::Caution;
            res.shortBadge = QStringLiteral("Weak Signal");
        }
        notes.append(QStringLiteral("Router signal is weak (%1 dBm) — move closer for reliable "
                                    "Download capture.")
                         .arg(ap.signalDbm, 0, 'f', 0));
    }

    if (ap.spatialStreams > 2) {
        if (res.level == CompatibilityLevel::Good) {
            res.level = CompatibilityLevel::Caution;
            res.shortBadge = QStringLiteral("%1x%1 MIMO").arg(ap.spatialStreams);
        }
        notes.append(QStringLiteral("Router supports %1x%1 MIMO; a 2x2 adapter may miss "
                                    "3/4-stream frames.")
                         .arg(ap.spatialStreams));
    }

    if (!notes.isEmpty()) {
        res.message = notes.join(u' ');
        return res;
    }

    res.level = CompatibilityLevel::Good;
    if (isOpenMonitorFriendlyDriver(iface.driver)) {
        res.shortBadge = QStringLiteral("Optimal (%1)").arg(iface.driver);
        res.message =
            QStringLiteral("Great match: %1 (%2, Ch %3, %4, %5 dBm) with open-driver adapter %6 "
                           "(%7). Header-only passive capture — no decryption.")
                .arg(ap.displaySsid(), wifiStandardToString(ap.standard))
                .arg(ap.channel)
                .arg(monitorWidthDisplay(ap.monitorWidthCode()))
                .arg(ap.signalDbm, 0, 'f', 0)
                .arg(iface.name, iface.driver);
    } else {
        res.shortBadge = QStringLiteral("Good");
        res.message =
            QStringLiteral("Good candidate: %1 (%2, Ch %3, %4, %5 dBm). Experimental header-only "
                           "passive Wi-Fi meter — no decryption.")
                .arg(ap.displaySsid(), wifiStandardToString(ap.standard))
                .arg(ap.channel)
                .arg(monitorWidthDisplay(ap.monitorWidthCode()))
                .arg(ap.signalDbm, 0, 'f', 0);
    }
    return res;
}

} // namespace airmeter
