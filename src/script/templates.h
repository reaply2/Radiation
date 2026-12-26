#pragma once
// Ready-made objectives: the things in the map and the script that goes with them.
#include "map/site.h"
#include "map/vehicle.h"
#include "script/graph.h"
#include "script/post.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace spline {

struct TemplateInfo {
    std::string id, title, text;
    std::string subject; // what it is called when nobody gives it a name
    bool brushes = false; // selected brushes can be used for it
    bool teams = true;    // it matters who attacks
};
const std::vector<TemplateInfo>& script_templates();

struct TemplateOptions {
    std::string id;
    std::string name;            // shown to players, such as "Old Wall"
    bool allies_attack = true;
    Vec3 place;                  // on the floor
    Heading heading = Heading::east; // away from the viewer
    std::vector<ObjectId> brushes; // to use instead of a new shape
    std::string texture = "common/caulk"; // for new shapes
    // Of things that engineers build
    std::optional<Vec3> crates;  // where the crates stand, or beside it
    bool listed = true;          // on the list of objectives
    // Of vehicles. With brushes, or with this, it is a simple block with three points to follow.
    bool simple = false;
    std::string vehicle = "truck";  // see vehicle_kinds()
    int vehicle_health = 0;      // 0 when nothing can damage it
    std::vector<Vec3> route;     // corners of its way. Without them it goes straight on
    double speed = 120;
    bool escorted = true;        // it stands still while nobody is near
    Floor floor;
    bool can_be_destroyed = true;
    Builders builders = Builders::both; // of a command post
    std::vector<std::pair<Vec3, double>> spawns; // around a flag: feet and yaw, for both teams in turns. Four for each without them
    double seconds = 0;          // how long building takes, 0 for the usual time
    Extent extent;               // how large models are, when somebody knows
};

struct TemplateResult {
    std::vector<ObjectId> objects;  // new things in the map, to select
    std::vector<NodeId> events;     // new events in the script
    std::string base;               // the targetname that everything of it begins with
    std::string done;               // the event of its script that means it is done, for a vehicle
    std::string next;               // what is left to do for the user
};
// Changes the map and the graph. Both stay as they were when it fails, if the
// caller drops the edit.
Result<TemplateResult> add_template(const TemplateOptions& options, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph);

// Adds the events of a script to a graph. Where the graph has the same event
// already, the new actions go to its end. Gives the events that are new.
std::vector<NodeId> add_script_text(Graph& graph, std::string_view text);

} // namespace spline
