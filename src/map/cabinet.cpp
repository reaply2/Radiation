#include "map/cabinet.h"

#include "map/group.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {

Result<std::vector<ObjectId>> add_cabinets(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const CabinetSpec& spec) {
    if (!spec.health && !spec.ammo) return Error{ErrorCode::invalid_argument, "there is nothing to place.", "", "Choose health, ammunition or both."};
    double yaw = std::fmod(std::round(spec.yaw), 360);
    if (yaw < 0) yaw += 360;
    const double turn = yaw * std::numbers::pi / 180;
    const Vec3 front{std::cos(turn), std::sin(turn), 0}, side{-front.y, front.x, 0};
    const auto tidy = [](Vec3 v) { return Vec3{std::round(v.x) + 0.0, std::round(v.y) + 0.0, std::round(v.z) + 0.0}; };
    std::vector<ObjectId> out;
    // One click selects all of it, so that nobody moves a cabinet away from its area.
    const auto together = [&]() -> Result<std::vector<ObjectId>> {
        if (auto parts = make_group(document, edit, out); !parts) return parts.error();
        const std::string* name = document.content().entities[document.locate(out[0]).entity].find("_group");
        if (name) if (auto s = rename_group(edit, std::string(*name), spec.health && spec.ammo ? "Health and ammo" : spec.health ? "Health" : "Ammo"); !s) return s.error();
        return out;
    };
    // An area in front of a place: how far back, forward and to each side.
    const auto area = [&](Vec3 at, double back, double ahead, double half, const char* classname) -> Result<ObjectId> {
        std::vector<Vec3> corners;
        for (const double a : {-back, ahead}) for (const double b : {-half, half}) for (const double z : {2.0, 84.0}) {
            Vec3 p = at + front * a + side * b + Vec3{0, 0, z};
            for (int i = 0; i < 3; ++i) p[i] = std::round(p[i] * 8) / 8 + 0.0;
            corners.push_back(p);
        }
        auto brush = make_hull(corners, edit.shader("common/trigger"), document.content().brush_format);
        if (!brush) return Error{ErrorCode::internal, "the area has no volume.", "", ""};
        const auto entity = edit.add_entity(classname);
        if (!entity) return entity;
        if (auto made = edit.add_primitive(*entity, std::move(*brush)); !made) return made.error();
        out.push_back(*entity);
        return entity;
    };
    const auto keys = [&](ObjectId id, std::initializer_list<std::pair<const char*, std::string>> all) -> Status {
        for (const auto& [key, value] : all) if (auto s = edit.set_key(id, key, value); !s) return s;
        return {};
    };
    const bool both = spec.health && spec.ammo;
    for (const bool health : {true, false}) {
        if (!(health ? spec.health : spec.ammo)) continue;
        // Models are 38 wide and 13 deep. The areas have the size of those in the maps of the game.
        const Vec3 at = tidy(spec.floor + side * (both ? (health ? 24.0 : -24.0) : 0.0));
        const auto cabinet = add_point_entity(edit, catalogue, health ? "misc_cabinet_health" : "misc_cabinet_supply", at, yaw);
        if (!cabinet) return cabinet.error();
        out.push_back(*cabinet);
        const std::string name = unused_name(document.content(), health ? "health_cabinet" : "ammo_cabinet");
        if (auto s = keys(*cabinet, {{"targetname", name}}); !s) return s.error();
        // The cabinet shows how much is left because the area targets it. The game stops when that
        // target is missing, see trigger_heal_setup and trigger_ammo_setup in g_trigger.c.
        const auto gives = area(at, 14, 42, 22, health ? "trigger_heal" : "trigger_ammo");
        if (!gives) return gives.error();
        const std::string total = std::to_string(std::clamp(health ? spec.health_total : spec.ammo_total, 0, 9998));
        const Status s = health ? keys(*gives, {{"target", name}, {"healtotal", total}, {"healrate", "20"}}) : keys(*gives, {{"target", name}, {"ammototal", total}, {"ammorate", "1"}});
        if (!s) return s.error();
    }
    // The game takes 18 of these signs and objectives (MAX_OID_TRIGGERS), and stops at one more.
    const auto& all = document.content().entities;
    const auto signs = std::count_if(all.begin(), all.end(), [](const Entity& e) { return e.classname() == "trigger_objective_info"; });
    if (!spec.on_map || signs >= 16) return together();
    const auto marker = add_point_entity(edit, catalogue, "misc_commandmap_marker", tidy(spec.floor) + Vec3{0, 0, 32});
    if (!marker) return marker.error();
    out.push_back(*marker);
    const std::string name = unused_name(document.content(), "cabinet_marker"), what = both ? "Health and Ammo Cabinets" : spec.health ? "Health Cabinet" : "Ammo Cabinet";
    if (auto s = keys(*marker, {{"targetname", name}}); !s) return s.error();
    const auto sign = area(tidy(spec.floor), 14, 80, both ? 64 : 40, "trigger_objective_info");
    if (!sign) return sign.error();
    // AXIS_OBJECTIVE 1, ALLIED_OBJECTIVE 2 and IS_HEALTHAMMOCABINET 32, see SP_trigger_objective_info in g_trigger.c.
    if (auto s = keys(*sign, {{"target", name}, {"spawnflags", "35"}, {"customimage", "gfx/limbo/cm_healthammo"}, {"track", "the " + what}, {"shortname", what}}); !s) return s.error();
    return together();
}

} // namespace spline
