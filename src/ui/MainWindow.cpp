// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/MainWindow.hpp"

#include "airmeter/Version.hpp"
#include "backend/AdapterDiagnostics.hpp"
#include "backend/ReplayController.hpp"
#include "core/AppInfo.hpp"
#include "core/export/ReportExporter.hpp"
#include "core/oui/OuiDatabase.hpp"
#include "ui/DiagnosticsDrawer.hpp"
#include "ui/DirectionCardWidget.hpp"
#include "ui/NoticeBanner.hpp"
#include "ui/RouterFilterProxyModel.hpp"
#include "ui/RouterTableModel.hpp"
#include "ui/ScanToggleButton.hpp"
#include "ui/SignalBarDelegate.hpp"
#include "ui/ThroughputGraphWidget.hpp"
#include "ui/UiIcons.hpp"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace airmeter {

namespace {

struct WidthOption {
    const char* label;
    const char* code;
};

constexpr WidthOption kWidthOptions[] = {
    {"20 MHz", "HT20"},
    {"40 MHz (auto)", "HT40"},
    {"40 MHz (+)", "HT40+"},
    {"40 MHz (-)", "HT40-"},
    {"80 MHz", "80"},
    {"160 MHz", "160"},
    {"320 MHz", "320"},
};

QString sanitizeFilenamePart(const QString& raw) {
    QString out = raw;
    out.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("_"));
    while (out.startsWith(u'_')) {
        out.remove(0, 1);
    }
    while (out.endsWith(u'_')) {
        out.chop(1);
    }
    return out.isEmpty() ? QStringLiteral("wifi") : out;
}

} // namespace

MainWindow::MainWindow(QWidget* parent, bool persistSettings, bool autoRefreshHardware)
    : QMainWindow(parent), m_persistSettings(persistSettings),
      m_nlReader(&OuiDatabase::instance(), this), m_dbusTrigger(this),
      m_captureController(&OuiDatabase::instance(), this) {
    setWindowTitle(QStringLiteral("%1 — Passive Wi-Fi Throughput Meter").arg(appDisplayTitle()));
    setWindowIcon(makeAppIcon());
    resize(1260, 760);
    setMinimumSize(920, 580);

    setupMenus();
    setupToolbar();
    setupCentralLayout();
    setupStatusBar();
    setupShortcuts();
    wireBackendSignals();

    if (m_persistSettings) {
        loadSettings();
    } else {
        refreshToolbarIcons();
        refreshDynamicStyles();
    }

    if (autoRefreshHardware) {
        m_nlReader.initialize();
        QTimer::singleShot(80, this, [this]() { refreshInterfaces(true); });
    }
}

MainWindow::~MainWindow() {
    if (m_persistSettings) {
        saveSettings();
    }
}

void MainWindow::setupMenus() {
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));

    QAction* openReplay = fileMenu->addAction(tr("&Open Replay (.pcap / .json)..."));
    openReplay->setShortcut(QKeySequence::Open);
    connect(openReplay, &QAction::triggered, this, &MainWindow::openReplayDialog);

    fileMenu->addSeparator();

    m_exportTxtAction = fileMenu->addAction(tr("Save &Report (.txt)..."));
    m_exportTxtAction->setShortcut(QKeySequence::Save);
    m_exportTxtAction->setEnabled(false);
    connect(m_exportTxtAction, &QAction::triggered, this, &MainWindow::exportTextDialog);

    m_exportCsvAction = fileMenu->addAction(tr("Export &CSV..."));
    m_exportCsvAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C));
    m_exportCsvAction->setEnabled(false);
    connect(m_exportCsvAction, &QAction::triggered, this, &MainWindow::exportCsvDialog);

    m_exportJsonAction = fileMenu->addAction(tr("Save Session &JSON..."));
    m_exportJsonAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    m_exportJsonAction->setEnabled(false);
    connect(m_exportJsonAction, &QAction::triggered, this, [this]() { exportJsonDialog(false); });

    m_exportAnonJsonAction = fileMenu->addAction(tr("Save &Anonymized JSON..."));
    m_exportAnonJsonAction->setEnabled(false);
    connect(m_exportAnonJsonAction, &QAction::triggered, this,
            [this]() { exportJsonDialog(true); });

    fileMenu->addSeparator();

    QAction* quitAct = fileMenu->addAction(tr("&Quit"));
    quitAct->setShortcut(QKeySequence::Quit);
    connect(quitAct, &QAction::triggered, this, &QWidget::close);

    QMenu* captureMenu = menuBar()->addMenu(tr("&Capture"));
    QAction* startStopAct = captureMenu->addAction(tr("Start / Stop Capture"));
    startStopAct->setShortcut(QKeySequence(Qt::Key_F5));
    connect(startStopAct, &QAction::triggered, this, [this]() {
        if (m_captureToggleBtn->isEnabled()) {
            m_captureToggleBtn->click();
        }
    });

    m_scanAction = captureMenu->addAction(tr("&Scan Routers"));
    m_scanAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    connect(m_scanAction, &QAction::triggered, this, &MainWindow::triggerRouterScan);

    captureMenu->addSeparator();
    QAction* restoreAct = captureMenu->addAction(tr("Emergency &Restore Wi-Fi"));
    connect(restoreAct, &QAction::triggered, this, &MainWindow::onRestoreWifiClicked);

    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    m_drawerAction = viewMenu->addAction(tr("Devices && &Diagnostics Drawer"));
    m_drawerAction->setCheckable(true);
    m_drawerAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_I));
    connect(m_drawerAction, &QAction::toggled, this, &MainWindow::setDiagnosticsVisible);

    viewMenu->addSeparator();
    QMenu* themeMenu = viewMenu->addMenu(tr("&Theme"));
    m_themeActionGroup = new QActionGroup(this);
    m_themeActionGroup->setExclusive(true);

    auto addThemeOption = [&](const QString& label, AppTheme theme) {
        QAction* act = themeMenu->addAction(label);
        act->setCheckable(true);
        act->setData(static_cast<int>(theme));
        m_themeActionGroup->addAction(act);
        connect(act, &QAction::triggered, this, [this, theme]() { applyAppTheme(theme); });
    };
    addThemeOption(tr("&System Default"), AppTheme::System);
    addThemeOption(tr("&Light"), AppTheme::Light);
    addThemeOption(tr("&Dark"), AppTheme::Dark);
    syncThemeActions();

    QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
    QAction* shortcutsAct = helpMenu->addAction(tr("&Keyboard Shortcuts"));
    shortcutsAct->setShortcut(QKeySequence(Qt::Key_F1));
    connect(shortcutsAct, &QAction::triggered, this, &MainWindow::showShortcutsDialog);

    QAction* aboutAct = helpMenu->addAction(tr("&About %1").arg(appDisplayTitle()));
    connect(aboutAct, &QAction::triggered, this, &MainWindow::showAboutDialog);
}

