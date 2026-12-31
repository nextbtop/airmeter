add_executable(airmeter-capture-helper main.cpp)
set_target_properties(
    airmeter-capture-helper
    PROPERTIES
        AUTOMOC OFF
        AUTORCC OFF
        AUTOUIC OFF
)
target_include_directories(
    airmeter-capture-helper
    PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_BINARY_DIR}/generated
)
target_link_libraries(
    airmeter-capture-helper
    PRIVATE
        PkgConfig::LIBNL
        PkgConfig::LIBPCAP
        airmeter_warnings
)

if(AIRMETER_APPIMAGE_HELPER_RPATH)
    set_target_properties(
        airmeter-capture-helper
        PROPERTIES
            INSTALL_RPATH "$ORIGIN/libs"
            BUILD_WITH_INSTALL_RPATH ON
    )
    target_link_options(airmeter-capture-helper PRIVATE -Wl,--disable-new-dtags)
endif()

set(AIRMETER_HELPER_INSTALL_DIR "${CMAKE_INSTALL_LIBEXECDIR}/airmeter")
set(AIRMETER_HELPER_INSTALL_PATH "${CMAKE_INSTALL_FULL_LIBEXECDIR}/airmeter/airmeter-capture-helper")

install(
    TARGETS airmeter-capture-helper
    RUNTIME DESTINATION ${AIRMETER_HELPER_INSTALL_DIR}
)

configure_file(
    ${CMAKE_SOURCE_DIR}/packaging/polkit/io.github.nextbtop.airmeter.capture-helper.policy.in
    ${CMAKE_BINARY_DIR}/generated/io.github.nextbtop.airmeter.capture-helper.policy
    @ONLY
)

install(
    FILES ${CMAKE_BINARY_DIR}/generated/io.github.nextbtop.airmeter.capture-helper.policy
    DESTINATION ${CMAKE_INSTALL_DATADIR}/polkit-1/actions
)
