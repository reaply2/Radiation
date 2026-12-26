#include "map/solid.h"
#include "map/building.h"
#include "map/fence.h"
#include "map/stairs.h"

#include "core/platform.h"
#include "map/scene.h"
#include "map/terrain.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace spline {
namespace {

using Data = std::variant<Brush, Patch, RawBlock>;

Error nothing(const char* what, const char* hint) { return {ErrorCode::invalid_argument, what, "", hint}; }

const Primitive* primitive_at(const MapDocument& document, ObjectId id) {
    const auto at = document.locate(id);
    return at.found() && at.is_primitive() ? document.content().entities[at.entity].primitives[at.primitive].get() : nullptr;
}

std::string number(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.6g", v + 0.0);
    return text;
}

// Puts objects of the world into a group, so that one click selects them all.
Result<ObjectId> group(MapDocument& document, MapEdit& edit, std::span<const ObjectId> primitives) {
    const auto entity = edit.add_entity("func_group");
    if (!entity) return entity.error();
    if (auto s = edit.move_to_entity(primitives, *entity); !s) return s.error();
    static_cast<void>(document);
    return *entity;
}

} // namespace

bool is_hidden_surface(std::string_view shader) { return iequals(shader, hidden_surface); }

std::vector<ObjectId> primitives_of(const MapContent& map, const MapDocument& document, std::span<const ObjectId> ids) {
    std::vector<ObjectId> out;
    std::unordered_set<ObjectId> seen;
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (!at.found()) continue;
        if (at.is_primitive()) {
            if (seen.insert(id).second) out.push_back(id);
            continue;
        }
        for (const PrimitivePtr& p : map.entities[at.entity].primitives) {
            if (seen.insert(p->id).second) out.push_back(p->id);
        }
    }
    return out;
}

Aabb bounds_of(const MapDocument& document, std::span<const ObjectId> ids) {
    Aabb box;
    for (const ObjectId id : primitives_of(document.content(), document, ids)) box.add(bounds_of(*primitive_at(document, id)));
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (!at.found() || at.is_primitive() || !document.content().entities[at.entity].primitives.empty()) continue;
        Vec3 origin;
        if (const std::string* text = document.content().entities[at.entity].find("origin"); text && parse_vector(*text, origin)) box.add(origin);
    }
    return box;
}

Result<std::vector<ObjectId>> add_shape(MapDocument& document, MapEdit& edit, ShapeSpec spec, const Surfaces& surfaces) {
    const auto shader = [&](const std::string& name) { return edit.shader(name.empty() ? hidden_surface : name); };
    spec.shader = shader(surfaces.wall);
    spec.floor = shader(surfaces.floor.empty() ? surfaces.wall : surfaces.floor);
    spec.ceiling = shader(surfaces.ceiling.empty() ? surfaces.wall : surfaces.ceiling);
    spec.hidden = shader(hidden_surface);
    spec.format = document.content().brush_format;
    std::vector<Data> data;
    for (Brush& brush : make_shape(spec)) data.push_back(std::move(brush));
    if (data.empty()) return nothing("this shape has no volume.", "Make it larger in every direction.");
    const ObjectId world = document.content().entities[0].id;
    auto made = edit.add_primitives(world, std::move(data));
    if (!made || made->size() == 1) return made;
    const auto entity = group(document, edit, *made);
    if (!entity) return entity.error();
    return std::vector<ObjectId>{*entity};
}

Result<std::vector<ObjectId>> add_curve(MapDocument& document, MapEdit& edit, CurveKind kind, const Aabb& box, Heading heading, const std::string& surface, bool caps) {
    const Vec3 size = box.size();
    if (size.x <= 0 || size.y <= 0 || size.z < 0) return nothing("this curve has no size.", "Make it larger.");
    const ShaderId shader = edit.shader(surface.empty() ? hidden_surface : surface);
    Patch curve = make_curve(kind, box, heading, shader);
    spread_texture(curve, 128, 128);
    std::vector<Data> data{curve};
    if (caps) {
        for (Patch& cap : make_caps(curve)) data.push_back(std::move(cap));
    }
    auto made = edit.add_primitives(document.content().entities[0].id, std::move(data));
    if (!made || made->size() == 1) return made;
    const auto entity = group(document, edit, *made);
    if (!entity) return entity.error();
    return std::vector<ObjectId>{*entity};
}