void MainWindow::setupToolbar() {
    auto* tb = addToolBar(tr("Controls"));
    tb->setObjectName(QStringLiteral("MainToolBar"));
    tb->setMovable(false);
    tb->setIconSize(QSize(18, 18));

    auto* ifaceLabel = new QLabel(tr(" Adapter: "), tb);
    tb->addWidget(ifaceLabel);

    m_interfaceCombo = new QComboBox(tb);
    m_interfaceCombo->setMinimumWidth(155);
    m_interfaceCombo->setToolTip(
        tr("Select Wi-Fi adapter (supports wlan0, wlp2s0, USB mt76, etc.)"));
    connect(m_interfaceCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::onInterfaceChanged);
    tb->addWidget(m_interfaceCombo);

    m_refreshIfaceBtn = new QToolButton(tb);
    m_refreshIfaceBtn->setToolTip(tr("Refresh Wi-Fi adapters"));
    m_refreshIfaceBtn->setAutoRaise(true);
    connect(m_refreshIfaceBtn, &QToolButton::clicked, this, [this]() { refreshInterfaces(false); });
    tb->addWidget(m_refreshIfaceBtn);

    m_scanRoutersBtn = new QToolButton(tb);
    m_scanRoutersBtn->setText(tr("Scan Routers"));
    m_scanRoutersBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_scanRoutersBtn->setToolTip(
        tr("Scan nearby routers unprivileged via nl80211 / D-Bus (Ctrl+R)"));
    connect(m_scanRoutersBtn, &QToolButton::clicked, this, &MainWindow::triggerRouterScan);
    tb->addWidget(m_scanRoutersBtn);

    tb->addSeparator();

    m_captureToggleBtn = new ScanToggleButton(tb);
    connect(m_captureToggleBtn, &QAbstractButton::toggled, this, &MainWindow::onCaptureToggled);
    tb->addWidget(m_captureToggleBtn);

    tb->addSeparator();

    tb->addWidget(new QLabel(tr(" Duration: "), tb));
    m_durationSpin = new QSpinBox(tb);
    m_durationSpin->setRange(0, 3600);
    m_durationSpin->setValue(60);
    m_durationSpin->setSuffix(tr(" s"));
    m_durationSpin->setSpecialValueText(tr("Manual"));
    m_durationSpin->setToolTip(tr("Capture duration in seconds (0 = Manual stop)"));
    tb->addWidget(m_durationSpin);

    tb->addWidget(new QLabel(tr("  Device: "), tb));
    m_clientCombo = new QComboBox(tb);
    m_clientCombo->setMinimumWidth(190);
    m_clientCombo->addItem(tr("Auto (busiest device)"), QStringLiteral("auto"));
    m_clientCombo->addItem(tr("All devices combined"), QStringLiteral("all"));
    m_clientCombo->setToolTip(
        tr("Track busiest device automatically (handles randomized MACs) or pick an observed client"));
    connect(m_clientCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (idx < 0) {
            return;
        }
        selectClientMode(m_clientCombo->itemData(idx).toString());
    });
    tb->addWidget(m_clientCombo);

    tb->addSeparator();

    m_exportBtn = new QToolButton(tb);
    m_exportBtn->setText(tr("Export"));
    m_exportBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_exportBtn->setPopupMode(QToolButton::InstantPopup);
    m_exportBtn->setEnabled(false);
    auto* exportMenu = new QMenu(m_exportBtn);
    exportMenu->addAction(m_exportTxtAction);
    exportMenu->addAction(m_exportCsvAction);
    exportMenu->addAction(m_exportJsonAction);
    exportMenu->addAction(m_exportAnonJsonAction);
    m_exportBtn->setMenu(exportMenu);
    tb->addWidget(m_exportBtn);

    m_restoreBtn = new QToolButton(tb);
    m_restoreBtn->setText(tr("Restore Wi-Fi"));
    m_restoreBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_restoreBtn->setToolTip(tr(
        "Emergency safety net: remove airmon0 and restore managed Wi-Fi (automatic on normal stop)"));
    connect(m_restoreBtn, &QToolButton::clicked, this, &MainWindow::onRestoreWifiClicked);
    tb->addWidget(m_restoreBtn);

    m_drawerBtn = new QToolButton(tb);
    m_drawerBtn->setText(tr("Diagnostics"));
    m_drawerBtn->setCheckable(true);
    m_drawerBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_drawerBtn->setToolTip(tr("Toggle Observed Devices & Diagnostics Drawer (Ctrl+I)"));
    connect(m_drawerBtn, &QToolButton::toggled, this, &MainWindow::setDiagnosticsVisible);
    tb->addWidget(m_drawerBtn);
}

