#include "map/prefab.h"

#include "core/platform.h"
#include "map/io.h"
#include "map/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>

namespace spline {
namespace {

std::optional<Transform> read_place(const std::string& text) {
    std::vector<double> n;
    for (const char* at = text.c_str(); n.size() < 13;) {
        char* end = nullptr;
        const double v = std::strtod(at, &end);
        if (end == at) break;
        if (!std::isfinite(v)) return std::nullopt;
        n.push_back(v);
        at = end;
    }
    Transform t;
    if (n.size() == 3) t.origin = {n[0], n[1], n[2]};
    else if (n.size() == 12) {
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 3; ++c) t.rows[r][c] = n[r * 3 + c];
        }
        t.origin = {n[9], n[10], n[11]};
    } else return std::nullopt;
    if (std::abs(t.determinant()) < 1e-6) return std::nullopt;
    return t;
}

} // namespace

std::string prefab_place(const Transform& t) {
    char out[400];
    if (t.rows == Transform{}.rows) std::snprintf(out, sizeof out, "%.10g %.10g %.10g", t.origin.x + 0.0, t.origin.y + 0.0, t.origin.z + 0.0);
    else std::snprintf(out, sizeof out, "%.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g", t.rows[0][0], t.rows[0][1], t.rows[0][2], t.rows[1][0], t.rows[1][1], t.rows[1][2], t.rows[2][0], t.rows[2][1], t.rows[2][2], t.origin.x + 0.0, t.origin.y + 0.0, t.origin.z + 0.0);
    return out;
}

// Called by MapEdit when a whole entity moves.
std::optional<std::string> moved_prefab_place(const std::string& old, const Transform& change) {
    const auto at = read_place(old);
    if (!at) return std::nullopt;
    Transform both;
    for (std::size_t c = 0; c < 3; ++c) {
        const Vec3 column = change.direction(at->column(c));
        for (std::size_t r = 0; r < 3; ++r) both.rows[r][c] = column[static_cast<int>(r)];
    }
    both.origin = change.apply(at->origin);
    return prefab_place(both);
}

std::optional<Transform> inverse(const Transform& t) {
    Transform out;
    if (t.rows == out.rows) {
        out.origin = t.origin * -1.0;
        return out;
    }
    const double d = t.determinant();
    if (!(std::abs(d) > 1e-9)) return std::nullopt;
    const Vec3 a = t.column(0), b = t.column(1), c = t.column(2);
    const Vec3 rows[3] = {cross(b, c) * (1 / d), cross(c, a) * (1 / d), cross(a, b) * (1 / d)};
    for (std::size_t r = 0; r < 3; ++r) out.rows[r] = {rows[r].x, rows[r].y, rows[r].z};
    out.origin = out.direction(t.origin) * -1.0;
    return out;
}

std::vector<PrefabCopy> find_prefabs(const MapContent& map) {
    std::vector<PrefabCopy> out;
    std::map<std::string, std::size_t> by_id;
    for (std::size_t e = 1; e < map.entities.size(); ++e) {
        const Entity& entity = map.entities[e];
        const std::string *name = entity.find("_prefab"), *id = entity.find("_prefab_id"), *place = entity.find("_prefab_at");
        if (!name || !id || !place || !is_prefab_name(*name)) continue;
        const auto at = read_place(*place);
        if (!at) continue;
        const auto [it, fresh] = by_id.try_emplace(*name + " " + *id, out.size());
        if (fresh) {
            const std::string* version = entity.find("_prefab_version");
            out.push_back({*name, *id, version ? *version : std::string(), *at, {}});
        }
        out[it->second].parts.push_back(entity.id);
    }
    return out;
}

std::vector<ObjectId> with_prefab(const MapContent& map, ObjectId id) {
    const auto it = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& e) { return e.id == id; });
    const std::string* group = it == map.entities.end() ? nullptr : it->find("_prefab_id");
    const std::string* name = group ? it->find("_prefab") : nullptr;
    if (!name) return {id};
    std::vector<ObjectId> out;
    for (const Entity& e : map.entities) {
        const std::string *other = e.find("_prefab_id"), *its = e.find("_prefab");
        if (other && its && *other == *group && *its == *name) out.push_back(e.id);
    }
    return out;
}