Result<ObjectId> add_point_entity(MapEdit& edit, const Catalogue& catalogue, std::string_view classname, Vec3 origin, double angle) {
    if (const EntityClass* c = catalogue.find(classname); c && c->brush) return nothing((std::string(classname) + " is made from brushes.").c_str(), "Select brushes first, and turn them into it.");
    const auto entity = edit.add_entity(classname);
    if (!entity) return entity;
    if (auto s = edit.set_key(*entity, "origin", number(origin.x) + " " + number(origin.y) + " " + number(origin.z)); !s) return s.error();
    if (angle != 0) {
        if (auto s = edit.set_key(*entity, "angle", number(angle)); !s) return s.error();
    }
    // The game skips spawn points without flag 2, see SelectRandomTeamSpawnPoint in g_team.c.
    if (classname == "team_CTF_redspawn" || classname == "team_CTF_bluespawn") {
        if (auto s = edit.set_key(*entity, "spawnflags", "2"); !s) return s.error();
    }
    // Without it players walk through the model.
    if (classname == "misc_model") {
        if (auto s = edit.set_key(*entity, model_solid_key, "shape"); !s) return s.error();
    }
    if (classname == "light") {
        if (auto s = edit.set_key(*entity, "light", "300"); !s) return s.error();
    }
    return entity;
}

Result<std::vector<ObjectId>> add_ready_room(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const Surfaces& surfaces) {
    ShapeSpec spec;
    spec.kind = ShapeKind::room;
    spec.box = {{-384, -256, 0}, {384, 256, 192}};
    auto room = add_shape(document, edit, spec, surfaces);
    if (!room) return room;
    const auto add = [&](const char* name, Vec3 origin, double angle) { return add_point_entity(edit, catalogue, name, origin, angle); };
    for (const double y : {-96.0, 0.0, 96.0}) {
        if (auto e = add("team_CTF_bluespawn", {-320, y, 32}, 0); !e) return e.error();
        if (auto e = add("team_CTF_redspawn", {320, y, 32}, 180); !e) return e.error();
    }
    // The game groups spawn points around these, and stops without any.
    for (const auto& [x, text, flag] : {std::tuple(-256.0, "Allied start", "2"), std::tuple(256.0, "Axis start", "1")}) {
        const auto e = add("team_WOLF_objective", {x, 0, 32}, 0);
        if (!e) return e.error();
        if (auto s = edit.set_key(*e, "description", text); !s) return s.error();
        if (auto s = edit.set_key(*e, "spawnflags", flag); !s) return s.error();
    }
    // Where spectators are, and what everybody sees at the end. See has_view in check.cpp.
    const auto view = add("info_player_intermission", {-352, -224, 152}, 32);
    if (!view) return view.error();
    if (auto s = edit.set_key(*view, "spawnflags", "3"); !s) return s.error();
    for (const double x : {-192.0, 192.0}) {
        if (auto e = add("light", {x, 0, 152}, 0); !e) return e.error();
        else if (auto s = edit.set_key(*e, "light", "400"); !s) return s.error();
    }
    // A little light everywhere. Corners that no lamp reaches would be black.
    if (const Entity& world = document.content().entities[0]; !world.find("_ambient") && !world.find("ambient")) {
        if (auto s = edit.set_key(world.id, "_ambient", "15"); !s) return s.error();
    }
    return room;
}

