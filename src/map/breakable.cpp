#include "map/breakable.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

namespace spline {
namespace {

using Part = std::variant<Brush, Patch, RawBlock>;

Error wrong(std::string what, std::string hint) { return Error{ErrorCode::invalid_argument, std::move(what), "", std::move(hint)}; }

// The same numbers on every system, unlike the distributions of the library.
struct Random {
    std::mt19937 engine;
    double operator()(double low, double high) { return low + (high - low) * (static_cast<double>(engine()) / 4294967295.0); }
};

// The broad side of a wall: n goes through it, u along it and v up.
struct Wall {
    Vec3 n, u, v;
    double thin0 = 1e30, thin1 = -1e30, u0 = 1e30, u1 = -1e30, v0 = 1e30, v1 = -1e30;
    Vec3 at(double a, double b, double c) const { return u * a + v * b + n * c; }
};

double area_of(const std::vector<Vec3>& side) {
    Vec3 sum{};
    for (std::size_t i = 2; i < side.size(); ++i) sum = sum + cross(side[i - 1] - side[0], side[i] - side[0]);
    return length(sum) / 2;
}

std::optional<Wall> find_wall(const std::vector<BrushShape>& shapes, const std::vector<const Brush*>& brushes) {
    Wall wall;
    double most = 0;
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        for (std::size_t side = 0; side < shapes[i].sides.size(); ++side) {
            const Vec3 n = brushes[i]->faces[side].plane().normal;
            const double area = area_of(shapes[i].sides[side]) * (std::abs(n.z) < 0.7 ? 1.05 : 1); // a cube is a wall rather than a floor
            if (area > most * 1.001) most = area, wall.n = n;
        }
    }
    if (most <= 0) return std::nullopt;
    const bool upright = std::abs(wall.n.z) < 0.7;
    wall.u = upright ? normalized(cross(Vec3{0, 0, 1}, wall.n)) : normalized(cross(wall.n, Vec3{0, 1, 0}));
    wall.v = cross(wall.n, wall.u);
    for (const BrushShape& shape : shapes) {
        for (const Vec3 p : corners_of(shape)) {
            const double a = dot(p, wall.u), b = dot(p, wall.v), c = dot(p, wall.n);
            wall.u0 = std::min(wall.u0, a), wall.u1 = std::max(wall.u1, a);
            wall.v0 = std::min(wall.v0, b), wall.v1 = std::max(wall.v1, b);
            wall.thin0 = std::min(wall.thin0, c), wall.thin1 = std::max(wall.thin1, c);
        }
    }
    return wall;
}

// A many-sided shape through the whole wall, with corners on whole units.
std::optional<Brush> ragged(const Wall& wall, double mid_u, double mid_v, double wide, double high, bool standing, Random& random, ShaderId shader, FaceFormat format) {
    std::vector<Vec3> points;
    const int corners = 9;
    const double turn = random(0, 2 * std::numbers::pi);
    for (int i = 0; i < corners; ++i) {
        const double angle = turn + (i + random(-0.3, 0.3)) * 2 * std::numbers::pi / corners, far = random(0.72, 1.0);
        double a = std::round(mid_u + std::cos(angle) * wide / 2 * far), b = std::round(mid_v + std::sin(angle) * high / 2 * far);
        // At the foot of a wall it goes right down, so that players can walk through.
        if (standing && b < mid_v - high * 0.22) b = wall.v0 - 8;
        a = std::clamp(a, wall.u0 - 8, wall.u1 + 8);
        for (const double c : {wall.thin0 - 8, wall.thin1 + 8}) points.push_back(wall.at(a, b, c));
    }
    return make_hull(points, shader, format);
}

std::optional<Brush> both(const Brush& a, const Brush& b, ShaderId shader) {
    std::optional<Brush> out = a;
    for (const Face& f : b.faces) {
        out = cut(*out, f.plane(), shader);
        if (!out) return out;
    }
    return out;
}

} // namespace

const char* to_string(BreakBy by) {
    switch (by) {
    case BreakBy::anything: return "Anything, also bullets";
    case BreakBy::explosion: return "Grenades and everything stronger";
    case BreakBy::satchel: return "Satchel charges and dynamite";
    case BreakBy::dynamite: return "Only dynamite";
    }
    return "";
}
const char* to_string(BreakStuff stuff) {
    switch (stuff) {
    case BreakStuff::glass: return "Glass";
    case BreakStuff::wood: return "Wood";
    case BreakStuff::metal: return "Metal";
    case BreakStuff::brick: return "Brick";
    case BreakStuff::rock: return "Rock";
    case BreakStuff::fabric: return "Fabric";
    }
    return "";
}

