// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/ThroughputGraphWidget.hpp"

#include "ui/ThemeManager.hpp"

#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace airmeter {

namespace {

inline constexpr double kLeftMargin = 58.0;
inline constexpr double kTopMargin = 26.0;
inline constexpr double kBottomMargin = 30.0;
inline constexpr double kRightMarginPlain = 18.0;
inline constexpr double kRightMarginBss = 52.0;

double computeNiceMaxY(double peakVal) noexcept {
    const double target = std::max(5.0, peakVal * 1.18);
    const double exp10 = std::pow(10.0, std::floor(std::log10(target)));
    const double norm = target / exp10;
    double nice = 10.0;
    if (norm <= 1.0) {
        nice = 1.0;
    } else if (norm <= 2.0) {
        nice = 2.0;
    } else if (norm <= 2.5) {
        nice = 2.5;
    } else if (norm <= 5.0) {
        nice = 5.0;
    }
    return nice * exp10;
}

int computeNiceTimeStep(int maxSec) noexcept {
    if (maxSec <= 20) {
        return 2;
    }
    if (maxSec <= 60) {
        return 10;
    }
    if (maxSec <= 120) {
        return 20;
    }
    if (maxSec <= 300) {
        return 30;
    }
    return 60;
}

} // namespace

class ThroughputPlotCanvas : public QWidget {
  public:
    explicit ThroughputPlotCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setMouseTracking(true);
        setMinimumHeight(210);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setSnapshot(const SessionSnapshot& snap, int targetDurationSec) {
        m_snapshot = snap;
        m_targetDurationSec = std::max(0, targetDurationSec);
        m_hasBssData = false;
        for (const auto& b : m_snapshot.bssLoadSeries) {
            if (b.has_value()) {
                m_hasBssData = true;
                break;
            }
        }
        update();
    }

    void clear() {
        m_snapshot = SessionSnapshot{};
        m_hasBssData = false;
        m_hoverActive = false;
        update();
    }

    void setShowBest5s(bool show) {
        m_showBest5s = show;
        update();
    }
    void setShowRawAir(bool show) {
        m_showRawAir = show;
        update();
    }
    void setShowBssLoad(bool show) {
        m_showBssLoad = show;
        update();
    }

    [[nodiscard]] bool showBest5s() const noexcept {
        return m_showBest5s;
    }
    [[nodiscard]] bool showRawAir() const noexcept {
        return m_showRawAir;
    }
    [[nodiscard]] bool showBssLoad() const noexcept {
        return m_showBssLoad;
    }

  protected:
    void mouseMoveEvent(QMouseEvent* event) override {
        m_hoverPos = event->position();
        m_hoverActive = true;
        update();
    }