Result<std::size_t> carve(MapDocument& document, MapEdit& edit, std::span<const Brush> holes, std::span<const ObjectId> brushes, const std::string& shader) {
    std::size_t changed = 0;
    std::vector<ObjectId> gone;
    for (const ObjectId id : primitives_of(document.content(), document, brushes)) {
        const Primitive* p = primitive_at(document, id);
        const Brush* brush = p ? p->brush() : nullptr;
        if (!brush) continue;
        std::vector<Brush> pieces{*brush};
        bool cut_any = false;
        for (const Brush& hole : holes) {
            std::vector<Brush> next;
            for (Brush& piece : pieces) {
                if (!overlap(piece, hole)) {
                    next.push_back(std::move(piece));
                    continue;
                }
                cut_any = true;
                ShaderId side = shader.empty() ? 0 : edit.shader(shader);
                if (shader.empty()) {
                    // The first side that can be seen gives its texture.
                    side = brush->faces[0].shader;
                    for (const Face& face : brush->faces) {
                        if (!is_hidden_surface(document.content().shaders.name(face.shader))) {
                            side = face.shader;
                            break;
                        }
                    }
                }
                for (Brush& part : subtract(piece, hole, side)) next.push_back(std::move(part));
            }
            pieces = std::move(next);
        }
        if (!cut_any) continue;
        ++changed;
        if (pieces.empty()) {
            gone.push_back(id);
            continue;
        }
        std::vector<Data> data;
        for (Brush& piece : pieces) data.push_back(std::move(piece));
        if (auto s = edit.replace(id, std::move(data)); !s) return s.error();
    }
    if (!gone.empty()) {
        if (auto s = edit.remove(gone); !s) return s.error();
    }
    return changed;
}

double wall_thickness(const MapDocument& document, std::span<const ObjectId> brushes, Vec3 surface, Vec3 inwards) {
    std::vector<std::pair<double, double>> parts;
    for (const ObjectId id : brushes) {
        const Primitive* p = primitive_at(document, id);
        const Brush* brush = p ? p->brush() : nullptr;
        if (!brush) continue;
        double in = -1e9, out = 1e9;
        for (const Face& face : brush->faces) {
            const Plane plane = face.plane();
            const double slope = dot(plane.normal, inwards), gap = plane.dist - dot(plane.normal, surface);
            if (std::abs(slope) < 1e-9) {
                if (gap < 0) out = -1e9;
            } else if (slope > 0) {
                out = std::min(out, gap / slope);
            } else {
                in = std::max(in, gap / slope);
            }
        }
        if (out > in + 0.01 && out > 0.01) parts.push_back({in, out});
    }
    std::sort(parts.begin(), parts.end());
    double depth = 0;
    for (const auto& [in, out] : parts) {
        if (in > depth + 0.5) break;
        depth = std::max(depth, out);
    }
    return depth;
}

Result<std::vector<ObjectId>> split(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Plane& plane, Keep keep) {
    const Plane other{-plane.normal, -plane.dist};
    std::vector<ObjectId> made, gone;
    std::size_t touched = 0;
    for (const ObjectId id : primitives_of(document.content(), document, ids)) {
        const Primitive* p = primitive_at(document, id);
        const Brush* brush = p ? p->brush() : nullptr;
        if (!brush || brush->faces.empty()) {
            made.push_back(id);
            continue;
        }
        const ShaderId shader = brush->faces[0].shader;
        auto back = cut(*brush, plane, shader), front = cut(*brush, other, shader);
        if (!back || !front) { // all of it is on one side
            const bool in_front = !back;
            if (keep == Keep::both || in_front == (keep == Keep::front)) made.push_back(id);
            else gone.push_back(id), ++touched;
            continue;
        }
        ++touched;
        std::vector<Data> data;
        if (keep != Keep::front) data.push_back(std::move(*back));
        if (keep != Keep::back) data.push_back(std::move(*front));
        const auto pieces = edit.replace(id, std::move(data));
        if (!pieces) return pieces.error();
        made.insert(made.end(), pieces->begin(), pieces->end());
    }
    if (touched == 0) return nothing("the cut does not touch the selected brushes.", "Draw the line across them.");
    if (!gone.empty()) {
        if (auto s = edit.remove(gone); !s) return s.error();
    }
    return made;
}

