# core, vfs, map: no UI and no OpenGL. They must build without a display.
add_library(spline_core STATIC
    core/build_info.cpp core/crash.cpp core/file_io.cpp core/jobs.cpp core/log.cpp core/platform.cpp core/undo.cpp)
target_link_libraries(spline_core PUBLIC spline_options Threads::Threads)
add_dependencies(spline_core spline_version)

add_library(spline_vfs STATIC vfs/pk3.cpp vfs/image.cpp vfs/model.cpp vfs/pk3_writer.cpp vfs/shader_index.cpp vfs/shader_script.cpp vfs/vfs.cpp)
target_include_directories(spline_vfs SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(spline_vfs PUBLIC spline_core
    PRIVATE $<IF:$<TARGET_EXISTS:libdeflate::libdeflate_static>,libdeflate::libdeflate_static,libdeflate::libdeflate_shared>)

add_library(spline_map STATIC
    map/asset_check.cpp map/brush_geometry.cpp map/bvh.cpp map/check.cpp map/document.cpp map/edit.cpp map/generate.cpp map/io.cpp
    map/mesh.cpp map/parser.cpp map/scene.cpp map/tokenizer.cpp map/writer.cpp)
target_link_libraries(spline_map PUBLIC spline_vfs)

add_library(spline_mcp_lib STATIC
    mcp/map_tools.cpp mcp/schema.cpp mcp/self_test.cpp mcp/server.cpp mcp/system_tools.cpp mcp/workspace.cpp)
target_link_libraries(spline_mcp_lib PUBLIC spline_map spline_vfs spline_bench_lib nlohmann_json::nlohmann_json)

add_executable(spline-mcp mcp/main.cpp)
target_link_libraries(spline-mcp PRIVATE spline_mcp_lib)
