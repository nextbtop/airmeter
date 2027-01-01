// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/DiagnosticsDrawer.hpp"

#include <QFont>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace airmeter {

namespace {

QLabel* makeVal(QWidget* parent, bool mono = false) {
    auto* lbl = new QLabel(QStringLiteral("—"), parent);
    lbl->setWordWrap(true);
    lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (mono) {
        lbl->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    return lbl;
}

QString formatMegabytes(std::uint64_t bytes) {
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 100.0) {
        return QString::number(mb, 'f', 1);
    }
    return QString::number(mb, 'f', 2);
}

} // namespace

DiagnosticsDrawer::DiagnosticsDrawer(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(330);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* headerFrame = new QFrame(this);
    headerFrame->setFrameShape(QFrame::StyledPanel);
    auto* headerLayout = new QHBoxLayout(headerFrame);
    headerLayout->setContentsMargins(10, 6, 6, 6);

    auto* title = new QLabel(tr("Devices & Diagnostics"), headerFrame);
    QFont tf = title->font();
    tf.setBold(true);
    title->setFont(tf);
    headerLayout->addWidget(title, 1);

    auto* closeBtn = new QToolButton(headerFrame);
    closeBtn->setText(QStringLiteral("×"));
    closeBtn->setToolTip(tr("Hide Diagnostics Drawer (Ctrl+I)"));
    closeBtn->setAutoRaise(true);
    connect(closeBtn, &QToolButton::clicked, this, &DiagnosticsDrawer::closeRequested);
    headerLayout->addWidget(closeBtn);
    outer->addWidget(headerFrame);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto* content = new QWidget(scroll);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(10, 10, 10, 10);
    contentLayout->setSpacing(10);

    // --- Section 1: Observed Client Devices ---
    auto* devGroup = new QGroupBox(tr("Observed Devices (click to track)"), content);
    auto* devLayout = new QVBoxLayout(devGroup);
    devLayout->setSpacing(6);

    m_devicesTable = new QTableWidget(0, 4, devGroup);
    m_devicesTable->setHorizontalHeaderLabels({tr("MAC"), tr("Vendor"), tr("DL"), tr("UL")});
    QFont tableFont = m_devicesTable->font();
    tableFont.setPointSizeF(8.5);
    m_devicesTable->setFont(tableFont);
    m_devicesTable->verticalHeader()->hide();
    m_devicesTable->verticalHeader()->setDefaultSectionSize(22);
    m_devicesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_devicesTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_devicesTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_devicesTable->setAlternatingRowColors(true);
    m_devicesTable->setWordWrap(false);
    auto* hdr = m_devicesTable->horizontalHeader();
    hdr->setStretchLastSection(false);
    hdr->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    hdr->setSectionResizeMode(1, QHeaderView::Stretch);
    hdr->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    hdr->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_devicesTable->setMinimumHeight(96);
    m_devicesTable->setMaximumHeight(140);
    connect(m_devicesTable, &QTableWidget::cellClicked, this, [this](int row, int /*col*/) {
        if (const QTableWidgetItem* item = m_devicesTable->item(row, 0)) {
            const QString mac = item->data(Qt::UserRole).toString();
            if (!mac.isEmpty()) {
                emit clientModeRequested(mac);
            }
        }
    });
    devLayout->addWidget(m_devicesTable);

    auto* modeRow = new QHBoxLayout();
    m_autoBtn = new QPushButton(tr("Auto (Busiest)"), devGroup);
    m_allBtn = new QPushButton(tr("All Combined"), devGroup);
    connect(m_autoBtn, &QPushButton::clicked, this,
            [this]() { emit clientModeRequested(QStringLiteral("auto")); });
    connect(m_allBtn, &QPushButton::clicked, this,
            [this]() { emit clientModeRequested(QStringLiteral("all")); });
    modeRow->addWidget(m_autoBtn);
    modeRow->addWidget(m_allBtn);
    devLayout->addLayout(modeRow);
    contentLayout->addWidget(devGroup);

    // --- Section 2: Wi-Fi Adapter Hardware ---
    auto* adapterGroup = new QGroupBox(tr("Wi-Fi Adapter"), content);
    auto* adapterForm = new QFormLayout(adapterGroup);
    adapterForm->setLabelAlignment(Qt::AlignLeft);
    m_ifaceVal = makeVal(adapterGroup, true);
    m_modelVal = makeVal(adapterGroup);
    m_driverVal = makeVal(adapterGroup, true);
    m_monitorVal = makeVal(adapterGroup);
    m_bandsVal = makeVal(adapterGroup);
    m_macVal = makeVal(adapterGroup, true);

    adapterForm->addRow(tr("Interface:"), m_ifaceVal);
    adapterForm->addRow(tr("Model:"), m_modelVal);
    adapterForm->addRow(tr("Driver:"), m_driverVal);
    adapterForm->addRow(tr("Monitor Mode:"), m_monitorVal);
    adapterForm->addRow(tr("Bands:"), m_bandsVal);
    adapterForm->addRow(tr("MAC:"), m_macVal);
    contentLayout->addWidget(adapterGroup);

    // --- Section 3: Radio & Capture Health ---
    auto* radioGroup = new QGroupBox(tr("Radio && Capture Health"), content);
    auto* radioForm = new QFormLayout(radioGroup);
    radioForm->setLabelAlignment(Qt::AlignLeft);
    m_targetVal = makeVal(radioGroup);
    m_channelVal = makeVal(radioGroup);
    m_beaconsVal = makeVal(radioGroup);
    m_bssLoadVal = makeVal(radioGroup);
    m_framesVal = makeVal(radioGroup);
    m_droppedFiltersVal = makeVal(radioGroup);
    m_kernelPcapVal = makeVal(radioGroup);

    radioForm->addRow(tr("Router:"), m_targetVal);
    radioForm->addRow(tr("Channel:"), m_channelVal);
    radioForm->addRow(tr("Beacons / RSSI:"), m_beaconsVal);
    radioForm->addRow(tr("BSS Load:"), m_bssLoadVal);
    radioForm->addRow(tr("Frames Parsed:"), m_framesVal);
    radioForm->addRow(tr("Excluded:"), m_droppedFiltersVal);
    radioForm->addRow(tr("Kernel libpcap:"), m_kernelPcapVal);
    contentLayout->addWidget(radioGroup);

    contentLayout->addStretch(1);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);
}