void MainWindow::setupCentralLayout() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(8, 6, 8, 6);
    rootLayout->setSpacing(6);

    // --- Adapter Hardware Info Strip ---
    m_adapterStrip = new QFrame(central);
    m_adapterStrip->setObjectName(QStringLiteral("AdapterStrip"));
    auto* stripLayout = new QHBoxLayout(m_adapterStrip);
    stripLayout->setContentsMargins(10, 5, 10, 5);
    stripLayout->setSpacing(10);

    m_adapterModelLabel = new QLabel(tr("Detecting Wi-Fi adapter..."), m_adapterStrip);
    QFont modelFont = m_adapterModelLabel->font();
    modelFont.setBold(true);
    m_adapterModelLabel->setFont(modelFont);
    stripLayout->addWidget(m_adapterModelLabel, 1);

    m_adapterDriverBadge = new QLabel(tr("Driver: —"), m_adapterStrip);
    m_adapterBandsBadge = new QLabel(tr("Bands: —"), m_adapterStrip);
    m_adapterMonitorBadge = new QLabel(tr("Monitor: —"), m_adapterStrip);
    stripLayout->addWidget(m_adapterDriverBadge);
    stripLayout->addWidget(m_adapterBandsBadge);
    stripLayout->addWidget(m_adapterMonitorBadge);

    rootLayout->addWidget(m_adapterStrip);

    // --- Notice / Compatibility Banner ---
    m_noticeBanner = new NoticeBanner(central);
    m_noticeBanner->showNotice(
        NoticeSeverity::Info,
        tr("Experimental passive Wi-Fi meter (802.11 frame headers & lengths only — no decryption, "
           "no EAPOL). Measures over-the-air Wi-Fi traffic, NOT the internet link directly."));
    rootLayout->addWidget(m_noticeBanner);

    // --- Outer Horizontal Splitter: Left Main Workspace | Right Collapsible Diagnostics Drawer ---
    m_outerSplitter = new QSplitter(Qt::Horizontal, central);

    m_mainSplitter = new QSplitter(Qt::Vertical, m_outerSplitter);

    // Top Panel: Router Picker + Manual Target Override Bar
    auto* routerPanel = new QWidget(m_mainSplitter);
    auto* routerLayout = new QVBoxLayout(routerPanel);
    routerLayout->setContentsMargins(0, 0, 0, 0);
    routerLayout->setSpacing(6);

    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(6);

    m_searchEdit = new QLineEdit(routerPanel);
    m_searchEdit->setPlaceholderText(
        tr("Filter routers by SSID, BSSID, vendor, model, or channel (Ctrl+F)..."));
    m_searchEdit->setClearButtonEnabled(true);
    filterRow->addWidget(m_searchEdit, 1);

    auto makeBandBtn = [&](const QString& text, WifiBand band) {
        auto* btn = new QToolButton(routerPanel);
        btn->setText(text);
        btn->setCheckable(true);
        btn->setAutoExclusive(true);
        connect(btn, &QToolButton::clicked, this, [this, band]() { updateBandFilterButtons(band); });
        filterRow->addWidget(btn);
        return btn;
    };
    m_bandAllBtn = makeBandBtn(tr("All"), WifiBand::Unknown);
    m_band24Btn = makeBandBtn(tr("2.4 GHz"), WifiBand::Band24GHz);
    m_band5Btn = makeBandBtn(tr("5 GHz"), WifiBand::Band5GHz);
    m_band6Btn = makeBandBtn(tr("6 GHz"), WifiBand::Band6GHz);
    m_bandAllBtn->setChecked(true);

    m_routerCountLabel = new QLabel(tr("0 routers"), routerPanel);
    filterRow->addWidget(m_routerCountLabel);
    routerLayout->addLayout(filterRow);

    m_routerModel = new RouterTableModel(this);
    m_routerProxy = new RouterFilterProxyModel(this);
    m_routerProxy->setSourceModel(m_routerModel);

    connect(m_searchEdit, &QLineEdit::textChanged, m_routerProxy,
            &RouterFilterProxyModel::setSearchText);
    auto updateCount = [this]() {
        m_routerCountLabel->setText(tr("%1 router(s)").arg(m_routerProxy->rowCount()));
    };
    connect(m_routerProxy, &QAbstractItemModel::rowsInserted, this, updateCount);
    connect(m_routerProxy, &QAbstractItemModel::rowsRemoved, this, updateCount);
    connect(m_routerProxy, &QAbstractItemModel::modelReset, this, updateCount);
    connect(m_routerProxy, &QAbstractItemModel::layoutChanged, this, updateCount);

    m_routerTableView = new QTableView(routerPanel);
    m_routerTableView->setModel(m_routerProxy);
    m_routerTableView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_routerTableView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_routerTableView->setAlternatingRowColors(true);
    m_routerTableView->setSortingEnabled(true);
    m_routerTableView->sortByColumn(static_cast<int>(RouterColumn::Signal), Qt::DescendingOrder);
    m_routerTableView->verticalHeader()->hide();
    m_routerTableView->verticalHeader()->setDefaultSectionSize(24);
    m_routerTableView->horizontalHeader()->setStretchLastSection(true);
    m_routerTableView->horizontalHeader()->setHighlightSections(false);
    m_routerTableView->setItemDelegateForColumn(static_cast<int>(RouterColumn::Signal),
                                                new SignalBarDelegate(m_routerTableView));
    m_routerTableView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_routerTableView, &QWidget::customContextMenuRequested, this,
            &MainWindow::showRouterContextMenu);
    connect(m_routerTableView->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &MainWindow::onRouterRowSelected);

    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Ssid), 165);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Bssid), 138);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Signal), 92);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Band), 68);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Channel), 128);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Standard), 76);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::BssLoad), 80);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::Vendor), 145);
    m_routerTableView->setColumnWidth(static_cast<int>(RouterColumn::RouterModel), 115);

    routerLayout->addWidget(m_routerTableView, 1);

    // Compact Manual Target Override Bar
    auto* targetFrame = new QFrame(routerPanel);
    targetFrame->setObjectName(QStringLiteral("TargetBar"));
    auto* targetLayout = new QHBoxLayout(targetFrame);
    targetLayout->setContentsMargins(8, 4, 8, 4);
    targetLayout->setSpacing(8);

    targetLayout->addWidget(new QLabel(tr("Target SSID:"), targetFrame));
    m_ssidEdit = new QLineEdit(targetFrame);
    m_ssidEdit->setPlaceholderText(tr("Click a router above or enter SSID"));
    m_ssidEdit->setMinimumWidth(140);
    targetLayout->addWidget(m_ssidEdit, 1);

    targetLayout->addWidget(new QLabel(tr("BSSID (optional):"), targetFrame));
    m_bssidEdit = new QLineEdit(targetFrame);
    m_bssidEdit->setPlaceholderText(tr("Auto-resolved from beacons"));
    m_bssidEdit->setMinimumWidth(140);
    targetLayout->addWidget(m_bssidEdit);

    targetLayout->addWidget(new QLabel(tr("Band:"), targetFrame));
    m_bandCombo = new QComboBox(targetFrame);
    m_bandCombo->addItem(tr("Auto"), static_cast<int>(WifiBand::Unknown));
    m_bandCombo->addItem(tr("2.4 GHz"), static_cast<int>(WifiBand::Band24GHz));
    m_bandCombo->addItem(tr("5 GHz"), static_cast<int>(WifiBand::Band5GHz));
    m_bandCombo->addItem(tr("6 GHz"), static_cast<int>(WifiBand::Band6GHz));
    connect(m_bandCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::onManualChannelEdited);
    targetLayout->addWidget(m_bandCombo);

    targetLayout->addWidget(new QLabel(tr("Channel:"), targetFrame));
    m_channelSpin = new QSpinBox(targetFrame);
    m_channelSpin->setRange(1, 233);
    m_channelSpin->setValue(11);
    connect(m_channelSpin, qOverload<int>(&QSpinBox::valueChanged), this,
            &MainWindow::onManualChannelEdited);
    targetLayout->addWidget(m_channelSpin);

    targetLayout->addWidget(new QLabel(tr("Width:"), targetFrame));
    m_widthCombo = new QComboBox(targetFrame);
    for (const WidthOption& opt : kWidthOptions) {
        m_widthCombo->addItem(QString::fromLatin1(opt.label), QString::fromLatin1(opt.code));
    }
    connect(m_widthCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
            &MainWindow::onManualChannelEdited);
    targetLayout->addWidget(m_widthCombo);

    routerLayout->addWidget(targetFrame);

    // Bottom Panel: Horizontal Splitter [Live Throughput Graph | Stacked DL & UL Metric Cards]
    // Placing DL & UL cards beside the graph saves ~155 px of vertical height on 14" laptop screens.
    m_meterSplitter = new QSplitter(Qt::Horizontal, m_mainSplitter);
    m_meterSplitter->setChildrenCollapsible(false);

    m_throughputGraph = new ThroughputGraphWidget(m_meterSplitter);
    m_meterSplitter->addWidget(m_throughputGraph);

    auto* cardsPanel = new QWidget(m_meterSplitter);
    cardsPanel->setMinimumWidth(315);
    cardsPanel->setMaximumWidth(460);
    auto* cardsCol = new QVBoxLayout(cardsPanel);
    cardsCol->setContentsMargins(2, 0, 0, 0);
    cardsCol->setSpacing(6);

    m_dlCard = new DirectionCardWidget(DirectionCardWidget::Direction::Download, cardsPanel);
    m_ulCard = new DirectionCardWidget(DirectionCardWidget::Direction::Upload, cardsPanel);
    cardsCol->addWidget(m_dlCard, 1);
    cardsCol->addWidget(m_ulCard, 1);
    m_meterSplitter->addWidget(cardsPanel);

    m_meterSplitter->setStretchFactor(0, 1);
    m_meterSplitter->setStretchFactor(1, 0);
    m_meterSplitter->setSizes({640, 325});

    m_mainSplitter->addWidget(routerPanel);
    m_mainSplitter->addWidget(m_meterSplitter);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->setStretchFactor(0, 1);
    m_mainSplitter->setStretchFactor(1, 0);
    m_mainSplitter->setSizes({330, 225});

    // Right Collapsible Diagnostics & Observed Devices Drawer
    m_diagnosticsDrawer = new DiagnosticsDrawer(m_outerSplitter);
    connect(m_diagnosticsDrawer, &DiagnosticsDrawer::closeRequested, this,
            [this]() { setDiagnosticsVisible(false); });
    connect(m_diagnosticsDrawer, &DiagnosticsDrawer::clientModeRequested, this,
            &MainWindow::selectClientMode);
    m_diagnosticsDrawer->hide();

    m_outerSplitter->addWidget(m_mainSplitter);
    m_outerSplitter->addWidget(m_diagnosticsDrawer);
    m_outerSplitter->setStretchFactor(0, 1);
    m_outerSplitter->setStretchFactor(1, 0);
    m_outerSplitter->setSizes({920, 340});

    rootLayout->addWidget(m_outerSplitter, 1);
    setCentralWidget(central);
}