bool is_prefab_name(std::string_view name) {
    return !name.empty() && name.size() <= 60 && std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
}

std::string prefab_name(std::string_view typed) {
    std::string out;
    for (const char c : ascii_lower(typed)) {
        if (is_prefab_name(std::string_view(&c, 1))) out += c;
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.size() > 60) out.resize(60);
    return out;
}

std::string prefab_version(std::string_view file) {
    char out[20];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(hash64(file)));
    return out;
}

Result<MapContent> make_prefab(const MapContent& map, std::span<const ObjectId> ids, const Transform& at) {
    const auto back = inverse(at);
    if (!back) return Error{ErrorCode::invalid_argument, "this copy has no size.", "", "Undo the last change of its size."};
    MapContent out = copy_objects(map, ids);
    // Names as they are in the file, so that a copy with "door_2" does not rename all others.
    std::unordered_map<std::string, std::string> names;
    for (const Entity& e : out.entities) {
        const std::string *now = e.find("targetname"), *before = e.find("_prefab_name");
        if (now && before) names[*now] = *before;
    }
    std::vector<Entity> kept;
    for (Entity& e : out.entities) {
        if (!kept.empty() && (e.find("_prefab_world") || e.find("_group_world"))) {
            kept[0].primitives.insert(kept[0].primitives.end(), e.primitives.begin(), e.primitives.end());
            continue;
        }
        std::erase_if(e.keys, [](const KeyValue& kv) { return kv.key.starts_with("_prefab") || kv.key.starts_with("_group"); });
        for (KeyValue& kv : e.keys) {
            if (kv.key != "targetname" && !is_link_key(kv.key)) continue;
            if (const auto it = names.find(kv.value); it != names.end()) kv.value = it->second;
        }
        kept.push_back(std::move(e));
    }
    out.entities = std::move(kept);
    if (out.entities.size() == 1 && out.entities[0].primitives.empty()) return Error{ErrorCode::invalid_argument, "there is nothing to make a prefab of.", "", "Select some objects first."};
    MapDocument work(std::move(out));
    MapEdit edit(work, "Move");
    std::vector<ObjectId> all;
    for (std::size_t e = 0; e < work.content().entities.size(); ++e) {
        const Entity& entity = work.content().entities[e];
        if (e != 0) all.push_back(entity.id);
        else for (const PrimitivePtr& p : entity.primitives) all.push_back(p->id);
    }
    if (auto s = edit.transform(all, *back, true); !s) return s.error();
    edit.commit();
    return work.content();
}

Result<PrefabFile> parse_prefab(std::string name, std::string text) {
    std::string version = prefab_version(text);
    auto parsed = parse_map(std::move(text), name);
    if (!parsed) return parsed.error();
    if (parsed->map.entities.empty()) return Error{ErrorCode::corrupt, "this prefab is empty.", name, "Save it again from a map."};
    return PrefabFile{std::move(name), std::move(version), std::move(parsed->map)};
}

