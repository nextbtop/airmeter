// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/AccessPoint.hpp"

#include <QString>
#include <cstdint>
#include <vector>

namespace airmeter {

struct InterfaceInfo {
    std::uint32_t ifIndex = 0;
    std::uint32_t wiphyId = 0;
    QString name;
    QString macAddress;
    QString driver;
    QString hardwareModel;
    QString busType; // "PCIe", "USB", etc.
    bool supportsMonitorMode = false;
    bool supports24GHz = false;
    bool supports5GHz = false;
    bool supports6GHz = false;
};

struct ScanSnapshot {
    qint64 timestampMs = 0;
    QString interfaceName;
    QString backendName;
    std::vector<AccessPoint> accessPoints;
};

} // namespace airmeter