void MainWindow::setupStatusBar() {
    m_statusLabel = new QLabel(tr("Ready. Select a router or click Scan Routers."), this);
    m_timerLabel = new QLabel(tr("Idle"), this);
    m_metaLabel = new QLabel(tr("Active avg >= max(0.5 Mbps, 10% peak)"), this);

    statusBar()->addWidget(m_statusLabel, 1);
    statusBar()->addPermanentWidget(m_timerLabel);
    statusBar()->addPermanentWidget(m_metaLabel);
}

void MainWindow::setupShortcuts() {
    auto* searchShortcut = new QShortcut(QKeySequence::Find, this);
    connect(searchShortcut, &QShortcut::activated, this, [this]() {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    });

    auto* escShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escShortcut, &QShortcut::activated, this, [this]() {
        if (m_searchEdit->hasFocus() && !m_searchEdit->text().isEmpty()) {
            m_searchEdit->clear();
        } else {
            m_routerTableView->clearSelection();
        }
    });
}

void MainWindow::wireBackendSignals() {
    connect(&m_nlReader, &Nl80211Reader::scanResultsAvailable, this, [this](std::uint32_t ifIndex) {
        if (m_captureController.isRunning()) {
            return;
        }
        const InterfaceInfo cur = selectedInterface();
        if (cur.ifIndex == ifIndex) {
            readScanCacheNow();
        }
    });

    connect(&m_dbusTrigger, &DbusScanTrigger::scanTriggered, this,
            [this](const QString& iface, DbusScanTrigger::DbusDaemon daemon) {
                m_statusLabel->setText(tr("Scanning routers on %1 via %2...")
                                           .arg(iface, DbusScanTrigger::daemonName(daemon)));
            });
    connect(&m_dbusTrigger, &DbusScanTrigger::scanRateLimited, this,
            [this](const QString& iface, const QString& /*reason*/) {
                m_statusLabel->setText(
                    tr("Using cached scan results on %1 (daemon scan recently ran).").arg(iface));
                readScanCacheNow();
            });
    connect(&m_dbusTrigger, &DbusScanTrigger::triggerError, this, [this](const QString& msg) {
        m_statusLabel->setText(msg);
        readScanCacheNow();
    });

    connect(&m_captureController, &CaptureController::statusChanged, this,
            [this](const QString& msg) { m_statusLabel->setText(msg); });
    connect(&m_captureController, &CaptureController::snapshotUpdated, this,
            &MainWindow::onSnapshotUpdated);
    connect(&m_captureController, &CaptureController::kernelStatsUpdated, this,
            [this](std::uint32_t recv, std::uint32_t drop) {
                if (m_diagnosticsDrawer != nullptr) {
                    m_diagnosticsDrawer->setKernelStats(recv, drop);
                }
            });
    connect(&m_captureController, &CaptureController::captureFinished, this,
            &MainWindow::onCaptureFinished);
}

void MainWindow::setDiagnosticsVisible(bool visible) {
    if (m_diagnosticsDrawer != nullptr) {
        m_diagnosticsDrawer->setVisible(visible);
    }
    if (m_drawerAction != nullptr) {
        const QSignalBlocker b(m_drawerAction);
        m_drawerAction->setChecked(visible);
    }
    if (m_drawerBtn != nullptr) {
        const QSignalBlocker b(m_drawerBtn);
        m_drawerBtn->setChecked(visible);
    }
}

bool MainWindow::isDiagnosticsVisible() const {
    return m_diagnosticsDrawer != nullptr && !m_diagnosticsDrawer->isHidden();
}

void MainWindow::refreshInterfaces(bool triggerInitialScan) {
    if (m_captureController.isRunning()) {
        return;
    }

    const RfkillState rf = checkWifiRfkillState();
    const QString rfWarn = rfkillWarningMessage(rf);
    if (!rfWarn.isEmpty()) {
        m_noticeBanner->showNotice(NoticeSeverity::Warning, rfWarn);
    }

    QString err;
    if (!m_nlReader.isAvailable() && !m_nlReader.initialize(&err)) {
        m_statusLabel->setText(tr("nl80211 unavailable: %1").arg(err));
        updateAdapterInfoStrip();
        return;
    }

    const QString prevName = selectedInterface().name;
    m_interfaces = m_nlReader.listInterfaces(&err);

    {
        const QSignalBlocker blocker(m_interfaceCombo);
        m_interfaceCombo->clear();
        for (const InterfaceInfo& info : m_interfaces) {
            const QString label = info.driver.isEmpty()
                                      ? info.name
                                      : QStringLiteral("%1 [%2]").arg(info.name, info.driver);
            m_interfaceCombo->addItem(label, info.name);
        }
        int targetIdx = 0;
        if (!prevName.isEmpty()) {
            const int idx = m_interfaceCombo->findData(prevName);
            if (idx >= 0) {
                targetIdx = idx;
            }
        }
        if (m_interfaceCombo->count() > 0) {
            m_interfaceCombo->setCurrentIndex(targetIdx);
        }
    }

    const InterfaceInfo cur = selectedInterface();
    m_routerModel->setActiveInterface(cur);
    updateAdapterInfoStrip();

    if (!cur.name.isEmpty()) {
        readScanCacheNow();
        if (triggerInitialScan) {
            triggerRouterScan();
        }
    } else {
        m_statusLabel->setText(tr("No Wi-Fi adapters detected via nl80211."));
    }
}

void MainWindow::triggerRouterScan() {
    if (m_captureController.isRunning()) {
        return;
    }
    const InterfaceInfo cur = selectedInterface();
    if (cur.name.isEmpty()) {
        m_statusLabel->setText(tr("No Wi-Fi adapter selected."));
        return;
    }
    m_statusLabel->setText(tr("Triggering router scan on %1...").arg(cur.name));
    m_dbusTrigger.requestScan(cur.name);
    QTimer::singleShot(1800, this, [this]() {
        if (!m_captureController.isRunning()) {
            readScanCacheNow();
        }
    });
}

void MainWindow::readScanCacheNow() {
    const InterfaceInfo cur = selectedInterface();
    if (cur.name.isEmpty() || !m_nlReader.isAvailable()) {
        return;
    }
    QString err;
    const auto snap =
        m_nlReader.readScanCache(cur.ifIndex, cur.name, QStringLiteral("nl80211"), &err);
    if (!snap.has_value()) {
        m_statusLabel->setText(tr("Failed to read scan cache: %1").arg(err));
        return;
    }
    m_routerModel->setRouters(snap->accessPoints);
    m_routerCountLabel->setText(tr("%1 router(s)").arg(m_routerProxy->rowCount()));
    if (!snap->accessPoints.empty()) {
        m_statusLabel->setText(
            tr("Found %1 nearby router(s) on %2. Click a router to auto-fill target settings.")
                .arg(snap->accessPoints.size())
                .arg(cur.name));
    }
}

void MainWindow::setSimulatedEnvironment(const std::vector<InterfaceInfo>& interfaces,
                                         const std::vector<AccessPoint>& routers) {
    m_interfaces = interfaces;
    {
        const QSignalBlocker blocker(m_interfaceCombo);
        m_interfaceCombo->clear();
        for (const InterfaceInfo& info : m_interfaces) {
            const QString label = info.driver.isEmpty()
                                      ? info.name
                                      : QStringLiteral("%1 [%2]").arg(info.name, info.driver);
            m_interfaceCombo->addItem(label, info.name);
        }
        if (m_interfaceCombo->count() > 0) {
            m_interfaceCombo->setCurrentIndex(0);
        }
    }
    m_routerModel->setActiveInterface(selectedInterface());
    m_routerModel->setRouters(routers);
    m_routerCountLabel->setText(tr("%1 router(s)").arg(m_routerProxy->rowCount()));
    updateAdapterInfoStrip();
}

