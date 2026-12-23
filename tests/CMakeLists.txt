include(Catch)
add_executable(spline_tests main.cpp
    test_assets.cpp test_core.cpp test_file_io.cpp test_fuzz_smoke.cpp test_map.cpp test_map_edit.cpp test_mcp.cpp test_scene.cpp test_vfs.cpp)
target_include_directories(spline_tests PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(spline_tests PRIVATE spline_mcp_lib Catch2::Catch2)
target_compile_definitions(spline_tests PRIVATE SPLINE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
catch_discover_tests(spline_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
add_test(NAME mcp_stdio_session COMMAND ${CMAKE_COMMAND}
    -DSERVER=$<TARGET_FILE:spline-mcp> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/mcp_session
    -P ${CMAKE_CURRENT_SOURCE_DIR}/mcp_stdio.cmake)
add_test(NAME crash_ends_without_dialog COMMAND spline_tests "Crash: abort")
set_tests_properties(crash_ends_without_dialog PROPERTIES PASS_REGULAR_EXPRESSION "abort|SIGABRT" TIMEOUT 20)
