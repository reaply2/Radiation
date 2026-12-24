#pragma once
// Makes a first set of waypoints from the map: everything that players can
// reach from the spawn points, sampled every 16 units, and then thinned out.
#include "bots/nav_world.h"
#include "bots/way.h"
#include "core/jobs.h"

#include <optional>

namespace spline {

struct GenerateOptions {
    double spacing = 224;          // about this far between points in the open
    std::optional<Aabb> area;      // only in here. Points that are not generated stay in any case
    bool jumps = true, drops = true, ladders = true;
};
struct Generated {
    NavMap nav;
    std::size_t added = 0, kept = 0, removed = 0;
    std::size_t places = 0;        // sampled places that players reach
    std::vector<std::string> notes;
};
// Fails when the map has no place to stand, or when the job was cancelled.
Result<Generated> generate_waypoints(const NavWorld& world, const MapContent& map, const NavMap& existing, const GenerateOptions& options, JobSystem& jobs, Job* job = nullptr);

// Where players begin: feet positions, with 2 for Axis and 4 for Allies.
struct SpawnPlace {
    Vec3 feet;
    int teams = 0;
    ObjectId entity = 0;
};
std::vector<SpawnPlace> spawn_places(const MapContent& map);

} // namespace spline