void MainWindow::onInterfaceChanged(int /*index*/) {
    const InterfaceInfo cur = selectedInterface();
    m_routerModel->setActiveInterface(cur);
    updateAdapterInfoStrip();
    onRouterRowSelected();
}

void MainWindow::updateAdapterInfoStrip() {
    const InterfaceInfo cur = selectedInterface();
    const bool dark = isAppDarkTheme();

    if (m_diagnosticsDrawer != nullptr) {
        m_diagnosticsDrawer->setInterfaceInfo(cur);
    }

    if (cur.name.isEmpty()) {
        m_adapterModelLabel->setText(tr("No Wi-Fi adapter detected"));
        m_adapterDriverBadge->setText(tr("Driver: —"));
        m_adapterBandsBadge->setText(tr("Bands: —"));
        m_adapterMonitorBadge->setText(tr("Monitor: Unavailable"));
        m_adapterMonitorBadge->setStyleSheet(
            QStringLiteral("padding: 2px 8px; border-radius: 9px; font-weight: bold; "
                           "background-color: %1; color: %2;")
                .arg(dark ? QStringLiteral("#450A0A") : QStringLiteral("#FEE2E2"),
                     dark ? QStringLiteral("#FCA5A5") : QStringLiteral("#991B1B")));
        return;
    }

    const QString modelText = cur.hardwareModel.isEmpty()
                                  ? tr("Wireless Adapter (%1)").arg(cur.name)
                                  : cur.hardwareModel;
    const QString busPart =
        cur.busType.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(cur.busType);
    m_adapterModelLabel->setText(QStringLiteral("%1%2").arg(modelText, busPart));

    m_adapterDriverBadge->setText(
        tr("Driver: %1").arg(cur.driver.isEmpty() ? tr("unknown") : cur.driver));

    QStringList bands;
    if (cur.supports24GHz) {
        bands.append(QStringLiteral("2.4"));
    }
    if (cur.supports5GHz) {
        bands.append(QStringLiteral("5"));
    }
    if (cur.supports6GHz) {
        bands.append(QStringLiteral("6"));
    }
    m_adapterBandsBadge->setText(
        tr("Bands: %1").arg(bands.isEmpty() ? tr("—") : (bands.join(u'/') + tr(" GHz"))));

    if (cur.supportsMonitorMode) {
        m_adapterMonitorBadge->setText(tr("Monitor: Supported"));
        m_adapterMonitorBadge->setStyleSheet(
            QStringLiteral("padding: 2px 8px; border-radius: 9px; font-weight: bold; "
                           "background-color: %1; color: %2;")
                .arg(dark ? QStringLiteral("#14532D") : QStringLiteral("#DCFCE7"),
                     dark ? QStringLiteral("#86EFAC") : QStringLiteral("#166534")));
    } else {
        m_adapterMonitorBadge->setText(tr("Monitor: Not Supported"));
        m_adapterMonitorBadge->setStyleSheet(
            QStringLiteral("padding: 2px 8px; border-radius: 9px; font-weight: bold; "
                           "background-color: %1; color: %2;")
                .arg(dark ? QStringLiteral("#450A0A") : QStringLiteral("#FEE2E2"),
                     dark ? QStringLiteral("#FCA5A5") : QStringLiteral("#991B1B")));
        m_noticeBanner->showNotice(
            NoticeSeverity::Error,
            tr("Adapter '%1' (%2) does not advertise Linux monitor-mode support. Connect a "
               "monitor-capable USB adapter (e.g., MediaTek mt76) to run live passive captures.")
                .arg(cur.name, modelText));
    }
}

void MainWindow::onRouterRowSelected() {
    const QModelIndexList rows = m_routerTableView->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        return;
    }
    const QModelIndex srcIdx = m_routerProxy->mapToSource(rows.first());
    const AccessPoint* ap = m_routerModel->routerAt(srcIdx.row());
    if (ap == nullptr) {
        return;
    }

    m_updatingTargetFields = true;
    m_ssidEdit->setText(ap->isHidden ? QString() : ap->ssid);
    m_bssidEdit->setText(ap->bssid);
    const int bandIdx = m_bandCombo->findData(static_cast<int>(ap->band));
    if (bandIdx >= 0) {
        m_bandCombo->setCurrentIndex(bandIdx);
    }
    if (ap->channel > 0) {
        m_channelSpin->setValue(ap->channel);
    }
    setWidthCodeUi(ap->monitorWidthCode());
    m_selectedFreqMHz = ap->frequencyMHz;
    m_selectedCenter1MHz = ap->centerFreq1MHz;
    m_updatingTargetFields = false;

    const CompatibilityAssessment compat = evaluateCaptureCompatibility(selectedInterface(), *ap);
    NoticeSeverity sev = NoticeSeverity::Info;
    if (compat.level == CompatibilityLevel::Unsupported) {
        sev = NoticeSeverity::Error;
    } else if (compat.level == CompatibilityLevel::Warning ||
               compat.level == CompatibilityLevel::Caution) {
        sev = NoticeSeverity::Warning;
    }
    m_noticeBanner->showNotice(sev, compat.message);
}

void MainWindow::onManualChannelEdited() {
    if (m_updatingTargetFields) {
        return;
    }
    m_selectedFreqMHz = 0;
    m_selectedCenter1MHz = 0;
}

void MainWindow::updateBandFilterButtons(WifiBand band) {
    m_routerProxy->setBandFilter(band);
    m_routerCountLabel->setText(tr("%1 router(s)").arg(m_routerProxy->rowCount()));
}

void MainWindow::selectClientMode(const QString& mode) {
    {
        const QSignalBlocker blocker(m_clientCombo);
        const int idx = m_clientCombo->findData(mode);
        if (idx >= 0) {
            m_clientCombo->setCurrentIndex(idx);
        }
    }

    if (m_replayMode && !m_loadedReplayPath.isEmpty() &&
        !m_loadedReplayPath.endsWith(u".json", Qt::CaseInsensitive)) {
        // Re-evaluate PCAP replay instantly for the newly chosen device!
        QString err;
        loadReplayFile(m_loadedReplayPath, &err);
        return;
    }
    m_captureController.setClientMode(mode);
}

