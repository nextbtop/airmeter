// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/AdapterDiagnostics.hpp"
#include "core/models/AccessPoint.hpp"
#include "core/models/ScanSnapshot.hpp"

#include <QAbstractTableModel>
#include <vector>

namespace airmeter {

enum class RouterColumn : int {
    Ssid = 0,
    Bssid,
    Signal,
    Band,
    Channel,
    Standard,
    BssLoad,
    Vendor,
    RouterModel,
    CaptureHint,
    Count,
};

enum RouterDataRole : int {
    SortValueRole = Qt::UserRole + 1,
    SignalDbmRole,
    BandRole,
    BssidRole,
    CompatLevelRole,
};

class RouterTableModel : public QAbstractTableModel {
    Q_OBJECT

  public:
    explicit RouterTableModel(QObject* parent = nullptr);

    void setRouters(std::vector<AccessPoint> routers);
    void setActiveInterface(const InterfaceInfo& iface);
    void clear();

    [[nodiscard]] const AccessPoint* routerAt(int row) const noexcept;
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation,
                                      int role = Qt::DisplayRole) const override;

  private:
    void recomputeCompatibility();

    InterfaceInfo m_activeInterface;
    std::vector<AccessPoint> m_routers;
    std::vector<CompatibilityAssessment> m_assessments;
};

} // namespace airmeter
