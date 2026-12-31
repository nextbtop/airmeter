// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/DirectionCardWidget.hpp"

#include "ui/ThemeManager.hpp"

#include <QFont>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace airmeter {

DirectionCardWidget::DirectionCardWidget(Direction direction, QWidget* parent)
    : QFrame(parent), m_direction(direction) {
    setObjectName(QStringLiteral("DirectionCard"));
    setFrameShape(QFrame::NoFrame);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 10, 12, 10);
    root->setSpacing(6);

    // Top Row: Title + Reliability Badge
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    m_titleLabel = new QLabel(
        direction == Direction::Download ? tr("DOWNLOAD  (Router → Device)")
                                         : tr("UPLOAD  (Device → Router)"),
        this);
    QFont titleFont = m_titleLabel->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() + 0.5);
    m_titleLabel->setFont(titleFont);
    topRow->addWidget(m_titleLabel, 1);

    m_badgeLabel = new QLabel(tr("Waiting"), this);
    topRow->addWidget(m_badgeLabel);
    root->addLayout(topRow);

    // Hero Row: Big Live Mbps + Air Peak
    auto* heroRow = new QHBoxLayout();
    m_liveLabel = new QLabel(QStringLiteral("0.00 Mbps"), this);
    QFont bigFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    bigFont.setBold(true);
    bigFont.setPointSizeF(19.0);
    m_liveLabel->setFont(bigFont);
    heroRow->addWidget(m_liveLabel);

    m_airPeakLabel = new QLabel(tr("Air peak: —"), this);
    m_airPeakLabel->setAlignment(Qt::AlignRight | Qt::AlignBottom);
    heroRow->addWidget(m_airPeakLabel, 1);
    root->addLayout(heroRow);

    // 4-column structured metrics row (Peak 1s | Best 3s | Best 5s | Active Avg)
    auto* grid = new QGridLayout();
    grid->setContentsMargins(0, 2, 0, 2);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(2);

    auto makeMetricCol = [&](int col, const QString& caption) -> QLabel* {
        auto* cap = new QLabel(caption, this);
        QFont cf = cap->font();
        cf.setPointSizeF(8.2);
        cap->setFont(cf);
        cap->setObjectName(QStringLiteral("MutedCaption"));
        grid->addWidget(cap, 0, col);

        auto* val = new QLabel(QStringLiteral("—"), this);
        QFont vf = val->font();
        vf.setBold(true);
        val->setFont(vf);
        grid->addWidget(val, 1, col);
        return val;
    };

    m_peak1sVal = makeMetricCol(0, tr("Peak 1s"));
    m_best3sVal = makeMetricCol(1, tr("Best 3s"));
    m_best5sVal = makeMetricCol(2, tr("Best 5s"));
    m_activeAvgVal = makeMetricCol(3, tr("Active Avg"));
    root->addLayout(grid);

    // Footer diagnostic detail line
    m_detailLabel = new QLabel(tr("Missed (seq gaps): —   |   RSSI: —   |   PHY: —"), this);
    m_detailLabel->setObjectName(QStringLiteral("MutedCaption"));
    m_detailLabel->setWordWrap(true);
    QFont df = m_detailLabel->font();
    df.setPointSizeF(8.5);
    m_detailLabel->setFont(df);
    root->addWidget(m_detailLabel);

    refreshTheme();
}

void DirectionCardWidget::setStats(const DirectionStats& stats) {
    m_lastReliability = stats.reliability;

    m_liveLabel->setText(QStringLiteral("%1 Mbps").arg(stats.liveMbps, 0, 'f', 2));
    m_airPeakLabel->setText(
        stats.peakAirMbps > 0.0
            ? tr("Air peak: %1 Mbps").arg(stats.peakAirMbps, 0, 'f', 2)
            : tr("Air peak: —"));

    m_peak1sVal->setText(stats.peak1sMbps > 0.0
                             ? QStringLiteral("%1 M (@%2s)")
                                   .arg(stats.peak1sMbps, 0, 'f', 2)
                                   .arg(stats.peak1sSec)
                             : QStringLiteral("0.00 M"));
    m_best3sVal->setText(QStringLiteral("%1 M").arg(stats.best3sMbps, 0, 'f', 2));
    m_best5sVal->setText(QStringLiteral("%1 M").arg(stats.best5sMbps, 0, 'f', 2));
    m_activeAvgVal->setText(QStringLiteral("%1 M (%2s)")
                                .arg(stats.activeAvgMbps, 0, 'f', 2)
                                .arg(stats.activeSeconds));

    const QString rssiStr = stats.avgRssi.has_value()
                                ? QStringLiteral("%1 dBm").arg(*stats.avgRssi, 0, 'f', 0)
                                : QStringLiteral("—");
    const QString phyStr = stats.avgPhy.has_value()
                               ? QStringLiteral("%1 Mbps").arg(*stats.avgPhy, 0, 'f', 0)
                               : QStringLiteral("—");

    m_detailLabel->setText(
        tr("Missed (seq gaps): %1% (%2 missed, %3 retries)  |  RSSI: %4  |  PHY: %5")
            .arg(stats.missedPct, 0, 'f', 1)
            .arg(stats.missedFrames)
            .arg(stats.dupFrames)
            .arg(rssiStr, phyStr));

    switch (stats.reliability) {
    case ReliabilityLevel::Good:
        m_badgeLabel->setText(tr("Reliable"));
        break;
    case ReliabilityLevel::Moderate:
        m_badgeLabel->setText(tr("Moderate Loss"));
        break;
    case ReliabilityLevel::Unreliable:
        m_badgeLabel->setText(tr("UNRELIABLE"));
        break;
    case ReliabilityLevel::NoTraffic:
        m_badgeLabel->setText(tr("No traffic"));
        break;
    }
    applyReliabilityBadgeStyle();
}

