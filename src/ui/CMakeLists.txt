add_library(
    airmeter_ui
    STATIC
        ThemeManager.hpp
        ThemeManager.cpp
        UiIcons.hpp
        UiIcons.cpp
        ScanToggleButton.hpp
        ScanToggleButton.cpp
        NoticeBanner.hpp
        NoticeBanner.cpp
        SignalBarDelegate.hpp
        SignalBarDelegate.cpp
        RouterTableModel.hpp
        RouterTableModel.cpp
        RouterFilterProxyModel.hpp
        RouterFilterProxyModel.cpp
        ThroughputGraphWidget.hpp
        ThroughputGraphWidget.cpp
        DirectionCardWidget.hpp
        DirectionCardWidget.cpp
        DiagnosticsDrawer.hpp
        DiagnosticsDrawer.cpp
        MainWindow.hpp
        MainWindow.cpp
)

qt_add_resources(
    airmeter_ui
    "airmeter_ui_resources"
    PREFIX "/airmeter/icons"
    BASE "${CMAKE_SOURCE_DIR}/src/ui/resources/icons"
    FILES
        "${CMAKE_SOURCE_DIR}/src/ui/resources/icons/scan.svg"
        "${CMAKE_SOURCE_DIR}/src/ui/resources/icons/refresh.svg"
        "${CMAKE_SOURCE_DIR}/src/ui/resources/icons/export.svg"
        "${CMAKE_SOURCE_DIR}/src/ui/resources/icons/drawer.svg"
        "${CMAKE_SOURCE_DIR}/src/ui/resources/icons/restore.svg"
)

qt_add_resources(
    airmeter_ui
    "airmeter_ui_app_icon"
    PREFIX "/airmeter/app"
    BASE "${CMAKE_SOURCE_DIR}/packaging/desktop"
    FILES
        "${CMAKE_SOURCE_DIR}/packaging/desktop/io.github.nextbtop.AirMeter.svg"
)

target_link_libraries(
    airmeter_ui
    PUBLIC
        airmeter_backend
        Qt6::Widgets
        Qt6::Svg
    PRIVATE
        airmeter_warnings
)
