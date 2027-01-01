cmake_minimum_required(VERSION 3.21)

project(
    airmeter
    VERSION 1.0.4
    LANGUAGES CXX
    DESCRIPTION "Passive 802.11 header-only Wi-Fi throughput meter for Linux (C++20 / Qt6)"
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

include(GNUInstallDirs)

option(AIRMETER_BUILD_TESTS "Build unit and widget tests" ON)
option(AIRMETER_BUILD_HELPER "Build privileged nl80211/libpcap capture helper" ON)
option(AIRMETER_APPIMAGE_HELPER_RPATH "Embed $ORIGIN/libs RPATH in capture helper for portable AppImage staging" OFF)
option(AIRMETER_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)
option(AIRMETER_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Widgets DBus Svg)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBNL REQUIRED IMPORTED_TARGET libnl-3.0 libnl-genl-3.0)
pkg_check_modules(LIBPCAP REQUIRED IMPORTED_TARGET libpcap)

add_library(airmeter_warnings INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(
        airmeter_warnings
        INTERFACE
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wnon-virtual-dtor
            -Wold-style-cast
            -Wcast-align
            -Woverloaded-virtual
            -Wconversion
            -Wsign-conversion
    )
    if(AIRMETER_WARNINGS_AS_ERRORS)
        target_compile_options(airmeter_warnings INTERFACE -Werror)
    endif()
    if(AIRMETER_ENABLE_SANITIZERS)
        target_compile_options(
            airmeter_warnings
            INTERFACE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
        )
        target_link_options(
            airmeter_warnings
            INTERFACE
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
        )
    endif()
endif()

configure_file(
    cmake/Version.hpp.in
    ${CMAKE_CURRENT_BINARY_DIR}/generated/airmeter/Version.hpp
    @ONLY
)

add_subdirectory(src/core)
add_subdirectory(src/backend)

if(AIRMETER_BUILD_HELPER)
    add_subdirectory(src/helper)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/CMakeLists.txt")
    add_subdirectory(src/ui)
endif()

add_executable(
    airmeter
    src/main.cpp
    src/cli/CliRunner.hpp
    src/cli/CliRunner.cpp
)
target_link_libraries(
    airmeter
    PRIVATE
        airmeter_backend
        airmeter_warnings
)
if(TARGET airmeter_ui)
    target_link_libraries(airmeter PRIVATE airmeter_ui)
endif()

install(TARGETS airmeter RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(
    FILES packaging/desktop/io.github.nextbtop.AirMeter.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
)
install(
    FILES packaging/desktop/io.github.nextbtop.AirMeter.metainfo.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo
)
install(
    FILES packaging/desktop/io.github.nextbtop.AirMeter.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
)

if(AIRMETER_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.2 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()

# Native Linux packaging metadata (used by `cpack -G DEB` for single universal Debian/Ubuntu/Mint .deb)
set(CPACK_PACKAGE_NAME "airmeter")
set(CPACK_PACKAGE_VENDOR "nextbtop")
set(CPACK_PACKAGE_CONTACT "nextbtop <344346620+nextbtop@users.noreply.github.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/nextbtop/airmeter")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native Qt6 passive 802.11 header-only Wi-Fi throughput meter for Linux")
set(CPACK_PACKAGE_DESCRIPTION
    "AirMeter is a native C++20 and pure Qt6 desktop and CLI utility that passively estimates live Download and Upload Wi-Fi throughput on Linux using only 802.11 and Radiotap frame headers and lengths (no decryption, no payload inspection, no EAPOL capture, and zero Wireshark/tshark dependency).")
set(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
set(CPACK_STRIP_FILES ON)

set(CPACK_DEBIAN_PACKAGE_NAME "airmeter")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "nextbtop <344346620+nextbtop@users.noreply.github.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION "net")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/nextbtop/airmeter")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "pkexec | policykit-1, hicolor-icon-theme")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "network-manager | iwd, qt6-wayland, pci.ids | hwdata")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_COMPRESSION_TYPE "xz")

include(CPack)