Result<std::vector<ObjectId>> hollow_out(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, double thickness) {
    std::vector<ObjectId> made;
    for (const ObjectId id : primitives_of(document.content(), document, ids)) {
        const Primitive* p = primitive_at(document, id);
        const Brush* brush = p ? p->brush() : nullptr;
        if (!brush) continue;
        auto walls = hollow(*brush, thickness);
        if (!walls) return walls.error();
        std::vector<Data> data;
        for (Brush& wall : *walls) data.push_back(std::move(wall));
        const bool in_world = document.locate(id).entity == 0;
        const auto pieces = edit.replace(id, std::move(data));
        if (!pieces) return pieces.error();
        if (in_world) {
            const auto entity = group(document, edit, *pieces);
            if (!entity) return entity.error();
            made.push_back(*entity);
        } else {
            made.insert(made.end(), pieces->begin(), pieces->end());
        }
    }
    if (made.empty()) return nothing("only brushes can be made hollow.", "Select one or more brushes.");
    return made;
}

Result<ObjectId> join(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids) {
    const std::vector<ObjectId> all = primitives_of(document.content(), document, ids);
    std::vector<const Brush*> brushes;
    for (const ObjectId id : all) {
        const Brush* brush = primitive_at(document, id)->brush();
        if (!brush) return nothing("only brushes can be joined.", "Leave curves out of the selection.");
        brushes.push_back(brush);
    }
    if (brushes.size() < 2) return nothing("joining needs at least two brushes.", "Select brushes that touch each other.");
    auto one = merge(brushes);
    if (!one) return one.error();
    std::vector<Data> data;
    data.push_back(std::move(*one));
    const auto made = edit.replace(all[0], std::move(data));
    if (!made) return made.error();
    if (auto s = edit.remove(std::span(all).subspan(1)); !s) return s.error();
    return (*made)[0];
}

namespace {

// Thin parts that close both ends of the box, such as the walls of a room.
bool has_walls(const MapDocument& document, std::span<const ObjectId> primitives, const Aabb& box, int axis) {
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    const double length = box.max[axis] - box.min[axis], area = (box.max[u] - box.min[u]) * (box.max[v] - box.min[v]);
    double low = 0, high = 0;
    for (const ObjectId id : primitives) {
        const Aabb part = bounds_of(*primitive_at(document, id));
        if (part.empty() || part.max[axis] - part.min[axis] > length * 0.3) continue;
        const double covers = (part.max[u] - part.min[u]) * (part.max[v] - part.min[v]);
        if (part.min[axis] < box.min[axis] + 0.1) low += covers;
        if (part.max[axis] > box.max[axis] - 0.1) high += covers;
    }
    return low > area * 0.5 && high > area * 0.5;
}

} // namespace

