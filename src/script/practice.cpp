#include "script/lesson.h"

#include "core/platform.h"
#include "script/templates.h"

namespace spline {

std::vector<PracticeThing> practice_things() {
    return {
        {"gate", "a block that a script can move and turn"}, {"gate_closed", "the marker where the gate stands"}, {"gate_open", "the marker above it, where it is open"},
        {"mat", "an area on the floor. A player who walks in sets it off"}, {"crate", "a box in the way"}, {"wall", "a wall that dynamite destroys"}, {"radar", "an explosive block"}, {"generator", "another explosive block"},
        {"bridge", "a bridge that engineers build"}, {"tower", "a tower that engineers build in two stages"}, {"truck", "drives on the path truck_path1, truck_path2, truck_path3"}, {"tank", "a tank that can be damaged"}, {"flag", "a flag that teams capture"},
        {"documents", "papers that somebody can steal"}, {"siren", "a loudspeaker"}, {"gun", "a machine gun"}, {"shape", "a shape that others can take"}, {"rubble", "pieces that can fly around"}, {"lamp", "a model with moving parts"}, {"spot", "a marker in the air"}, {"game_manager", "the script of the match"},
    };
}

Status add_practice_map(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const Surfaces& surfaces, const std::string& things) {
    const auto room = add_ready_room(document, edit, catalogue, surfaces);
    if (!room) return room.error();
    for (const auto& [axis, upper, offset] : {std::tuple(0, true, 1100.0), std::tuple(1, true, 900.0), std::tuple(1, false, -500.0)}) {
        if (auto s = resize(document, edit, *room, axis, upper, offset, false); !s) return s;
    }
    // Light everywhere, so that nothing stands in the dark.
    for (const double x : {-192.0, 192.0, 576.0, 960.0, 1300.0}) {
        for (const double y : {-560.0, -280.0, 0.0, 320.0, 640.0, 960.0}) {
            if (y == 0 && x < 400) continue; // the room has these
            const auto light = add_point_entity(edit, catalogue, "light", {x, y, 152});
            if (!light) return light.error();
            if (auto s = edit.set_key(*light, "light", "400"); !s) return s;
        }
    }
    // The ready-made objectives give the things that need several parts. Their script stays out.
    Graph none;
    for (const auto& [id, name, x, y] : {std::tuple("dynamite", "Wall", 700.0, -500.0), std::tuple("bridge", "Bridge", 200.0, 550.0), std::tuple("flag", "Flag", 1100.0, 300.0), std::tuple("vehicle", "Truck", 100.0, 900.0), std::tuple("documents", "Documents", 900.0, 800.0)}) {
        TemplateOptions options;
        options.id = id, options.name = name, options.place = {x, y, 0}, options.texture = things, options.simple = true;
        if (const auto made = add_template(options, document, edit, catalogue, none); !made) return made.error();
        // "wall" is easier to read than "wall_1". Each is there only once.
        const std::string plain = ascii_lower(name), numbered = plain + "_1";
        std::vector<std::tuple<ObjectId, std::string, std::string>> renamed;
        for (const Entity& e : document.content().entities) {
            for (const char* key : {"targetname", "scriptname", "target", "track"}) {
                if (const std::string* value = e.find(key); value && value->starts_with(numbered)) renamed.emplace_back(e.id, key, plain + value->substr(numbered.size()));
            }
        }
        for (const auto& [thing, key, value] : renamed) {
            if (auto s = edit.set_key(thing, key, value); !s) return s;
        }
    }
    using Keys = std::vector<std::pair<const char*, const char*>>;
    const auto set = [&](ObjectId id, const char* name, const Keys& keys) -> Status {
        for (const char* key : {"targetname", "scriptname"}) {
            if (auto s = edit.set_key(id, key, name); !s) return s;
        }
        for (const auto& [key, value] : keys) {
            if (auto s = edit.set_key(id, key, value); !s) return s;
        }
        return {};
    };
    const auto point = [&](const char* classname, const char* name, Vec3 at, const Keys& keys = {}) -> Status {
        const auto id = add_point_entity(edit, catalogue, classname, at);
        return id ? set(*id, name, keys) : Status(id.error());
    };
    const auto solid = [&](const char* classname, const char* name, Aabb box, const std::string& texture, const Keys& keys = {}, bool middle = false) -> Status {
        ShapeSpec spec;
        spec.box = box;
        const auto shape = add_shape(document, edit, spec, {texture, texture, texture});
        if (!shape) return shape.error();
        const auto id = make_entity(document, edit, *shape, classname);
        if (!id) return id.error();
        if (middle) {
            // It moves and turns around its origin brush.
            const Vec3 c = (box.min + box.max) * 0.5;
            spec.box = {{c.x - 8, c.y - 8, c.z - 8}, {c.x + 8, c.y + 8, c.z + 8}};
            const auto origin = add_shape(document, edit, spec, {"common/origin", "common/origin", "common/origin"});
            if (!origin) return origin.error();
            if (auto s = edit.move_to_entity(*origin, *id); !s) return s;
        }
        return set(*id, name, keys);
    };
    const std::string& wall = things;
    Status s;
    if (s = solid("script_mover", "gate", {{0, -300, 0}, {16, -172, 112}}, wall, {}, true); !s) return s;
    if (s = point("path_corner", "gate_closed", {8, -236, 56}); !s) return s;
    if (s = point("path_corner", "gate_open", {8, -236, 136}); !s) return s;
    if (s = solid("trigger_multiple", "mat", {{-160, -300, 0}, {-32, -172, 64}}, "common/trigger"); !s) return s;
    if (s = solid("func_static", "crate", {{200, -300, 0}, {264, -236, 64}}, wall); !s) return s;
    if (s = solid("func_brushmodel", "shape", {{200, 200, 0}, {216, 328, 64}}, wall); !s) return s;
    if (s = solid("func_explosive", "radar", {{320, -300, 0}, {368, -252, 80}}, wall, {{"health", "100"}, {"type", "metal"}, {"mass", "100"}}); !s) return s;
    if (s = solid("func_explosive", "generator", {{420, -300, 0}, {468, -252, 80}}, wall, {{"health", "100"}, {"type", "metal"}, {"mass", "100"}}); !s) return s;
    // 4: other vehicles can be damaged only with this, see SP_script_mover in g_script_actions.c.
    if (s = solid("script_mover", "tank", {{420, 60, 8}, {548, 140, 72}}, wall, {{"spawnflags", "4"}, {"health", "1200"}, {"model2", "models/mapobjects/tanks_sd/churchhill.md3"}}, true); !s) return s;
    // Two stages to build and one to fall apart: only such a construction gets "destroyed" (func_constructible_explode in g_mover.c).
    if (s = solid("func_brushmodel", "tower_half", {{420, -160, 0}, {484, -96, 48}}, wall); !s) return s;
    if (s = solid("func_brushmodel", "tower_ruin", {{420, -160, 0}, {484, -96, 24}}, wall); !s) return s;
    if (s = solid("func_constructible", "tower", {{420, -160, 0}, {484, -96, 96}}, wall, {{"spawnflags", "8"}, {"constructible_class", "3"}, {"track", "tower"}, {"constages", "tower_half;"}, {"desstages", "tower_ruin;"}}); !s) return s;
    if (s = solid("trigger_objective_info", "tower_area", {{356, -224, 0}, {548, -32, 96}}, "common/trigger", {{"spawnflags", "2"}, {"target", "tower"}, {"track", "the Tower"}, {"shortname", "Tower"}}); !s) return s;
    if (s = point("target_speaker", "siren", {8, -236, 160}, {{"noise", "sound/world/alarm_01.wav"}, {"spawnflags", "4"}}); !s) return s;
    if (s = point("misc_mg42", "gun", {620, 100, 40}); !s) return s;
    if (s = point("path_corner", "spot", {240, -120, 96}); !s) return s;
    if (s = solid("func_debris", "rubble", {{280, -120, 40}, {304, -96, 64}}, wall, {{"target", "spot"}}); !s) return s;
    return point("misc_gamemodel", "lamp", {100, -120, 0}, {{"model", "models/multiplayer/flagpole/flag_waypoint.md3"}});
}

} // namespace spline
