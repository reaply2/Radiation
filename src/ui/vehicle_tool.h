#pragma once
// The vehicle tool: click where a truck or a tank starts and along the way that
// it drives. The points can be dragged until the way is right, also later.
#include "map/vehicle.h"
#include "script/templates.h"
#include "ui/editor.h"

#include <imgui.h>

namespace spline {

struct PaneInput;

class VehicleTool {
public:
    explicit VehicleTool(Editor& editor);

    TemplateOptions options; // of the next one
    void change(const Vehicle& vehicle); // its way is what the mouse changes now
    bool damage = true; // of the next one, or of the one that is changed
    bool changing() const { return changing_.has_value(); }
    void leave();       // when another tool is chosen. A new way stays for the next time

    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    void draw_options();
    std::string hint() const;
    bool finish();      // Enter: makes the vehicle, or gives it the new way
    bool ready() const { return route().has_value(); }
    bool step_back();   // takes the last change of the way back. False when there is none
    bool dragging() const { return drag_ >= 0; }
    void stop_drag();
    std::function<void()> on_done; // the tool has nothing more to do

    std::vector<Vec3>& corners() { return corners_; }

private:
    const VehicleKind& kind() const;
    std::optional<Vec3> place(const PaneInput& pane) const;
    int corner_under(const PaneInput& pane) const;    // or -1
    int part_under(const PaneInput& pane) const;      // the line behind this corner, or -1
    const std::optional<Route>& route() const;        // planned again only when something changed
    void remember() { before_.push_back(corners_); if (before_.size() > 200) before_.erase(before_.begin()); }

    Editor& editor_;
    std::vector<Vec3> corners_;
    std::vector<std::vector<Vec3>> before_;
    std::optional<Vehicle> changing_;
    int drag_ = -1, pane_ = -1;
    double level_ = 0;
    std::string last_name_;
    std::pair<TemplateOptions, bool> before_change_;

    mutable std::optional<Route> route_;
    mutable std::string problem_;
    mutable std::vector<Vec3> planned_;
    mutable const VehicleKind* planned_for_ = nullptr;
    mutable std::pair<std::uint64_t, std::uint64_t> planned_map_{UINT64_MAX, UINT64_MAX};
};

} // namespace spline
