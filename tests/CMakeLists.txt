function(airmeter_add_test target_name source_file)
    add_executable(${target_name} ${source_file})
    target_link_libraries(
        ${target_name}
        PRIVATE
            airmeter_core
            Qt6::Test
            airmeter_warnings
    )
    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

airmeter_add_test(test_channel_math test_channel_math.cpp)
airmeter_add_test(test_ie_oui test_ie_oui.cpp)
airmeter_add_test(test_radiotap_dot11 test_radiotap_dot11.cpp)
airmeter_add_test(test_analyzer_export test_analyzer_export.cpp)

add_executable(test_backend_pcap test_backend_pcap.cpp)
target_link_libraries(
    test_backend_pcap
    PRIVATE
        airmeter_backend
        Qt6::Test
        airmeter_warnings
)
if(TARGET airmeter-capture-helper)
    target_compile_definitions(
        test_backend_pcap
        PRIVATE
            AIRMETER_TEST_HELPER_BIN="$<TARGET_FILE:airmeter-capture-helper>"
    )
endif()
add_test(NAME test_backend_pcap COMMAND test_backend_pcap)

if(TARGET airmeter_ui)
    add_executable(test_ui_shell test_ui_shell.cpp)
    target_link_libraries(
        test_ui_shell
        PRIVATE
            airmeter_ui
            Qt6::Test
            airmeter_warnings
    )
    add_test(NAME test_ui_shell COMMAND test_ui_shell)
    set_tests_properties(test_ui_shell PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