void DiagnosticsDrawer::setInterfaceInfo(const InterfaceInfo& iface) {
    if (iface.name.isEmpty()) {
        m_ifaceVal->setText(QStringLiteral("—"));
        m_modelVal->setText(tr("No Wi-Fi adapter detected"));
        m_driverVal->setText(QStringLiteral("—"));
        m_monitorVal->setText(QStringLiteral("—"));
        m_bandsVal->setText(QStringLiteral("—"));
        m_macVal->setText(QStringLiteral("—"));
        return;
    }

    m_ifaceVal->setText(iface.busType.isEmpty()
                            ? iface.name
                            : QStringLiteral("%1 (%2)").arg(iface.name, iface.busType));
    m_modelVal->setText(iface.hardwareModel.isEmpty() ? tr("Unknown") : iface.hardwareModel);
    m_driverVal->setText(iface.driver.isEmpty() ? tr("unknown") : iface.driver);
    m_monitorVal->setText(iface.supportsMonitorMode ? tr("Supported") : tr("Not Supported"));

    QStringList bands;
    if (iface.supports24GHz) {
        bands.append(QStringLiteral("2.4 GHz"));
    }
    if (iface.supports5GHz) {
        bands.append(QStringLiteral("5 GHz"));
    }
    if (iface.supports6GHz) {
        bands.append(QStringLiteral("6 GHz"));
    }
    m_bandsVal->setText(bands.isEmpty() ? QStringLiteral("—") : bands.join(QStringLiteral(", ")));
    m_macVal->setText(iface.macAddress.isEmpty() ? QStringLiteral("—") : iface.macAddress);
}

