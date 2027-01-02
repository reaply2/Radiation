# core, vfs, map: no UI and no OpenGL. They must build without a display.
add_library(spline_core STATIC
    core/build_info.cpp core/color_text.cpp core/crash.cpp core/file_io.cpp core/jobs.cpp core/local_socket.cpp core/log.cpp core/platform.cpp core/process.cpp core/undo.cpp)
target_link_libraries(spline_core PUBLIC spline_options Threads::Threads)
add_dependencies(spline_core spline_version)

add_library(spline_vfs STATIC vfs/asset_groups.cpp vfs/pk3.cpp vfs/image.cpp vfs/import.cpp vfs/import_obj.cpp vfs/map_sets.cpp vfs/model.cpp vfs/plants.cpp vfs/pk3_writer.cpp vfs/profiles.cpp vfs/raster.cpp
    vfs/shader_index.cpp vfs/shader_script.cpp vfs/thumbnail.cpp vfs/tool_picture.cpp vfs/vfs.cpp vfs/watch.cpp)
target_include_directories(spline_vfs SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
target_link_libraries(spline_vfs PUBLIC spline_core
    PRIVATE nlohmann_json::nlohmann_json $<IF:$<TARGET_EXISTS:libdeflate::libdeflate_static>,libdeflate::libdeflate_static,libdeflate::libdeflate_shared>)

add_library(spline_map STATIC
    map/asset_check.cpp map/blocker.cpp map/brush_geometry.cpp map/bsp.cpp map/building.cpp map/bvh.cpp map/catalogue.cpp map/check.cpp map/document.cpp map/edit.cpp map/generate.cpp map/group.cpp map/io.cpp map/links.cpp
    map/breakable.cpp map/everyday.cpp map/limits.cpp map/landform.cpp map/landscape.cpp map/mesh.cpp map/geo.cpp map/parser.cpp map/place.cpp map/polygon.cpp map/prefab.cpp map/scene.cpp map/shapes.cpp map/site.cpp map/sky.cpp map/sky_flight.cpp map/stairs.cpp map/fence.cpp map/cabinet.cpp map/small_detail.cpp map/solid.cpp map/terrain.cpp map/texture.cpp map/tokenizer.cpp map/vehicle.cpp map/writer.cpp)
target_link_libraries(spline_map PUBLIC spline_vfs PRIVATE nlohmann_json::nlohmann_json)

add_library(spline_script STATIC script/assist.cpp script/catalogue.cpp script/check.cpp script/graph.cpp script/graph_compile.cpp script/graph_file.cpp script/groups.cpp script/ideas.cpp script/lesson.cpp script/manual.cpp script/map_helpers.cpp script/mission.cpp script/names.cpp script/node_list.cpp script/post.cpp script/practice.cpp script/templates.cpp script/script.cpp script/script_file.cpp script/simulate.cpp script/symmetry.cpp script/text_code.cpp script/text_sync.cpp script/trace.cpp script/vehicle.cpp)
target_link_libraries(spline_script PUBLIC spline_map PRIVATE nlohmann_json::nlohmann_json)

add_library(spline_bots STATIC bots/bot_files.cpp bots/bot_script.cpp bots/goals.cpp bots/nav_generate.cpp bots/nav_world.cpp bots/radar.cpp bots/routes.cpp bots/suggest.cpp bots/team_base.cpp bots/balance.cpp bots/way.cpp)
target_link_libraries(spline_bots PUBLIC spline_script PRIVATE nlohmann_json::nlohmann_json)

add_library(spline_build STATIC build/blend.cpp build/bot_install.cpp build/compile.cpp build/compile_log.cpp build/launch.cpp build/objdata.cpp build/package.cpp build/place_fetch.cpp)
target_link_libraries(spline_build PUBLIC spline_bots PRIVATE nlohmann_json::nlohmann_json)

add_library(spline_mcp_lib STATIC
    mcp/bot_tools.cpp mcp/editor_tools.cpp mcp/map_tools.cpp mcp/play_tools.cpp mcp/schema.cpp mcp/script_tools.cpp mcp/self_test.cpp mcp/server.cpp mcp/system_tools.cpp mcp/transport.cpp mcp/workspace.cpp)
target_link_libraries(spline_mcp_lib PUBLIC spline_build spline_map spline_vfs spline_bench_lib nlohmann_json::nlohmann_json)

# The programs find it beside themselves.
add_custom_target(spline_data COMMAND ${CMAKE_COMMAND} -E copy_directory ${PROJECT_SOURCE_DIR}/data ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/data VERBATIM)
add_dependencies(spline_mcp_lib spline_data)

add_executable(spline-mcp mcp/main.cpp)
target_link_libraries(spline-mcp PRIVATE spline_mcp_lib)

if(SPLINE_EDITOR)
    find_package(SDL3 CONFIG REQUIRED)
    find_package(imgui CONFIG REQUIRED)
    find_package(Stb REQUIRED)
    find_path(GLCOREARB_INCLUDE_DIR GL/glcorearb.h REQUIRED)
    find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
    add_library(spline_render STATIC render/camera.cpp render/gl.cpp render/map_renderer.cpp render/materials.cpp)
    target_include_directories(spline_render SYSTEM PUBLIC ${GLCOREARB_INCLUDE_DIR})
    target_link_libraries(spline_render PUBLIC spline_map)

    add_library(spline_ui STATIC
        ui/actions.cpp ui/asset_browser.cpp ui/audio.cpp ui/bot_panel.cpp ui/bot_session.cpp ui/bot_tools.cpp ui/editing.cpp ui/editor.cpp ui/game_setup.cpp ui/inspector.cpp ui/maker.cpp ui/outliner.cpp ui/place_panel.cpp ui/play.cpp ui/quick_tools.cpp ui/prefabs.cpp ui/release_panel.cpp ui/script_panel.cpp ui/script_session.cpp ui/script_text.cpp ui/text_view.cpp ui/compiled_view.cpp ui/guide.cpp ui/lesson_panel.cpp ui/message_text.cpp ui/settings.cpp ui/sky_panel.cpp ui/terrain_tool.cpp ui/theme.cpp ui/tools.cpp ui/vehicle_extra.cpp ui/vehicle_tool.cpp ui/world_panel.cpp
        ui/viewport.cpp ui/workbench.cpp)
    target_include_directories(spline_ui SYSTEM PRIVATE ${Stb_INCLUDE_DIR} ${MINIAUDIO_INCLUDE_DIR})
    target_link_libraries(spline_ui PUBLIC spline_build spline_render imgui::imgui SDL3::SDL3 PRIVATE nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})

    add_library(spline_app STATIC app/app.cpp app/attach.cpp app/window_bench.cpp app/window_place.cpp)
    target_link_libraries(spline_app PUBLIC spline_ui spline_bench_lib spline_mcp_lib)
    add_executable(Radiation app/main.cpp)
    if(WIN32)
        target_sources(Radiation PRIVATE app/radiation.rc) # the icon, and what Explorer shows
    endif()
    target_link_libraries(Radiation PRIVATE spline_app)
    if(MSVC)
        # A window program, but with the usual main().
        target_link_options(Radiation PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
    endif()
endif()

# Makes data/catalogue from the game sources. Run by hand when they change.
add_executable(spline_catalogue ${PROJECT_SOURCE_DIR}/tools/make_catalogue.cpp)
target_link_libraries(spline_catalogue PRIVATE spline_core nlohmann_json::nlohmann_json)
# The manual, beside the programs. docs/manual has its texts and pictures.
add_executable(spline_manual ${PROJECT_SOURCE_DIR}/tools/make_manual.cpp)
target_link_libraries(spline_manual PRIVATE spline_script)
add_custom_target(spline_manual_pages ALL COMMAND spline_manual ${PROJECT_SOURCE_DIR}/docs/manual ${PROJECT_SOURCE_DIR}/data/catalogue ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/manual VERBATIM)
add_executable(spline_script_source ${PROJECT_SOURCE_DIR}/tools/read_script_source.cpp)
target_link_libraries(spline_script_source PRIVATE spline_core nlohmann_json::nlohmann_json)
