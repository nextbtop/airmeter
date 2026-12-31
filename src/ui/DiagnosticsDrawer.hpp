// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/ScanSnapshot.hpp"
#include "core/models/ThroughputModels.hpp"

#include <QWidget>
#include <cstdint>

class QLabel;
class QPushButton;
class QTableWidget;

namespace airmeter {

class DiagnosticsDrawer : public QWidget {
    Q_OBJECT

  public:
    explicit DiagnosticsDrawer(QWidget* parent = nullptr);

    void setInterfaceInfo(const InterfaceInfo& iface);
    void setSessionSnapshot(const SessionSnapshot& snap, const SessionMetadata& meta);
    void setKernelStats(std::uint32_t received, std::uint32_t dropped);
    void clearSession();

    [[nodiscard]] int observedDeviceRowCount() const;

  signals:
    void closeRequested();
    void clientModeRequested(const QString& mode); // "auto", "all", or MAC

  private:
    QTableWidget* m_devicesTable = nullptr;
    QPushButton* m_autoBtn = nullptr;
    QPushButton* m_allBtn = nullptr;

    // Adapter info labels
    QLabel* m_ifaceVal = nullptr;
    QLabel* m_modelVal = nullptr;
    QLabel* m_driverVal = nullptr;
    QLabel* m_monitorVal = nullptr;
    QLabel* m_bandsVal = nullptr;
    QLabel* m_macVal = nullptr;

    // Radio & capture health labels
    QLabel* m_targetVal = nullptr;
    QLabel* m_channelVal = nullptr;
    QLabel* m_beaconsVal = nullptr;
    QLabel* m_bssLoadVal = nullptr;
    QLabel* m_framesVal = nullptr;
    QLabel* m_droppedFiltersVal = nullptr;
    QLabel* m_kernelPcapVal = nullptr;
};

} // namespace airmeter
