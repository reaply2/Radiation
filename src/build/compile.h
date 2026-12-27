#pragma once
// Turns a map into what the game loads, with q3map2. Everything happens in a
// work folder of the editor. Only a finished map goes to the game's folder.
#include "build/compile_log.h"
#include "core/jobs.h"
#include "core/process.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace spline {

class ShaderIndex;

// The options of each stage as one would type them. An empty stage is left out.
struct CompilePreset {
    std::string name, bsp = "-meta", vis, light;
    friend bool operator==(const CompilePreset&, const CompilePreset&) = default;
};
const std::vector<CompilePreset>& standard_presets(); // Quick look, Normal, Final
std::vector<std::string> split_options(std::string_view text); // "a b" stays one with quotes

// The name that the game uses: lower case, and only letters that are safe in it.
std::string map_name(const std::filesystem::path& file);

// Where to find the compiler, in this order: the profile, then beside the editor.
std::filesystem::path find_compiler(const GameProfile& profile, const std::filesystem::path& program_folder);

struct CompileRequest {
    bool smooth = false; // light goes smoothly from one part of the ground to the next. add_blends sets it.
    MapContent map; // a snapshot
    std::string name;
    GameProfile profile;
    std::filesystem::path compiler, work_folder;
    std::filesystem::path source_folder; // of the map file, for pictures that lie beside it. May be empty
    CompilePreset preset;
    bool from_scratch = false; // do not skip anything
    bool small_detail = true;  // small blocks inside of the map count as detail. add_blends does it, in this copy
    std::vector<ObjectId> made_detail; // the blocks that it was. A leak after that takes it back
    std::vector<std::string> news; // for the beginning of the log, about what was done to the copy
};

// What has to run after a change.
enum class CompileNeed { nothing, entities, everything };
struct CompilePlan {
    CompileNeed need = CompileNeed::everything;
    std::string reason; // for people
};

// Remembers what the finished .bsp in a work folder was made from.
struct CompileState {
    std::string structure, entities, options; // hashes. The structure decides about geometry and light
    std::vector<std::string> spots; // place of each point entity
    bool leaked = false;
};
CompileState describe(const CompileRequest& request);
// `inside` says whether a place is in the open part of the compiled map.
CompilePlan plan_compile(const CompileState& now, const CompileState* before, const std::function<bool(Vec3)>& inside);

struct CompileResult {
    CompilePlan plan;
    bool leaked = false;
    std::string too_much; // why the game would not load it, or empty
    std::vector<Vec3> leak_line;
    std::vector<LogItem> items; // with the objects they are about
    std::vector<std::string> commands;
    std::filesystem::path bsp;
    double seconds = 0;
};
// Runs in a job, which shows the progress and can be cancelled. The output goes
// to `output` in pieces, and to a log file in the work folder.
Result<CompileResult> compile_map(const CompileRequest& request, Job& job, const std::function<void(std::string_view)>& output);
std::vector<ProcessOptions> compile_commands(const CompileRequest& request); // the same, only to look at

// Old ways to paint ground name a small picture that says which texture goes
// where ("alphamap" or "_indexmap", see LoadEntityIndexMap in map.cpp of q3map2),
// and people keep it beside the map. This puts a copy where the compiler looks.
// Without the picture the ground keeps the textures of its sides, because the
// compiler would stop. Returns notes for people. add_blends calls it.
std::vector<std::string> add_index_maps(CompileRequest& request, const Vfs* vfs);

// For patches with two textures: changes the map of the request, and writes the
// pictures and shaders that the compiler and the game need. Without `vfs` it
// reads the game files itself. Call it before compile_map. Returns notes for people.
std::vector<std::string> add_blends(CompileRequest& request, std::shared_ptr<const Vfs> vfs = nullptr, const ShaderIndex* shaders = nullptr);

// Is this place in the open part of a compiled map? Input is hostile. A damaged
// file gives false.
bool open_place(std::string_view bsp, Vec3 place);

} // namespace spline
