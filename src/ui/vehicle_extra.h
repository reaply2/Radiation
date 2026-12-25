#pragma once
// Two small tools for a vehicle that is there already: a click on its way puts
// a roadblock there, and a click on the ground puts down the gold that it waits for.
#include "map/vehicle.h"
#include "ui/editor.h"

#include <imgui.h>

namespace spline {

struct PaneInput;

// The ground under the mouse where something can drive or stand, on a grid of 8.
std::optional<Vec3> ground_under(const Editor& editor, const PaneInput& pane, double level, double above);

class VehicleExtra {
public:
    enum class What { roadblock, cargo };
    explicit VehicleExtra(Editor& editor) : editor_(editor) {}

    void start(What what);
    void mean(const std::string& base) { base_ = base; } // this vehicle, when there are several
    void input(const PaneInput& pane);
    void draw(const PaneInput& pane, ImDrawList* list);
    void draw_options();
    std::string hint() const;
    std::function<void()> on_done;

    double width = 224;
    int crates = 2;
    std::string block_name = "Roadblock", crate_name = "Gold Crate";

private:
    struct Way {
        Vehicle vehicle;
        Route route;
    };
    const std::vector<Way>& ways() const; // read again only when the map changed
    const Way* chosen() const;            // of the gold
    struct Spot {
        const Way* way = nullptr;
        Vec3 at;
        double yaw = 0;
        std::string problem;
    };
    const Spot& spot(Vec3 mouse) const; // the place of a way that is closest

    Editor& editor_;
    What what_ = What::roadblock;
    std::string base_;
    bool other_side_ = false;
    mutable std::vector<Way> ways_;
    mutable std::pair<std::uint64_t, std::uint64_t> read_{UINT64_MAX, UINT64_MAX};
    mutable Spot spot_;
    mutable std::optional<Vec3> spot_for_;
};

} // namespace spline
