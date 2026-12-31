// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/AccessPoint.hpp"
#include "core/models/ScanSnapshot.hpp"

#include <QString>
#include <QStringList>
#include <cstdint>

namespace airmeter {

enum class RfkillState : std::uint8_t {
    Unknown = 0,
    Unblocked,
    SoftBlocked,
    HardBlocked,
};

enum class CompatibilityLevel : std::uint8_t {
    Good = 0,
    Caution,
    Warning,
    Unsupported,
};

struct AdapterHardwareInfo {
    QString model;
    QString busType; // "PCIe", "USB", or empty
};

struct CompatibilityAssessment {
    CompatibilityLevel level = CompatibilityLevel::Good;
    QString shortBadge; // e.g., "Good", "5 GHz Limit", "No Monitor"
    QString message;
};

[[nodiscard]] RfkillState
checkWifiRfkillState(const QString& sysfsDir = QStringLiteral("/sys/class/rfkill"));
[[nodiscard]] QString rfkillWarningMessage(RfkillState state);

[[nodiscard]] AdapterHardwareInfo resolveAdapterHardware(
    const QString& ifName, const QString& sysfsNetDir = QStringLiteral("/sys/class/net"),
    const QStringList& pciIdsCandidates = {}, const QStringList& usbIdsCandidates = {});

[[nodiscard]] QString lookupHardwareIdName(const QString& idsFilePath, const QString& vendorHex4,
                                           const QString& deviceHex4);

[[nodiscard]] bool isIntelIwlwifiDriver(const QString& driverName) noexcept;
[[nodiscard]] bool isOpenMonitorFriendlyDriver(const QString& driverName) noexcept;

[[nodiscard]] CompatibilityAssessment evaluateCaptureCompatibility(const InterfaceInfo& iface,
                                                                   const AccessPoint& ap);

} // namespace airmeter
