# The scenarios are a library, so spline_bench and spline-mcp measure the same code.
add_library(spline_bench_lib STATIC runner.cpp scenarios.cpp script_graph.cpp)
target_include_directories(spline_bench_lib PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(spline_bench_lib PUBLIC spline_bots spline_script spline_map spline_vfs nlohmann_json::nlohmann_json
    PRIVATE benchmark::benchmark)
add_executable(spline_bench main.cpp)
target_link_libraries(spline_bench PRIVATE spline_bench_lib)
