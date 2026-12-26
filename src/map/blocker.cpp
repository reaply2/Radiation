#include "map/blocker.h"

#include "core/platform.h"
#include "map/building.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace spline {
namespace {

constexpr Blocks only_bullets{false, true, true};
constexpr int contents_corpse = 0x04000000; // CONTENTS_CORPSE in surfaceflags.h: in MASK_SHOT, but not in MASK_PLAYERSOLID

std::string vector_text(Vec3 v) {
    char text[96];
    std::snprintf(text, sizeof text, "%.6g %.6g %.6g", v.x + 0.0, v.y + 0.0, v.z + 0.0);
    return text;
}

// Six sides along the axes. The entity knows only such boxes.
bool straight_box(const Brush& brush, const BrushShape& shape) {
    if (!shape.usable()) return false;
    for (std::size_t i = 0; i < brush.faces.size(); ++i) {
        if (i < shape.sides.size() && shape.sides[i].empty()) continue; // touches nothing
        const Vec3 n = brush.faces[i].plane().normal;
        if (std::max({std::abs(n.x), std::abs(n.y), std::abs(n.z)}) < 0.99999) return false;
    }
    return true;
}

} // namespace

Blocks possible(Blocks b, GameKind game) {
    if (!b.players && !b.bullets) (b.grenades ? b.players : b.bullets) = true;
    if (b.bullets) b.grenades = true;
    if (!b.players && game != GameKind::etlegacy) b.players = true;
    return b;
}

const char* blocker_surface(Blocks b) {
    if (!b.players) return "common/clipshot";
    return b.bullets ? "common/clipweap" : b.grenades ? "common/clipmissile" : "common/clip";
}

std::optional<Blocks> blocks_of(std::string_view shader) {
    std::string name = normalize_asset_name(shader);
    if (name.starts_with("textures/")) name.erase(0, 9);
    // Their surfaceparms in scripts/common.shader. "playerclip" and "clipmissile" take
    // the solid flag away (games.cpp in q3map2), and those without either stay solid.
    if (name == "common/clip" || name == "common/clipfull") return Blocks{true, false, false};
    if (name == "common/clipmissile" || name == "common/clip_metal") return Blocks{true, false, true};
    if (name == "common/clipweap" || name == "common/clipweap_metal" || name == "common/clipweapmetal" || name == "common/clipweap_wood") return Blocks{true, true, true};
    if (name == "common/clipshot") return only_bullets;
    return std::nullopt;
}

std::optional<Blocks> blocks_of(const MapContent& map, const Primitive& primitive) {
    const Brush* brush = primitive.brush();
    if (!brush || brush->faces.empty()) return std::nullopt;
    const auto first = blocks_of(map.shaders.name(brush->faces[0].shader));
    if (!first) return first;
    for (const Face& f : brush->faces) {
        if (f.shader != brush->faces[0].shader && blocks_of(map.shaders.name(f.shader)) != first) return std::nullopt;
    }
    return first;
}

Result<ObjectId> add_blocker(MapDocument& document, MapEdit& edit, const Aabb& box, Blocks blocks) {
    const Vec3 size = box.size();
    if (box.empty() || size.x <= 0 || size.y <= 0 || size.z <= 0) return Error{ErrorCode::invalid_argument, "this block has no volume.", "", "Make it larger in every direction."};
    Brush brush = make_box(box.min, box.max, edit.shader(blocker_surface(blocks)), document.content().brush_format);
    // Nobody sees it, so it must not divide the map for the compiler either.
    for (Face& f : brush.faces) f.flags[0] |= contents_detail, f.has_flags = true;
    return edit.add_primitive(document.content().entities[0].id, std::move(brush));
}

Status set_blocks(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, Blocks blocks) {
    std::vector<ObjectId> change;
    for (const ObjectId id : primitives_of(document.content(), document, ids)) {
        const auto at = document.locate(id);
        if (!at.found() || !at.is_primitive()) continue;
        const auto now = blocks_of(document.content(), *document.content().entities[at.entity].primitives[at.primitive]);
        if (now && *now != blocks) change.push_back(id);
    }
    return change.empty() ? Status() : edit.set_shader(change, blocker_surface(blocks));
}

std::string bullet_wall_problem(const Entity& owner, const Brush& brush, GameKind game) {
    if (game != GameKind::etlegacy) return "In the original game nothing stops bullets without stopping players, so this block does nothing. Let it stop players too.";
    if (!iequals(owner.classname(), "worldspawn") && !iequals(owner.classname(), "func_group")) return "This block belongs to a " + std::string(owner.classname()) + ". There it cannot stop bullets without stopping players, so it does nothing.";
    if (!straight_box(brush, build_shape(brush))) return "Only a straight box can stop bullets without stopping players, and this block has other sides. It does nothing. Use several boxes, or let it stop players too.";
    return {};
}

std::size_t add_bullet_walls(MapContent& map, GameKind game, std::vector<std::string>* notes) {
    std::vector<Entity> made;
    std::size_t useless = 0;
    for (Entity& e : map.entities) {
        std::erase_if(e.primitives, [&](const PrimitivePtr& p) {
            if (blocks_of(map, *p) != only_bullets) return false;
            if (!bullet_wall_problem(e, *p->brush(), game).empty()) {
                ++useless;
                return false;
            }
            const Aabb box = build_shape(*p->brush()).bounds;
            const Vec3 middle = box.center();
            Entity wall;
            wall.id = map.next_id++;
            const auto key = [&](const char* name, std::string value) {
                KeyValue kv;
                kv.key = name, kv.value = std::move(value);
                wall.keys.push_back(std::move(kv));
            };
            key("classname", "func_fakebrush");
            key("origin", vector_text(middle));
            key("mins", vector_text(box.min - middle));
            key("maxs", vector_text(box.max - middle));
            key("contents", std::to_string(contents_corpse));
            made.push_back(std::move(wall));
            return true;
        });
    }
    // A group that held nothing else has no more shape.
    std::erase_if(map.entities, [](const Entity& e) { return iequals(e.classname(), "func_group") && e.primitives.empty(); });
    if (useless > 0 && notes) notes->push_back(std::to_string(useless) + (useless == 1 ? " invisible block that is" : " invisible blocks that are") + " to stop only bullets will do nothing. The Problems window says why.");
    if (!made.empty()) map.renumber = true;
    const std::size_t count = made.size();
    for (Entity& e : made) map.entities.push_back(std::move(e));
    return count;
}

} // namespace spline
