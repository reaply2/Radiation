#pragma once
// The base of a team in one step: spawn points on free floor that look the way
// out, the area that players choose on the map, and the view of the map. If
// wanted, also cabinets, a command post, guns at the way out and a flag that
// the other team can capture.
#include "bots/nav_world.h"
#include "map/building.h"
#include "script/graph.h"

#include <optional>

namespace spline {

struct BaseSpec {
    bool axis = false;
    Vec3 place;                // on the floor, in the middle
    int count = 16;
    std::string name;          // that players read. Empty for a usual one
    std::optional<double> yaw; // all look there. Without it, the way out
    bool cabinets = false, post = false;
    int nests = 0;             // of an MG42 at the way out, up to 2
    bool capture = false;      // a flag. Who touches it gets the base, so it has spawn points for both teams
};
struct BasePlan {
    std::vector<Vec3> feet;
    std::vector<int> yaw;
    // What was wanted and found room. Places are on the floor.
    struct Spot { Vec3 at; double yaw = 0; };
    Vec3 middle;
    std::optional<Spot> cabinets, post;
    std::vector<Spot> nests;
    std::string missing; // such as "the command post", when something found no room
};
constexpr int most_in_base = 64;
// Slow on large maps, so call it in a job. Fails when there is no room for a single player.
Result<BasePlan> plan_base(const NavWorld& world, const MapContent& map, const BaseSpec& spec);
// The spawn points, and the area last.
Result<std::vector<ObjectId>> add_base(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const BaseSpec& spec, const BasePlan& plan);
// With everything else that was wanted, and the script for it. The base itself comes first.
Result<std::vector<ObjectId>> add_whole_base(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph, const BaseSpec& spec, const BasePlan& plan);

// A group of spawn points of one team with their area.
struct FoundBase {
    std::string group, name; // the name is what players read
    bool axis = false;
    bool capture = false;    // it has a flag, so it belongs to whoever took it last
    std::size_t points = 0;  // for each team
    std::vector<ObjectId> parts;
};
std::optional<FoundBase> find_base(const MapDocument& document, ObjectId part);
// The other team, or another name. Its command post and its nests change along, unless both teams can build them.
Status change_base(const FoundBase& found, bool axis, const std::string& name, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph);

} // namespace spline
