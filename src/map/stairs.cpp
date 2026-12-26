#include "map/stairs.h"

#include "core/platform.h"
#include "map/building.h"
#include "map/fence.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <sstream>

namespace spline {
namespace {

constexpr int most_steps = 256;
constexpr double rail_height = 40;

// How many brushes a railing has, and how many steps so many brushes are.
int rail_parts(const Stairs& s, int steps) { return s.railing ? (s.spiral ? 1 : 2) * (2 * steps - 1) : 0; }
bool has_pole(const Stairs& s) { return s.spiral && s.pole && s.middle > 0; }
int steps_in(const Stairs& s, int parts) {
    const int sides = s.railing ? (s.spiral ? 1 : 2) : 0;
    return (parts - (has_pole(s) ? 1 : 0) + sides) / (1 + 2 * sides);
}
constexpr const char* headings[] = {"east", "north", "west", "south"};

double eighth(double v) { return std::round(v * 8) / 8; }

Heading turned(Heading h, int quarters) { return static_cast<Heading>((static_cast<int>(h) + quarters + 4) % 4); }

// One solid as its corners. Of a box only two.
using Piece = std::vector<Vec3>;

// Posts on the steps, and a handrail from one to the next. `edge` gives where a post stands.
template <class Edge>
void add_railing(std::vector<Piece>& out, int steps, const Edge& edge) {
    std::vector<std::array<Vec3, 2>> posts; // on the outer and on the inner side of the rail
    for (int i = 0; i < steps; ++i) posts.push_back(edge(i));
    const auto along = [&](int i) {
        const Vec3 a = posts[static_cast<std::size_t>(std::max(i - 1, 0))][0], b = posts[static_cast<std::size_t>(std::min(i + 1, steps - 1))][0], d{b.x - a.x, b.y - a.y, 0};
        const Vec3 across = posts[static_cast<std::size_t>(i)][1] - posts[static_cast<std::size_t>(i)][0];
        return length(d) > 0.01 ? normalized(d) : normalized(Vec3{-across.y, across.x, 0});
    };
    const auto corner = [&](Vec3 p, double z) { return Vec3{eighth(p.x), eighth(p.y), eighth(p.z + z)}; };
    for (int i = 0; i < steps; ++i) {
        const Vec3 half = along(i) * 1.5;
        Piece p;
        for (const double z : {0.0, rail_height - 2}) for (const Vec3& at : posts[static_cast<std::size_t>(i)]) p.push_back(corner(at - half, z)), p.push_back(corner(at + half, z));
        out.push_back(std::move(p));
    }
    for (int i = 0; i + 1 < steps; ++i) {
        Piece p;
        for (const int k : {i, i + 1}) for (const Vec3& at : posts[static_cast<std::size_t>(k)]) p.push_back(corner(at, rail_height - 4)), p.push_back(corner(at, rail_height));
        out.push_back(std::move(p));
    }
}

std::vector<Piece> pieces_of(const Stairs& s, int steps) {
    std::vector<Piece> out;
    const Vec3 size = s.box.size(), low = s.box.min, c = s.box.center();
    if (!(size.x > 0 && size.y > 0 && size.z > 0)) return out;
    const auto height = [&](int i) { return i == steps ? s.box.max.z : low.z + eighth(size.z * i / steps); };
    if (!s.spiral) {
        const bool along_y = s.heading == Heading::north || s.heading == Heading::south, back = s.heading == Heading::west || s.heading == Heading::south;
        const int axis = along_y ? 1 : 0;
        const auto place = [&](int i) {
            const double far = i == steps ? size[axis] : eighth(size[axis] * i / steps);
            return back ? s.box.max[axis] - far : low[axis] + far;
        };
        for (int i = 0; i < steps; ++i) {
            Vec3 a = low, b = s.box.max;
            a[axis] = place(i), b[axis] = place(i + 1);
            if (back) std::swap(a[axis], b[axis]);
            b.z = height(i + 1);
            out.push_back({a, b});
        }
        // First the one on the right on the way up, also after a turn. In a mirror it is the other one.
        const bool low_first = (s.heading == Heading::east || s.heading == Heading::south) != s.right;
        for (const bool left : {low_first, !low_first}) {
            if (!s.railing) break;
            const int across = 1 - axis;
            add_railing(out, steps, [&](int i) {
                std::array<Vec3, 2> p;
                for (std::size_t k = 0; k < 2; ++k) {
                    p[k][axis] = (place(i) + place(i + 1)) / 2, p[k].z = height(i + 1);
                    p[k][across] = left ? low[across] + (k ? 4 : 1) : s.box.max[across] - (k ? 4 : 1);
                }
                return p;
            });
        }
        return out;
    }
    const double rx = size.x / 2, ry = size.y / 2, narrow = std::min(rx, ry), hole = std::clamp(s.middle / 2 / narrow, 0.0, 0.9);
    // Steps reach a little into the pole, so that no gap shows between them.
    const double inner = s.pole ? hole * 0.8 : hole, thick = std::max(s.thickness, size.z / steps + 0.125);
    const auto at = [&](double angle, double far, double z) { return Vec3{eighth(c.x + std::cos(angle) * rx * far), eighth(c.y + std::sin(angle) * ry * far), z}; };
    const double first = std::numbers::pi * (1 + static_cast<int>(s.heading) * 0.5), all = s.degrees * std::numbers::pi / 180 * (s.right ? -1 : 1);
    for (int i = 0; i < steps; ++i) {
        const double a = first + all * i / steps, b = first + all * (i + 1) / steps, top = height(i + 1);
        const double bottom = s.solid && s.degrees <= 360 ? low.z : std::max(low.z, top - thick);
        Piece p;
        for (const double z : {bottom, top}) {
            p.push_back(at(a, 1, z)), p.push_back(at(b, 1, z));
            p.push_back(at(a, inner, z));
            if (inner > 0) p.push_back(at(b, inner, z));
        }
        out.push_back(std::move(p));
    }
    if (s.pole && hole > 0) {
        Piece p;
        for (const double z : {low.z, s.box.max.z}) for (int i = 0; i < 12; ++i) p.push_back(at((i + 0.5) * std::numbers::pi / 6, hole, z));
        out.push_back(std::move(p));
    }
    if (s.railing) {
        add_railing(out, steps, [&](int i) {
            const double angle = first + all * (i + 0.5) / steps, inside = std::cos(all / steps / 2); // the edge of a step is straight
            return std::array<Vec3, 2>{at(angle, inside - 1 / narrow, height(i + 1)), at(angle, inside - 4 / narrow, height(i + 1))};
        });
    }
    return out;
}

Aabb box_of(const Piece& piece) {
    Aabb out;
    for (const Vec3& p : piece) out.add(p);
    return out;
}

std::vector<Brush> brushes_of(const Stairs& s, int steps, ShaderId shader, FaceFormat format) {
    std::vector<Brush> out;
    for (const Piece& p : pieces_of(s, steps)) {
        if (p.size() == 2) {
            const Vec3 size = p[1] - p[0];
            if (size.x > 0 && size.y > 0 && size.z > 0) out.push_back(make_box(p[0], p[1], shader, format));
        } else if (auto brush = make_hull(p, shader, format)) out.push_back(std::move(*brush));
    }
    return out;
}

std::string number(double v) {
    char text[32];
    std::snprintf(text, sizeof text, "%.9g", v);
    return text;
}

std::string write(const Stairs& s) {
    std::string out = std::string(s.spiral ? "spiral" : "straight") + " up " + headings[static_cast<int>(s.heading)] + " step " + number(s.step) + " fit " + (s.fit ? "1" : "0") + (s.railing ? " railing 1" : "");
    const Vec3 size = s.box.size();
    const std::string sizes = " size " + number(size.x) + " " + number(size.y) + " " + number(size.z);
    if (!s.spiral) return s.railing ? out + sizes : out;
    return out + " degrees " + number(s.degrees) + " middle " + number(s.middle) + " thick " + number(s.thickness) + " pole " + (s.pole ? "1" : "0") + " right " + (s.right ? "1" : "0") + " solid " + (s.solid ? "1" : "0") + sizes;
}

// Anything can be written there by hand. What makes no sense gets its usual value.
std::optional<Stairs> read(const std::string& text) {
    std::istringstream in(text);
    std::string word;
    Stairs s;
    in >> word;
    if (word != "straight" && word != "spiral") return std::nullopt;
    s.spiral = word == "spiral";
    Vec3 size{128, 128, 128};
    const auto real = [&](double& v, double low, double high) {
        std::string t;
        in >> t;
        double n = 0;
        if (std::sscanf(t.c_str(), "%lf", &n) == 1 && std::isfinite(n)) v = std::clamp(n, low, high);
    };
    const auto flag = [&](bool& v) {
        double n = v;
        real(n, 0, 1);
        v = n > 0.5;
    };
    while (in >> word) {
        if (word == "up") {
            in >> word;
            for (int i = 0; i < 4; ++i) if (word == headings[i]) s.heading = static_cast<Heading>(i);
        } else if (word == "step") real(s.step, 1, 64);
        else if (word == "fit") flag(s.fit);
        else if (word == "railing") flag(s.railing);
        else if (word == "degrees") real(s.degrees, 1, Stairs::most_degrees);
        else if (word == "middle") real(s.middle, 0, 4096);
        else if (word == "thick") real(s.thickness, 1, 1024);
        else if (word == "pole") flag(s.pole);
        else if (word == "right") flag(s.right);
        else if (word == "solid") flag(s.solid);
        else if (word == "size") for (int i = 0; i < 3; ++i) real(size[i], 1, 65536);
    }
    s.box = {{0, 0, 0}, size};
    return s;
}

struct Match {
    Stairs stairs;
    bool exact = false;
};
// What these brushes are, when they come from this recipe. Any stretching along the axes is allowed.
std::optional<Match> match(const Stairs& recipe, const std::vector<Aabb>& parts) {
    Aabb now;
    for (const Aabb& p : parts) now.add(p.min), now.add(p.max);
    if (now.empty()) return std::nullopt;
    std::optional<Match> best;
    for (int turn = 0; turn < 4; ++turn) {
        for (const bool mirrored : {false, true}) {
            if (mirrored && !recipe.spiral && !recipe.railing) continue;
            Stairs s = recipe;
            s.heading = turned(recipe.heading, turn), s.right = recipe.right != mirrored;
            if (turn % 2 == 1) std::swap(s.box.max.x, s.box.max.y);
            const int steps = steps_in(s, static_cast<int>(parts.size()));
            if (!s.spiral && !s.railing) s.box = now; // with a railing the size in the key counts
            const std::vector<Piece> pieces = pieces_of(s, std::clamp(steps, 1, most_steps));
            Aabb made;
            for (const Piece& p : pieces) for (const Vec3& q : p) made.add(q);
            if (made.empty()) continue;
            Vec3 factor;
            const auto map = [&](Vec3 p) {
                for (int i = 0; i < 3; ++i) p[i] = now.min[i] + (p[i] - made.min[i]) * factor[i];
                return p;
            };
            for (int i = 0; i < 3; ++i) {
                const double was = made.max[i] - made.min[i], is = now.max[i] - now.min[i];
                factor[i] = was <= 0 || std::abs(was - is) < 0.26 ? 1 : is / was;
            }
            bool same = pieces.size() == parts.size();
            for (std::size_t p = 0; same && p < pieces.size(); ++p) {
                const Aabb expected = box_of(pieces[p]);
                const Vec3 a = map(expected.min), b = map(expected.max);
                for (int i = 0; i < 3; ++i) {
                    const double room = 0.3 * std::max(1.0, factor[i]);
                    same &= std::abs(a[i] - parts[p].min[i]) < room && std::abs(b[i] - parts[p].max[i]) < room;
                }
            }
            const Vec3 a = map(s.box.min), b = map(s.box.max);
            for (int i = 0; i < 3; ++i) s.box.min[i] = eighth(a[i]), s.box.max[i] = eighth(b[i]);
            if (same) return Match{s, true};
            if (!best) best = Match{s, false};
        }
    }
    return best;
}

const Entity* entity_at(const MapDocument& document, ObjectId id) {
    const auto at = document.locate(id);
    return at.found() && !at.is_primitive() && at.entity != 0 ? &document.content().entities[at.entity] : nullptr;
}

// The look of an old step for a new one: for each side that of the old side which faces the same way.
void put_on(Brush& fresh, const Brush& old) {
    for (Face& face : fresh.faces) {
        const Vec3 normal = face.plane().normal;
        const Face* best = nullptr;
        double most = -2;
        for (const Face& f : old.faces) {
            if (const double d = dot(f.plane().normal, normal); d > most) most = d, best = &f;
        }
        if (!best) continue;
        const Face made = face;
        face = *best;
        face.points = made.points;
        if (most > 0.7) set_projection(face, fresh.format, texture_projection(*best, fresh.format), best->points[0]);
        else {
            Face plain = make_face(made.points[0], made.points[1], made.points[2], best->shader, fresh.format);
            plain.flags = best->flags;
            face = plain;
        }
    }
    fresh.keys = old.keys;
}

Status rebuild(MapDocument& document, MapEdit& edit, ObjectId entity, const Stairs& stairs, const std::vector<Brush>& look) {
    const Entity* e = entity_at(document, entity);
    if (!e || e->primitives.empty() || look.empty()) return Error{ErrorCode::not_found, "these stairs are gone.", "", ""};
    const std::string* key = e->find(stairs_key);
    const Stairs before = key ? read(*key).value_or(Stairs{}) : Stairs{};
    const bool pole = has_pole(stairs);
    std::vector<Brush> made = make_stairs(stairs, look[0].faces[0].shader, look[0].format);
    if (made.size() < (pole ? 2u : 1u)) return Error{ErrorCode::invalid_argument, "these stairs have no room for a step.", "", "Make them larger."};
    std::vector<std::variant<Brush, Patch, RawBlock>> data;
    // First the steps, then the pole, then the railing. What was not there before looks like a step.
    const auto parts = [](const Stairs& s, std::size_t all) {
        const std::size_t steps = std::clamp<std::size_t>(static_cast<std::size_t>(std::max(steps_in(s, static_cast<int>(all)), 1)), 1, all);
        return std::array<std::size_t, 2>{steps, std::min(steps + (has_pole(s) ? 1 : 0), all)};
    };
    const auto now = parts(stairs, made.size()), was = parts(before, look.size());
    for (std::size_t i = 0; i < made.size(); ++i) {
        std::size_t from = i < now[0] ? (2 * i + 1) * was[0] / (2 * now[0]) : 0;
        if (i >= now[0] && i < now[1] && was[1] > was[0]) from = was[0];
        if (i >= now[1] && look.size() > was[1]) from = was[1];
        put_on(made[i], look[std::min(from, look.size() - 1)]);
        if (i >= now[1]) for (Face& f : made[i].faces) f.flags[0] |= contents_detail;
        else if (from == 0 && i > 0) for (Face& f : made[i].faces) f.flags[0] = look[0].faces[0].flags[0];
        data.push_back(std::move(made[i]));
    }
    std::vector<ObjectId> old;
    for (const PrimitivePtr& p : e->primitives) old.push_back(p->id);
    if (auto fresh = edit.replace(old[0], std::move(data)); !fresh) return fresh.error();
    if (old.size() > 1) if (auto s = edit.remove_primitives(std::span(old).subspan(1)); !s) return s;
    return edit.set_key(entity, stairs_key, write(stairs));
}

std::vector<Brush> brushes_in(const MapDocument& document, ObjectId entity) {
    std::vector<Brush> out;
    if (const Entity* e = entity_at(document, entity)) for (const PrimitivePtr& p : e->primitives) if (const Brush* b = p->brush()) out.push_back(*b);
    return out;
}

} // namespace

int Stairs::steps() const {
    int out = std::clamp(static_cast<int>(std::ceil(box.size().z / std::max(step, 1.0) - 1e-6)), 1, most_steps);
    // Wide steps would no longer look round.
    if (spiral) out = std::clamp(out, std::min(static_cast<int>(std::ceil(degrees / 45)), most_steps), most_steps);
    return out;
}

double Stairs::depth() const {
    const Vec3 size = box.size();
    if (!spiral) return (heading == Heading::north || heading == Heading::south ? size.y : size.x) / steps();
    const double far = (std::min(size.x, size.y) + middle) / 4;
    return 2 * std::numbers::pi * far * degrees / 360 / steps();
}

double Stairs::headroom() const {
    if (!spiral || degrees <= 360) return 0;
    return box.size().z * 360 / degrees - std::max(thickness, rise()) - rise();
}

namespace {

Stairs grown(Stairs s, int count, double height_before) {
    if (!s.spiral || count < 1) return s;
    // Steps are lower than they may be where a turn needs more of them. New ones are as low, unless
    // players could not stand between the turns then: the steps become as high as they may be first.
    const double one = s.degrees / count, height = s.box.size().z;
    const bool low = height_before > 0 && static_cast<int>(std::ceil(height_before / std::max(s.step, 1.0) - 1e-6)) < count;
    const double rise = low ? height_before / count : std::max(s.step, 1.0);
    int steps = std::clamp(static_cast<int>(std::ceil(height / rise - 1e-6)), 1, most_steps);
    if (low && rise * 360 / one - std::max(s.thickness, rise) - rise < player_headroom) steps = std::max(count, std::min(static_cast<int>(std::ceil(height / std::max(s.step, 1.0) - 1e-6)), most_steps));
    s.degrees = std::min(one * steps, Stairs::most_degrees);
    return s;
}

} // namespace

Stairs fitted(const FoundStairs& found) {
    Stairs s = found.stairs;
    s.fit = true;
    return found.as_made && found.count != s.steps() ? grown(s, found.count, 0) : s;
}

std::vector<Brush> make_stairs(const Stairs& stairs, ShaderId shader, FaceFormat format) { return brushes_of(stairs, stairs.steps(), shader, format); }

Result<ObjectId> add_stairs(MapDocument& document, MapEdit& edit, const Stairs& stairs, const std::string& surface) {
    std::vector<std::variant<Brush, Patch, RawBlock>> data;
    for (Brush& b : make_stairs(stairs, edit.shader(surface.empty() ? "common/caulk" : surface), document.content().brush_format)) data.push_back(std::move(b));
    if (data.empty()) return Error{ErrorCode::invalid_argument, "these stairs have no volume.", "", "Make them larger in every direction."};
    const auto entity = edit.add_entity("func_group");
    if (!entity) return entity;
    if (auto made = edit.add_primitives(*entity, std::move(data)); !made) return made.error();
    if (auto s = edit.set_key(*entity, stairs_key, write(stairs)); !s) return s.error();
    return entity;
}

void wear_look(Brush& fresh, const Brush& old) { put_on(fresh, old); }

std::vector<FoundStairs> find_stairs(const MapDocument& document, std::span<const ObjectId> ids) {
    std::vector<FoundStairs> out;
    for (const ObjectId id : ids) {
        const Entity* e = entity_at(document, id);
        if (!e || e->primitives.empty() || e->primitives.size() > most_steps * 5) continue;
        const std::string* key = e->find(stairs_key);
        if (!key && (!iequals(e->classname(), "func_group") || e->primitives.size() < 2)) continue;
        std::vector<Aabb> parts;
        for (const PrimitivePtr& p : e->primitives) {
            const Brush* b = p->brush();
            if (!b || (!key && b->faces.size() != 6)) break;
            const BrushShape shape = build_shape(*b);
            if (!shape.usable()) break;
            parts.push_back(shape.bounds);
        }
        if (parts.size() != e->primitives.size()) continue;
        std::optional<Stairs> recipe = key ? read(*key) : Stairs{};
        if (!recipe) continue;
        const auto found = match(*recipe, parts);
        if (!found || (!key && !found->exact)) continue;
        FoundStairs f{id, found->stairs, steps_in(*recipe, static_cast<int>(parts.size())), found->exact, key != nullptr};
        if (!key) f.stairs.fit = false, f.stairs.step = std::clamp(std::ceil(f.stairs.box.size().z / static_cast<double>(parts.size()) * 8 - 1e-6) / 8, 1.0, 64.0);
        out.push_back(std::move(f));
    }
    return out;
}

Status change_stairs(MapDocument& document, MapEdit& edit, ObjectId entity, const Stairs& stairs, bool make_new) {
    if (!make_new) return edit.set_key(entity, stairs_key, write(stairs));
    return rebuild(document, edit, entity, stairs, brushes_in(document, entity));
}

Status scale(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Transform& change, bool lock) {
    struct Before {
        FoundStairs found;
        std::vector<Brush> look;
    };
    std::vector<Before> all;
    for (FoundStairs& f : find_stairs(document, ids)) {
        if (f.marked && f.as_made && f.stairs.fit) all.push_back({f, brushes_in(document, f.entity)});
    }
    std::vector<FoundFence> fences = find_fences(document, ids);
    std::erase_if(fences, [](const FoundFence& f) { return !f.as_made || !f.fence.fit; });
    if (auto s = edit.transform(ids, change, lock); !s) return s;
    for (FoundFence& f : fences) {
        for (Vec3& c : f.fence.corners) c = change.apply(c);
        f.fence.height = std::clamp(f.fence.height * std::abs(change.apply({0, 0, 1}).z - change.apply({0, 0, 0}).z), 8.0, 1024.0);
        if (auto s = change_fence(document, edit, f.entity, f.fence); !s) return s;
    }
    for (Before& b : all) {
        Stairs s = b.found.stairs;
        Aabb box;
        box.add(change.apply(s.box.min)), box.add(change.apply(s.box.max));
        for (int i = 0; i < 3; ++i) {
            // The circle of a spiral is only known from its steps. Whole numbers keep it from creeping.
            if (s.spiral && i < 2) {
                const double middle = (box.min[i] + box.max[i]) / 2, half = std::max(std::round(box.max[i] - box.min[i]), 1.0) / 2;
                box.min[i] = eighth(middle - half), box.max[i] = box.min[i] + half * 2;
            } else box.min[i] = eighth(box.min[i]), box.max[i] = eighth(box.max[i]);
        }
        const double before = s.box.size().z;
        s.box = box;
        if (std::abs(box.size().z - before) > 0.01) s = grown(s, b.found.count, before);
        if (auto made = rebuild(document, edit, b.found.entity, s, b.look); !made) return made;
    }
    return {};
}

} // namespace spline
