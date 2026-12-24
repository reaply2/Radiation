#pragma once
// Groups: things of any kind that are selected together. Each part has the
// key "_group" with the name of its group. The game and the compiler ignore it,
// so a door in a group stays a door. Brushes of the world have no keys, so they
// get a func_group of their own, which has "_group_world" "1" beside it.
#include "map/edit.h"

#include <set>

namespace spline {

struct Group {
    std::string name;
    std::vector<ObjectId> parts; // entities
};
std::vector<Group> find_groups(const MapContent& map);
// All that belongs together with this entity: its group, and prefabs in it. At least itself.
std::vector<ObjectId> with_parts(const MapContent& map, ObjectId entity);
// Such as "Group 3", or "Bunker 2" when there is a "Bunker" already.
std::string free_group_name(const MapContent& map, std::string_view wanted = "Group 1", const std::set<std::string>& also_used = {});

// Gives the parts. Groups and prefabs that are partly in it come in as a whole.
Result<std::vector<ObjectId>> make_group(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids);
// Gives what was in it, one by one.
Result<std::vector<ObjectId>> remove_group(MapDocument& document, MapEdit& edit, std::string_view name);
Status rename_group(MapEdit& edit, std::string_view name, std::string_view wanted);

} // namespace spline
