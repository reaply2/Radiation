#include "map/links.h"

#include "core/platform.h"
#include "map/scene.h"

#include <algorithm>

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
