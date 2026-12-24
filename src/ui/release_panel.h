#pragma once
// The Release window: texts for the menus, the two pictures, and the pk3.
#include "build/package.h"
#include "ui/play.h"
#include "ui/viewport.h"

namespace spline {

class ReleasePanel {
public:
    ReleasePanel(Editor& editor, Play& play, Viewports& views) : editor_(editor), play_(play), views_(views) {}

    void open() { open_ = true, loaded_ = UINT64_MAX; }
    void draw();
    void update(); // once per frame, also while the window is closed
    void make_loading_picture(); // from the 3D view
    void make_command_map();     // from above, and it tells the map which area it shows
    void make_package();         // compiles first
    bool busy() const { return waiting_ || job_ != nullptr; }
    const PackageResult* result() const { return result_ ? &*result_ : nullptr; }
    std::function<void()> compile; // saves and compiles the map

private:
    void load();
    void save_arena();
    void save_picture(const std::string& file, Image image, std::string shader);
    std::string name() const { return map_name(editor_.path()); }

    Editor& editor_;
    Play& play_;
    Viewports& views_;
    bool open_ = false, waiting_ = false, compiled_ = false, has_loading_ = false, has_map_ = false;
    std::uint64_t loaded_ = UINT64_MAX;
    ArenaInfo arena_;
    JobPtr job_;
    std::optional<PackageResult> result_;
    std::filesystem::path made_;
};

} // namespace spline
