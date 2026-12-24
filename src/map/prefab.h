#pragma once
// Prefabs: groups of things that are kept in their own small .map file and
// can stand in a map many times. The map holds a full copy of each, so every
// other editor and compiler understands it. These keys link a copy to its file:
//   _prefab          the name of the file
//   _prefab_id       the same for all parts of one copy
//   _prefab_at       where it stands and how it is turned, 3 or 12 numbers
//   _prefab_version  of the file that the copy was made from
//   _prefab_world    "1" on the group that holds brushes of the world
//   _prefab_name     the targetname in the file, when the copy has another one
#include "map/edit.h"

namespace spline {

struct PrefabCopy {
    std::string name, id, version;
    Transform at;
    std::vector<ObjectId> parts; // entities
};
std::vector<PrefabCopy> find_prefabs(const MapContent& map);
// All parts of the copy that this entity belongs to, or only itself.
std::vector<ObjectId> with_prefab(const MapContent& map, ObjectId entity);

bool is_prefab_name(std::string_view name); // small letters, digits, _ and -
std::string prefab_name(std::string_view typed); // makes one of what somebody typed
std::string prefab_version(std::string_view file); // of its contents

// What goes into the file: these objects, with the place `at` as the middle of the grid and without links.
Result<MapContent> make_prefab(const MapContent& map, std::span<const ObjectId> ids, const Transform& at);
struct PrefabFile {
    std::string name, version;
    MapContent map;
};
Result<PrefabFile> parse_prefab(std::string name, std::string text);

Result<std::vector<ObjectId>> place_prefab(MapEdit& edit, const PrefabFile& prefab, const Transform& at); // gives its parts
// Makes the copies like the file again. They keep their places, and names that something else may use.
Result<int> update_prefabs(MapEdit& edit, const PrefabFile& prefab);
Status unlink_prefab(MapEdit& edit, std::span<const ObjectId> parts);

std::optional<Transform> inverse(const Transform& t);

} // namespace spline
