// Tools that compile a map, start the game and compare pictures.
#include "build/compile.h"
#include "build/launch.h"
#include "core/platform.h"
#include "mcp/server.h"
#include "script/map_helpers.h"
#include "script/script_file.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace spline::mcp {
namespace {

using namespace schema;
namespace fs = std::filesystem;

json job_started(const JobRecord& record) { return {{"job_id", record.id}, {"name", record.job->name()}}; }
json started_schema() { return object({{"job_id", text("Give this to get_job or cancel_job")}, {"name", text("")}}, {"job_id"}); }

fs::path work_root() { return fs::temp_directory_path() / "Radiation" / "mcp"; }

Result<json> compile(Workspace& ws, const json& args) {
    const auto doc = ws.document(args["document_id"]);
    if (!doc) return doc.error();
    const auto profile = ws.profile(args["profile"]);
    if (!profile) return profile.error();
    CompileRequest r;
    r.map = (*doc)->map.content(); // shares all brushes, and later edits do not touch it
    r.profile = **profile;
    r.name = map_name(args.contains("name") ? path_from_utf8(args["name"].get<std::string>()) : (*doc)->path);
    r.source_folder = (*doc)->path.parent_path();
    r.compiler = find_compiler(r.profile, ws.config().program_folder);
    r.work_folder = work_root() / (r.name + "-" + std::to_string(hash64(path_to_utf8((*doc)->path) + (*doc)->id) % 100000000));
    r.from_scratch = args.value("from_scratch", false);
    const std::string preset = args.value("preset", standard_presets()[0].name);
    const auto known = std::find_if(standard_presets().begin(), standard_presets().end(), [&](const CompilePreset& p) { return iequals(p.name, preset); });
    if (known == standard_presets().end()) return Error{ErrorCode::not_found, "there is no preset with this name.", preset, ""};
    r.preset = *known;
    const bool play = args.value("make_playable", false);
    std::shared_ptr<const ScriptCatalogue> scripts;
    if (const auto list = ws.script_catalogue()) scripts = *list;
    return job_started(ws.start_job("Compile map", [r, play, scripts, source = (*doc)->path](Job& job) mutable -> Result<json> {
        std::string log;
        std::vector<std::string> warnings;
        if (play) warnings = make_playable(r.map, {0, 0, 64}, 0);
        // The script beside the map is copied to the game, and may need things in the map.
        if (std::error_code ec; scripts && !source.empty() && fs::is_regular_file(script_file_of(source), ec)) {
            if (const auto opened = open_script(script_file_of(source), *scripts, r.profile.kind)) {
                for (std::string& note : add_map_helpers(r.map, compile_graph(opened->graph, *scripts, r.profile.kind))) warnings.push_back(std::move(note));
            }
        }
        for (std::string& note : add_blends(r)) warnings.push_back(std::move(note));
        const auto result = compile_map(r, job, [&](std::string_view text) { log += text; });
        if (!result) return result.error();
        json items = json::array(), line = json::array();
        for (const LogItem& i : result->items) {
            json item{{"severity", to_string(i.severity)}, {"message", i.text}};
            if (!i.hint.empty()) item["hint"] = i.hint;
            if (i.object) item["object_id"] = i.object;
            if (i.point) item["place"] = {i.point->x, i.point->y, i.point->z};
            items.push_back(std::move(item));
        }
        for (const Vec3& p : result->leak_line) line.push_back({p.x, p.y, p.z});
        json out{{"ok", !result->bsp.empty()}, {"leaked", result->leaked}, {"leak_line", line}, {"problems", items}, {"commands", result->commands},
                 {"stages", result->plan.reason}, {"seconds", result->seconds}, {"map", r.name}};
        if (!result->bsp.empty()) {
            const fs::path home = output_folder(r.profile, work_root() / "play");
            const auto installed = install_map(result->bsp, r.name, source, r.profile, home);
            if (!installed) return installed.error();
            warnings.insert(warnings.end(), installed->begin(), installed->end());
            out["bsp"] = path_to_utf8(home / "etmain" / "maps" / (r.name + ".bsp"));
        }
        out["warnings"] = warnings;
        // The end says most, and a whole log would fill the answer.
        out["log_end"] = log.size() > 4000 ? log.substr(log.size() - 4000) : log;
        return out;
    }));
}

Result<json> launch(Workspace& ws, const json& args) {
    bool allowed = ws.config().allow_launch;
    if (EditorLink* editor = ws.editor()) {
        if (auto s = editor->on_main([&] { allowed = editor->may_launch(); }); !s) return s.error();
    }
    if (!allowed) {
        return Error{ErrorCode::access_denied, "starting the game is turned off.", "",
                     ws.editor() ? "Ask the user to turn on \"and may start the game\" in Edit, Preferences." : "The user can allow it by starting spline-mcp with --allow-launch."};
    }
    const auto profile = ws.profile(args["profile"]);
    if (!profile) return profile.error();
    const std::string name = args["map"];
    if (name != map_name(path_from_utf8(name))) return Error{ErrorCode::invalid_argument, "this is not the name of a map.", name, "Use the \"map\" that compile_map returned."};
    LaunchOptions options;
    if (args.contains("width") || args.contains("height")) options.screen = LaunchOptions::Screen::window;
    options.width = args.value("width", 1280);
    options.height = args.value("height", 720);
    const std::string team = args.value("team", "");
    options.team = team == "axis" ? 1 : team == "allies" ? 2 : 0;
    options.player_class = args.value("class", 0);
    options.bots = args.value("bots", 0);
    const fs::path home = output_folder(**profile, work_root() / "play");
    auto command = launch_command(**profile, name, home, options);
    if (!command) return command.error();
    if (auto s = write_join_file(**profile, name, home, options); !s) return s.error();
    command->hidden = true; // no console beside the window of the game
    const fs::path log_file = home / ((*profile)->mod.empty() ? "etmain" : (*profile)->mod) / "etconsole.log";
    return job_started(ws.start_job("Game", [command = *command, log_file](Job& job) -> Result<json> {
        auto game = Process::start(command);
        if (!game) return game.error();
        job.report(0, "The game runs");
        while ((*game)->running()) {
            if (job.cancel_requested()) (*game)->stop();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        json out{{"exit_code", (*game)->exit_code()}, {"errors", json::array()}};
        if (const auto log = read_file(log_file, 64u << 20)) out["errors"] = game_errors(*log);
        return out;
    }));
}

Result<Image> load_picture(Workspace& ws, const std::string& name) {
    const auto path = ws.readable(name);
    if (!path) return path.error();
    const auto data = read_file(*path, 256u << 20);
    if (!data) return data.error();
    return decode_image(*data);
}

Result<json> compare_pictures(Workspace& ws, const json& args) {
    const auto a = load_picture(ws, args["before"]), b = load_picture(ws, args["after"]);
    if (!a || !b) return a ? b.error() : a.error();
    json out{{"before_size", {a->width, a->height}}, {"after_size", {b->width, b->height}}};
    if (a->width != b->width || a->height != b->height) {
        out.update({{"same", false}, {"different", 1.0}, {"largest", 255}});
        return out;
    }
    const int allowed = args.value("tolerance", 2);
    Image shown = *b;
    std::size_t different = 0;
    int largest = 0, x0 = a->width, y0 = a->height, x1 = -1, y1 = -1;
    for (std::size_t i = 0; i < a->rgba.size(); i += 4) {
        int most = 0;
        for (std::size_t c = 0; c < 3; ++c) most = std::max(most, std::abs(a->rgba[i + c] - b->rgba[i + c]));
        largest = std::max(largest, most);
        // The picture of the differences is dark where nothing changed.
        const auto dim = [&](std::size_t c) { return static_cast<std::uint8_t>(b->rgba[i + c] / 5); };
        const bool differs = most > allowed;
        shown.rgba[i] = differs ? 255 : dim(0);
        shown.rgba[i + 1] = differs ? 60 : dim(1);
        shown.rgba[i + 2] = differs ? 40 : dim(2);
        shown.rgba[i + 3] = 255;
        if (!differs) continue;
        ++different;
        const int x = static_cast<int>(i / 4) % a->width, y = static_cast<int>(i / 4) / a->width;
        x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    }
    const double share = a->rgba.empty() ? 0 : static_cast<double>(different) * 4 / static_cast<double>(a->rgba.size());
    out.update({{"same", different == 0}, {"different", share}, {"largest", largest}});
    if (different) out["area"] = {x0, y0, x1 + 1, y1 + 1};
    if (args.contains("save_as")) {
        const auto path = ws.writable(args["save_as"].get<std::string>(), ".png");
        if (!path) return path.error();
        const FileStamp none; // never replaces a file
        if (auto s = save_file(*path, encode_png(shown), {.backups = 0, .expected = &none}); !s) return s.error();
        out["path"] = path_to_utf8(*path);
    }
    return out;
}

} // namespace

std::vector<Tool> play_tools() {
    std::vector<Tool> tools;
    json preset = text("How much time to spend");
    preset["enum"] = json::array();
    for (const CompilePreset& p : standard_presets()) preset["enum"].push_back(p.name);
    const json profile = text("A name from list_profiles");
    tools.push_back({"compile_map", "Compile a map",
                     "Starts a job that runs q3map2 on the map as it is in memory, and copies a finished map to the home folder of the profile. It skips stages that a change does not need. "
                     "The result has ok, leaked, leak_line, problems with object_id, the exact commands and the end of the log.",
                     object({{"document_id", text("From open_map or create_map, or \"editor\"")}, {"profile", profile}, {"preset", preset}, {"name", text("Name of the finished map. That of the file when left out")},
                             {"from_scratch", flag("Run all stages")}, {"make_playable", flag("Add a spawn point and a spawn area to the compiled copy when the map has none")}},
                            {"document_id", "profile"}),
                     started_schema(), false, false, compile});
    tools.push_back({"launch_game", "Start the game",
                     "Starts the game of a profile in a compiled map, as a job that runs as long as the game does. cancel_job stops the game. The result has its exit code and the errors from its log. "
                     "It is off until the user allows it, and starts no other program.",
                     object({{"profile", profile}, {"map", text("The \"map\" that compile_map returned")}, {"team", choice("Only ET: Legacy joins by itself", {"axis", "allies"})},
                             {"class", integer("0 soldier, 1 medic, 2 engineer, 3 field ops, 4 covert ops", 0, 4)}, {"bots", integer("Omni-bot players", 0, 63)}, {"width", integer("Of a window. The game remembers it. Its own settings stay when left out", 320, 16384)}, {"height", integer("", 240, 16384)}},
                            {"profile", "map"}),
                     started_schema(), false, true, launch});
    const json size = list("Width and height", integer("", 0, INT32_MAX), 2);
    tools.push_back({"compare_screenshot", "Compare two pictures", "Compares two PNG, JPG or TGA files of the same size, pixel by pixel.",
                     object({{"before", text("Path of a picture")}, {"after", text("Path of a picture")}, {"tolerance", integer("How far a colour from 0 to 255 may be off. 2 when left out", 0, 255)},
                             {"save_as", text("Also save a new .png that shows the differences in red")}},
                            {"before", "after"}),
                     object({{"same", flag("")}, {"different", number("Share of the pixels, from 0 to 1")}, {"largest", integer("Largest difference of a colour", 0, 255)},
                             {"area", list("Left, top, right and bottom of what differs", integer("", 0, INT32_MAX), 4)}, {"before_size", size}, {"after_size", size}, {"path", text("The picture of the differences")}},
                            {"same", "different", "largest"}),
                     false, false, compare_pictures});
    return tools;
}

} // namespace spline::mcp