void MainWindow::onCaptureToggled(bool start) {
    if (!start) {
        if (m_captureController.isRunning()) {
            m_captureController.stopCapture();
        }
        return;
    }

    const InterfaceInfo cur = selectedInterface();
    if (cur.name.isEmpty()) {
        QMessageBox::warning(this, tr("No Adapter"),
                             tr("No Wi-Fi adapter is available for monitor capture."));
        const QSignalBlocker blocker(m_captureToggleBtn);
        m_captureToggleBtn->setChecked(false);
        return;
    }

    const QString ssid = m_ssidEdit->text().trimmed();
    const QString rawBssid = m_bssidEdit->text().trimmed();
    QString normBssid;
    if (!rawBssid.isEmpty()) {
        normBssid = OuiDatabase::normalizeMac(rawBssid);
        if (normBssid.isEmpty()) {
            QMessageBox::warning(
                this, tr("Invalid BSSID"),
                tr("BSSID must be a valid MAC address (e.g. 34:0A:33:52:78:48) or left blank."));
            const QSignalBlocker blocker(m_captureToggleBtn);
            m_captureToggleBtn->setChecked(false);
            return;
        }
    }
    if (ssid.isEmpty() && normBssid.isEmpty()) {
        QMessageBox::warning(
            this, tr("Missing Target Router"),
            tr("Select a router from the table or enter at least its SSID or BSSID."));
        const QSignalBlocker blocker(m_captureToggleBtn);
        m_captureToggleBtn->setChecked(false);
        return;
    }

    const MonitorChannelConfig chCfg =
        computeMonitorConfig(m_channelSpin->value(), currentWidthCode(), currentBandHint(),
                             m_selectedFreqMHz, m_selectedCenter1MHz);
    if (!chCfg.valid) {
        QMessageBox::warning(this, tr("Invalid Channel Settings"), chCfg.errorMessage);
        const QSignalBlocker blocker(m_captureToggleBtn);
        m_captureToggleBtn->setChecked(false);
        return;
    }

    m_knownClients.clear();
    {
        const QSignalBlocker blocker(m_clientCombo);
        const QString prevMode = m_clientCombo->currentData().toString();
        m_clientCombo->clear();
        m_clientCombo->addItem(tr("Auto (busiest device)"), QStringLiteral("auto"));
        m_clientCombo->addItem(tr("All devices combined"), QStringLiteral("all"));
        m_clientCombo->setCurrentIndex(prevMode == u"all" ? 1 : 0);
    }

    m_throughputGraph->clear();
    m_dlCard->reset();
    m_ulCard->reset();
    m_diagnosticsDrawer->clearSession();

    CaptureRequest req;
    req.interfaceName = cur.name;
    req.driverName = cur.driver;
    req.targetSsid = ssid;
    req.targetBssid = normBssid;
    req.channelConfig = chCfg;
    req.durationSec = m_durationSpin->value();
    req.clientMode = m_clientCombo->currentData().toString();

    QString err;
    if (!m_captureController.startCapture(req, &err)) {
        QMessageBox::warning(this, tr("Cannot Start Capture"), err);
        const QSignalBlocker blocker(m_captureToggleBtn);
        m_captureToggleBtn->setChecked(false);
        return;
    }

    m_replayMode = false;
    m_loadedReplayPath.clear();
    m_hasSessionData = true;
    setControlsRunning(true);
    m_noticeBanner->showNotice(
        NoticeSeverity::Info,
        tr("Capturing passively (headers & lengths only — no decryption). Run your speed test on "
           "the target device once monitoring locks to channel %1 (%2).")
            .arg(chCfg.channel)
            .arg(chCfg.displayWidth));
}

void MainWindow::setControlsRunning(bool running) {
    m_interfaceCombo->setEnabled(!running);
    m_refreshIfaceBtn->setEnabled(!running);
    m_scanRoutersBtn->setEnabled(!running);
    m_scanAction->setEnabled(!running);
    m_durationSpin->setEnabled(!running);
    m_restoreBtn->setEnabled(!running);
    m_ssidEdit->setEnabled(!running);
    m_bssidEdit->setEnabled(!running);
    m_bandCombo->setEnabled(!running);
    m_channelSpin->setEnabled(!running);
    m_widthCombo->setEnabled(!running);
    m_routerTableView->setEnabled(!running);

    const bool canExport = m_hasSessionData;
    m_exportBtn->setEnabled(canExport);
    m_exportTxtAction->setEnabled(canExport);
    m_exportCsvAction->setEnabled(canExport);
    m_exportJsonAction->setEnabled(canExport);
    m_exportAnonJsonAction->setEnabled(canExport);
}

void MainWindow::onSnapshotUpdated(const SessionSnapshot& snap) {
    m_lastSnapshot = snap;
    if (!m_replayMode) {
        m_lastMetadata = m_captureController.currentMetadata();
    }
    m_hasSessionData = true;
    m_exportBtn->setEnabled(true);
    m_exportTxtAction->setEnabled(true);
    m_exportCsvAction->setEnabled(true);
    m_exportJsonAction->setEnabled(true);
    m_exportAnonJsonAction->setEnabled(true);

    // Populate newly observed client devices into dropdown without forcing MAC entry.
    QStringList observedMacs;
    observedMacs.reserve(static_cast<qsizetype>(snap.clients.size()));
    for (const ClientSummary& c : snap.clients) {
        observedMacs.append(c.mac);
    }
    if (observedMacs != m_knownClients) {
        m_knownClients = observedMacs;
        const QString curMode = m_clientCombo->currentData().toString();
        const QSignalBlocker blocker(m_clientCombo);
        m_clientCombo->clear();
        m_clientCombo->addItem(tr("Auto (busiest device)"), QStringLiteral("auto"));
        m_clientCombo->addItem(tr("All devices combined"), QStringLiteral("all"));
        for (const ClientSummary& c : snap.clients) {
            const QString tag = c.isRandomizedMac
                                    ? tr("Randomized")
                                    : (c.vendor.isEmpty() ? tr("Observed") : c.vendor);
            m_clientCombo->addItem(QStringLiteral("%1 (%2)").arg(c.mac, tag), c.mac);
        }
        const int idx = m_clientCombo->findData(curMode);
        m_clientCombo->setCurrentIndex(idx >= 0 ? idx : 0);
    }

    if (m_captureController.isRunning()) {
        const int target = m_durationSpin->value();
        m_timerLabel->setText(target > 0 ? tr("Live: %1 / %2 s").arg(snap.elapsedSec).arg(target)
                                         : tr("Live: %1 s").arg(snap.elapsedSec));
    }

    if (!snap.warnings.empty()) {
        const bool unreliable = (snap.dlStats.reliability == ReliabilityLevel::Unreliable ||
                                 snap.ulStats.reliability == ReliabilityLevel::Unreliable);
        QStringList wl;
        for (const QString& w : snap.warnings) {
            wl.append(w);
        }
        m_noticeBanner->showNotice(unreliable ? NoticeSeverity::Error : NoticeSeverity::Warning,
                                   tr("WARNING: %1").arg(wl.join(QStringLiteral(" | "))));
    } else if (snap.beacons > 0U || snap.dlStats.uniqueFrames > 0U ||
               snap.ulStats.uniqueFrames > 0U) {
        m_noticeBanner->showNotice(
            NoticeSeverity::Info,
            tr("Tracking %1 on %2. Experimental passive Wi-Fi meter (headers only, no decryption) "
               "— approximates Wi-Fi traffic, not ISP link directly.")
                .arg(snap.activeClientLabel,
                     snap.resolvedSsid.isEmpty() ? snap.resolvedBssid : snap.resolvedSsid));
    }

    QStringList metaParts = {tr("Active avg >= max(0.5 Mbps, 10% peak)")};
    if (snap.apBeaconRssi.has_value()) {
        metaParts.append(tr("AP RSSI: %1 dBm").arg(*snap.apBeaconRssi, 0, 'f', 0));
    }
    if (snap.latestBssLoadPct.has_value()) {
        metaParts.append(tr("BSS Load: %1%").arg(*snap.latestBssLoadPct, 0, 'f', 0));
    }
    metaParts.append(tr("Beacons: %1").arg(snap.beacons));
    m_metaLabel->setText(metaParts.join(QStringLiteral("  |  ")));

    const int targetSpan = m_replayMode ? std::max(10, snap.elapsedSec) : m_durationSpin->value();
    m_throughputGraph->setSnapshot(snap, targetSpan);
    m_dlCard->setStats(snap.dlStats);
    m_ulCard->setStats(snap.ulStats);
    m_diagnosticsDrawer->setSessionSnapshot(snap, m_lastMetadata);
}

