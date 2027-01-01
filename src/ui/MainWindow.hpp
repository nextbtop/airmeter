// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/CaptureController.hpp"
#include "backend/DbusScanTrigger.hpp"
#include "backend/Nl80211Reader.hpp"
#include "core/models/AccessPoint.hpp"
#include "core/models/ScanSnapshot.hpp"
#include "core/models/ThroughputModels.hpp"
#include "ui/ThemeManager.hpp"

#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

class QAction;
class QActionGroup;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QSpinBox;
class QSplitter;
class QTableView;
class QToolButton;

namespace airmeter {

class DiagnosticsDrawer;
class DirectionCardWidget;
class NoticeBanner;
class RouterFilterProxyModel;
class RouterTableModel;
class ScanToggleButton;
class ThroughputGraphWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT

  public:
    explicit MainWindow(QWidget* parent = nullptr, bool persistSettings = true,
                        bool autoRefreshHardware = true);
    ~MainWindow() override;

    bool loadReplayFile(const QString& path, QString* errorOut = nullptr);
    void setSimulatedEnvironment(const std::vector<InterfaceInfo>& interfaces,
                                 const std::vector<AccessPoint>& routers);
    void applyAppTheme(AppTheme theme);
    void setDiagnosticsVisible(bool visible);
    [[nodiscard]] bool isDiagnosticsVisible() const;

    [[nodiscard]] RouterTableModel* routerTableModel() const noexcept {
        return m_routerModel;
    }
    [[nodiscard]] RouterFilterProxyModel* routerFilterProxy() const noexcept {
        return m_routerProxy;
    }
    [[nodiscard]] QTableView* routerTableView() const noexcept {
        return m_routerTableView;
    }
    [[nodiscard]] NoticeBanner* noticeBanner() const noexcept {
        return m_noticeBanner;
    }
    [[nodiscard]] ScanToggleButton* captureToggleButton() const noexcept {
        return m_captureToggleBtn;
    }
    [[nodiscard]] ThroughputGraphWidget* throughputGraph() const noexcept {
        return m_throughputGraph;
    }
    [[nodiscard]] DirectionCardWidget* downloadCard() const noexcept {
        return m_dlCard;
    }
    [[nodiscard]] DirectionCardWidget* uploadCard() const noexcept {
        return m_ulCard;
    }
    [[nodiscard]] DiagnosticsDrawer* diagnosticsDrawer() const noexcept {
        return m_diagnosticsDrawer;
    }
    [[nodiscard]] QLineEdit* ssidEdit() const noexcept {
        return m_ssidEdit;
    }
    [[nodiscard]] QLineEdit* bssidEdit() const noexcept {
        return m_bssidEdit;
    }
    [[nodiscard]] QSpinBox* channelSpin() const noexcept {
        return m_channelSpin;
    }
    [[nodiscard]] QComboBox* widthCombo() const noexcept {
        return m_widthCombo;
    }
    [[nodiscard]] QLabel* adapterModelLabel() const noexcept {
        return m_adapterModelLabel;
    }
    [[nodiscard]] QLabel* adapterMonitorBadge() const noexcept {
        return m_adapterMonitorBadge;
    }

  protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

  private:
    void setupMenus();
    void setupToolbar();
    void setupCentralLayout();
    void setupStatusBar();
    void setupShortcuts();
    void wireBackendSignals();

    void refreshInterfaces(bool triggerInitialScan = true);
    void triggerRouterScan();
    void readScanCacheNow();
    void updateAdapterInfoStrip();
    void onInterfaceChanged(int index);
    void onRouterRowSelected();
    void onManualChannelEdited();
    void updateBandFilterButtons(WifiBand band);
    void selectClientMode(const QString& mode);

    void onCaptureToggled(bool start);
    void setControlsRunning(bool running);
    void onSnapshotUpdated(const SessionSnapshot& snap);
    void onCaptureFinished(const QString& errorMsg);
    void onRestoreWifiClicked();

