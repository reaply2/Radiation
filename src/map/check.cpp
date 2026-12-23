#include "map/check.h"

#include "map/brush_geometry.h"

#include <unordered_set>

namespace spline {

std::vector<Diagnostic> check_map(const MapContent& map, const MapLimits& limits) {
    std::vector<Diagnostic> out;
    const auto add = [&](Severity severity, ObjectId id, std::string message) {
        if (out.size() < 10000) out.push_back({severity, std::move(message), 0, id});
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

    std::unordered_set<std::string_view> names;
    for (const Entity& entity : map.entities) {
        if (const std::string* name = entity.find("targetname")) names.insert(*name);
    }
    for (const Entity& entity : map.entities) {
        if (entity.classname().empty()) add(Severity::error, entity.id, "This entity has no class name.");
        if (const std::string* target = entity.find("target"); target && !names.contains(*target)) {
            add(Severity::warning, entity.id, "The target \"" + *target + "\" does not exist.");
        }
        for (const PrimitivePtr& p : entity.primitives) {
            const Brush* brush = p->brush();
            if (!brush) continue;
            switch (build_shape(*brush).problem) {
            case BrushProblem::none: break;
            case BrushProblem::bad_plane: add(Severity::error, p->id, "A side of this brush has all three points on one line."); break;
            case BrushProblem::open: add(Severity::error, p->id, "The sides of this brush do not close."); break;
            case BrushProblem::empty: add(Severity::error, p->id, "This brush has no volume."); break;
            case BrushProblem::unused_side: add(Severity::warning, p->id, "This brush has a side that touches nothing."); break;
            }
        }
    }
    return out;
}

} // namespace spline
