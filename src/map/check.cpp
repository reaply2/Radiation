#include "map/check.h"
#include "map/site.h"
#include "map/sky_flight.h"
#include "map/blocker.h"
#include "map/solid.h"

#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/scene.h"
#include "map/terrain.h"
#include "map/shapes.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace spline {
namespace {

// The same solid twice flickers in the game and helps nobody.
std::string solid_key(const Brush& brush) {
    std::vector<std::array<long long, 4>> planes;
    for (const Face& face : brush.faces) {
        const Plane p = face.plane();
        planes.push_back({std::llround(p.normal.x * 1e4), std::llround(p.normal.y * 1e4), std::llround(p.normal.z * 1e4), std::llround(p.dist * 100)});
    }
    std::sort(planes.begin(), planes.end());
    return std::string(reinterpret_cast<const char*>(planes.data()), planes.size() * sizeof planes[0]);
}

// Cheap, and different for nearly all brushes that are not the same.
std::uint64_t box_key(const Aabb& box, std::size_t sides) {
    std::uint64_t key = sides;
    for (const Vec3& corner : {box.min, box.max}) {
        for (int i = 0; i < 3; ++i) key = (key ^ static_cast<std::uint64_t>(std::llround(corner[i] * 16))) * 0x9E3779B97F4A7C15ull, key ^= key >> 29;
    }
    return key;
}

} // namespace

const char* to_string(Fix fix) {
    switch (fix) {
    case Fix::none: return "";
    case Fix::remove_object: return "Remove it";
    case Fix::remove_unused_sides: return "Remove those sides";
    case Fix::remove_target: return "Clear the target";
    case Fix::add_spawn_area:
    case Fix::add_view: return "Add it";
    case Fix::make_solid: return "Make it solid";
    case Fix::make_visible: return "Give it a texture";
    case Fix::free_ground: return "Take the ground out";
    case Fix::fit_area: return "Fit the area";
    case Fix::give_team: return "Give it its team";
    }
    return "";
}

