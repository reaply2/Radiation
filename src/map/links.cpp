#include "map/links.h"

#include "core/platform.h"
#include "map/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace spline {
namespace {

bool origin_of(const Entity& entity, Vec3& out) {
    const std::string* text = entity.find("origin");
    return text && parse_vector(*text, out);
}

// Keys that name another entity: target, and the control points of a path.
int control_number(std::string_view key) { // SP_info_train_spline_main in g_mover.c
    if (iequals(key, "control")) return 0;
    if (key.size() == 8 && iequals(key.substr(0, 7), "control") && key[7] >= '2' && key[7] <= '9') return key[7] - '1';
    return -1;
}

} // namespace

std::vector<Facing> find_facings(const MapContent& map) {
    std::vector<Facing> out;
    // Few have a target, and this also runs while something is dragged.
    const auto can_look = [](std::string_view kind) { return iequals(kind, "team_CTF_bluespawn") || iequals(kind, "team_CTF_redspawn") || iequals(kind, "info_player_start") || iequals(kind, "info_player_deathmatch") || iequals(kind, "info_player_intermission"); };
    for (std::uint32_t i = 1; i < map.entities.size(); ++i) {
        const Entity& entity = map.entities[i];
        Vec3 origin;
        if (can_look(entity.classname()) && origin_of(entity, origin)) {
            // "angle" and "angles" go to the same place, so the later one counts (G_ParseField in g_spawn.c).
            Vec3 angles;
            for (const KeyValue& k : entity.keys) {
                Vec3 all;
                if (iequals(k.key, "angles") && parse_vector(k.value, all)) angles = all;
                else if (iequals(k.key, "angle")) angles = {0, std::strtod(k.value.c_str(), nullptr), 0};
            }
            const double pitch = angles.x * std::numbers::pi / 180, yaw = angles.y * std::numbers::pi / 180;
            Vec3 direction{std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
            // A target turns it, but the game only finds what comes earlier in the
            // file (SP_team_CTF_redspawn in g_team.c, G_PickTarget in g_utils.c).
            if (const std::string* target = entity.find("target"); target && !target->empty()) {
                const auto end = map.entities.begin() + i;
                const auto it = std::find_if(map.entities.begin() + 1, end, [&](const Entity& e) {
                    const std::string* name = e.find("targetname");
                    return name && iequals(*name, *target);
                });
                Vec3 to;
                if (it != end) static_cast<void>(origin_of(*it, to));
                if (it != end && length(to - origin) > 0.01) direction = normalized(to - origin);
            }
            if (std::isfinite(direction.x + direction.y + direction.z)) out.push_back({i, origin, direction});
        }
    }
    return out;
}

std::vector<EntityLink> find_links(const MapContent& map) {
    std::unordered_map<std::string, std::vector<std::uint32_t>> names;
    for (std::uint32_t i = 1; i < map.entities.size(); ++i) {
        if (const std::string* name = map.entities[i].find("targetname"); name && !name->empty()) names[ascii_lower(*name)].push_back(i);
    }
    std::vector<EntityLink> out;
    if (names.empty()) return out;
    for (std::uint32_t i = 1; i < map.entities.size(); ++i) {
        const Entity& entity = map.entities[i];
        const bool path = iequals(entity.classname(), "info_train_spline_main") || iequals(entity.classname(), "path_corner_2");
        std::array<std::optional<Vec3>, max_path_controls> controls;
        if (path) {
            for (const KeyValue& kv : entity.keys) {
                const int number = control_number(kv.key);
                if (number < 0 || static_cast<std::size_t>(number) >= max_path_controls) continue;
                const auto it = names.find(ascii_lower(kv.value));
                if (it == names.end()) continue;
                const Entity& control = map.entities[it->second.front()];
                Vec3 at;
                if (!origin_of(control, at)) continue;
                controls[static_cast<std::size_t>(number)] = at;
                out.push_back({entity.id, control.id, i, it->second.front(), EntityLink::Kind::control, {}});
            }
        }
        const std::string* target = entity.find("target");
        if (!target || target->empty()) continue;
        const auto it = names.find(ascii_lower(*target));
        if (it == names.end()) continue;
        for (const std::uint32_t to : it->second) {
            if (out.size() > 100000) return out;
            EntityLink link{entity.id, map.entities[to].id, i, to, path ? EntityLink::Kind::path : EntityLink::Kind::target, {}};
            for (const auto& at : controls) {
                if (!at) break; // the game stops at the first key that is missing
                link.controls.push_back(*at);
            }
            out.push_back(std::move(link));
        }
    }
    return out;
}

Vec3 path_point(Vec3 from, const std::vector<Vec3>& controls, Vec3 to, double t) {
    std::array<Vec3, max_path_controls + 2> points;
    std::size_t count = 0;
    points[count++] = from;
    for (std::size_t i = 0; i < std::min(controls.size(), max_path_controls); ++i) points[count++] = controls[i];
    points[count++] = to;
    for (; count > 1; --count) {
        for (std::size_t i = 0; i + 1 < count; ++i) points[i] = points[i] + (points[i + 1] - points[i]) * t;
    }
    return points[0];
}

} // namespace spline