    void leaveEvent(QEvent* event) override {
        QWidget::leaveEvent(event);
        m_hoverActive = false;
        update();
    }

    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);

        const bool dark = isAppDarkTheme();
        const QColor outerBg = palette().color(QPalette::Window);
        const QColor canvasBg = dark ? QColor(0x0B, 0x12, 0x20) : QColor(0xFF, 0xFF, 0xFF);
        const QColor gridColor = dark ? QColor(0x1E, 0x29, 0x3B) : QColor(0xE2, 0xE8, 0xF0);
        const QColor borderColor = dark ? QColor(0x33, 0x41, 0x55) : QColor(0xCB, 0xD5, 0xE1);
        const QColor axisText = dark ? QColor(0x94, 0xA3, 0xB8) : QColor(0x47, 0x55, 0x69);

        const QColor dlColor = dark ? QColor(0x38, 0xBD, 0xF8) : QColor(0x02, 0x84, 0xC7);
        const QColor ulColor = dark ? QColor(0xFB, 0x92, 0x3C) : QColor(0xEA, 0x58, 0x0C);
        const QColor bssColor = dark ? QColor(0xA7, 0x8B, 0xFA) : QColor(0x7C, 0x3A, 0xED);

        painter.fillRect(rect(), outerBg);

        const bool drawBssAxis = m_showBssLoad && m_hasBssData;
        const double rightMargin = drawBssAxis ? kRightMarginBss : kRightMarginPlain;
        const QRectF plot(
            kLeftMargin, kTopMargin,
            std::max(100.0, static_cast<double>(width()) - kLeftMargin - rightMargin),
            std::max(80.0, static_cast<double>(height()) - kTopMargin - kBottomMargin));

        // Rounded plot card background
        QPainterPath bgPath;
        bgPath.addRoundedRect(plot, 6.0, 6.0);
        painter.fillPath(bgPath, canvasBg);

        // Compute axis bounds
        const int lastSec = m_snapshot.times.empty() ? 0 : m_snapshot.times.back();
        const int baseSpan = m_targetDurationSec > 0 ? m_targetDurationSec : 60;
        const int maxXSec = std::max({10, baseSpan, lastSec + 1});

        double peakY = 0.0;
        for (double v : m_snapshot.dlSeries) {
            peakY = std::max(peakY, v);
        }
        for (double v : m_snapshot.ulSeries) {
            peakY = std::max(peakY, v);
        }
        if (m_showRawAir) {
            for (double v : m_snapshot.dlAirSeries) {
                peakY = std::max(peakY, v);
            }
            for (double v : m_snapshot.ulAirSeries) {
                peakY = std::max(peakY, v);
            }
        }
        const double maxY = computeNiceMaxY(peakY);

        auto xForSec = [&](double sec) -> double {
            return plot.left() + (sec / static_cast<double>(maxXSec)) * plot.width();
        };
        auto yForMbps = [&](double mbps) -> double {
            const double clamped = std::clamp(mbps, 0.0, maxY);
            return plot.bottom() - (clamped / maxY) * plot.height();
        };
        auto yForPct = [&](double pct) -> double {
            const double clamped = std::clamp(pct, 0.0, 100.0);
            return plot.bottom() - (clamped / 100.0) * plot.height();
        };

        // Horizontal gridlines & left Y-axis labels
        QFont axisFont = font();
        axisFont.setPointSizeF(8.5);
        painter.setFont(axisFont);

        constexpr int kHorizontalTicks = 5;
        for (int i = 0; i <= kHorizontalTicks; ++i) {
            const double val = (maxY * static_cast<double>(i)) / static_cast<double>(kHorizontalTicks);
            const double y = yForMbps(val);

            painter.setPen(QPen(gridColor, 1.0, (i == 0) ? Qt::SolidLine : Qt::DashLine));
            painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

            painter.setPen(axisText);
            const QString lbl =
                (maxY >= 20.0) ? QString::number(val, 'f', 0) : QString::number(val, 'f', 1);
            painter.drawText(QRectF(4.0, y - 9.0, kLeftMargin - 10.0, 18.0),
                             Qt::AlignRight | Qt::AlignVCenter, lbl);

            if (drawBssAxis) {
                const int pct = (100 * i) / kHorizontalTicks;
                painter.setPen(bssColor);
                painter.drawText(QRectF(plot.right() + 6.0, y - 9.0, rightMargin - 8.0, 18.0),
                                 Qt::AlignLeft | Qt::AlignVCenter,
                                 QStringLiteral("%1%").arg(pct));
            }
        }

        // Left Y-axis title ("Mbps") & optional right Y-axis title ("BSS %")
        painter.save();
        painter.setPen(axisText);
        QFont unitFont = axisFont;
        unitFont.setBold(true);
        painter.setFont(unitFont);
        painter.drawText(QRectF(4.0, 1.0, kLeftMargin - 10.0, 14.0),
                         Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("Mbps"));
        if (drawBssAxis) {
            painter.setPen(bssColor);
            painter.drawText(QRectF(plot.right() + 6.0, 1.0, rightMargin - 6.0, 14.0),
                             Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("BSS %"));
        }
        painter.restore();

        // Vertical gridlines & X-axis labels
        const int stepSec = computeNiceTimeStep(maxXSec);
        for (int s = 0; s <= maxXSec; s += stepSec) {
            const double x = xForSec(static_cast<double>(s));
            painter.setPen(QPen(gridColor, 1.0, Qt::DotLine));
            painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));

            painter.setPen(axisText);
            painter.drawText(QRectF(x - 24.0, plot.bottom() + 4.0, 48.0, 18.0), Qt::AlignCenter,
                             QStringLiteral("%1s").arg(s));
        }

        // Clip data curves inside plot area
        painter.save();
        painter.setClipPath(bgPath);

        if (m_snapshot.times.empty()) {
            painter.setPen(axisText);
            QFont emptyFont = font();
            emptyFont.setPointSizeF(10.0);
            painter.setFont(emptyFont);
            painter.drawText(plot, Qt::AlignCenter,
                             tr("Select a router above and click START (or open a .pcap / .json "
                                "replay via Ctrl+O) to visualize live passive throughput."));
        } else {
            auto drawFilledSeries = [&](const std::vector<double>& series, const QColor& col,
                                        bool filled, double penWidth, Qt::PenStyle style) {
                if (series.empty()) {
                    return;
                }
                QPainterPath linePath;
                QPainterPath fillPath;
                const std::size_t n = std::min(m_snapshot.times.size(), series.size());
                for (std::size_t i = 0; i < n; ++i) {
                    const QPointF pt(xForSec(static_cast<double>(m_snapshot.times[i])),
                                     yForMbps(series[i]));
                    if (i == 0U) {
                        linePath.moveTo(pt);
                        if (filled) {
                            fillPath.moveTo(pt.x(), plot.bottom());
                            fillPath.lineTo(pt);
                        }
                    } else {
                        linePath.lineTo(pt);
                        if (filled) {
                            fillPath.lineTo(pt);
                        }
                    }
                    if (i + 1U == n && filled) {
                        fillPath.lineTo(pt.x(), plot.bottom());
                        fillPath.closeSubpath();
                    }
                }

                if (filled && n >= 2U) {
                    QLinearGradient grad(plot.topLeft(), plot.bottomLeft());
                    QColor topC = col;
                    topC.setAlpha(dark ? 54 : 46);
                    QColor botC = col;
                    botC.setAlpha(4);
                    grad.setColorAt(0.0, topC);
                    grad.setColorAt(1.0, botC);
                    painter.fillPath(fillPath, grad);
                }

                painter.setPen(QPen(col, penWidth, style, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(linePath);

                if (n == 1U) {
                    const QPointF pt(xForSec(static_cast<double>(m_snapshot.times[0])),
                                     yForMbps(series[0]));
                    painter.setBrush(col);
                    painter.setPen(Qt::NoPen);
                    painter.drawEllipse(pt, 3.5, 3.5);
                }
            };

            // Optional Raw 802.11 Air rate curves
            if (m_showRawAir) {
                QColor dlAirCol = dlColor;
                dlAirCol.setAlpha(150);
                QColor ulAirCol = ulColor;
                ulAirCol.setAlpha(150);
                drawFilledSeries(m_snapshot.dlAirSeries, dlAirCol, false, 1.3, Qt::DashLine);
                drawFilledSeries(m_snapshot.ulAirSeries, ulAirCol, false, 1.3, Qt::DashLine);
            }

            // Optional BSS Load % curve (right Y-axis)
            if (drawBssAxis) {
                QPainterPath bssPath;
                bool started = false;
                const std::size_t n =
                    std::min(m_snapshot.times.size(), m_snapshot.bssLoadSeries.size());
                for (std::size_t i = 0; i < n; ++i) {
                    if (!m_snapshot.bssLoadSeries[i].has_value()) {
                        started = false;
                        continue;
                    }
                    const QPointF pt(xForSec(static_cast<double>(m_snapshot.times[i])),
                                     yForPct(*m_snapshot.bssLoadSeries[i]));
                    if (!started) {
                        bssPath.moveTo(pt);
                        started = true;
                    } else {
                        bssPath.lineTo(pt);
                    }
                }
                QColor bssPenCol = bssColor;
                bssPenCol.setAlpha(180);
                painter.setPen(QPen(bssPenCol, 1.4, Qt::DotLine, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(bssPath);
            }

            // Primary Estimated Download & Upload curves
            drawFilledSeries(m_snapshot.dlSeries, dlColor, true, 2.2, Qt::SolidLine);
            drawFilledSeries(m_snapshot.ulSeries, ulColor, true, 2.2, Qt::SolidLine);

            // Best 5s reference dashed lines
            if (m_showBest5s) {
                auto drawBestLine = [&](double mbps, const QColor& col, const QString& prefix) {
                    if (mbps < 0.5) {
                        return;
                    }
                    const double y = yForMbps(mbps);
                    QColor lineCol = col;
                    lineCol.setAlpha(175);
                    painter.setPen(QPen(lineCol, 1.2, Qt::DashLine));
                    painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));

                    const QString tag = QStringLiteral("%1 %2 M").arg(prefix).arg(mbps, 0, 'f', 1);
                    QFont tagFont = axisFont;
                    tagFont.setBold(true);
                    painter.setFont(tagFont);
                    const QFontMetrics fm(tagFont);
                    const double tw = static_cast<double>(fm.horizontalAdvance(tag)) + 10.0;
                    const double ty = std::clamp(y - 17.0, plot.top() + 3.0, plot.bottom() - 18.0);
                    const QRectF pill(plot.right() - tw - 6.0, ty, tw, 16.0);
                    QColor pillBg = canvasBg;
                    pillBg.setAlpha(215);
                    painter.fillRect(pill, pillBg);
                    painter.setPen(col);
                    painter.drawText(pill, Qt::AlignCenter, tag);
                };
                drawBestLine(m_snapshot.dlStats.best5sMbps, dlColor, QStringLiteral("DL 5s"));
                drawBestLine(m_snapshot.ulStats.best5sMbps, ulColor, QStringLiteral("UL 5s"));
            }

            // Interactive Hover Crosshair + Floating Tooltip
            if (m_hoverActive && plot.contains(m_hoverPos)) {
                const double secFloat =
                    ((m_hoverPos.x() - plot.left()) / plot.width()) * static_cast<double>(maxXSec);
                const int nearestSec =
                    std::clamp(static_cast<int>(std::lround(secFloat)), m_snapshot.times.front(),
                               m_snapshot.times.back());

                // Find index matching nearestSec
                std::size_t idx = 0;
                int bestDiff = std::abs(m_snapshot.times[0] - nearestSec);
                for (std::size_t i = 1; i < m_snapshot.times.size(); ++i) {
                    const int diff = std::abs(m_snapshot.times[i] - nearestSec);
                    if (diff < bestDiff) {
                        bestDiff = diff;
                        idx = i;
                    }
                }

                const int s = m_snapshot.times[idx];
                const double cx = xForSec(static_cast<double>(s));
                const double dlVal = m_snapshot.dlSeries[idx];
                const double ulVal = m_snapshot.ulSeries[idx];
                const double dlAir = m_snapshot.dlAirSeries[idx];
                const double ulAir = m_snapshot.ulAirSeries[idx];

                QColor guideColor = axisText;
                guideColor.setAlpha(150);
                painter.setPen(QPen(guideColor, 1.0, Qt::DashLine));
                painter.drawLine(QPointF(cx, plot.top()), QPointF(cx, plot.bottom()));

                auto drawMarker = [&](double val, const QColor& col) {
                    const QPointF pt(cx, yForMbps(val));
                    painter.setPen(QPen(canvasBg, 2.0));
                    painter.setBrush(col);
                    painter.drawEllipse(pt, 4.5, 4.5);
                };
                drawMarker(dlVal, dlColor);
                drawMarker(ulVal, ulColor);

                QStringList tipLines;
                tipLines.append(QStringLiteral("t = %1 s").arg(s));
                QString dlLine = QStringLiteral("DL: %1 Mbps  (Air %2)")
                                     .arg(dlVal, 0, 'f', 2)
                                     .arg(dlAir, 0, 'f', 2);
                QString ulLine = QStringLiteral("UL: %1 Mbps  (Air %2)")
                                     .arg(ulVal, 0, 'f', 2)
                                     .arg(ulAir, 0, 'f', 2);

                const auto bIt = m_snapshot.selectedBuckets.find(s);
                if (bIt != m_snapshot.selectedBuckets.end()) {
                    const SecondBucket& b = bIt->second;
                    if (const auto phy = b.avgDlPhy(); phy.has_value()) {
                        dlLine += QStringLiteral("  PHY %1M").arg(*phy, 0, 'f', 0);
                    }
                    if (const auto rssi = b.avgDlRssi(); rssi.has_value()) {
                        dlLine += QStringLiteral("  %1 dBm").arg(*rssi, 0, 'f', 0);
                    }
                    if (const auto phy = b.avgUlPhy(); phy.has_value()) {
                        ulLine += QStringLiteral("  PHY %1M").arg(*phy, 0, 'f', 0);
                    }
                    if (const auto rssi = b.avgUlRssi(); rssi.has_value()) {
                        ulLine += QStringLiteral("  %1 dBm").arg(*rssi, 0, 'f', 0);
                    }
                }
                tipLines.append(dlLine);
                tipLines.append(ulLine);
                if (idx < m_snapshot.bssLoadSeries.size() &&
                    m_snapshot.bssLoadSeries[idx].has_value()) {
                    tipLines.append(
                        QStringLiteral("BSS Load: %1%")
                            .arg(*m_snapshot.bssLoadSeries[idx], 0, 'f', 0));
                }

                QFont tipFont = font();
                tipFont.setPointSizeF(8.5);
                painter.setFont(tipFont);
                const QFontMetrics fm(tipFont);
                int maxLineW = 0;
                for (const QString& ln : tipLines) {
                    maxLineW = std::max(maxLineW, fm.horizontalAdvance(ln));
                }
                const int lineH = fm.height() + 3;
                const double boxW = static_cast<double>(maxLineW) + 18.0;
                const double boxH = static_cast<double>(lineH * tipLines.size()) + 12.0;
                double boxX = cx + 12.0;
                if (boxX + boxW > plot.right() - 6.0) {
                    boxX = cx - boxW - 12.0;
                }
                boxX = std::max(plot.left() + 6.0, boxX);
                const double boxY = plot.top() + 8.0;

                const QRectF tipRect(boxX, boxY, boxW, boxH);
                QColor tipBg = dark ? QColor(0x1E, 0x29, 0x3B, 238) : QColor(0xFF, 0xFF, 0xFF, 240);
                painter.setPen(QPen(borderColor, 1.0));
                painter.setBrush(tipBg);
                painter.drawRoundedRect(tipRect, 6.0, 6.0);

                double ty = boxY + 6.0;
                for (int i = 0; i < tipLines.size(); ++i) {
                    if (i == 0) {
                        QFont boldTip = tipFont;
                        boldTip.setBold(true);
                        painter.setFont(boldTip);
                        painter.setPen(palette().color(QPalette::Text));
                    } else if (i == 1) {
                        painter.setFont(tipFont);
                        painter.setPen(dlColor);
                    } else if (i == 2) {
                        painter.setFont(tipFont);
                        painter.setPen(ulColor);
                    } else {
                        painter.setFont(tipFont);
                        painter.setPen(bssColor);
                    }
                    painter.drawText(QRectF(boxX + 9.0, ty, boxW - 18.0, lineH),
                                     Qt::AlignLeft | Qt::AlignVCenter, tipLines[i]);
                    ty += static_cast<double>(lineH);
                }
            }
        }

        painter.restore();

        // Crisp outer plot border
        painter.setPen(QPen(borderColor, 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(bgPath);
    }

  private:
    SessionSnapshot m_snapshot;
    int m_targetDurationSec = 60;
    bool m_hasBssData = false;
    bool m_showBest5s = true;
    bool m_showRawAir = false;
    bool m_showBssLoad = true;
    bool m_hoverActive = false;
    QPointF m_hoverPos;
};

ThroughputGraphWidget::ThroughputGraphWidget(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    auto* header = new QHBoxLayout();
    header->setContentsMargins(4, 2, 4, 0);
    header->setSpacing(8);

    m_titleLabel = new QLabel(tr("Live Passive Throughput (1-second buckets)"), this);
    QFont tf = m_titleLabel->font();
    tf.setBold(true);
    m_titleLabel->setFont(tf);
    header->addWidget(m_titleLabel);

    m_legendLabel = new QLabel(this);
    m_legendLabel->setTextFormat(Qt::RichText);
    header->addWidget(m_legendLabel, 1);

    auto makeToggle = [&](const QString& label, bool checked, const QString& tip) {
        auto* btn = new QToolButton(this);
        btn->setText(label);
        btn->setCheckable(true);
        btn->setChecked(checked);
        btn->setToolTip(tip);
        header->addWidget(btn);
        return btn;
    };

    m_best5Btn = makeToggle(tr("Best 5s"), true, tr("Show Best 5-second reference lines"));
    m_rawAirBtn = makeToggle(tr("Raw Air"), false,
                             tr("Overlay raw 802.11 over-the-air Mbps before overhead subtraction"));
    m_bssLoadBtn =
        makeToggle(tr("BSS Load %"), true, tr("Overlay router BSS Load channel utilization %"));

    layout->addLayout(header);

    m_canvas = new ThroughputPlotCanvas(this);
    layout->addWidget(m_canvas, 1);

    connect(m_best5Btn, &QToolButton::toggled, m_canvas, &ThroughputPlotCanvas::setShowBest5s);
    connect(m_rawAirBtn, &QToolButton::toggled, m_canvas, &ThroughputPlotCanvas::setShowRawAir);
    connect(m_bssLoadBtn, &QToolButton::toggled, m_canvas, &ThroughputPlotCanvas::setShowBssLoad);

    refreshTheme();
}

void ThroughputGraphWidget::setSnapshot(const SessionSnapshot& snapshot, int targetDurationSec) {
    m_canvas->setSnapshot(snapshot, targetDurationSec);
}

void ThroughputGraphWidget::clear() {
    m_canvas->clear();
}

void ThroughputGraphWidget::refreshTheme() {
    const bool dark = isAppDarkTheme();
    const QString dlHex = dark ? QStringLiteral("#38BDF8") : QStringLiteral("#0284C7");
    const QString ulHex = dark ? QStringLiteral("#FB923C") : QStringLiteral("#EA580C");
    const QString bssHex = dark ? QStringLiteral("#A78BFA") : QStringLiteral("#7C3AED");
    m_legendLabel->setText(
        QStringLiteral("&nbsp;&nbsp;<span style='color:%1;'><b>&#9679;</b></span> Download"
                       "&nbsp;&nbsp;&nbsp;<span style='color:%2;'><b>&#9679;</b></span> Upload"
                       "&nbsp;&nbsp;&nbsp;<span style='color:%3;'><b>&#9679;</b></span> BSS Load")
            .arg(dlHex, ulHex, bssHex));
    m_canvas->update();
}

bool ThroughputGraphWidget::showBest5s() const noexcept {
    return m_canvas->showBest5s();
}

bool ThroughputGraphWidget::showRawAir() const noexcept {
    return m_canvas->showRawAir();
}

bool ThroughputGraphWidget::showBssLoad() const noexcept {
    return m_canvas->showBssLoad();
}

} // namespace airmeter
