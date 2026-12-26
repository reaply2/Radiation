#include "app/app.h"

#include "bench/runner.h"
#include "bench/script_graph.h"
#include "core/build_info.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/building.h"
#include "map/generate.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>
#include <ctime>
#include <numbers>
#include <stdexcept>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace spline {
namespace {

double now_ms() { return static_cast<double>(SDL_GetTicksNS()) * 1e-6; }

// Processor time that this program has used, on all cores.
double cpu_ms() {
#if defined(_WIN32)
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto value = [](FILETIME t) { return static_cast<double>(static_cast<std::uint64_t>(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10000; };
    return value(kernel) + value(user);
#else
    timespec t{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1000 + static_cast<double>(t.tv_nsec) / 1e6;
#endif
}

// From starting the program until it says that its first frame is done.
double start_program(const std::string& program, const std::string& game, bool with_files) {
    std::vector<const char*> args{program.c_str(), "--start-test", with_files ? "files" : "window"};
    if (!game.empty()) args.insert(args.end(), {"--game", game.c_str()});
    args.push_back(nullptr);
    const double start = now_ms();
    const std::unique_ptr<SDL_Process, void (*)(SDL_Process*)> process(SDL_CreateProcess(args.data(), true), SDL_DestroyProcess);
    if (!process) throw std::runtime_error(std::string("the program could not be started again: ") + SDL_GetError());
    SDL_IOStream* out = SDL_GetProcessOutput(process.get());
    std::string text;
    char part[64];
    while (text.find("ready") == std::string::npos) {
        const std::size_t got = SDL_ReadIO(out, part, sizeof part);
        text.append(part, got);
        if (got == 0 && SDL_GetIOStatus(out) != SDL_IO_STATUS_NOT_READY) throw std::runtime_error("the program ended before its first frame.");
        if (got == 0) SDL_DelayPrecise(200'000);
    }
    const double time = now_ms() - start;
    int code = 0;
    SDL_WaitProcess(process.get(), true, &code);
    return time;
}

} // namespace

int run_window_benchmarks(App& app, const fs::path& program, const fs::path& game, const std::string& json_file, int samples, bool check) {
    Editor& editor = app.editor();
    const fs::path map_file = fs::temp_directory_path() / ("spline_window_bench_" + std::to_string(SDL_GetTicksNS()) + ".map");
    if (auto saved = save_file(map_file, write_map(generate_test_map(test_map_size('L'))), {.backups = 0}); !saved) {
        std::fprintf(stderr, "%s\n", saved.error().text().c_str());
        return 2;
    }
    const auto open = [&] {
        const std::uint64_t before = editor.document_version;
        editor.open(map_file);
        while (editor.document_version == before) {
            SDL_Event event;
            SDL_WaitEventTimeout(&event, 5);
            editor.jobs.run_main_queue();
            if (!editor.loading() && editor.document_version == before) throw std::runtime_error("the test map could not be opened.");
        }
    };
    const auto frame = [&app] {
        static double seconds = 0;
        seconds += 1.0 / 60;
        app.draw_frame(seconds, 1.0f / 60);
        gl::Finish(); // the graphics card counts too
    };
    const auto ready = [&] {
        if (editor.document().content().entities.size() < 100) open();
        editor.select({});
        editor.settings.view_mode = "textured";
        editor.settings.four_views = false;
        if (!app.settle(60)) throw std::runtime_error("the files did not finish loading.");
    };
    // A loop through and around the map, at full window size.
    const auto fly = [&](const char* mode, bool four) {
        return [&app, &editor, ready, frame, mode, four]() -> std::function<double()> {
            ready();
            editor.settings.view_mode = mode;
            editor.settings.four_views = four;
            frame();
            const Aabb box = editor.scene().bounds();
            auto step = std::make_shared<int>(0);
            return [&app, frame, box, step] {
                const double t = (*step)++ / 600.0 * 2 * std::numbers::pi;
                Camera& camera = app.workbench().views().camera();
                const Vec3 size = box.size(), mid = box.center();
                camera.position = mid + Vec3{std::cos(t) * size.x * 0.45, std::sin(2 * t) * size.y * 0.45, size.z * (0.4 + 0.3 * std::sin(3 * t))};
                camera.look_at(mid + Vec3{std::sin(t) * size.x * 0.2, std::cos(t) * size.y * 0.2, 0});
                const double start = now_ms();
                frame();
                return now_ms() - start;
            };
        };
    };
    const auto drag = [&](std::size_t count) {
        return [&editor, ready, frame, &app, count]() -> std::function<double()> {
            ready();
            app.workbench().views().frame_all();
            const auto& primitives = editor.document().content().entities[0].primitives;
            std::vector<ObjectId> ids;
            for (std::size_t i = 0; i < count; ++i) ids.push_back(primitives[i * (primitives.size() / count)]->id);
            editor.select(ids);
            auto step = std::make_shared<int>(0);
            return [&editor, frame, ids, step] {
                const double start = now_ms();
                editor.edit("Move", [&](MapEdit& e) { return e.translate(ids, {(*step)++ % 2 ? 8.0 : -8.0, 0, 0}); });
                frame();
                return now_ms() - start;
            };
        };
    };
    // The Script window with 2,000 nodes.
    const auto script = [&](float zoom, bool move) {
        return [&app, &editor, ready, frame, zoom, move]() -> std::function<double()> {
            ready();
            editor.script.document().replace(bench::test_graph(2000));
            editor.script.changed();
            app.workbench().show_script();
            if (!app.settle(60)) throw std::runtime_error("the script was not checked in time.");
            for (int i = 0; i < 5; ++i) frame();
            app.workbench().script().look(0, 0, zoom);
            auto step = std::make_shared<int>(0);
            return [&app, &editor, frame, zoom, move, step] {
                const int i = (*step)++;
                const double start = now_ms();
                if (move) {
                    Graph graph = editor.script.graph();
                    for (int k = 0; k < 20; ++k) graph.change(graph.nodes[static_cast<std::size_t>(5 + k)]->id)->x += i % 2 ? 8.0f : -8.0f;
                    editor.script.document().preview(std::move(graph));
                    editor.script.changed();
                } else {
                    app.workbench().script().look(static_cast<float>(i % 100) * 20, static_cast<float>(i % 40) * 10, zoom);
                }
                frame();
                return now_ms() - start;
            };
        };
    };
    // The same script as text. A letter is typed in the middle of it, or the page moves.
    const auto script_text = [&](bool type) {
        return [&, type]() -> std::function<double()> {
            const auto run = script(1, false)();
            ScriptPanel& panel = app.workbench().script();
            panel.set_view(ScriptPanel::View::text);
            for (int i = 0; i < 5; ++i) frame();
            if (!app.settle(60)) throw std::runtime_error("the script was not read in time.");
            ScriptText& text = editor.script.text;
            if (text.buffer.lines() < 2000) throw std::runtime_error("the text is not there");
            auto step = std::make_shared<int>(0);
            const std::shared_ptr<void> back(nullptr, [&panel](void*) { panel.set_view(ScriptPanel::View::nodes); });
            return [&panel, &text, frame, type, step, back] {
                const int i = (*step)++;
                const double start = now_ms();
                if (type) {
                    if (i == 0) panel.text_view().go_to_line(text.buffer.lines() / 2);
                    text.edit([&](TextBuffer& b, TextCaret& c) { i % 2 ? erase_text(b, c, false, false) : type_text(b, c, "7"); });
                } else panel.text_view().go_to_line(static_cast<std::size_t>(i * 37) % text.buffer.lines());
                frame();
                return now_ms() - start;
            };
        };
    };
    const auto waypoints = [&](bool move) {
        return [&, move]() -> std::function<double()> {
            const auto run = fly("textured", false)();
            app.workbench().views().tools().choose(Tool::bots);
            static_cast<void>(editor.bots.edit("Test", [&](BotData& d) -> Status {
                d.nav = bench::test_waypoints(10000, editor.scene().bounds());
                return {};
            }));
            frame();
            return [&editor, run, move, frame] {
                if (editor.bots.data().nav.points.size() != 10000) throw std::runtime_error("the waypoints are gone");
                if (!move) return run();
                const double start = now_ms();
                static_cast<void>(editor.bots.edit("Move", [&](BotData& d) -> Status {
                    Waypoint w = *d.nav.points[5000];
                    w.position[2] += 1;
                    d.nav.points[5000] = std::make_shared<const Waypoint>(w);
                    return {};
                }));
                frame();
                return now_ms() - start;
            };
        };
    };
    const std::string program_text = path_to_utf8(program), game_text = path_to_utf8(game);
    std::vector<bench::Scenario> scenarios{
        {"window_start", "Start the program until its first frame", 1500, 20, [&] { return [&] { return start_program(program_text, game_text, false); }; }},
        {"window_open_l", "Open map L until it is on screen", 2000, 15,
         [&]() -> std::function<double()> {
             return [&] {
                 const double start = now_ms();
                 open();
                 frame();
                 return now_ms() - start;
             };
         }},
        {"window_fly_l", "One frame while flying through map L, textured", 8, 1200, fly("textured", false)},
        {"window_fly_l_lit", "The same with the lit preview", 0, 600, fly("lit", false)},
        {"window_fly_l_lines", "The same as wireframe", 0, 600, fly("wireframe", false)},
        {"window_fly_l_four", "The same with four views", 0, 600, fly("textured", true)},
        {"window_drag_1_l", "Drag one brush in map L, with the new frame", 16, 300, drag(1)},
        {"window_drag_1000_l", "Drag 1,000 brushes in map L, with the new frame", 16, 200, drag(1000)},
        {"window_draw_room_l", "Draw a new room in map L with the mouse, one frame", 16, 200,
         [&]() -> std::function<double()> {
             ready();
             app.workbench().views().frame_all();
             auto step = std::make_shared<int>(0);
             return [&editor, frame, step] {
                 const double start = now_ms();
                 const double size = 256 + (*step)++ % 8 * 8;
                 editor.live("Add room", [&](MapEdit& e) -> Status {
                     const auto made = add_shape(editor.document(), e, {.kind = ShapeKind::room, .box = {{0, 0, 2048}, {size, size, 2240}}}, {"test/a", "test/b", "test/c"});
                     return made ? Status() : Status(made.error());
                 });
                 frame();
                 const double time = now_ms() - start;
                 if (*step == 200) editor.cancel_live();
                 return time;
             };
         }},
        {"window_all_l", "One frame while everything in map L is selected", 16, 100,
         [&]() -> std::function<double()> {
             editor.cancel_live();
             ready();
             editor.select_all();
             frame();
             auto step = std::make_shared<int>(0);
             return [&app, frame, step] {
                 app.workbench().views().camera().yaw += (*step)++ % 2 ? 1 : -1;
                 const double start = now_ms();
                 frame();
                 return now_ms() - start;
             };
         }},
        // One percent of a core is 10 ms in each second.
        {"window_idle_1s", "Processor time used in one idle second, from 5 seconds each", 10, 6,
         [&]() -> std::function<double()> {
             ready();
             const double end = now_ms() + 2000;
             while (now_ms() < end) {
                 std::thread waker([] { SDL_Delay(100); SDL_Event e{}; e.type = SDL_EVENT_USER; SDL_PushEvent(&e); });
                 app.step();
                 waker.join();
             }
             return [&] {
                 std::thread clock([] {
                     SDL_Delay(5000);
                     SDL_Event e{};
                     e.type = SDL_EVENT_USER;
                     SDL_PushEvent(&e);
                 });
                 const double before = cpu_ms(), start = now_ms();
                 while (now_ms() - start < 5000) app.step();
                 clock.join();
                 return (cpu_ms() - before) / 5;
             };
         }},
        {"window_waypoints_10000", "One frame while flying over map L with 10,000 waypoints and their links", 8, 600, waypoints(false)},
        {"window_waypoints_move", "Move one of these waypoints and draw the next frame", 16, 200, waypoints(true)},
        {"window_script_2000", "One frame while moving over a script with 2,000 nodes", 8, 400, script(1, false)},
        {"window_script_2000_far", "The same from so far away that every node shows", 8, 400, script(0.08f, false)},
        {"window_script_2000_drag", "Drag 20 nodes of it, from far away", 8, 300, script(0.08f, true)},
        {"window_text_2000", "One frame while going through that script as text", 8, 400, script_text(false)},
        {"window_text_2000_type", "Type a letter in the middle of it and draw the next frame", 8, 300, script_text(true)},
    };
    if (!game.empty()) scenarios.push_back({"window_start_files", "Start the program until all game files are listed", 0, 10, [&] { return [&] { return start_program(program_text, game_text, true); }; }});

    bench::RunOptions options;
    options.scenarios = &scenarios;
    options.samples = samples;
    options.driver = app.gpu().renderer + ", " + app.gpu().version;
    options.progress = [](std::size_t i, std::size_t count, const std::string& name) {
        std::fprintf(stderr, "[%zu/%zu] %s\n", i + 1, count, name.c_str());
        return true;
    };
    const auto result = bench::run(options);
    std::error_code ec;
    fs::remove(map_file, ec);
    if (!result) {
        std::fprintf(stderr, "%s\n", result.error().text().c_str());
        return 2;
    }
    std::printf("%s", bench::text_table(*result).c_str());
    std::fflush(stdout);
    if (!json_file.empty()) {
        const fs::path path = path_from_utf8(json_file);
        if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
        if (auto s = save_file(path, result->dump(2) + "\n", {.backups = 0}); !s) std::fprintf(stderr, "%s\n", s.error().text().c_str());
    }
    return check && !bench::over_budget(*result).empty() ? 1 : 0;
}

} // namespace spline
