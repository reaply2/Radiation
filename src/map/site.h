#pragma once
// Things that engineers build: the crates in the map, the area around them, and
// what appears when the work is done.
#include "map/building.h"

#include <functional>
#include <optional>

namespace spline {

// How large a model is, which only those know who loaded it. Without it, a usual size counts.
using Extent = std::function<Aabb(ObjectId)>;

// Brushes and models as one entity. A model joins it with its key "target", which
// InsertModel of q3map2 looks for, and then comes and goes with it in the game.
// Gives 0 when there is nothing to use. The box is around all of it.
Result<ObjectId> one_entity(MapDocument& document, MapEdit& edit, std::span<const ObjectId> objects, std::string_view classname, const std::string& name, Aabb& body, const Extent& extent = {});
bool can_be_built(const MapDocument& document, ObjectId object); // a shape or a model of the world, but not the ground

// Everything that belongs to one thing that engineers build. Any of its parts finds it.
struct BuildingSite {
    ObjectId built = 0, area = 0;
    std::vector<ObjectId> crates; // to see, and what stops players there
    std::string name;             // its targetname
};
std::optional<BuildingSite> building_site(const MapDocument& document, ObjectId part);
// Engineers build this instead. What was built so far becomes a part of the world again.
Status build_instead(MapDocument& document, MapEdit& edit, const BuildingSite& site, std::span<const ObjectId> objects, const Extent& extent = {});
Status move_crates(MapDocument& document, MapEdit& edit, const BuildingSite& site, Vec3 place, const Extent& extent = {}); // the middle of their bottom
// The crates that show where something can be built, with what stops players there. Gives the marker first.
Result<std::vector<ObjectId>> add_crates(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const std::string& base, const std::string& name, Vec3 place, const std::string& whose);
Status fit_area(MapEdit& edit, const BuildingSite& site, const Extent& extent = {}); // around the crates and what is built

} // namespace spline
