#include "script/map_helpers.h"

#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/vehicle.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace spline {

namespace {

void set_key(Entity& entity, std::string_view key, std::string value) {
    for (KeyValue& k : entity.keys) {
        if (iequals(k.key, key)) {
            k.value = std::move(value);
            k.raw = {};
            return;
        }
    }
    KeyValue k;
    k.key = key, k.value = std::move(value);
    entity.keys.push_back(std::move(k));
}

bool is_called(const Entity& e, const char* key, std::string_view name) {
    const std::string* has = e.find(key);
    return has && iequals(*has, name);
}

std::string text_of(Vec3 v) {
    char out[96];
    std::snprintf(out, sizeof out, "%.0f %.0f %.0f", v.x, v.y, v.z);
    return out;
}

// 1 Axis, 2 Allies, 3 both, 0 when nobody spawns here.
int spawns(const Entity& e) {
    const std::string name = ascii_lower(e.classname());
    if (name == "team_ctf_redspawn" || name == "team_ctf_redplayer") return 1;
    if (name == "team_ctf_bluespawn" || name == "team_ctf_blueplayer") return 2;
    return name == "info_player_deathmatch" || name == "info_player_start" ? 3 : 0;
}

} // namespace

std::optional<Vec3> entity_middle(const Entity& e) {
    Aabb box;
    for (const PrimitivePtr& p : e.primitives) {
        const Aabb b = bounds_of(*p);
        if (!b.empty()) box.add(b);
    }
    if (!box.empty()) return (box.min + box.max) * 0.5;
    const std::string* origin = e.find("origin");
    Vec3 at;
    if (origin && std::sscanf(origin->c_str(), "%lf %lf %lf", &at.x, &at.y, &at.z) == 3) return at;
    return std::nullopt;
}

std::optional<Vec3> place_of(const MapContent& map, std::string_view name) {
    if (name.empty()) return std::nullopt;
    for (const char* key : {"targetname", "scriptname"}) {
        for (const Entity& e : map.entities) {
            if (!is_called(e, key, name)) continue;
            if (const auto at = entity_middle(e)) return at;
        }
    }
    return std::nullopt;
}

std::vector<std::string> add_map_helpers(MapContent& map, const CompiledGraph& script) {
    std::vector<std::string> notes;
    if (map.entities.empty()) return notes;
    // Everything new goes behind the old, because spawn points look for their
    // target when they appear, to face it (SP_team_CTF_redspawn in g_team.c).
    // They must not find ours.
    const std::size_t old = map.entities.size();
    std::vector<Entity> fresh;
    const auto add = [&](const std::string& classname) -> Entity& {
        Entity& e = fresh.emplace_back();
        e.id = map.next_id++;
        set_key(e, "classname", classname);
        return e;
    };
    // SP_script_multiplayer in g_script.c is what runs the block game_manager, and stops at a second one.
    const bool managed = std::any_of(script.script.blocks.begin(), script.script.blocks.end(), [](const ScriptBlock& b) { return iequals(b.name, "game_manager") && !b.handlers.empty(); });
    if (managed && std::none_of(map.entities.begin(), map.entities.end(), [](const Entity& e) { return iequals(e.classname(), "script_multiplayer"); })) set_key(add("script_multiplayer"), "scriptname", "game_manager");

    // Tanks of an older version of the editor do not say which part has the gun, and it sat inside of them.
    for (Entity& e : map.entities) {
        renew_truck_body(map, e);
        const std::string *kind = e.find("_vehicle"), *flags = e.find("spawnflags"), *base = e.find("targetname");
        if (!kind || !flags || !base || (std::atoi(flags->c_str()) & 128) == 0 || (e.find("tagent") && !e.find("tagent")->empty())) continue;
        const VehicleKind* k = find_vehicle_kind(*kind);
        if (!k || !*k->gun) continue;
        set_key(e, "tagent", *base + "_part1");
        if (!e.find("gun")) set_key(e, "gun", k->gun);
    }

    // What uses its targets already keeps them, and ours get the same name.
    const auto hook = [&](Entity& from, const std::string& name, const std::string& to, std::set<std::string>& done) {
        const std::string* target = from.find("target");
        const bool has = target && !target->empty();
        const std::string called = has ? *target : name;
        if (!has) set_key(from, "target", called);
        if (called == to || !done.insert(ascii_lower(called)).second) return;
        Entity& relay = add("target_relay");
        set_key(relay, "targetname", called);
        set_key(relay, "target", to);
    };
    for (const MapHelper& h : script.helpers) {
        if (h.kind == MapHelper::Kind::spawn) {
            std::set<std::string> done;
            std::size_t found = 0;
            for (std::size_t i = 0; i < old; ++i) {
                const int team = spawns(map.entities[i]);
                if ((team & h.team) == 0) continue;
                ++found;
                // G_UseTargets( spawnPoint, ent ) in ClientSpawn, g_client.c.
                hook(map.entities[i], team == 1 ? "_sp_axis" : team == 2 ? "_sp_allies" : "_sp_all", h.target, done);
            }
            if (found == 0) notes.push_back("The script waits for players to spawn, but the map has no spawn point for them.");
        } else if (h.kind == MapHelper::Kind::fired) {
            std::set<std::string> done;
            for (std::size_t i = 0; i < old; ++i) {
                if (is_called(map.entities[i], "targetname", h.at) || is_called(map.entities[i], "scriptname", h.at)) hook(map.entities[i], h.target, h.target, done);
            }
        } else {
            std::optional<Vec3> at;
            if (!h.at.empty() && !(at = place_of(map, h.at))) notes.push_back("The script uses the place of '" + h.at + "', but nothing in the map has this name.");
            Entity& e = add(h.classname);
            for (const auto& [key, value] : h.keys) set_key(e, key, value);
            if (h.size > 0) {
                const Vec3 middle_of = at.value_or(Vec3{}), half{h.size, h.size, h.size};
                auto p = std::make_shared<Primitive>();
                p->id = map.next_id++;
                p->data = make_box(middle_of - half, middle_of + half, map.shaders.intern("common/trigger"), map.brush_format);
                e.primitives.push_back(std::move(p));
            } else if (at) set_key(e, "origin", text_of(*at));
        }
    }
    for (Entity& e : fresh) map.entities.push_back(std::move(e));
    return notes;
}

} // namespace spline
