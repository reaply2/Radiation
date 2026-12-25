#pragma once
// Small jobs that every mapper has: find and replace, things of one kind,
// sides that nobody sees, and how much the map holds.
#include "map/building.h"
#include "map/site.h"

namespace spline {

struct ReplaceSpec {
    std::string find, with;
    bool textures = true, values = true; // where to look
    bool whole = false;                  // the whole name or value, not a part of it
    std::string key;                     // only values of this key. Empty for all
};
struct Replaced {
    std::vector<ObjectId> objects; // primitives and entities
    std::size_t surfaces = 0, values = 0;
};
// `within` holds what to look at. Empty for the whole map.
Replaced find_all(const MapDocument& document, const ReplaceSpec& spec, std::span<const ObjectId> within = {});
Result<Replaced> replace_all(MapDocument& document, MapEdit& edit, const ReplaceSpec& spec, std::span<const ObjectId> within = {});

// Kinds that can be hidden while working.
enum class ThingKind { structural, detail, curves, ground, tools, areas, models, lights, spawns, parts, points };
constexpr int thing_kinds = 11;
const char* to_string(ThingKind kind);
const char* describe(ThingKind kind);
ThingKind kind_of(const MapContent& map, const Entity& entity, const Primitive* primitive);

// Everything like these: entities of the same class, and for shapes of the
// world those with the same main texture.
std::vector<ObjectId> all_alike(const MapDocument& document, std::span<const ObjectId> ids);

// Gives sides that other solid blocks cover completely the texture that is not
// drawn. `solid` says whether nobody can look through a texture. Counts the sides.
Result<std::size_t> hide_covered_sides(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const std::function<bool(const std::string&)>& solid);

struct MapNumber {
    std::string name, help;
    std::size_t count = 0, limit = 0; // 0 for none
};
std::vector<MapNumber> map_numbers(const MapContent& map);

// ---- Things that do something in the game without a script
struct BehaviourSpec {
    std::string id;       // of behaviours()
    double amount = 0;    // what amount means there
    double speed = 0;
};
struct BehaviourInfo {
    const char *id, *name, *help;
    const char* amount; // what the number is, or empty
    double low, high, usual;
    const char* speed;
    double slow, fast, usual_speed;
    bool shapes; // the chosen things themselves become it, so they must be brushes
};
std::span<const BehaviourInfo> behaviours();
Result<std::vector<ObjectId>> add_behaviour(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, std::span<const ObjectId> ids, const BehaviourSpec& spec, const Extent& extent = {});

} // namespace spline