BreakSpec usual_break(std::string_view texture) {
    const std::string name = ascii_lower(texture);
    const auto has = [&](std::initializer_list<const char*> words) { return std::any_of(words.begin(), words.end(), [&](const char* w) { return name.find(w) != std::string::npos; }); };
    BreakSpec s;
    if (has({"glass", "window"})) s.stuff = BreakStuff::glass, s.health = 5;
    else if (has({"wood", "crate", "plank", "door", "board"})) s.stuff = BreakStuff::wood, s.health = 60;
    else if (has({"metal", "steel", "iron", "tin", "pipe"})) s.stuff = BreakStuff::metal, s.by = BreakBy::satchel, s.health = 100;
    else if (has({"rock", "stone", "cliff", "cave"})) s.stuff = BreakStuff::rock, s.by = BreakBy::dynamite, s.health = 100, s.hole = s.rubble = true;
    else if (has({"fabric", "cloth", "canvas", "tent", "curtain"})) s.stuff = BreakStuff::fabric, s.health = 20;
    else s.stuff = BreakStuff::brick, s.by = BreakBy::satchel, s.health = 100, s.hole = s.rubble = true;
    return s;
}

Result<BreakResult> make_breakable(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const BreakSpec& spec, const Extent& extent) {
    if (ids.empty()) return wrong("there is nothing to break.", "Select a wall, a window or a crate first.");
    for (const ObjectId id : ids) {
        const auto at = document.locate(id);
        if (!at.found()) return wrong("the object is gone.", "Select it again.");
        const Entity& e = document.content().entities[at.entity];
        if (at.entity == 0 && !at.is_primitive()) return wrong("the whole world cannot break.", "Select a wall, a window or a crate.");
        if (e.find("_terrain")) return wrong("the ground cannot break.", "Use Hole in the Ground window, or select a wall.");
        if (at.entity != 0 && !iequals(e.classname(), "func_group") && !iequals(e.classname(), "misc_model")) return wrong("this is a " + std::string(e.classname()) + " already.", "Only parts of the world can be made to break.");
    }
    BreakResult out;
    const bool with_models = !spec.hole && std::any_of(ids.begin(), ids.end(), [&](ObjectId id) { const auto at = document.locate(id); return !at.is_primitive() && iequals(document.content().entities[at.entity].classname(), "misc_model"); });
    Random random{std::mt19937(spec.seed * 7919u + 17u)};
    const std::string name = unused_name(document.content(), "breakable");
    std::vector<ObjectId> parts(ids.begin(), ids.end());
    std::optional<Wall> wall;
    double hole_u = 0, hole_wide = 0;
    ShaderId look = 0;
    bool look_known = false;
    FaceFormat format = document.content().brush_format;
    {
        std::vector<BrushShape> shapes;
        std::vector<const Brush*> brushes;
        std::vector<ObjectId> which;
        for (const ObjectId id : primitives_of(document.content(), document, ids)) {
            const auto at = document.locate(id);
            const Brush* b = document.content().entities[at.entity].primitives[at.primitive]->brush();
            if (!b) continue;
            BrushShape shape = build_shape(*b);
            if (!shape.usable()) continue;
            for (const Face& f : b->faces) {
                if (!look_known && !ascii_lower(document.content().shaders.name(f.shader)).starts_with("common/")) look = f.shader, look_known = true;
            }
            shapes.push_back(std::move(shape)), brushes.push_back(b), which.push_back(id);
        }
        if (!look_known && !brushes.empty()) look = brushes[0]->faces[0].shader;
        wall = find_wall(shapes, brushes);
        if (spec.hole) {
            if (!wall) return wrong("a hole needs a wall made of blocks.", "Select a wall, or choose that the whole thing breaks.");
            const bool upright = std::abs(wall->n.z) < 0.7;
            const double wide = std::clamp(spec.width, 24.0, 1024.0), high = std::clamp(spec.height, 24.0, 1024.0);
            const double mid_u = spec.place ? dot(*spec.place, wall->u) : (wall->u0 + wall->u1) / 2;
            double mid_v = spec.place ? dot(*spec.place, wall->v) : upright ? wall->v0 + high / 2 : (wall->v0 + wall->v1) / 2;
            const bool standing = upright && mid_v - high / 2 <= wall->v0 + 24;
            if (standing) mid_v = wall->v0 + high / 2;
            hole_u = mid_u, hole_wide = wide;
            const ShaderId hidden = edit.shader(hidden_surface);
            std::vector<Brush> holes;
            for (int i = 0; i < 2; ++i) {
                const double shift = i ? wide * random(-0.1, 0.1) : 0;
                if (auto h = ragged(*wall, mid_u + shift, mid_v, wide * (i ? 0.9 : 1), high * (i ? 1.0 : 0.9), standing, random, look, format)) holes.push_back(std::move(*h));
            }
            // The plan first, because every change moves the brushes in memory.
            std::vector<std::pair<ObjectId, std::vector<Part>>> stay;
            std::vector<Part> go;
            double all = 0, gone = 0;
            for (std::size_t i = 0; i < brushes.size(); ++i) {
                all += volume(shapes[i]);
                std::vector<Brush> rest{*brushes[i]};
                bool touched = false;
                for (const Brush& hole : holes) {
                    std::vector<Brush> next;
                    for (Brush& piece : rest) {
                        if (!overlap(piece, hole)) {
                            next.push_back(std::move(piece));
                            continue;
                        }
                        touched = true;
                        if (auto part = both(piece, hole, hidden)) gone += volume(build_shape(*part)), go.push_back(std::move(*part));
                        for (Brush& part : subtract(piece, hole, look)) next.push_back(std::move(part));
                    }
                    rest = std::move(next);
                }
                if (!touched) continue;
                stay.emplace_back(which[i], std::vector<Part>{});
                for (Brush& piece : rest) stay.back().second.push_back(std::move(piece));
            }
            if (go.empty()) return wrong("the hole does not touch the wall.", "Click the wall where the hole should be.");
            if (gone > all * 0.98) go.clear(); // nothing would stay, so all of it breaks
            if (!go.empty()) {
                std::vector<ObjectId> empty;
                for (auto& [id, pieces] : stay) {
                    if (pieces.empty()) empty.push_back(id);
                    else if (auto r = edit.replace(id, std::move(pieces)); !r) return r.error();
                }
                if (!empty.empty()) if (auto s = edit.remove(empty); !s) return s.error();
                auto fresh = edit.add_primitives(document.content().entities[0].id, std::move(go));
                if (!fresh) return fresh.error();
                parts = std::move(*fresh);
            }
        }
    }
    Aabb body;
    const auto made = one_entity(document, edit, parts, "func_explosive", name, body, extent);
    if (!made) return made.error();
    if (*made == 0) return wrong("nothing here can break.", "Select a block, a shape or a model.");
    out.broken = *made;
    out.all.push_back(*made);
    // One small piece for each 25 of mass, see the comment of func_explosive.
    const Vec3 size = body.size();
    const int mass = static_cast<int>(std::clamp((size.x * size.y + size.y * size.z + size.x * size.z) / 80, 75.0, 800.0));
    std::vector<std::pair<const char*, std::string>> keys{{"type", ascii_lower(to_string(spec.stuff))}, {"health", std::to_string(std::clamp(spec.health, 1, 10000))}, {"mass", std::to_string(mass)}};
    if (spec.by != BreakBy::anything) keys.emplace_back("constructible_weaponclass", std::to_string(static_cast<int>(spec.by)));
    if (with_models) keys.emplace_back("targetname", name); // the models look for it
    for (const auto& [key, value] : keys) if (auto s = edit.set_key(*made, key, value); !s) return s.error();

    if (spec.rubble && wall && !body.empty()) {
        const bool upright = std::abs(wall->n.z) < 0.7;
        if (!hole_wide) hole_u = (wall->u0 + wall->u1) / 2, hole_wide = std::min(wall->u1 - wall->u0, 256.0);
        std::vector<Part> chunks;
        const int count = std::clamp(static_cast<int>(hole_wide / 14), 4, 18);
        for (int i = 0; i < count && upright; ++i) {
            const double along = std::round(hole_u + hole_wide * random(-0.45, 0.45)), side = i % 2 ? 1 : -1;
            const double away = std::round((side > 0 ? wall->thin1 : wall->thin0) + side * (random(0, 1) * random(0, 40) - 4));
            const double broad = random(7, 17), tall = random(4, 13); // low enough to walk over, see STEPSIZE in bg_public.h
            std::vector<Vec3> points;
            for (int k = 0; k < 7; ++k) {
                const double angle = (k + random(-0.3, 0.3)) * 2 * std::numbers::pi / 7, far = broad * random(0.7, 1);
                points.push_back(wall->at(along + std::round(std::cos(angle) * far), wall->v0, away + std::round(std::sin(angle) * far)));
                if (k % 2) points.push_back(wall->at(along + std::round(std::cos(angle) * far * 0.6), wall->v0 + std::round(tall * random(0.6, 1) + 1), away + std::round(std::sin(angle) * far * 0.6)));
            }
            if (auto chunk = make_hull(points, look, format)) chunks.push_back(std::move(*chunk));
        }
        if (!chunks.empty()) {
            const auto fresh = edit.add_primitives(document.content().entities[0].id, std::move(chunks));
            if (!fresh) return fresh.error();
            // Use_Static in g_mover.c shows it, when func_explosive_explode uses its target.
            const auto pile = make_entity(document, edit, *fresh, "func_static");
            if (!pile) return pile.error();
            const std::string rubble = unused_name(document.content(), "rubble");
            if (auto s = edit.set_key(*pile, "targetname", rubble); !s) return s.error();
            if (auto s = edit.set_key(*pile, "spawnflags", "1"); !s) return s.error(); // start_invis
            if (auto s = edit.set_key(*made, "target", rubble); !s) return s.error();
            out.all.push_back(*pile);
        }
    }
    return out;
}

} // namespace spline
