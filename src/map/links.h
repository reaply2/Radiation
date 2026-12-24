#pragma once
// Which entity starts which, and the curved paths that trains follow.
#include "map/document.h"

namespace spline {

struct EntityLink {
    ObjectId from = 0, to = 0;
    std::uint32_t from_entity = 0, to_entity = 0; // indices
    enum class Kind { target, path, control } kind = Kind::target;
    // Paths only: the places of the control points between the two.
    std::vector<Vec3> controls;
};
std::vector<EntityLink> find_links(const MapContent& map);

constexpr std::size_t max_path_controls = 4; // MAX_SPLINE_CONTROLS in bg_public.h

// Where players look when they start at a spawn point, or watch from the view of the map.
struct Facing {
    std::uint32_t entity = 0; // index
    Vec3 origin, direction;   // the direction has length 1
};
std::vector<Facing> find_facings(const MapContent& map);

// A point on a path, t from 0 to 1. The same steps as BG_CalculateSpline_r in bg_misc.c.
Vec3 path_point(Vec3 from, const std::vector<Vec3>& controls, Vec3 to, double t);

} // namespace spline
