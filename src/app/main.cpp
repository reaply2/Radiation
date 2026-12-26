#include "app/app.h"
#include "core/build_info.h"
#include "core/crash.h"
#include "core/file_io.h"
#include "core/log.h"
#include "core/platform.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace spline;
namespace fs = std::filesystem;

// Laptops with two graphics cards pick the faster one for programs that export these.
#if defined(_WIN32)
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {

constexpr const char* usage =
    "Radiation [options] [map file]\n"
    "  --game <folder>       use this game folder for this run, without saving any settings\n"
    "  --data-dir <folder>   keep settings and thumbnails here\n"
    "  --size <w>x<h>        size of the window\n"
    "  --version\n"
    "Without a visible window:\n"
    "  --screenshot <file>   save a picture of the window as PNG and stop\n"
    "    --view <mode>       textured, lit, lightmap, wireframe, flat or overdraw\n"
    "    --four              four views\n"
    "    --camera <x,y,z,yaw,pitch>\n"
    "    --assets <kind> <search>  textures, shaders, models or sounds\n"
    "    --setup             show the game folder window\n"
    "    --select <n>        select the first n objects under the middle of the picture\n"
    "  --serve <name>        wait for spline-mcp --attach --attach-name <name>, until file.quit\n"
    "  --bench               measure what needs a window. Add --json <file>, --samples <n>, --check-budgets\n";

// A window program has no terminal of its own, so borrow the one it was started
// from. Output that goes to a file or a pipe already works.
void use_terminal() {
#if defined(_WIN32)
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_UNKNOWN || !AttachConsole(ATTACH_PARENT_PROCESS)) return;
    static_cast<void>(std::freopen("CONOUT$", "w", stdout));
    static_cast<void>(std::freopen("CONOUT$", "w", stderr));
#endif
}

int fail(const std::string& message, bool window) {
    std::fprintf(stderr, "%s\n", message.c_str());
    if (window) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Radiation", message.c_str(), nullptr);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    SDL_SetMainReady();
    if (argc > 1) use_terminal();
    const std::vector<std::string> args = command_line_utf8(argc, argv);
    AppOptions options;
    std::string screenshot, view, camera, kind, search, json, start_test;
    bool four = false, setup = false, bench = false, check = false, own_data = false;
    int samples = 0, select = 0;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const std::size_t left = args.size() - i - 1;
        if (arg == "--version") {
            std::printf("Radiation %s %s %s\n", build_info().version, build_info().commit, build_info().type);
            return 0;
        }
        if (arg == "--help") {
            std::printf("%s", usage);
            return 0;
        }
        if (arg == "--game" && left) options.game = path_from_utf8(args[++i]);
        else if (arg == "--data-dir" && left) options.data_folder = path_from_utf8(args[++i]), own_data = true;
        else if (arg == "--size" && left) {
            if (std::sscanf(args[++i].c_str(), "%dx%d", &options.width, &options.height) != 2 || options.width < 320 || options.height < 200 || options.width > 8192 || options.height > 8192) return fail(usage, false);
        } else if (arg == "--screenshot" && left) screenshot = args[++i];
        else if (arg == "--view" && left) view = args[++i];
        else if (arg == "--four") four = true;
        else if (arg == "--setup") setup = true;
        else if (arg == "--camera" && left) camera = args[++i];
        else if (arg == "--assets" && left >= 2) kind = args[++i], search = args[++i];
        else if (arg == "--select" && left) select = std::atoi(args[++i].c_str());
        else if (arg == "--serve" && left) options.tools_name = args[++i];
        else if (arg == "--bench") bench = true;
        else if (arg == "--json" && left) json = args[++i];
        else if (arg == "--samples" && left) samples = std::atoi(args[++i].c_str());
        else if (arg == "--check-budgets") check = true;
        else if (arg == "--start-test" && left) start_test = args[++i];
        else if (!arg.starts_with("-") && options.map.empty()) options.map = path_from_utf8(arg);
        else return fail(usage, false);
    }
    options.hidden = !options.tools_name.empty() || !screenshot.empty() || bench || !start_test.empty();
    if (bench) options.width = 1920, options.height = 1080;
    if (!options.hidden && !own_data) {
        char* folder = SDL_GetPrefPath(nullptr, "Radiation");
        if (folder) {
            const std::filesystem::path now = path_from_utf8(folder).parent_path(); // it ends with a slash
            options.data_folder = take_over_settings(now, now.parent_path() / "SplineEditor");
        }
        SDL_free(folder);
    }
    auto app = App::create(options);
    if (!app) return fail(app.error().text(), !options.hidden);

    if (!start_test.empty()) {
        if (start_test == "files") {
            if (!(*app)->settle(60)) return 1;
        }
        (*app)->draw_frame(0, 0.016f);
        gl::Finish();
        std::puts("ready");
        std::fflush(stdout);
        return 0;
    }
    if (bench) return run_window_benchmarks(**app, path_from_utf8(args[0]), options.game, json, samples, check);
    if (!screenshot.empty()) {
        App& a = **app;
        if (!view.empty()) a.editor().settings.view_mode = view;
        a.editor().settings.four_views = four;
        if (setup) a.workbench().setup().open();
        const bool done = a.settle(60);
        if (!kind.empty()) {
            a.workbench().browser().set_kind(kind == "shaders" ? AssetKind::shader : kind == "models" ? AssetKind::model : kind == "sounds" ? AssetKind::sound : AssetKind::texture);
            a.workbench().browser().set_search(search);
        }
        if (!camera.empty()) {
            Camera& c = a.workbench().views().camera();
            if (std::sscanf(camera.c_str(), "%lf,%lf,%lf,%lf,%lf", &c.position.x, &c.position.y, &c.position.z, &c.yaw, &c.pitch) != 5) return fail(usage, false);
        }
        if (select > 0) {
            const Camera& c = a.workbench().views().camera();
            std::vector<ObjectId> ids;
            for (const Hit& hit : a.editor().scene().pick({c.position, c.forward()})) {
                if (static_cast<int>(ids.size()) < select) ids.push_back(a.editor().scene().objects()[hit.object].id);
            }
            a.editor().select(ids);
        }
        a.settle(30);
        const DrawStats& stats = a.renderer().stats();
        std::fprintf(stderr, "%s: %zu objects, %zu draws in %zu batches, %zu triangles\n", done ? "ready" : "not everything finished loading", stats.objects, stats.draws, stats.batches, stats.triangles);
        const fs::path file = path_from_utf8(screenshot);
        if (auto saved = save_file(file, encode_png(a.picture()), {.backups = 0}); !saved) return fail(saved.error().text(), false);
        return done ? 0 : 1;
    }
    (*app)->run();
    return 0;
}