Result<std::vector<ObjectId>> place_prefab(MapEdit& edit, const PrefabFile& prefab, const Transform& at) {
    const MapContent& map = edit.document().content();
    std::set<std::string> used;
    for (const Entity& e : map.entities) {
        if (const std::string* id = e.find("_prefab_id")) used.insert(*id);
    }
    std::size_t number = used.size() + 1;
    while (used.contains(std::to_string(number))) ++number;
    const auto made = edit.insert(prefab.map, {});
    if (!made) return made.error();
    std::vector<ObjectId> parts, brushes;
    for (const ObjectId id : *made) (edit.document().locate(id).is_primitive() ? brushes : parts).push_back(id);
    // The names in the file, in the same order as the new entities.
    std::vector<std::string> names;
    for (std::size_t e = 1; e < prefab.map.entities.size(); ++e) {
        if (prefab.map.entities[e].classname() == "worldspawn") continue;
        const std::string* name = prefab.map.entities[e].find("targetname");
        names.push_back(name ? *name : std::string());
    }
    for (std::size_t i = 0; i < parts.size() && i < names.size(); ++i) {
        if (names[i].empty()) continue;
        if (auto s = edit.set_key(parts[i], "_prefab_name", names[i]); !s) return s.error();
    }
    if (!brushes.empty()) {
        const auto group = edit.add_entity("func_group");
        if (!group) return group.error();
        if (auto s = edit.move_to_entity(brushes, *group); !s) return s.error();
        if (auto s = edit.set_key(*group, "_prefab_world", "1"); !s) return s.error();
        parts.push_back(*group);
    }
    for (const ObjectId id : parts) {
        for (const auto& [key, value] : {std::pair<const char*, std::string>{"_prefab", prefab.name}, {"_prefab_id", std::to_string(number)}, {"_prefab_at", "0 0 0"}, {"_prefab_version", prefab.version}}) {
            if (auto s = edit.set_key(id, key, value); !s) return s.error();
        }
    }
    if (parts.empty()) return Error{ErrorCode::corrupt, "this prefab is empty.", prefab.name, "Save it again from a map."};
    if (auto s = edit.transform(parts, at, true); !s) return s.error(); // also moves _prefab_at
    return parts;
}

Result<int> update_prefabs(MapEdit& edit, const PrefabFile& prefab) {
    int count = 0;
    for (const PrefabCopy& copy : find_prefabs(edit.document().content())) {
        if (copy.name != prefab.name) continue;
        // Something outside, such as the script, may use the names of this copy.
        std::unordered_map<std::string, std::string> names;
        int layer = 0;
        std::string group;
        for (const ObjectId id : copy.parts) {
            const Entity& e = edit.document().content().entities[edit.document().locate(id).entity];
            const std::string *now = e.find("targetname"), *file = e.find("_prefab_name");
            if (now && file) names[*file] = *now;
            layer = e.layer;
            if (const std::string* its = e.find("_group")) group = *its;
        }
        if (auto s = edit.remove(copy.parts); !s) return s.error();
        PrefabFile own = prefab;
        for (Entity& e : own.map.entities) {
            for (KeyValue& kv : e.keys) {
                if (kv.key != "targetname" && !is_link_key(kv.key)) continue;
                if (const auto it = names.find(kv.value); it != names.end()) kv.value = it->second, kv.raw = {};
            }
        }
        const auto parts = place_prefab(edit, own, copy.at);
        if (!parts) return parts.error();
        // place_prefab saw the names of the copy, not those of the file.
        std::unordered_map<std::string, std::string> back;
        for (const auto& [file, now] : names) back[now] = file;
        for (const ObjectId id : *parts) {
            const Entity& e = edit.document().content().entities[edit.document().locate(id).entity];
            const std::string* seen = e.find("_prefab_name");
            if (!seen) continue;
            if (const auto it = back.find(*seen); it != back.end()) {
                if (auto s = edit.set_key(id, "_prefab_name", it->second); !s) return s.error();
            }
        }
        for (const ObjectId id : *parts) {
            if (group.empty()) break;
            if (auto s = edit.set_key(id, "_group", group); !s) return s.error();
        }
        if (layer != 0) {
            if (auto s = edit.set_layer(*parts, layer); !s) return s.error();
        }
        ++count;
    }
    return count;
}

Status unlink_prefab(MapEdit& edit, std::span<const ObjectId> parts) {
    for (const ObjectId id : parts) {
        const auto at = edit.document().locate(id);
        if (!at.found() || at.is_primitive() || at.entity == 0) continue;
        std::vector<std::string> keys;
        for (const KeyValue& kv : edit.document().content().entities[at.entity].keys) {
            if (kv.key.starts_with("_prefab")) keys.push_back(kv.key);
        }
        for (const std::string& key : keys) {
            if (auto s = edit.remove_key(id, key); !s) return s;
        }
    }
    return {};
}

} // namespace spline