std::vector<MapProblem> check_map(const MapContent& map, const MapLimits& limits, const Catalogue* catalogue, GameKind game) {
    std::vector<MapProblem> out;
    const auto add = [&](Severity severity, ObjectId id, std::string message, Fix fix = Fix::none) {
        if (out.size() < 10000) out.push_back({{severity, std::move(message), 0, id}, fix});
    };
    if (map.entities.empty() || map.entities[0].classname() != "worldspawn") {
        add(Severity::error, map.entities.empty() ? 0 : map.entities[0].id, "The first entity must be the worldspawn.");
    }
    const MapStats stats = count_objects(map);
    const auto limit = [&](std::size_t count, std::size_t most, const char* what) {
        if (count > most) {
            add(Severity::error, 0, "The map has " + std::to_string(count) + " " + what + ", and the game allows " + std::to_string(most) + ".");
        }
    };
    limit(stats.brushes, limits.brushes, "brushes");
    limit(stats.brush_models, limits.brush_models, "brush models");
    limit(stats.entities, limits.entities, "entities");

    std::unordered_set<std::string> names;
    bool axis = false, allies = false, area = false;
    ObjectId spawn = 0;
    for (const Entity& entity : map.entities) {
        // G_Find compares without looking at capitals.
        if (const std::string* name = entity.find("targetname")) names.insert(ascii_lower(*name));
        // SelectRandomTeamSpawnPoint in g_team.c
        axis |= iequals(entity.classname(), "team_CTF_redspawn");
        allies |= iequals(entity.classname(), "team_CTF_bluespawn");
        area |= iequals(entity.classname(), "team_WOLF_objective");
        if (iequals(entity.classname(), "team_CTF_redspawn") || iequals(entity.classname(), "team_CTF_bluespawn")) spawn = entity.id;
    }
    if (catalogue && stats.brushes > 0 && !(axis && allies)) {
        add(Severity::warning, 0, std::string("There is no spawn point for ") + (axis ? "the Allies" : allies ? "the Axis" : "either team") + ". Place one with the buttons on the left.");
    }
    // The same function ends the game with "No spawnpoints found".
    if (catalogue && spawn != 0 && !area) add(Severity::error, spawn, "The map has no spawn area (team_WOLF_objective). The game stops when a player joins.", Fix::add_spawn_area);
    if (catalogue && spawn != 0 && !has_view(map)) add(Severity::error, spawn, "The map has no view for spectators and for the end of a round (info_player_intermission). The game stops when it needs one.", Fix::add_view);
    Aabb whole;
    std::vector<Aabb> clips; // made by hand, to stop players at a model
    std::unordered_multimap<std::uint64_t, const Brush*> solids;
    solids.reserve(stats.brushes);
    for (std::size_t e = 0; e < map.entities.size(); ++e) {
        const Entity& entity = map.entities[e];
        const std::string name(entity.classname());
        if (name.empty()) add(Severity::error, entity.id, "This entity has no class name.");
        const EntityClass* known = catalogue && !name.empty() ? catalogue->find(name) : nullptr;
        if (catalogue && !catalogue->empty() && !name.empty()) {
            if (!known) add(Severity::warning, entity.id, "The games have no entity called " + name + ". They ignore it.");
            else if (!known->in(game)) add(Severity::warning, entity.id, name + " does not exist in " + (game == GameKind::et260b ? "the original game" : "ET: Legacy") + ".");
        }
        // A brush entity without brushes has no model, and func_group is only for editors.
        if (e > 0 && entity.primitives.empty() && (name == "func_group" || (known && known->brush && !entity.find("model") && !entity.find("origin")))) {
            add(Severity::warning, entity.id, "This " + name + " has no brushes.", Fix::remove_object);
        }
        // SP_func_constructible in g_mover.c
        if (const std::string* flags = entity.find("spawnflags"); iequals(name, "func_constructible") && !(flags && std::atoi(flags->c_str()) & 12)) {
            const std::string* part = entity.find("_part");
            const bool ours = part && part->starts_with("built_");
            add(Severity::error, entity.id, ours ? "This part of a nest or command post has lost its team. The game stops with \"does not have a team that can build it\"." : "No team can build this func_constructible, so the game stops. Tick AXIS_CONSTRUCTIBLE or ALLIED_CONSTRUCTIBLE in the Inspector.", ours ? Fix::give_team : Fix::none);
        }

        if (e > 0 && is_terrain(entity) && name != "func_group" && !entity.primitives.empty()) {
            const std::string* called = entity.find("targetname");
            add(Severity::warning, entity.id, "The ground of the map is part of " + (called ? *called : "a " + name) + ", so nothing of its own can be seen there, and the ground goes away together with it.", Fix::free_ground);
        }
        // Engineers only build inside of the area, see TryConstructing in g_weapon.c.
        if (const std::string* around = entity.find("target"); around && iequals(name, "misc_constructiblemarker") && !entity.primitives.empty()) {
            const auto box_of = [](const PrimitivePtr& p) {
                Aabb box;
                if (p && p->brush()) for (const Vec3 c : corners_of(build_shape(*p->brush()))) box.add(c);
                return box;
            };
            const Aabb crates = box_of(entity.primitives[0]);
            for (const Entity& x : map.entities) {
                const std::string* called = x.find("targetname");
                if (crates.empty() || !called || !iequals(*called, *around) || !iequals(x.classname(), "trigger_objective_info") || x.primitives.empty()) continue;
                const Vec3 c = crates.center();
                if (std::none_of(x.primitives.begin(), x.primitives.end(), [&](const PrimitivePtr& p) {
                        const Aabb b = box_of(p);
                        return !b.empty() && c.x > b.min.x && c.x < b.max.x && c.y > b.min.y && c.y < b.max.y && c.z > b.min.z && c.z < b.max.z;
                    })) add(Severity::warning, entity.id, "These crates stand outside of the area " + *called + ", so engineers cannot build there.", Fix::fit_area);
                break;
            }
        }
        if (const std::string* target = entity.find("target"); target && !target->empty() && !names.contains(ascii_lower(*target))) {
            add(Severity::warning, entity.id, "The target \"" + *target + "\" does not exist.", Fix::remove_target);
        }
        for (const PrimitivePtr& p : entity.primitives) {
            const Brush* brush = p->brush();
            if (!brush) continue;
            const BrushShape shape = build_shape(*brush);
            switch (shape.problem) {
            case BrushProblem::none: break;
            case BrushProblem::bad_plane: add(Severity::error, p->id, "A side of this brush has all three points on one line.", Fix::remove_object); break;
            case BrushProblem::open: add(Severity::error, p->id, "The sides of this brush do not close.", Fix::remove_object); break;
            case BrushProblem::empty: add(Severity::error, p->id, "This brush has no volume.", Fix::remove_object); break;
            case BrushProblem::unused_side: add(Severity::warning, p->id, "This brush has a side that touches nothing.", Fix::remove_unused_sides); break;
            }
            if (!shape.usable()) continue;
            const Vec3 size = shape.bounds.size();
            whole.add(shape.bounds.min), whole.add(shape.bounds.max);
            if (const auto stops = blocks_of(map, *p); stops && stops->players) clips.push_back(shape.bounds);
            else if (stops) {
                if (std::string why = bullet_wall_problem(entity, *brush, game); !why.empty()) add(Severity::warning, p->id, std::move(why));
            }
            if (std::max({size.x, size.y, size.z}) < 1) add(Severity::warning, p->id, "This brush is smaller than one unit. The compiler may drop it.", Fix::remove_object);
            const std::uint64_t key = box_key(shape.bounds, brush->faces.size());
            const auto [first, last] = solids.equal_range(key);
            const bool twice = first != last && std::any_of(first, last, [mine = solid_key(*brush)](const auto& other) { return solid_key(*other.second) == mine; });
            if (!twice) solids.emplace(key, brush);
            else add(Severity::warning, p->id, "Another brush has exactly the same shape and place.", Fix::remove_object);
        }
    }
    // G_RunMissile in g_missile.c deletes a shell that leaves this area above the sky.
    if (const auto flight = map.entities.empty() ? std::nullopt : area_of(map.entities[0]); flight && !whole.empty()) {
        if (!flight->valid()) add(Severity::warning, map.entities[0].id, "mapcoordsmins must be the upper left corner of the map and mapcoordsmaxs the lower right one. Now mortar shells vanish at the sky. Take the picture of the command map again in the Release window.");
        else if (whole.min.x < flight->left - 64 || whole.max.x > flight->right + 64 || whole.min.y < flight->bottom - 64 || whole.max.y > flight->top + 64) add(Severity::info, map.entities[0].id, "The map is larger than its command map. Mortar shells vanish outside of it. Take the picture of the command map again in the Release window.");
    }
    std::size_t soft = 0;
    for (const Entity& entity : map.entities) {
        const std::string *model = entity.find("model"), *flags = entity.find("spawnflags");
        if (!iequals(entity.classname(), "misc_model") || !model) continue;
        if (const std::string* solid = entity.find(model_solid_key); solid && !solid->empty()) continue;
        // Flags from 2 up can ask q3map2 for a brush at each triangle.
        if (flags && (std::atoi(flags->c_str()) & ~5) != 0) continue;
        const std::string file = ascii_lower(*model);
        if (file.find("grass") != std::string::npos || file.find("bush") != std::string::npos || file.find("leaf") != std::string::npos || file.find("plant") != std::string::npos) continue;
        Vec3 at;
        if (const std::string* origin = entity.find("origin")) parse_vector(*origin, at);
        const auto around = [&](const Aabb& box) { return at.x > box.min.x - 16 && at.y > box.min.y - 16 && at.z > box.min.z - 16 && at.x < box.max.x + 16 && at.y < box.max.y + 16 && at.z < box.max.z + 16; };
        if (std::any_of(clips.begin(), clips.end(), around) || ++soft > 200) continue;
        add(Severity::info, entity.id, "Players walk through this model: " + model->substr(model->find_last_of("/\\") + 1) + ".", Fix::make_solid);
    }

    return out;
}

