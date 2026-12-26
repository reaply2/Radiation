#pragma once
// The base of a team in one step: spawn points on free floor that look the way
// out, the area that players choose on the map, and the view of the map.
#include "bots/nav_world.h"
#include "map/building.h"

#include <optional>

namespace spline {

struct BaseSpec {
    bool axis = false;
    Vec3 place;                // on the floor, in the middle
    int count = 16;
    std::string name;          // that players read. Empty for a usual one
    std::optional<double> yaw; // all look there. Without it, the way out
};
struct BasePlan {
    std::vector<Vec3> feet;
    std::vector<int> yaw;
};
constexpr int most_in_base = 64;
// Slow on large maps, so call it in a job. Fails when there is no room for a single player.
Result<BasePlan> plan_base(const NavWorld& world, const MapContent& map, const BaseSpec& spec);
// The spawn points, and the area last.
Result<std::vector<ObjectId>> add_base(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const BaseSpec& spec, const BasePlan& plan);

} // namespace spline