    void openReplayDialog();
    void exportTextDialog();
    void exportCsvDialog();
    void exportJsonDialog(bool anonymize);
    void showShortcutsDialog();
    void showAboutDialog();
    void showRouterContextMenu(const QPoint& pos);

    void refreshToolbarIcons();
    void refreshDynamicStyles();
    void syncThemeActions();
    void loadSettings();
    void saveSettings() const;

    [[nodiscard]] InterfaceInfo selectedInterface() const;
    [[nodiscard]] QString currentWidthCode() const;
    void setWidthCodeUi(const QString& code);
    [[nodiscard]] WifiBand currentBandHint() const;

    bool m_persistSettings = true;
    bool m_hasSessionData = false;
    bool m_replayMode = false;
    bool m_updatingTargetFields = false;
    QString m_loadedReplayPath;

    Nl80211Reader m_nlReader;
    DbusScanTrigger m_dbusTrigger;
    CaptureController m_captureController;

    std::vector<InterfaceInfo> m_interfaces;
    SessionSnapshot m_lastSnapshot;
    SessionMetadata m_lastMetadata;
    QStringList m_knownClients;
    int m_selectedFreqMHz = 0;
    int m_selectedCenter1MHz = 0;

    // Toolbar widgets
    QComboBox* m_interfaceCombo = nullptr;
    QToolButton* m_refreshIfaceBtn = nullptr;
    QToolButton* m_scanRoutersBtn = nullptr;
    ScanToggleButton* m_captureToggleBtn = nullptr;
    QSpinBox* m_durationSpin = nullptr;
    QComboBox* m_clientCombo = nullptr;
    QToolButton* m_exportBtn = nullptr;
    QToolButton* m_restoreBtn = nullptr;
    QToolButton* m_drawerBtn = nullptr;
    QAction* m_scanAction = nullptr;
    QAction* m_drawerAction = nullptr;
    QAction* m_exportTxtAction = nullptr;
    QAction* m_exportCsvAction = nullptr;
    QAction* m_exportJsonAction = nullptr;
    QAction* m_exportAnonJsonAction = nullptr;
    QActionGroup* m_themeActionGroup = nullptr;

    // Adapter hardware strip
    QFrame* m_adapterStrip = nullptr;
    QLabel* m_adapterModelLabel = nullptr;
    QLabel* m_adapterDriverBadge = nullptr;
    QLabel* m_adapterMonitorBadge = nullptr;
    QLabel* m_adapterBandsBadge = nullptr;

    // Banner & splitters
    NoticeBanner* m_noticeBanner = nullptr;
    QSplitter* m_outerSplitter = nullptr;
    QSplitter* m_mainSplitter = nullptr;
    QSplitter* m_meterSplitter = nullptr;

    // Router picker panel
    QLineEdit* m_searchEdit = nullptr;
    QToolButton* m_bandAllBtn = nullptr;
    QToolButton* m_band24Btn = nullptr;
    QToolButton* m_band5Btn = nullptr;
    QToolButton* m_band6Btn = nullptr;
    QLabel* m_routerCountLabel = nullptr;
    QTableView* m_routerTableView = nullptr;
    RouterTableModel* m_routerModel = nullptr;
    RouterFilterProxyModel* m_routerProxy = nullptr;

    // Target / Manual override strip
    QLineEdit* m_ssidEdit = nullptr;
    QLineEdit* m_bssidEdit = nullptr;
    QComboBox* m_bandCombo = nullptr;
    QSpinBox* m_channelSpin = nullptr;
    QComboBox* m_widthCombo = nullptr;

    // Live Throughput Graph, Metric Cards & Diagnostics Drawer
    ThroughputGraphWidget* m_throughputGraph = nullptr;
    DirectionCardWidget* m_dlCard = nullptr;
    DirectionCardWidget* m_ulCard = nullptr;
    DiagnosticsDrawer* m_diagnosticsDrawer = nullptr;

    // Status bar
    QLabel* m_statusLabel = nullptr;
    QLabel* m_timerLabel = nullptr;
    QLabel* m_metaLabel = nullptr;
};

} // namespace airmeter
