#pragma once
// Three tools that do a lot with few clicks: the base of a team, cabinets with
// health and ammunition, and fences along a line.
#include "bots/team_base.h"
#include "map/cabinet.h"
#include "map/fence.h"
#include "ui/editor.h"

#include <imgui.h>

namespace spline {

struct PaneInput;

class QuickTools {
public:
    enum class What { base, supplies, fence };
    explicit QuickTools(Editor& editor) : editor_(editor), fence(usual_fence(FenceKind::fence)) {}

    void start(What what);
    void leave();
    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    void draw_options();
    std::string hint() const;
    bool ready() const { return what_ == What::fence && !fence.corners.empty(); }
    bool finish();    // Enter: makes the fence
    bool step_back(); // takes the last point back
    bool cancel();    // the line that is drawn. False when there is none
    bool busy() const { return job_ != nullptr; }
    std::function<void()> on_done;
    double view_yaw = 0; // where the camera looks

private:
    Editor& editor_;
    What what_ = What::base;
    JobPtr job_;
    // Where the cabinets go for a place of the mouse.
    std::optional<CabinetSpec> spot(const PaneInput& pane) const;
    const FenceLine& line(std::optional<Vec3> mouse) const;
    mutable GroundAt ground_;
    mutable std::pair<std::uint64_t, std::uint64_t> ground_state_{UINT64_MAX, UINT64_MAX};
    mutable FenceLine line_;
    mutable Fence line_of_;
    mutable bool line_ready_ = false;

public:
    // The settings, for tests and pictures too.
    BaseSpec base;
    bool look_out = true; // to the way out. Otherwise where the camera looks
    CabinetSpec supplies;
    Fence fence; // its corners are what was clicked so far
};

} // namespace spline