void DirectionCardWidget::reset() {
    m_lastReliability = ReliabilityLevel::NoTraffic;
    m_liveLabel->setText(QStringLiteral("0.00 Mbps"));
    m_airPeakLabel->setText(tr("Air peak: —"));
    m_peak1sVal->setText(QStringLiteral("—"));
    m_best3sVal->setText(QStringLiteral("—"));
    m_best5sVal->setText(QStringLiteral("—"));
    m_activeAvgVal->setText(QStringLiteral("—"));
    m_detailLabel->setText(tr("Missed (seq gaps): —   |   RSSI: —   |   PHY: —"));
    m_badgeLabel->setText(tr("Waiting"));
    applyReliabilityBadgeStyle();
}

void DirectionCardWidget::refreshTheme() {
    const bool dark = isAppDarkTheme();
    const QString cardBg = dark ? QStringLiteral("#1E293B") : QStringLiteral("#F8FAFC");
    const QString border = dark ? QStringLiteral("#334155") : QStringLiteral("#CBD5E1");
    const QString text = dark ? QStringLiteral("#F1F5F9") : QStringLiteral("#0F172A");
    const QString muted = dark ? QStringLiteral("#94A3B8") : QStringLiteral("#64748B");
    const QString accent =
        (m_direction == Direction::Download)
            ? (dark ? QStringLiteral("#38BDF8") : QStringLiteral("#0284C7"))
            : (dark ? QStringLiteral("#FB923C") : QStringLiteral("#EA580C"));

    setStyleSheet(QStringLiteral("#DirectionCard { background-color: %1; border: 1px solid %2; "
                                 "border-top: 3px solid %3; border-radius: 6px; }"
                                 "#DirectionCard QLabel { color: %4; }"
                                 "#DirectionCard QLabel#MutedCaption { color: %5; }")
                      .arg(cardBg, border, accent, text, muted));

    const QString accentTextCss = QStringLiteral("color: %1;").arg(accent);
    m_titleLabel->setStyleSheet(accentTextCss);
    m_liveLabel->setStyleSheet(accentTextCss);
    m_airPeakLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 9pt;").arg(muted));

    applyReliabilityBadgeStyle();
}

void DirectionCardWidget::applyReliabilityBadgeStyle() {
    const bool dark = isAppDarkTheme();
    QString bg;
    QString fg;
    switch (m_lastReliability) {
    case ReliabilityLevel::Good:
        bg = dark ? QStringLiteral("#14532D") : QStringLiteral("#DCFCE7");
        fg = dark ? QStringLiteral("#86EFAC") : QStringLiteral("#166534");
        break;
    case ReliabilityLevel::Moderate:
        bg = dark ? QStringLiteral("#451A03") : QStringLiteral("#FEF3C7");
        fg = dark ? QStringLiteral("#FBBF24") : QStringLiteral("#92400E");
        break;
    case ReliabilityLevel::Unreliable:
        bg = dark ? QStringLiteral("#450A0A") : QStringLiteral("#FEE2E2");
        fg = dark ? QStringLiteral("#FCA5A5") : QStringLiteral("#991B1B");
        break;
    case ReliabilityLevel::NoTraffic:
        bg = dark ? QStringLiteral("#334155") : QStringLiteral("#E2E8F0");
        fg = dark ? QStringLiteral("#CBD5E1") : QStringLiteral("#475569");
        break;
    }
    m_badgeLabel->setStyleSheet(
        QStringLiteral("padding: 2px 8px; border-radius: 9px; font-weight: bold; font-size: 8.5pt; "
                       "background-color: %1; color: %2;")
            .arg(bg, fg));
}

QString DirectionCardWidget::liveValueText() const {
    return m_liveLabel->text();
}

QString DirectionCardWidget::reliabilityBadgeText() const {
    return m_badgeLabel->text();
}

} // namespace airmeter
