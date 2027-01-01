// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/models/ThroughputModels.hpp"

#include <QFrame>

class QLabel;

namespace airmeter {

class DirectionCardWidget : public QFrame {
    Q_OBJECT

  public:
    enum class Direction {
        Download,
        Upload,
    };

    explicit DirectionCardWidget(Direction direction, QWidget* parent = nullptr);

    void setStats(const DirectionStats& stats);
    void reset();
    void refreshTheme();

    [[nodiscard]] QString liveValueText() const;
    [[nodiscard]] QString reliabilityBadgeText() const;

  private:
    void applyReliabilityBadgeStyle();

    Direction m_direction;
    ReliabilityLevel m_lastReliability = ReliabilityLevel::NoTraffic;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_badgeLabel = nullptr;
    QLabel* m_liveLabel = nullptr;
    QLabel* m_peak1sCap = nullptr;
    QLabel* m_peak1sVal = nullptr;
    QLabel* m_best3sVal = nullptr;
    QLabel* m_best5sVal = nullptr;
    QLabel* m_activeAvgCap = nullptr;
    QLabel* m_activeAvgVal = nullptr;
    QLabel* m_detailLabel = nullptr;
};

} // namespace airmeter
