#pragma once
// Command posts and nests of an MG42: what stands in the map, what engineers
// can do there and the script for it, all in one step. Who may build it can be
// changed later.
#include "map/building.h"
#include "script/graph.h"

#include <optional>
#include <string>
#include <vector>

namespace spline {

enum class Builders { axis, allies, both };
const char* to_string(Builders who); // "Axis", "Allies" or "Both teams"

enum class PostKind { command_post, nest };
struct PostSpec {
    PostKind kind = PostKind::command_post;
    std::string name;            // that players read. Empty for a usual one
    Builders who = Builders::both;
    bool can_be_destroyed = true; // when it was built. A gun can always be shot to pieces and repaired
    Vec3 place;                  // on the floor, below the middle of the case or of the gun
    double yaw = 0;              // where its front looks, or where the gun shoots
    double seconds = 0;          // how long building takes. 0 for the usual time
    // Of nests
    bool ready = true;           // it is there from the start. Otherwise engineers build it first
    bool sandbags = true;
    double arc = 57.5;           // how far the gun turns to each side
};
const char* usual_name(PostKind kind);

struct FoundPost {
    PostSpec spec;               // as it is now
    std::string base;            // its names begin with this. Empty for a copy, which needs names of its own
    std::string group;
    std::vector<ObjectId> parts;
    bool script = true;          // false when engineers build it and the script says nothing about it
};
std::optional<FoundPost> find_post(const MapDocument& document, const Graph& graph, ObjectId part);

struct MadePost {
    std::vector<ObjectId> objects;
    std::vector<NodeId> events; // that are new in the script
    std::string base;
};
Result<MadePost> add_post(const PostSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph);
// The same post with other settings, at the place where it is now. Events of the
// script that are still needed stay as they are, with everything that was added to them.
Result<MadePost> change_post(const FoundPost& found, PostSpec wanted, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph);

// After it was taken out of the map: what engineers did there leaves the script too.
// False when there was nothing.
bool remove_post_script(const FoundPost& found, const MapDocument& document, Graph& graph);

} // namespace spline
