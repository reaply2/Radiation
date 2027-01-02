include(Catch)
add_executable(spline_tests main.cpp
    test_assets.cpp test_assist.cpp test_bots.cpp test_build.cpp test_building.cpp test_make.cpp test_symmetry.cpp test_landscape.cpp test_plants.cpp test_place.cpp test_radar.cpp test_core.cpp test_file_io.cpp test_fuzz_smoke.cpp test_game_files.cpp test_lessons.cpp test_manual.cpp test_map.cpp test_map_edit.cpp test_mcp.cpp test_release.cpp test_scene.cpp test_script.cpp test_shapes.cpp test_solid.cpp test_stairs.cpp test_import.cpp test_quick.cpp test_text.cpp test_vfs.cpp)
target_include_directories(spline_tests PRIVATE ${PROJECT_SOURCE_DIR})
target_link_libraries(spline_tests PRIVATE spline_mcp_lib Catch2::Catch2)
target_compile_definitions(spline_tests PRIVATE SPLINE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data" SPLINE_DATA="${PROJECT_SOURCE_DIR}/data")
if(SPLINE_EDITOR)
    target_sources(spline_tests PRIVATE test_editor.cpp)
    target_link_libraries(spline_tests PRIVATE spline_ui)
    # Opens a hidden window, so it skips itself on a machine without OpenGL 4.5.
    add_executable(spline_window_tests test_window.cpp test_manual_pictures.cpp)
    target_compile_definitions(spline_window_tests PRIVATE SPLINE_MANUAL_TEXTS="${PROJECT_SOURCE_DIR}/docs/manual")
    add_dependencies(spline_window_tests spline_manual_pages)
    target_include_directories(spline_window_tests PRIVATE ${PROJECT_SOURCE_DIR})
    if(MSVC)
        target_compile_options(spline_window_tests PRIVATE /bigobj) # more sections than usual with ASan
    endif()
    target_link_libraries(spline_window_tests PRIVATE spline_app Catch2::Catch2 nlohmann_json::nlohmann_json $<IF:$<TARGET_EXISTS:libdeflate::libdeflate_static>,libdeflate::libdeflate_static,libdeflate::libdeflate_shared>)
    catch_discover_tests(spline_window_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 300 LABELS window SKIP_RETURN_CODE 4 RUN_SERIAL ON)
endif()
catch_discover_tests(spline_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 600) # against tests that hang. The sanitizers take long on small machines
add_test(NAME mcp_stdio_session COMMAND ${CMAKE_COMMAND}
    -DSERVER=$<TARGET_FILE:spline-mcp> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/mcp_session
    -P ${CMAKE_CURRENT_SOURCE_DIR}/mcp_stdio.cmake)
if(WIN32) # elsewhere there is no dialog, and CTest calls every abort a failure
    add_test(NAME crash_ends_without_dialog COMMAND spline_tests "Crash: abort")
    set_tests_properties(crash_ends_without_dialog PROPERTIES PASS_REGULAR_EXPRESSION "abort|SIGABRT" TIMEOUT 20)
endif()
