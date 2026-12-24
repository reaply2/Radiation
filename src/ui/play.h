#pragma once
// Compiles the open map and starts the game in it. All of it runs in jobs.
#include "build/compile.h"
#include "build/launch.h"
#include "script/trace.h"
#include "ui/editor.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace spline {

class Play {
public:
    enum class Mode {
        compile, // only make the map
        play,
        here, // play a copy in which you start at the camera
    };

    Play(Editor& editor, const std::filesystem::path& program_folder);
    ~Play();

    // Looks at the map as it is now. Saving it first is up to the caller.
    void start(Mode mode, Vec3 eye, double yaw, bool from_scratch = false);
    void cancel();
    bool busy() const { return job_ != nullptr; }
    float progress() const { return job_ ? job_->progress() : 0; }
    std::string step() const { return job_ ? job_->message() : std::string(); }
    Mode mode() const { return mode_; }

    // The log of the last run, line by line.
    const std::vector<std::string>& log() const { return log_; }
    // What the last finished run found, and null before the first.
    const CompileResult* result() const { return result_.get(); }
    const std::vector<std::string>& warnings() const { return warnings_; }
    const std::string& verdict() const { return verdict_; } // one line for people
    bool good() const { return good_; }

    // The way from the hole to an entity, while the map has one.
    const std::vector<Vec3>& leak_line() const;
    bool show_leak = true;

    bool game_running() const { return game_ != nullptr; }
    std::uint32_t game_id() const { return game_ ? game_->id() : 0; }
    void stop_game();

    // What the script does in the running game, when LaunchOptions::watch_script was on.
    struct Live {
        std::unordered_map<NodeId, std::chrono::steady_clock::time_point> nodes; // when each ran last
        std::vector<TraceStep> steps; // newest last
        std::vector<NodeId> step_nodes;
        std::uint64_t dropped = 0; // from the front of the list
        bool on = false;
    };
    const Live& live() const { return live_; }
    static constexpr std::chrono::milliseconds glow{2000}; // how long a node stays lit

    // Notices the end of the game. Call it once per frame.
    void update();
    double seconds_to_update() const; // negative when nothing waits

    std::vector<CompilePreset> presets() const; // the standard ones and the user's
    CompilePreset preset() const;               // the chosen one
    std::filesystem::path compiler() const;
    // The newest .bsp of the open map, or empty. The name alone, as it need not exist.
    std::filesystem::path compiled_file() const;
    std::uint64_t runs = 0; // finished ones
    std::filesystem::path output() const; // the home folder of the game
    std::filesystem::path own_folder() const; // for files of the editor
    std::vector<std::string> commands() const; // of the chosen preset, for people
    std::uint64_t version = 0;            // grows with every change

private:
    struct Shared {
        std::mutex mutex;
        std::string text;
        bool told = false; // the main thread will look
    };
    CompileRequest request() const;
    void take_text();
    void read_game_log();
    void read_steps();

    Editor& editor_;
    const std::filesystem::path program_folder_;
    JobPtr job_;
    Mode mode_ = Mode::play;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::vector<std::string> log_;
    std::shared_ptr<CompileResult> result_;
    std::vector<std::string> warnings_;
    std::string verdict_;
    bool good_ = false;
    std::unique_ptr<Process> game_;
    std::chrono::steady_clock::time_point game_start_{}, look_at_{};
    std::filesystem::path game_log_;
    Live live_;
    std::shared_ptr<ScriptTrace> trace_;
    CompiledGraph traced_;
    std::uint64_t log_read_ = 0;
    JobPtr log_job_;
};

} // namespace spline
