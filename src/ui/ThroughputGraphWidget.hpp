// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/ThroughputModels.hpp"

#include <QWidget>

class QLabel;
class QToolButton;

namespace airmeter {

class ThroughputPlotCanvas;

class ThroughputGraphWidget : public QWidget {
    Q_OBJECT

  public:
    explicit ThroughputGraphWidget(QWidget* parent = nullptr);

    void setSnapshot(const SessionSnapshot& snapshot, int targetDurationSec = 60);
    void clear();
    void refreshTheme();

    [[nodiscard]] bool showBest5s() const noexcept;
    [[nodiscard]] bool showRawAir() const noexcept;
    [[nodiscard]] bool showBssLoad() const noexcept;

  private:
    ThroughputPlotCanvas* m_canvas = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_legendLabel = nullptr;
    QToolButton* m_best5Btn = nullptr;
    QToolButton* m_rawAirBtn = nullptr;
    QToolButton* m_bssLoadBtn = nullptr;
};

} // namespace airmeter