// FindIntermissionPoint in g_main.c. Before the end it takes a view without
// flags or one for the winner, who is the Axis until somebody won. At the end it
// takes only one for the winner. Otherwise SelectSpawnPoint in g_client.c wants
// an info_player_deathmatch, which info_player_start turns into.
bool has_view(const MapContent& map) {
    int teams = 0;
    for (const Entity& e : map.entities) {
        if (iequals(e.classname(), "info_player_start") || iequals(e.classname(), "info_player_deathmatch")) return true;
        const std::string* flags = e.find("spawnflags");
        if (flags && iequals(e.classname(), "info_player_intermission")) teams |= std::atoi(flags->c_str());
    }
    return (teams & 3) == 3;
}

Status apply_fix(MapEdit& edit, ObjectId object, Fix fix, std::string_view texture, const Extent& extent) {
    switch (fix) {
    case Fix::none: return {};
    case Fix::make_visible: return make_visible(edit, object, texture);
    case Fix::free_ground: return free_ground(edit, object, texture);
    case Fix::fit_area: {
        const auto site = building_site(edit.document(), object);
        return site ? fit_area(edit, *site, extent) : Status(Error{ErrorCode::not_found, "these crates build nothing.", "", "Delete them, or press Buildable on the left to make new ones."});
    }
    case Fix::give_team: {
        const MapContent& map = edit.document().content();
        const Entity& e = map.entities[edit.document().locate(object).entity];
        const std::string* part = e.find("_part");
        const bool allies = part && *part == "built_allies";
        // Whatever else was ticked came with the mistake.
        return edit.set_key(object, "spawnflags", allies ? "8" : "4");
    }
    case Fix::make_solid: return edit.set_key(object, model_solid_key, "shape");
    case Fix::remove_object: return edit.remove(std::span(&object, 1));
    case Fix::add_spawn_area: {
        const auto& all = edit.document().content().entities;
        const auto spawn = std::find_if(all.begin(), all.end(), [&](const Entity& e) { return e.id == object; });
        const std::string* origin = spawn != all.end() ? spawn->find("origin") : nullptr;
        if (!origin) return Error{ErrorCode::invalid_argument, "this spawn point has no place.", "", "Delete it and place a new one."};
        const std::string place = *origin;
        const auto entity = edit.add_entity("team_WOLF_objective");
        if (!entity) return entity.error();
        if (auto status = edit.set_key(*entity, "origin", place); !status) return status;
        return edit.set_key(*entity, "description", "Start");
    }
    case Fix::add_view: {
        const auto& all = edit.document().content().entities;
        const auto spawn = std::find_if(all.begin(), all.end(), [&](const Entity& e) { return e.id == object; });
        Vec3 at;
        const std::string* origin = spawn != all.end() ? spawn->find("origin") : nullptr;
        if (!origin || std::sscanf(origin->c_str(), "%lf %lf %lf", &at.x, &at.y, &at.z) != 3) return Error{ErrorCode::invalid_argument, "this spawn point has no place.", "", "Delete it and place a new one."};
        const std::string angle = spawn->find("angle") ? *spawn->find("angle") : "";
        const auto entity = edit.add_entity("info_player_intermission");
        if (!entity) return entity.error();
        char place[96];
        std::snprintf(place, sizeof place, "%.6g %.6g %.6g", at.x, at.y, at.z + 40); // the eyes of a player there
        if (auto status = edit.set_key(*entity, "origin", place); !status) return status;
        if (!angle.empty()) {
            if (auto status = edit.set_key(*entity, "angle", angle); !status) return status;
        }
        return edit.set_key(*entity, "spawnflags", "3"); // for both teams, see has_view
    }
    case Fix::remove_target: return edit.remove_key(object, "target");
    case Fix::remove_unused_sides:
        return edit.change(std::span(&object, 1), [](Primitive& p) -> Status {
            auto* brush = std::get_if<Brush>(&p.data);
            if (!brush || !remove_unused_sides(*brush)) return Error{ErrorCode::invalid_argument, "nothing would be left of this brush.", "", "Delete it instead."};
            return {};
        });
    }
    return {};
}

} // namespace spline
