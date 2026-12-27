#include "ui/play.h"

#include "bots/bot_script.h"
#include "build/bot_install.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/solid.h"
#include "script/map_helpers.h"

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {

namespace {
// Waypoints and goals for a map that has none.
Status make_bots(MapContent map, const AssetsPtr& files, BotData& data, JobSystem& jobs, Job& job) {
    if (files) add_solids(map, *files->vfs, files->shaders);
    const NavWorld world = NavWorld::build(map, files ? surfaces_of({files, &files->shaders}) : SurfaceLookup(surface_by_name));
    auto made = generate_waypoints(world, map, {}, {}, jobs, &job);
    if (!made) return made.error();
    data.nav = std::move(made->nav);
    if (data.goals.goals.empty()) {
        for (const Suggestion& s : suggest_goals(map, game_goals(map), data.goals, WayGraph(data.nav, &world), world, &job)) data.goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
    }
    return {};
}
} // namespace

Play::Play(Editor& editor, const fs::path& program_folder) : editor_(editor), program_folder_(program_folder.has_filename() ? program_folder : program_folder.parent_path()) {}

Play::~Play() { cancel(); }

void Play::cancel() {
    if (job_) job_->cancel();
}

std::vector<CompilePreset> Play::presets() const {
    std::vector<CompilePreset> all = standard_presets();
    all.insert(all.end(), editor_.settings.presets.begin(), editor_.settings.presets.end());
    return all;
}

CompilePreset Play::preset() const {
    const auto all = presets();
    const auto it = std::find_if(all.begin(), all.end(), [&](const CompilePreset& p) { return p.name == editor_.settings.preset; });
    return it == all.end() ? all.front() : *it;
}

fs::path Play::compiler() const {
    const GameProfile* profile = editor_.settings.active();
    return find_compiler(profile ? *profile : GameProfile{}, program_folder_);
}

fs::path Play::own_folder() const { return editor_.data_folder.empty() ? fs::temp_directory_path() / "Radiation" : editor_.data_folder; }

fs::path Play::output() const {
    const GameProfile* profile = editor_.settings.active();
    const fs::path own = editor_.data_folder.empty() ? fs::temp_directory_path() / "Radiation" : editor_.data_folder;
    return profile ? output_folder(*profile, own / "play") : own / "play";
}

CompileRequest Play::request() const {
    CompileRequest r;
    if (const GameProfile* profile = editor_.settings.active()) r.profile = editor_.with_imported(*profile);
    r.name = map_name(editor_.path());
    r.source_folder = editor_.path().parent_path();
    r.compiler = compiler();
    r.preset = preset();
    r.small_detail = editor_.settings.small_detail;
    // Two maps with one name in different folders must not share their files.
    const std::string where = path_to_utf8(editor_.path().parent_path());
    char mark[17];
    std::snprintf(mark, sizeof mark, "%08x", static_cast<unsigned>(hash64(where)));
    const fs::path own = editor_.data_folder.empty() ? fs::temp_directory_path() / "Radiation" : editor_.data_folder;
    r.work_folder = own / "compile" / (r.name + "-" + mark);
    return r;
}

std::filesystem::path Play::compiled_file() const {
    const CompileRequest r = request();
    std::filesystem::path file = r.work_folder / "etmain" / "maps" / (r.name + ".bsp");
    // A map without a name shares its place with earlier ones, so only what was just made counts.
    if (editor_.path().empty() && (!result_ || result_->bsp != file)) return {};
    return file;
}

std::vector<std::string> Play::commands() const {
    std::vector<std::string> out;
    const CompileRequest r = request();
    for (const ProcessOptions& command : compile_commands(r)) out.push_back(shown_command(command));
    if (const auto command = launch_command(r.profile, r.name, output(), editor_.settings.play)) out.push_back(shown_command(*command));
    return out;
}

void Play::start(Mode mode, Vec3 eye, double yaw, bool from_scratch) {
    if (job_) return;
    if (!editor_.settings.active()) {
        editor_.report(Severity::error, "Choose your game folder first: File, Game folders.");
        return;
    }
    if (editor_.script.text.settle([this, mode, eye, yaw, from_scratch] { start(mode, eye, yaw, from_scratch); })) return;
    if (editor_.script.text.unfinished()) {
        editor_.report(Severity::error, "The text of the script is not finished. " + editor_.script.text.why() + " Correct it in the Script window, or put it back there.");
        return;
    }
    const MapContent& open = editor_.document().content();
    if (open.entities.empty() || std::all_of(open.entities.begin(), open.entities.end(), [](const Entity& e) { return e.primitives.empty(); })) {
        editor_.report(Severity::error, "The map is empty. Build a room first, with the buttons on the left.");
        return;
    }
    if (mode != Mode::compile && game_) {
        // The game has the map open and would show the old one.
        stop_game();
    }
    mode_ = mode;
    log_.clear();
    result_.reset();
    warnings_.clear();
    verdict_.clear();
    good_ = false;
    shared_ = std::make_shared<Shared>();
    ++version;

    struct Outcome {
        std::shared_ptr<CompileResult> result;
        std::vector<std::string> warnings;
        std::optional<ProcessOptions> game;
        std::optional<Error> error;
        CompiledGraph script;
    };
    auto r = std::make_shared<CompileRequest>(request());
    r->map = open;
    r->from_scratch = from_scratch;
    const LaunchOptions options = editor_.settings.play;
    job_ = editor_.jobs.submit("Compile map", [this, r, mode, eye, yaw, options, source = editor_.path(), home = output(), shared = shared_, graph = editor_.script.graph(), scripts = editor_.script.catalogue, bots = editor_.bots.data(), bot_script = editor_.bots.opened().script, files = editor_.assets, own_dir = own_folder(), &back = editor_.jobs](Job& own) {
        const auto print = [&](std::string_view text) {
            bool tell = false;
            {
                const std::lock_guard lock(shared->mutex);
                shared->text += text;
                tell = !std::exchange(shared->told, true);
            }
            // Many small pieces become one redraw.
            if (tell) back.post_to_main([this, shared] {
                if (shared == shared_) take_text();
            });
        };
        auto out = std::make_shared<Outcome>();
        if (mode == Mode::here) {
            r->map = start_here(r->map, eye, yaw);
            r->name += "_here";
        }
        if (mode != Mode::compile) out->warnings = make_playable(r->map, eye, yaw);
        // As it is in the editor now, also when it is not saved.
        out->script = compile_graph(graph, *scripts, r->profile.kind);
        for (std::string& note : add_map_helpers(r->map, out->script)) out->warnings.push_back(std::move(note));
        for (std::string& note : add_blends(*r, files ? files->vfs : nullptr, files ? &files->shaders : nullptr)) out->warnings.push_back(std::move(note));
        auto compiled = compile_map(*r, own, print);
        if (!compiled) {
            out->error = compiled.error();
        } else {
            out->result = std::make_shared<CompileResult>(std::move(*compiled));
            if (!out->result->bsp.empty()) {
                own.report(1, "Copying the map to the game");
                // A map without a file is always "untitled", and must not find the script of another one.
                const std::string& script = out->script.text;
                std::error_code ec;
                const bool own_script = !script.empty() || (source.empty() && std::filesystem::exists(home / "etmain" / "maps" / (r->name + ".script"), ec));
                auto installed = install_map(out->result->bsp, r->name, source, r->profile, home, own_script ? &script : nullptr);
                if (!installed) out->error = installed.error();
                else out->warnings.insert(out->warnings.end(), installed->begin(), installed->end());
                if (!out->error && mode != Mode::compile) {
                    if (options.bots > 0) {
                        BotData data = bots;
                        if (data.nav.empty()) {
                            own.report(1, "Making waypoints for the bots");
                            if (auto made = make_bots(r->map, files, data, back, own); !made) out->warnings.push_back(made.error().text());
                            else out->warnings.push_back("This map has no waypoints yet, so the bots use some that were made for this start. Generate your own in the Bots window to keep and change them.");
                        }
                        auto folder = install_bots(data, bot_script, r->name, r->profile, options.bots, own_dir / "omni-bot", &own);
                        if (folder) r->profile.omnibot_path = *folder;
                        else out->warnings.push_back(folder.error().text());
                    } else if (std::error_code none; std::filesystem::exists(own_dir / "omni-bot" / "copied.txt", none)) {
                        // The game remembers that bots were wanted last time.
                        static_cast<void>(set_bot_count(own_dir / "omni-bot", 0));
                    }
                    auto command = launch_command(r->profile, r->name, home, options);
                    if (!command) out->error = command.error();
                    else if (auto written = write_join_file(r->profile, r->name, home, options); !written) out->error = written.error();
                    else out->game = std::move(*command);
                }
            }
        }
        back.post_to_main([this, shared, out, r, home, mode, eye, watch = options.watch_script] {
            if (shared != shared_) return;
            take_text();
            job_.reset();
            ++version;
            ++runs;
            result_ = out->result;
            warnings_ = out->warnings;
            for (const std::string& w : warnings_) editor_.report(Severity::warning, w);
            if (out->error) {
                verdict_ = out->error->code == ErrorCode::cancelled ? "Stopped." : out->error->text();
                editor_.report(out->error->code == ErrorCode::cancelled ? Severity::info : Severity::error, verdict_);
                return;
            }
            char seconds[32];
            std::snprintf(seconds, sizeof seconds, "%.1f", result_->seconds);
            if (result_->bsp.empty()) {
                const auto problem = std::find_if(result_->items.begin(), result_->items.end(), [](const LogItem& i) { return i.severity == Severity::error; });
                verdict_ = "The map could not be compiled: " + (problem == result_->items.end() ? std::string("see the log.") : problem->text + (problem->hint.empty() ? "" : " " + problem->hint));
                editor_.report(Severity::error, verdict_);
                return;
            }
            if (!result_->too_much.empty()) {
                verdict_ = "The game would not start this map. " + result_->too_much;
                editor_.report(Severity::error, verdict_);
                return;
            }
            good_ = !result_->leaked;
            // The start of Play here can be outside the rooms. Then the map itself may be fine.
            const auto at_eye = [&](const Vec3& p) { return length(p - eye) < 128; };
            const std::vector<Vec3>& line = result_->leak_line;
            const bool from_camera = mode == Mode::here && result_->leaked && !line.empty() && (at_eye(line.front()) || at_eye(line.back()));
            if (from_camera) {
                verdict_ = "The camera was outside your rooms, or the map has a hole. Move the camera into a room and press Play here again.";
                for (LogItem& item : result_->items) {
                    if (item.text.starts_with("The map has a hole.")) item.text = "You start outside the rooms, or the map has a hole.", item.hint = "Compile only tells whether the map itself has one.";
                }
            } else if (result_->leaked) verdict_ = "The map has a hole. Follow the red line and close it. Until then the game draws more than it needs.";
            else if (result_->plan.need == CompileNeed::nothing) verdict_ = "Nothing changed since the last time.";
            else verdict_ = "Finished in " + std::string(seconds) + " seconds.";
            editor_.report(result_->leaked ? Severity::warning : Severity::info, verdict_);
            if (!out->game) return;
            auto started = Process::start(*out->game);
            if (!started) {
                good_ = false;
                verdict_ = started.error().text();
                editor_.report(Severity::error, verdict_);
                return;
            }
            game_ = std::move(*started);
            game_start_ = look_at_ = std::chrono::steady_clock::now();
            game_log_ = home / (r->profile.mod.empty() ? "etmain" : r->profile.mod) / "etconsole.log";
            live_ = {};
            trace_.reset();
            if (watch) {
                live_.on = true;
                traced_ = std::move(out->script);
                trace_ = std::make_shared<ScriptTrace>(traced_.script);
                log_read_ = 0;
                std::error_code none;
                // Until the game begins a new log, the old one is still there.
                log_read_ = std::filesystem::file_size(game_log_, none);
                if (none) log_read_ = 0;
            }
            editor_.report(Severity::info, "Started the game.");
        });
    });
}

void Play::take_text() {
    std::string text;
    {
        const std::lock_guard lock(shared_->mutex);
        text.swap(shared_->text);
        shared_->told = false;
    }
    if (log_.empty()) log_.emplace_back();
    for (const char c : text) {
        if (c == '\n') log_.emplace_back();
        else if (c != '\r') log_.back() += c;
    }
    if (log_.size() > 50000) log_.erase(log_.begin(), log_.begin() + 10000);
    ++version;
}

const std::vector<Vec3>& Play::leak_line() const {
    static const std::vector<Vec3> none;
    return result_ && show_leak ? result_->leak_line : none;
}

void Play::stop_game() {
    if (!game_) return;
    trace_.reset();
    live_.on = false, live_.nodes.clear();
    game_->stop();
    game_.reset();
    ++version;
}

double Play::seconds_to_update() const {
    if (!game_) return -1;
    return std::max(std::chrono::duration<double>(look_at_ - std::chrono::steady_clock::now()).count(), 0.0);
}

void Play::update() {
    if (!game_ || std::chrono::steady_clock::now() < look_at_) return;
    look_at_ = std::chrono::steady_clock::now() + (trace_ ? std::chrono::milliseconds(200) : std::chrono::milliseconds(1000));
    if (trace_) {
        read_steps();
        const auto now = std::chrono::steady_clock::now();
        if (std::erase_if(live_.nodes, [&](const auto& n) { return now - n.second > glow; }) > 0) ++version;
    }
    if (game_->running()) return;
    const bool quick = std::chrono::steady_clock::now() - game_start_ < std::chrono::seconds(10);
    const int code = game_->exit_code();
    trace_.reset();
    live_.on = false, live_.nodes.clear();
    game_.reset();
    ++version;
    if (code != 0 && quick) editor_.report(Severity::error, "The game ended at once, with code " + std::to_string(code) + ". Start it by itself to see whether it works.");
    read_game_log();
}

void Play::read_steps() {
    if (log_job_) return;
    log_job_ = editor_.jobs.submit("Follow the script of the game", [this, file = game_log_, from = log_read_, trace = trace_, &back = editor_.jobs](Job&) {
        std::error_code ec;
        const std::uint64_t size = std::filesystem::file_size(file, ec);
        std::uint64_t start = from;
        if (!ec && size < start) start = 0; // a new log
        auto steps = std::make_shared<std::vector<TraceStep>>();
        std::uint64_t next = start;
        if (!ec && size > start) {
            if (const auto text = read_file_from(file, start, 4u << 20)) {
                next = start + text->size();
                *steps = trace->add(*text);
            }
        }
        back.post_to_main([this, trace, steps, next] {
            log_job_.reset();
            if (trace != trace_) return;
            log_read_ = next;
            if (steps->empty()) return;
            const auto now = std::chrono::steady_clock::now();
            for (TraceStep& s : *steps) {
                const NodeId node = s.place ? traced_.node_at(*s.place) : 0;
                if (node) live_.nodes[node] = now;
                live_.steps.push_back(std::move(s));
                live_.step_nodes.push_back(node);
            }
            if (constexpr std::size_t most = 5000; live_.steps.size() > most) {
                const auto extra = static_cast<std::ptrdiff_t>(live_.steps.size() - most);
                live_.steps.erase(live_.steps.begin(), live_.steps.begin() + extra);
                live_.step_nodes.erase(live_.step_nodes.begin(), live_.step_nodes.begin() + extra);
                live_.dropped += static_cast<std::uint64_t>(extra);
            }
            ++version;
        });
    });
}

// The game writes its console to a file. Its errors are worth a look.
void Play::read_game_log() {
    editor_.jobs.submit("Read the log of the game", [this, file = game_log_, shared = shared_, &back = editor_.jobs](Job&) {
        const auto text = read_file(file, 64u << 20);
        if (!text) return;
        auto found = std::make_shared<std::vector<std::string>>(game_errors(*text));
        if (found->empty()) return;
        back.post_to_main([this, shared, found] {
            if (shared != shared_) return;
            for (const std::string& said : *found) editor_.report(Severity::warning, "The game said: " + said);
        });
    });
}

} // namespace spline