void DiagnosticsDrawer::setSessionSnapshot(const SessionSnapshot& snap,
                                           const SessionMetadata& meta) {
    // Populate observed devices table
    m_devicesTable->setRowCount(static_cast<int>(snap.clients.size()));
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(8.3);

    for (std::size_t i = 0; i < snap.clients.size(); ++i) {
        const ClientSummary& c = snap.clients[i];
        const int row = static_cast<int>(i);

        auto* macItem = new QTableWidgetItem(c.mac);
        macItem->setData(Qt::UserRole, c.mac);
        macItem->setFont(mono);
        if (c.mac == snap.activeClientMac) {
            QFont boldMono = mono;
            boldMono.setBold(true);
            macItem->setFont(boldMono);
        }

        const QString vendorStr =
            c.isRandomizedMac ? tr("Randomized")
                              : (c.vendor.isEmpty() ? QStringLiteral("—") : c.vendor);
        auto* vendorItem = new QTableWidgetItem(vendorStr);
        if (c.isRandomizedMac) {
            QFont itFont = vendorItem->font();
            itFont.setItalic(true);
            vendorItem->setFont(itFont);
        }

        auto* dlItem = new QTableWidgetItem(formatMegabytes(c.dlBytes));
        dlItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto* ulItem = new QTableWidgetItem(formatMegabytes(c.ulBytes));
        ulItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);

        m_devicesTable->setItem(row, 0, macItem);
        m_devicesTable->setItem(row, 1, vendorItem);
        m_devicesTable->setItem(row, 2, dlItem);
        m_devicesTable->setItem(row, 3, ulItem);
    }

    const QString routerText =
        snap.resolvedSsid.isEmpty()
            ? (snap.resolvedBssid.isEmpty() ? QStringLiteral("—") : snap.resolvedBssid)
            : QStringLiteral("%1 (%2)").arg(snap.resolvedSsid, snap.resolvedBssid);
    m_targetVal->setText(routerText);

    if (meta.channel > 0) {
        QString chText = QStringLiteral("Ch %1").arg(meta.channel);
        if (!meta.widthDisplay.isEmpty()) {
            chText += QStringLiteral(" · %1").arg(meta.widthDisplay);
        }
        if (meta.frequencyMHz > 0) {
            chText += QStringLiteral(" (%1 MHz)").arg(meta.frequencyMHz);
        }
        m_channelVal->setText(chText);
    } else if (!meta.captureMode.isEmpty()) {
        m_channelVal->setText(meta.captureMode);
    } else {
        m_channelVal->setText(QStringLiteral("—"));
    }

    QString bcnText = QString::number(snap.beacons);
    if (snap.apBeaconRssi.has_value()) {
        bcnText += QStringLiteral("  (%1 dBm)").arg(*snap.apBeaconRssi, 0, 'f', 0);
    }
    m_beaconsVal->setText(bcnText);

    m_bssLoadVal->setText(snap.latestBssLoadPct.has_value()
                              ? QStringLiteral("%1%").arg(*snap.latestBssLoadPct, 0, 'f', 0)
                              : QStringLiteral("N/A"));

    m_framesVal->setText(QString::number(snap.totalFramesParsed));
    m_droppedFiltersVal->setText(
        tr("%1 bad-FCS, %2 EAPOL").arg(snap.badFcsDropped).arg(snap.eapolDropped));
}

void DiagnosticsDrawer::setKernelStats(std::uint32_t received, std::uint32_t dropped) {
    const double dropPct =
        received > 0U ? (100.0 * static_cast<double>(dropped) / static_cast<double>(received)) : 0.0;
    m_kernelPcapVal->setText(tr("%1 recv, %2 dropped (%3%)")
                                 .arg(received)
                                 .arg(dropped)
                                 .arg(dropPct, 0, 'f', 2));
}

void DiagnosticsDrawer::clearSession() {
    m_devicesTable->setRowCount(0);
    m_targetVal->setText(QStringLiteral("—"));
    m_channelVal->setText(QStringLiteral("—"));
    m_beaconsVal->setText(QStringLiteral("—"));
    m_bssLoadVal->setText(QStringLiteral("—"));
    m_framesVal->setText(QStringLiteral("—"));
    m_droppedFiltersVal->setText(QStringLiteral("—"));
    m_kernelPcapVal->setText(QStringLiteral("—"));
}

int DiagnosticsDrawer::observedDeviceRowCount() const {
    return m_devicesTable->rowCount();
}

} // namespace airmeter
