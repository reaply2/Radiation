#pragma once
// Makes a map symmetrical: one half is finished, and the other one becomes its
// mirror image or the same half turned around. What was in the other half goes.
#include "map/building.h"
#include "map/catalogue.h"
#include "script/graph.h"
#include "vfs/model.h"

#include <functional>
#include <vector>

namespace spline {

struct SymmetrySpec {
    int axis = 0;            // the middle line lies across X (0) or Y (1)
    bool keep_high = false;  // the finished half is the one with the larger X or Y
    bool turned = false;     // turned by 180 degrees instead of mirrored
    Vec3 middle;             // X and Y count. Of a mirrored map only that of the axis
    bool swap_teams = true;  // what belongs to one team belongs to the other one there
    Transform change() const;
    double side(Vec3 p) const { return (p[axis] - middle[axis]) * (keep_high ? 1 : -1); } // above 0 in the finished half
};

struct SymmetryResult {
    std::vector<ObjectId> objects;     // the new ones. Of things that reach over the middle only the thing
    std::vector<ObjectId> left;        // reach over the middle and stay as they are
    std::size_t removed = 0;           // in the other half
    std::size_t cut = 0;               // at the middle
    std::size_t posts = 0;             // command posts and nests, with their own script
    std::size_t scripted = 0;          // other things that use the script of the original
    std::vector<ObjectId> moved;       // a camera or the manager of the match, which would be outside of the map now
    std::size_t vehicles = 0;          // trucks and tanks, which stay alone
    bool script_changed = false;
    double step = 0;                   // the largest one in turned ground at the middle
};
// The model of a thing, or nothing when it is not loaded.
using ModelOf = std::function<const Model*(ObjectId)>;

// The half with more in it, and a middle line that fits.
SymmetrySpec guess_symmetry(const MapContent& map);
Result<SymmetryResult> make_symmetrical(const SymmetrySpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph, const ModelOf& model_of = {});

// For the same thing on the other side. False when nothing in it names a team.
bool swap_team(Entity& entity, const Catalogue& catalogue);
// The part of a patch on the side where the plane points to. Nothing when its
// lines do not follow the plane.
std::optional<Patch> cut_patch(const Patch& patch, const Plane& plane);

} // namespace spline