void MainWindow::onCaptureFinished(const QString& errorMsg) {
    {
        const QSignalBlocker blocker(m_captureToggleBtn);
        m_captureToggleBtn->setChecked(false);
        m_captureToggleBtn->syncStateText();
    }
    setControlsRunning(false);
    if (!errorMsg.isEmpty()) {
        m_noticeBanner->showNotice(NoticeSeverity::Error, errorMsg);
        m_timerLabel->setText(tr("Stopped (error)"));
    } else {
        m_timerLabel->setText(tr("Finished"));
    }
}

void MainWindow::onRestoreWifiClicked() {
    const InterfaceInfo cur = selectedInterface();
    const QString iface = cur.name.isEmpty() ? QStringLiteral("wlan0") : cur.name;
    m_statusLabel->setText(tr("Restoring %1 to managed mode...").arg(iface));
    QString msg;
    const bool ok = CaptureController::forceRestoreWifi(iface, &msg);
    m_statusLabel->setText(msg);
    m_noticeBanner->showNotice(ok ? NoticeSeverity::Info : NoticeSeverity::Warning, msg);
}

bool MainWindow::loadReplayFile(const QString& path, QString* errorOut) {
    PcapLoadOptions opts;
    opts.targetBssid = m_bssidEdit->text().trimmed();
    opts.targetSsid = m_ssidEdit->text().trimmed();
    opts.clientMode = m_clientCombo->currentData().toString();

    LoadedSession loaded;
    if (!ReplayController::loadReplayFile(path, opts, loaded, &OuiDatabase::instance(), errorOut)) {
        return false;
    }

    m_replayMode = true;
    m_loadedReplayPath = path;
    m_lastMetadata = loaded.metadata;
    onSnapshotUpdated(loaded.snapshot);
    m_timerLabel->setText(tr("Replay (%1 s)").arg(loaded.snapshot.elapsedSec));
    m_statusLabel->setText(tr("Loaded offline replay: %1").arg(QFileInfo(path).fileName()));
    m_statusLabel->setToolTip(path);
    return true;
}

