#pragma once
// What the tools can do with an open editor. The editor implements it, and so
// does the self-test with a stand-in.
#include "core/file_io.h"
#include "map/document.h"
#include "mcp/schema.h"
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

    virtual json state() const = 0;   // selection, camera, view
    virtual json actions() const = 0; // every command of the editor
    virtual Status invoke(const std::string& id) = 0;
    virtual Result<Image> picture(const Shot& shot) = 0;
    virtual std::vector<double> frame_times(int count) = 0; // milliseconds
    virtual bool may_launch() const = 0; // the user allowed tools to start the game
};

} // namespace spline::mcp