Status resize(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, int axis, bool upper, double offset, bool lock) {
    if (offset == 0) return {};
    // Stairs are never the walls of a room, although the lowest and the highest step of a
    // spiral look like a floor and a ceiling. They are scaled, and make their steps anew.
    std::vector<ObjectId> steps, others;
    for (const ObjectId id : ids) {
        const auto found = find_stairs(document, std::span(&id, 1));
        if (!find_fences(document, std::span(&id, 1)).empty()) steps.push_back(id);
        else (!found.empty() && (found[0].marked || found[0].as_made) ? steps : others).push_back(id);
    }
    const std::vector<ObjectId> primitives = primitives_of(document.content(), document, others);
    Aabb box = bounds_of(document, ids);
    if (ids.size() == 1 && steps.size() == 1) {
        // The dot is above the railing, but it is the stairs that become higher, and a fence stands on the ground.
        const auto stairs = find_stairs(document, ids);
        if (!stairs.empty() && stairs[0].stairs.railing && stairs[0].stairs.fit && stairs[0].as_made) box = stairs[0].stairs.box;
        auto fences = find_fences(document, ids);
        if (axis == 2 && upper && !fences.empty() && fences[0].fence.fit && fences[0].as_made) {
            fences[0].fence.height = std::clamp(fences[0].fence.height + offset, 8.0, 1024.0);
            return change_fence(document, edit, ids[0], fences[0].fence);
        }
    }
    const double size = box.empty() ? 0 : box.max[axis] - box.min[axis];
    const double wanted = size + (upper ? offset : -offset);
    if (size <= 0 || wanted < 0.125) return nothing("this would leave nothing.", "Make it at least 1 unit large.");
    if (primitives.size() > 1 && has_walls(document, primitives, box, axis)) {
        const double middle = (box.min[axis] + box.max[axis]) / 2;
        Vec3 move;
        move[axis] = offset;
        if (!steps.empty()) {
            Vec3 factor{1, 1, 1};
            factor[axis] = wanted / size;
            if (auto s = scale(document, edit, steps, Transform::scale(factor, upper ? box.min : box.max), lock); !s) return s;
        }
        return edit.change(primitives, [&](Primitive& p) -> Status {
            const auto moves = [&](Vec3 q) { return upper ? q[axis] > middle : q[axis] < middle; };
            if (auto* patch = std::get_if<Patch>(&p.data)) {
                for (PatchPoint& point : patch->points) {
                    if (moves(point.position)) point.position = point.position + move;
                }
                return {};
            }
            auto* brush = std::get_if<Brush>(&p.data);
            if (!brush) return {};
            const std::vector<Vec3> corners = corners_of(build_shape(*brush));
            std::vector<Vec3> moving;
            for (const Vec3 q : corners) {
                if (moves(q)) moving.push_back(q);
            }
            if (moving.empty()) return {};
            if (moving.size() == corners.size()) {
                transform(*brush, Transform::move(move), lock);
                return {};
            }
            return move_corners(*brush, moving, move, lock);
        });
    }
    Vec3 factor{1, 1, 1}, fixed = box.min;
    factor[axis] = wanted / size;
    if (!upper) fixed = box.max;
    return scale(document, edit, ids, Transform::scale(factor, fixed), lock);
}

Result<ObjectId> make_entity(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, std::string_view classname) {
    const std::vector<ObjectId> primitives = primitives_of(document.content(), document, ids);
    if (primitives.empty()) return nothing("this needs brushes.", "Select one or more brushes first.");
    if (classname != "worldspawn" && classname != "func_group") {
        for (const ObjectId id : primitives) {
            const Entity& owner = document.content().entities[document.locate(id).entity];
            if (is_terrain(owner)) return nothing("the ground of the map is selected.", "It cannot become something else, because it would no longer be the ground. Select or draw a block for this.");
        }
    }
    // A whole entity keeps its other values when only its class changes.
    if (ids.size() == 1 && classname != "worldspawn") {
        if (const auto at = document.locate(ids[0]); !at.is_primitive() && at.entity != 0) {
            if (auto s = edit.set_key(ids[0], "classname", classname); !s) return s.error();
            return ids[0];
        }
    }
    std::vector<ObjectId> owners;
    for (const ObjectId id : primitives) {
        const auto at = document.locate(id);
        const ObjectId owner = document.content().entities[at.entity].id;
        if (at.entity != 0 && std::find(owners.begin(), owners.end(), owner) == owners.end()) owners.push_back(owner);
    }
    ObjectId target = document.content().entities[0].id;
    if (classname != "worldspawn") {
        const auto entity = edit.add_entity(classname);
        if (!entity) return entity;
        target = *entity;
    }
    if (auto s = edit.move_to_entity(primitives, target); !s) return s.error();
    for (const ObjectId owner : owners) {
        const auto at = document.locate(owner);
        if (!at.found() || !document.content().entities[at.entity].primitives.empty()) continue;
        if (auto s = edit.remove_entity(owner); !s) return s.error();
    }
    return target;
}

