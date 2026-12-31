add_library(
    airmeter_core
    STATIC
        AppInfo.hpp
        AppInfo.cpp
        models/ChannelMath.hpp
        models/ChannelMath.cpp
        models/AccessPoint.hpp
        models/AccessPoint.cpp
        models/ThroughputModels.hpp
        oui/OuiDatabase.hpp
        oui/OuiDatabase.cpp
        parser/IeParser.hpp
        parser/IeParser.cpp
        parser/RadiotapParser.hpp
        parser/RadiotapParser.cpp
        parser/Dot11Parser.hpp
        parser/Dot11Parser.cpp
        analyzer/SeqTracker.hpp
        analyzer/SeqTracker.cpp
        analyzer/ThroughputAnalyzer.hpp
        analyzer/ThroughputAnalyzer.cpp
        export/ReportExporter.hpp
        export/ReportExporter.cpp
)

qt_add_resources(
    airmeter_core
    "airmeter_core_data"
    PREFIX "/airmeter"
    BASE "${CMAKE_SOURCE_DIR}/data"
    FILES "${CMAKE_SOURCE_DIR}/data/oui.tsv"
)

target_include_directories(
    airmeter_core
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
)

target_link_libraries(
    airmeter_core
    PUBLIC
        Qt6::Core
    PRIVATE
        airmeter_warnings
)
