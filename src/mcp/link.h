#pragma once
// What the tools can do with an open editor. The editor implements it, and so
// does the self-test with a stand-in.
#include "bots/bot_files.h"
#include "bots/nav_world.h"
#include "core/file_io.h"
#include "map/document.h"
#include "mcp/schema.h"
#include "script/graph.h"
#include "vfs/image.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spline::mcp {

struct Shot {
    bool map_only = true; // without the panels
    std::optional<Vec3> from;
    double yaw = 0, pitch = 0;
};

// The script of the map in the editor. Copying it is cheap.
struct ScriptState {
    std::shared_ptr<const ScriptCatalogue> catalogue;
    ScriptCheck with; // without the names of the map
    Graph graph;
    std::optional<FileStamp> stamp; // of the script file
    std::uint64_t state = 0;        // of its undo steps
    bool modified = false;
};

struct BotState {
    BotData data;
    OpenedBots opened;
    SurfaceLookup surfaces; // of the game files, or none
    std::uint64_t state = 0;
    bool modified = false;
    std::function<void(MapContent&)> solids = {}; // adds what stops players at models, or none
};

enum class Part { map, script, bots }; // each has undo steps of its own

class EditorLink {
public:
    virtual ~EditorLink() = default;

    // Runs this on the main thread and waits for it. Fails when the editor
    // closes or does not get to it in time. All other functions must be called
    // from inside such a function.
    virtual Status on_main(const std::function<void()>& function) = 0;

    virtual MapDocument& document() = 0;
    virtual std::filesystem::path path() const = 0;
    virtual std::optional<FileStamp> stamp() const = 0;
    virtual std::uint64_t version() const = 0; // changes when another map is opened
    virtual void before_change() = 0;          // ends a drag that is going on
    virtual void after_change() = 0;           // shows it
    virtual void saved(const std::filesystem::path& path, const FileStamp& stamp, std::uint64_t state, std::uint64_t version) = 0;
    virtual Status open(const std::filesystem::path& path) = 0; // refuses when there are unsaved changes
    virtual bool busy() const = 0;                              // still loading or saving

    virtual ScriptState script() const = 0;
    virtual Status edit_script(const std::string& label, Graph graph) = 0; // one undo step
    virtual void script_saved(const FileStamp& stamp, std::uint64_t state, std::uint64_t version) = 0;
    virtual BotState bots() const = 0;
    virtual Status edit_bots(const std::string& label, BotData data) = 0; // one undo step
    virtual void bots_saved(OpenedBots now, std::uint64_t state, std::uint64_t version) = 0;
    virtual UndoStack& history(Part part) = 0;
    virtual void step(bool undo, Part part) = 0; // an objective is one step in both

    virtual json state() const = 0;   // selection, camera, view
    virtual json actions() const = 0; // every command of the editor
    virtual Status invoke(const std::string& id) = 0;
    virtual Result<Image> picture(const Shot& shot) = 0;
    virtual std::vector<double> frame_times(int count) = 0; // milliseconds
    virtual bool may_launch() const = 0; // the user allowed tools to start the game
};

} // namespace spline::mcp