Status make_visible(MapEdit& edit, ObjectId object, std::string_view texture) {
    if (texture.empty()) return Error{ErrorCode::invalid_argument, "this needs a texture.", "", "Choose one in Assets first."};
    const auto tool = [&](ShaderId id) { return ascii_lower(edit.document().content().shaders.name(id)).starts_with("common/"); };
    const auto hidden = [&](ShaderId id) { return is_hidden_surface(edit.document().content().shaders.name(id)); };
    const ShaderId shader = edit.shader(texture);
    return edit.change(std::span(&object, 1), [&](Primitive& p) -> Status {
        if (auto* patch = std::get_if<Patch>(&p.data)) patch->shader = shader;
        if (auto* brush = std::get_if<Brush>(&p.data)) {
            // Origin and clip brushes have a meaning of their own.
            if (std::all_of(brush->faces.begin(), brush->faces.end(), [&](const Face& f) { return tool(f.shader) && !hidden(f.shader); })) return {};
            for (Face& face : brush->faces) {
                if (!tool(face.shader) || hidden(face.shader)) face.shader = shader;
            }
        }
        return {};
    });
}

Status repeat_objects(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Repeat& r, bool lock) {
    if (r.count < 2 || r.count > 256) return Error{ErrorCode::invalid_argument, "this works with 2 to 256 copies.", "", ""};
    const MapContent one = copy_objects(document.content(), ids);
    Aabb box = bounds_of(document, ids);
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (at.found() && !at.is_primitive() && document.content().entities[at.entity].primitives.empty()) box.add(entity_transform(document.content().entities[at.entity]).origin);
    }
    if (box.empty()) return nothing("there is nothing to repeat.", "Select something first.");
    const Vec3 first = box.center(), middle = first - Vec3{r.radius, 0, 0};
    // In a whole circle the last one would stand on the first.
    const double step = r.degrees / (r.degrees >= 359.9 ? r.count : r.count - 1);
    for (int i = 1; i < r.count; ++i) {
        const Transform turn = Transform::rotate({0, 0, 1}, step * i, middle);
        const auto made = edit.insert(one, r.circle ? r.turn ? Vec3{} : turn.apply(first) - first : r.offset * i);
        if (!made) return made.error();
        if (r.circle && r.turn) {
            if (auto s = edit.transform(*made, turn, lock); !s) return s;
        }
    }
    return {};
}

Status set_detail(MapEdit& edit, std::span<const ObjectId> ids, bool detail) {
    return edit.change(ids, [detail](Primitive& p) -> Status {
        if (auto* brush = std::get_if<Brush>(&p.data)) {
            for (Face& face : brush->faces) {
                face.flags[0] = detail ? face.flags[0] | contents_detail : face.flags[0] & ~contents_detail;
                face.has_flags = true;
            }
        }
        return {};
    });
}

std::string unused_name(const MapContent& map, std::string_view base) {
    std::unordered_set<std::string> names;
    for (const Entity& entity : map.entities) {
        for (const KeyValue& kv : entity.keys) {
            if (iequals(kv.key, "targetname") || iequals(kv.key, "scriptname")) names.insert(ascii_lower(kv.value));
        }
    }
    for (int i = 1;; ++i) {
        std::string name = std::string(base) + "_" + std::to_string(i);
        if (!names.contains(ascii_lower(name))) return name;
    }
}

Status connect(MapDocument& document, MapEdit& edit, ObjectId from, ObjectId to) {
    const auto a = document.locate(from), b = document.locate(to);
    if (from == to || !a.found() || !b.found() || a.is_primitive() || b.is_primitive() || a.entity == 0 || b.entity == 0) return nothing("a link needs two different entities.", "Select two entities, first the one that starts it.");
    const Entity& target = document.content().entities[b.entity];
    std::string name;
    if (const std::string* old = target.find("targetname"); old && !old->empty()) name = *old;
    if (name.empty()) {
        name = unused_name(document.content(), target.classname());
        if (auto s = edit.set_key(to, "targetname", name); !s) return s;
    }
    return edit.set_key(from, "target", name);
}

} // namespace spline
