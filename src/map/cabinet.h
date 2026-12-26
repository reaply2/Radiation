#pragma once
// Cabinets with health and ammunition, each with the area that gives it and,
// if wanted, their sign on the command map.
#include "map/building.h"

namespace spline {

struct CabinetSpec {
    Vec3 floor;       // below the middle of them
    double yaw = 0;   // where their front looks
    bool health = true, ammo = true, on_map = true;
    int health_total = 400, ammo_total = 20; // before they are empty for a while. 0 is without end
};
Result<std::vector<ObjectId>> add_cabinets(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const CabinetSpec& spec);

} // namespace spline