void MainWindow::openReplayDialog() {
    if (m_captureController.isRunning()) {
        QMessageBox::information(this, tr("Capture Active"),
                                 tr("Stop the live capture before opening a replay file."));
        return;
    }
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Open Offline Replay"), QString(),
        tr("Replay Files (*.pcap *.pcapng *.json);;PCAP Captures (*.pcap *.pcapng);;AirMeter JSON "
           "(*.json);;All Files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString err;
    if (!loadReplayFile(path, &err)) {
        QMessageBox::warning(this, tr("Replay Load Failed"), err);
    }
}

void MainWindow::exportTextDialog() {
    if (!m_hasSessionData) {
        return;
    }
    const QString safe = sanitizeFilenamePart(m_lastSnapshot.resolvedSsid);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString defaultName = QStringLiteral("airmeter_report_%1_%2.txt").arg(safe, ts);
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Save Text Report"), defaultName, tr("Text Reports (*.txt);;All Files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString err;
    if (ReportExporter::writeTextReport(path, m_lastSnapshot, m_lastMetadata, false, &err)) {
        m_statusLabel->setText(tr("Saved text report to %1").arg(path));
    } else {
        QMessageBox::warning(this, tr("Save Failed"), err);
    }
}

void MainWindow::exportCsvDialog() {
    if (!m_hasSessionData) {
        return;
    }
    const QString safe = sanitizeFilenamePart(m_lastSnapshot.resolvedSsid);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString defaultName = QStringLiteral("airmeter_%1_%2.csv").arg(safe, ts);
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export CSV"), defaultName, tr("CSV Files (*.csv);;All Files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString err;
    if (ReportExporter::writeCsvReport(path, m_lastSnapshot, m_lastMetadata, false, &err)) {
        m_statusLabel->setText(tr("Exported CSV to %1").arg(path));
    } else {
        QMessageBox::warning(this, tr("Export Failed"), err);
    }
}

void MainWindow::exportJsonDialog(bool anonymize) {
    if (!m_hasSessionData) {
        return;
    }
    const QString safe = sanitizeFilenamePart(m_lastSnapshot.resolvedSsid);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString suffix = anonymize ? QStringLiteral("_anon") : QString();
    const QString defaultName =
        QStringLiteral("airmeter_session_%1_%2%3.json").arg(safe, ts, suffix);
    const QString path = QFileDialog::getSaveFileName(
        this, anonymize ? tr("Save Anonymized Session JSON") : tr("Save Session JSON"), defaultName,
        tr("JSON Files (*.json);;All Files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString err;
    if (ReportExporter::writeSessionJson(path, m_lastSnapshot, m_lastMetadata, anonymize, &err)) {
        m_statusLabel->setText(tr("Saved session JSON to %1").arg(path));
    } else {
        QMessageBox::warning(this, tr("Save Failed"), err);
    }
}

void MainWindow::showShortcutsDialog() {
    const QString text = tr("<h3>Keyboard Shortcuts</h3>"
                            "<table>"
                            "<tr><td><b>F5</b></td><td>&nbsp;&nbsp;Start / Stop passive capture</td></tr>"
                            "<tr><td><b>Ctrl+R</b></td><td>&nbsp;&nbsp;Scan nearby routers</td></tr>"
                            "<tr><td><b>Ctrl+F</b></td><td>&nbsp;&nbsp;Focus router filter</td></tr>"
                            "<tr><td><b>Ctrl+I</b></td><td>&nbsp;&nbsp;Toggle Devices &amp; Diagnostics drawer</td></tr>"
                            "<tr><td><b>Ctrl+O</b></td><td>&nbsp;&nbsp;Open offline replay (.pcap / .json)</td></tr>"
                            "<tr><td><b>Ctrl+S</b></td><td>&nbsp;&nbsp;Save text report (.txt)</td></tr>"
                            "<tr><td><b>Ctrl+Shift+C</b></td><td>&nbsp;&nbsp;Export CSV</td></tr>"
                            "<tr><td><b>Ctrl+Shift+J</b></td><td>&nbsp;&nbsp;Save session JSON</td></tr>"
                            "<tr><td><b>Esc</b></td><td>&nbsp;&nbsp;Clear filter / selection</td></tr>"
                            "<tr><td><b>F1</b></td><td>&nbsp;&nbsp;Show keyboard shortcuts</td></tr>"
                            "<tr><td><b>Ctrl+Q</b></td><td>&nbsp;&nbsp;Quit</td></tr>"
                            "</table>");
    QMessageBox::information(this, tr("Keyboard Shortcuts"), text);
}

void MainWindow::showAboutDialog() {
    const QString aboutText =
        tr("<h3>%1 %2</h3>"
           "<p>A native C++20 and Qt6 passive 802.11 header-only Wi-Fi throughput meter for "
           "Linux.</p>"
           "<p>Measures over-the-air Wi-Fi frame headers &amp; lengths only (no decryption, no "
           "EAPOL, zero Wireshark dependency) using native <code>libnl3</code> and "
           "<code>libpcap</code>.</p>"
           "<p>Designed in the modern Linux desktop style of <b>LinSSID-NG</b>.</p>"
           "<p>Created with <b>Gemini Neon</b>.</p>"
           "<p>Licensed under <b>GPL-3.0-or-later</b>.</p>")
            .arg(appDisplayTitle(), appVersionString());
    QMessageBox::about(this, tr("About %1").arg(appDisplayTitle()), aboutText);
}

void MainWindow::showRouterContextMenu(const QPoint& pos) {
    const QModelIndex proxyIdx = m_routerTableView->indexAt(pos);
    if (!proxyIdx.isValid()) {
        return;
    }
    const QModelIndex srcIdx = m_routerProxy->mapToSource(proxyIdx);
    const AccessPoint* ap = m_routerModel->routerAt(srcIdx.row());
    if (ap == nullptr) {
        return;
    }

    QMenu menu(this);
    QAction* copySsid = menu.addAction(tr("Copy SSID"));
    QAction* copyBssid = menu.addAction(tr("Copy BSSID"));
    QAction* chosen = menu.exec(m_routerTableView->viewport()->mapToGlobal(pos));
    if (chosen == copySsid) {
        QApplication::clipboard()->setText(ap->displaySsid());
    } else if (chosen == copyBssid) {
        QApplication::clipboard()->setText(ap->bssid);
    }
}

void MainWindow::applyAppTheme(AppTheme theme) {
    applyTheme(theme);
    syncThemeActions();
    refreshToolbarIcons();
    refreshDynamicStyles();
    if (m_persistSettings) {
        QSettings settings;
        settings.setValue(QStringLiteral("ui/theme"), themeToString(theme));
    }
}

void MainWindow::syncThemeActions() {
    if (m_themeActionGroup == nullptr) {
        return;
    }
    const int cur = static_cast<int>(currentTheme());
    for (QAction* act : m_themeActionGroup->actions()) {
        if (act->data().toInt() == cur) {
            act->setChecked(true);
            break;
        }
    }
}

void MainWindow::refreshToolbarIcons() {
    const QColor tint = QApplication::palette().color(QPalette::ButtonText);
    if (m_refreshIfaceBtn != nullptr) {
        m_refreshIfaceBtn->setIcon(
            makeTintedSvgIcon(QStringLiteral(":/airmeter/icons/refresh.svg"), tint));
    }
    if (m_scanRoutersBtn != nullptr) {
        m_scanRoutersBtn->setIcon(
            makeTintedSvgIcon(QStringLiteral(":/airmeter/icons/scan.svg"), tint));
    }
    if (m_exportBtn != nullptr) {
        m_exportBtn->setIcon(
            makeTintedSvgIcon(QStringLiteral(":/airmeter/icons/export.svg"), tint));
    }
    if (m_restoreBtn != nullptr) {
        m_restoreBtn->setIcon(
            makeTintedSvgIcon(QStringLiteral(":/airmeter/icons/restore.svg"), tint));
    }
    if (m_drawerBtn != nullptr) {
        m_drawerBtn->setIcon(
            makeTintedSvgIcon(QStringLiteral(":/airmeter/icons/drawer.svg"), tint));
    }
}

void MainWindow::refreshDynamicStyles() {
    const bool dark = isAppDarkTheme();
    const QString cardBg = dark ? QStringLiteral("#1E293B") : QStringLiteral("#F1F5F9");
    const QString border = dark ? QStringLiteral("#334155") : QStringLiteral("#CBD5E1");
    const QString pillBg = dark ? QStringLiteral("#0F172A") : QStringLiteral("#E2E8F0");
    const QString pillFg = dark ? QStringLiteral("#CBD5E1") : QStringLiteral("#334155");

    if (m_adapterStrip != nullptr) {
        m_adapterStrip->setStyleSheet(
            QStringLiteral("#AdapterStrip { background-color: %1; border: 1px solid %2; "
                           "border-radius: 6px; }")
                .arg(cardBg, border));
    }
    const QString badgeCss =
        QStringLiteral("padding: 2px 8px; border-radius: 9px; background-color: %1; color: %2;")
            .arg(pillBg, pillFg);
    if (m_adapterDriverBadge != nullptr) {
        m_adapterDriverBadge->setStyleSheet(badgeCss);
    }
    if (m_adapterBandsBadge != nullptr) {
        m_adapterBandsBadge->setStyleSheet(badgeCss);
    }
    if (m_noticeBanner != nullptr) {
        m_noticeBanner->refreshTheme();
    }
    if (m_throughputGraph != nullptr) {
        m_throughputGraph->refreshTheme();
    }
    if (m_dlCard != nullptr) {
        m_dlCard->refreshTheme();
    }
    if (m_ulCard != nullptr) {
        m_ulCard->refreshTheme();
    }
    updateAdapterInfoStrip();
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::ApplicationPaletteChange) {
        refreshToolbarIcons();
        refreshDynamicStyles();
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (m_captureController.isRunning()) {
        m_statusLabel->setText(tr("Stopping capture and restoring Wi-Fi before exit..."));
        QApplication::processEvents();
        m_captureController.stopCapture();
    }
    if (m_persistSettings) {
        saveSettings();
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::loadSettings() {
    QSettings settings;
    const AppTheme savedTheme = themeFromString(
        settings.value(QStringLiteral("ui/theme"), QStringLiteral("system")).toString());
    applyAppTheme(savedTheme);

    const QByteArray geom = settings.value(QStringLiteral("ui/geometry")).toByteArray();
    if (!geom.isEmpty()) {
        restoreGeometry(geom);
    }
    const QByteArray splitState = settings.value(QStringLiteral("ui/splitterV2")).toByteArray();
    if (!splitState.isEmpty() && m_mainSplitter != nullptr) {
        m_mainSplitter->restoreState(splitState);
    }
    const QByteArray meterState = settings.value(QStringLiteral("ui/meterSplitter")).toByteArray();
    if (!meterState.isEmpty() && m_meterSplitter != nullptr) {
        m_meterSplitter->restoreState(meterState);
    }
    const QByteArray outerState = settings.value(QStringLiteral("ui/outerSplitter")).toByteArray();
    if (!outerState.isEmpty() && m_outerSplitter != nullptr) {
        m_outerSplitter->restoreState(outerState);
    }
    const bool showDrawer = settings.value(QStringLiteral("ui/showDiagnostics"), false).toBool();
    setDiagnosticsVisible(showDrawer);

    const int savedDur = settings.value(QStringLiteral("capture/duration"), 60).toInt();
    m_durationSpin->setValue(std::clamp(savedDur, 0, 3600));
}

void MainWindow::saveSettings() const {
    QSettings settings;
    settings.setValue(QStringLiteral("ui/theme"), themeToString(currentTheme()));
    settings.setValue(QStringLiteral("ui/geometry"), saveGeometry());
    if (m_mainSplitter != nullptr) {
        settings.setValue(QStringLiteral("ui/splitterV2"), m_mainSplitter->saveState());
    }
    if (m_meterSplitter != nullptr) {
        settings.setValue(QStringLiteral("ui/meterSplitter"), m_meterSplitter->saveState());
    }
    if (m_outerSplitter != nullptr) {
        settings.setValue(QStringLiteral("ui/outerSplitter"), m_outerSplitter->saveState());
    }
    settings.setValue(QStringLiteral("ui/showDiagnostics"), isDiagnosticsVisible());
    if (m_durationSpin != nullptr) {
        settings.setValue(QStringLiteral("capture/duration"), m_durationSpin->value());
    }
}

InterfaceInfo MainWindow::selectedInterface() const {
    const int idx = m_interfaceCombo != nullptr ? m_interfaceCombo->currentIndex() : -1;
    if (idx >= 0 && static_cast<std::size_t>(idx) < m_interfaces.size()) {
        return m_interfaces[static_cast<std::size_t>(idx)];
    }
    return {};
}

QString MainWindow::currentWidthCode() const {
    return m_widthCombo != nullptr ? m_widthCombo->currentData().toString()
                                   : QStringLiteral("HT20");
}

void MainWindow::setWidthCodeUi(const QString& code) {
    const int idx = m_widthCombo->findData(code);
    m_widthCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

WifiBand MainWindow::currentBandHint() const {
    return static_cast<WifiBand>(m_bandCombo->currentData().toInt());
}

} // namespace airmeter
