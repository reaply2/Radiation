#pragma once
// A whole match in one step: objectives in an order, where each one opens the
// next, with spawn points that move along.
#include "script/templates.h"

namespace spline {

struct MissionStage {
    std::string id = "dynamite"; // of script_templates(), but not "match" or "command_post"
    std::string name;            // shown to players
    std::optional<Vec3> place;   // on the floor. Without it the planner chooses one on the way
    std::vector<ObjectId> brushes; // to use instead of a new shape
    bool spawns_move = false;    // the attackers can spawn here afterwards
};
struct MissionSpec {
    std::vector<MissionStage> stages;
    bool allies_attack = true;
    bool in_order = true;        // a stage is locked until the one before it is done
    bool first_spawns = true;    // spawn points for both teams at the ends
    Vec3 from, to;               // where the attackers begin, and the end of the last stage. On the floor
    std::string texture = "common/caulk";
    std::function<double(double, double, double)> floor; // the height of the floor at x, y, near z. May be empty
    Extent extent;
};
struct MissionResult {
    std::vector<ObjectId> objects;
    std::vector<std::vector<ObjectId>> stages; // what belongs to each
    std::vector<std::string> bases;            // their targetnames
};
// The first reason why this plan does not work, or an empty string.
std::string mission_problem(const MissionSpec& spec);
bool stage_can_end(std::string_view id); // whether it counts for winning
Result<MissionResult> add_mission(const MissionSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph);

} // namespace spline
