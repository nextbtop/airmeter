// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/RouterTableModel.hpp"

#include <QColor>
#include <QFont>

namespace airmeter {

RouterTableModel::RouterTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void RouterTableModel::setRouters(std::vector<AccessPoint> routers) {
    beginResetModel();
    m_routers = std::move(routers);
    recomputeCompatibility();
    endResetModel();
}

void RouterTableModel::setActiveInterface(const InterfaceInfo& iface) {
    m_activeInterface = iface;
    if (m_routers.empty()) {
        return;
    }
    recomputeCompatibility();
    const QModelIndex topLeft = index(0, static_cast<int>(RouterColumn::CaptureHint));
    const QModelIndex bottomRight =
        index(static_cast<int>(m_routers.size()) - 1, static_cast<int>(RouterColumn::CaptureHint));
    emit dataChanged(topLeft, bottomRight);
}

void RouterTableModel::clear() {
    beginResetModel();
    m_routers.clear();
    m_assessments.clear();
    endResetModel();
}

void RouterTableModel::recomputeCompatibility() {
    m_assessments.clear();
    m_assessments.reserve(m_routers.size());
    for (const AccessPoint& ap : m_routers) {
        m_assessments.push_back(evaluateCaptureCompatibility(m_activeInterface, ap));
    }
}

const AccessPoint* RouterTableModel::routerAt(int row) const noexcept {
    if (row < 0 || static_cast<std::size_t>(row) >= m_routers.size()) {
        return nullptr;
    }
    return &m_routers[static_cast<std::size_t>(row)];
}

int RouterTableModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(m_routers.size());
}

int RouterTableModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(RouterColumn::Count);
}

QVariant RouterTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= m_routers.size()) {
        return {};
    }

    const AccessPoint& ap = m_routers[static_cast<std::size_t>(index.row())];
    const CompatibilityAssessment& compat = m_assessments[static_cast<std::size_t>(index.row())];
    const auto col = static_cast<RouterColumn>(index.column());

    if (role == SignalDbmRole) {
        return ap.signalDbm;
    }
    if (role == BandRole) {
        return static_cast<int>(ap.band);
    }
    if (role == BssidRole) {
        return ap.bssid;
    }
    if (role == CompatLevelRole) {
        return static_cast<int>(compat.level);
    }

    if (role == SortValueRole) {
        switch (col) {
        case RouterColumn::Ssid:
            return ap.displaySsid().toLower();
        case RouterColumn::Bssid:
            return ap.bssid;
        case RouterColumn::Signal:
            return ap.signalDbm;
        case RouterColumn::Band:
            return static_cast<int>(ap.band);
        case RouterColumn::Channel:
            return ap.frequencyMHz;
        case RouterColumn::Standard:
            return static_cast<int>(ap.standard);
        case RouterColumn::BssLoad:
            return ap.bssLoad.present ? ap.bssLoad.channelUtilizationPercent() : -1.0;
        case RouterColumn::Vendor:
            return ap.vendor.toLower();
        case RouterColumn::RouterModel:
            return ap.routerModel.toLower();
        case RouterColumn::CaptureHint:
            return static_cast<int>(compat.level);
        case RouterColumn::Count:
            break;
        }
        return {};
    }

    if (role == Qt::TextAlignmentRole) {
        if (col == RouterColumn::Signal || col == RouterColumn::BssLoad) {
            return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
        }
        if (col == RouterColumn::Band || col == RouterColumn::Standard) {
            return static_cast<int>(Qt::AlignCenter);
        }
        return static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter);
    }

    if (role == Qt::FontRole) {
        QFont f;
        if (col == RouterColumn::Ssid) {
            if (ap.isHidden || ap.ssid.isEmpty()) {
                f.setItalic(true);
            } else {
                f.setBold(true);
            }
            return f;
        }
        if (col == RouterColumn::Bssid) {
            f.setStyleHint(QFont::Monospace);
            f.setFamily(QStringLiteral("monospace"));
            return f;
        }
        if (col == RouterColumn::CaptureHint) {
            f.setBold(true);
            return f;
        }
        return {};
    }

    if (role == Qt::ForegroundRole && col == RouterColumn::CaptureHint) {
        switch (compat.level) {
        case CompatibilityLevel::Good:
            return QColor(0x16, 0xA3, 0x4A);
        case CompatibilityLevel::Caution:
            return QColor(0xCA, 0x8A, 0x04);
        case CompatibilityLevel::Warning:
            return QColor(0xEA, 0x58, 0x0C);
        case CompatibilityLevel::Unsupported:
            return QColor(0xDC, 0x26, 0x26);
        }
    }

    if (role == Qt::ToolTipRole && col == RouterColumn::CaptureHint) {
        return compat.message;
    }

    if (role != Qt::DisplayRole) {
        return {};
    }

    switch (col) {
    case RouterColumn::Ssid:
        return ap.displaySsid();
    case RouterColumn::Bssid:
        return ap.bssid;
    case RouterColumn::Signal:
        return QStringLiteral("%1 dBm").arg(ap.signalDbm, 0, 'f', 0);
    case RouterColumn::Band:
        return bandToString(ap.band);
    case RouterColumn::Channel:
        return ap.formattedChannel();
    case RouterColumn::Standard:
        return wifiStandardToString(ap.standard);
    case RouterColumn::BssLoad:
        return ap.bssLoad.present
                   ? QStringLiteral("%1% (%2)")
                         .arg(ap.bssLoad.channelUtilizationPercent(), 0, 'f', 0)
                         .arg(ap.bssLoad.stationCount)
                   : QStringLiteral("—");
    case RouterColumn::Vendor:
        return ap.vendor.isEmpty() ? QStringLiteral("—") : ap.vendor;
    case RouterColumn::RouterModel:
        return ap.routerModel.isEmpty() ? QStringLiteral("—") : ap.routerModel;
    case RouterColumn::CaptureHint:
        return compat.shortBadge;
    case RouterColumn::Count:
        break;
    }
    return {};
}

QVariant RouterTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (static_cast<RouterColumn>(section)) {
    case RouterColumn::Ssid:
        return tr("SSID");
    case RouterColumn::Bssid:
        return tr("BSSID");
    case RouterColumn::Signal:
        return tr("Signal");
    case RouterColumn::Band:
        return tr("Band");
    case RouterColumn::Channel:
        return tr("Channel / Width");
    case RouterColumn::Standard:
        return tr("Wi-Fi");
    case RouterColumn::BssLoad:
        return tr("BSS Load");
    case RouterColumn::Vendor:
        return tr("Vendor");
    case RouterColumn::RouterModel:
        return tr("Router Model");
    case RouterColumn::CaptureHint:
        return tr("Capture Hint");
    case RouterColumn::Count:
        break;
    }
    return {};
}

} // namespace airmeter
