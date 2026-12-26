#include "map/group.h"

#include <algorithm>
#include <map>

namespace spline {
namespace {
constexpr std::string_view group_key = "_group", world_key = "_group_world";
}

std::vector<Group> find_groups(const MapContent& map) {
    std::vector<Group> out;
    std::map<std::string, std::size_t, std::less<>> places;
    for (std::size_t e = 1; e < map.entities.size(); ++e) {
        const std::string* name = map.entities[e].find(group_key);
        if (!name || name->empty()) continue;
        const auto [it, fresh] = places.try_emplace(*name, out.size());
        if (fresh) out.push_back({*name, {}});
        out[it->second].parts.push_back(map.entities[e].id);
    }
    return out;
}

std::vector<ObjectId> with_parts(const MapContent& map, ObjectId entity) {
    // What ties an entity to others.
    const auto links = [](const Entity& e) {
        std::vector<std::string> out;
        if (const std::string* group = e.find(group_key); group && !group->empty()) out.push_back("g" + *group);
        const std::string *prefab = e.find("_prefab"), *id = e.find("_prefab_id");
        if (prefab && id) out.push_back("p" + *prefab + " " + *id);
        return out;
    };
    const auto first = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& e) { return e.id == entity; });
    if (first == map.entities.end() || first == map.entities.begin()) return {entity};
    std::set<std::string> known;
    for (std::string& link : links(*first)) known.insert(std::move(link));
    if (known.empty()) return {entity};
    std::vector<std::pair<ObjectId, std::vector<std::string>>> tied;
    for (std::size_t e = 1; e < map.entities.size(); ++e) {
        if (auto l = links(map.entities[e]); !l.empty()) tied.emplace_back(map.entities[e].id, std::move(l));
    }
    const auto mine = [&](const auto& t) { return std::any_of(t.second.begin(), t.second.end(), [&](const std::string& l) { return known.contains(l); }); };
    for (std::size_t before = 0; before != known.size();) {
        before = known.size();
        for (const auto& t : tied) {
            if (mine(t)) known.insert(t.second.begin(), t.second.end());
        }
    }
    std::vector<ObjectId> out;
    for (const auto& t : tied) {
        if (mine(t)) out.push_back(t.first);
    }
    return out;
}

std::string free_group_name(const MapContent& map, std::string_view wanted, const std::set<std::string>& also_used) {
    std::set<std::string, std::less<>> used(also_used.begin(), also_used.end());
    for (const Group& g : find_groups(map)) used.insert(g.name);
    if (!used.contains(wanted)) return std::string(wanted);
    std::string base(wanted);
    if (const std::size_t digits = base.find_last_not_of("0123456789"); digits != std::string::npos && digits + 1 < base.size() && base[digits] == ' ') base.resize(digits);
    for (int n = 2;; ++n) {
        if (std::string name = base + " " + std::to_string(n); !used.contains(name)) return name;
    }
}

Result<std::vector<ObjectId>> make_group(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids) {
    std::vector<ObjectId> brushes, parts;
    std::set<ObjectId> seen;
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (!at.found()) continue;
        if (at.entity == 0) {
            if (at.is_primitive()) brushes.push_back(id);
            continue;
        }
        for (const ObjectId part : with_parts(document.content(), document.content().entities[at.entity].id)) {
            if (seen.insert(part).second) parts.push_back(part);
        }
    }
    if (brushes.size() + parts.size() < 2) return Error{ErrorCode::invalid_argument, "a group needs two or more things.", "", "Hold Ctrl and click everything that belongs to it, or draw a box around it in a flat view."};
    const std::string name = free_group_name(document.content());
    if (!brushes.empty()) {
        const auto world = edit.add_entity("func_group");
        if (!world) return world.error();
        if (auto s = edit.move_to_entity(brushes, *world); !s) return s.error();
        if (auto s = edit.set_key(*world, world_key, "1"); !s) return s.error();
        parts.push_back(*world);
    }
    for (const ObjectId part : parts) {
        if (auto s = edit.set_key(part, group_key, name); !s) return s.error();
    }
    return parts;
}

Result<std::vector<ObjectId>> remove_group(MapDocument& document, MapEdit& edit, std::string_view name) {
    std::vector<ObjectId> out;
    for (const Group& g : find_groups(document.content())) {
        if (g.name != name) continue;
        for (const ObjectId part : g.parts) {
            const Entity& entity = document.content().entities[document.locate(part).entity];
            if (!entity.find(world_key)) {
                if (auto s = edit.remove_key(part, group_key); !s) return s.error();
                out.push_back(part);
                continue;
            }
            std::vector<ObjectId> brushes;
            for (const PrimitivePtr& p : entity.primitives) brushes.push_back(p->id);
            if (!brushes.empty()) {
                if (auto s = edit.move_to_entity(brushes, document.content().entities[0].id); !s) return s.error();
            }
            if (document.locate(part).found()) {
                if (auto s = edit.remove_entity(part); !s) return s.error();
            }
            out.insert(out.end(), brushes.begin(), brushes.end());
        }
    }
    return out;
}

Status rename_group(MapEdit& edit, std::string_view name, std::string_view wanted) {
    std::string clean(wanted);
    std::erase_if(clean, [](char c) { return c == '"' || static_cast<unsigned char>(c) < ' '; });
    if (clean.empty() || clean == name) return {};
    const std::string fresh = free_group_name(edit.document().content(), clean);
    for (const Group& g : find_groups(edit.document().content())) {
        if (g.name != name) continue;
        for (const ObjectId part : g.parts) {
            if (auto s = edit.set_key(part, group_key, fresh); !s) return s;
        }
    }
    // What belongs to a base knows it by the name of its group, see team_base.h.
    std::vector<ObjectId> linked;
    for (const Entity& e : edit.document().content().entities) if (const std::string* base = e.find("_base"); base && *base == name) linked.push_back(e.id);
    for (const ObjectId id : linked) if (auto s = edit.set_key(id, "_base", fresh); !s) return s;
    return {};
}

} // namespace spline
