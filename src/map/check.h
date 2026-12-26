#pragma once
#include "map/catalogue.h"
#include "map/document.h"
#include "map/edit.h"
#include "map/site.h"

namespace spline {

// Limits from src/qcommon/qfiles.h, the same in both games.
struct MapLimits {
    std::size_t brushes = 16384;      // MAX_MAP_BRUSHES
    std::size_t brush_models = 2048;  // MAX_MAP_MODELS
    std::size_t entities = 4096;      // MAX_MAP_ENTITIES
};

// What one click can do about a problem, without a decision that is the user's.
enum class Fix { none, remove_object, remove_unused_sides, remove_target, add_spawn_area, add_view, make_solid, make_visible, free_ground, fit_area, give_team };

// Whether spectators and the end of a round have a place to look from. Without
// one the server stops with "Couldn't find a spawn point".
bool has_view(const MapContent& map);
const char* to_string(Fix fix); // as shown on a button

struct MapProblem : Diagnostic {
    Fix fix = Fix::none;
};
// Problems that a mapper should know about. Without a catalogue and a game the
// classes of entities are not checked.
std::vector<MapProblem> check_map(const MapContent& map, const MapLimits& limits = {}, const Catalogue* catalogue = nullptr, GameKind game = GameKind::etlegacy);
// Some fixes need a texture that can be seen.
Status apply_fix(MapEdit& edit, ObjectId object, Fix fix, std::string_view texture = {}, const Extent& extent = {});

} // namespace spline
