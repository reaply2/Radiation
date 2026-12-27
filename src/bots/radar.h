#pragma once
// A picture of the map from above in the style of the maps of Counter-Strike 2.
//
// Those are drawings and no photographs. Where players can walk is filled with
// a dark colour that changes with the height, things to hide behind are grey,
// and everything else is transparent. Lines and shadows were measured in the
// pictures of Dust II, Mirage and Inferno, see docs/adr/0019-radar-style.md.
#include "bots/nav_world.h"
#include "core/jobs.h"
#include "map/sky_flight.h"
#include "vfs/image.h"

#include <optional>
#include <string>
#include <vector>

namespace spline {

struct Radar {
    MapArea area; // what the picture shows: the places that players reach, and a margin
    Image image;  // with transparency
    std::size_t bases = 0, objectives = 0; // drawn zones
    std::vector<std::string> notes;
};
// Needs a spawn point, because only places count that players can reach.
Result<Radar> draw_radar(const NavWorld& world, const MapContent& map, JobSystem& jobs, Job* job = nullptr);

} // namespace spline
