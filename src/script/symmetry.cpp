#include "script/symmetry.h"

#include "core/platform.h"
#include "core/profile.h"
#include "map/group.h"
#include "map/mesh.h"
#include "map/scene.h"
#include "map/terrain.h"
#include "script/post.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace spline {
std::optional<std::string> moved_prefab_place(const std::string& old, const Transform& change); // prefab.cpp
namespace {

using Data = std::variant<Brush, Patch, RawBlock>;
constexpr double near = 0.1; // closer to the middle counts as on it

void set_value(Entity& e, std::string_view key, std::string value) {
    for (auto it = e.keys.rbegin(); it != e.keys.rend(); ++it) {
        if (it->key != key) continue;
        it->value = std::move(value), it->raw = {};
        return;
    }
    KeyValue k;
    k.key = key, k.value = std::move(value);
    e.keys.push_back(std::move(k));
}
std::string value_of(const Entity& e, std::string_view key) { const std::string* v = e.find(key); return v ? *v : std::string(); }

// "Axis Base" becomes "Allied Base", and the other way round.
std::string other_words(const std::string& text) {
    std::string out;
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    for (std::size_t i = 0; i < text.size();) {
        if (!letter(text[i])) {
            out += text[i++];
            continue;
        }
        std::size_t end = i;
        while (end < text.size() && letter(text[end])) ++end;
        const std::string word = text.substr(i, end - i);
        const bool small = word[0] >= 'a';
        if (iequals(word, "axis")) out += small ? "allied" : "Allied";
        else if (iequals(word, "allied") || iequals(word, "allies")) out += small ? "axis" : "Axis";
        else out += word;
        i = end;
    }
    return out;
}

std::string replaced(std::string name, std::string_view from, std::string_view to) {
    if (const auto at = name.find(from); at != std::string::npos) name.replace(at, from.size(), to);
    return name;
}

// The game takes only one of these, or they belong to a place of the whole match.
bool stays_alone(std::string_view classname) {
    for (const char* name : {"script_multiplayer", "info_player_intermission", "info_player_start", "info_limbo_camera", "misc_skyportal", "_skybox"}) if (iequals(classname, name)) return true;
    return false;
}
// The way of a vehicle and what belongs to it cannot work twice without a script of its own.
bool of_vehicle(const Entity& e) {
    if (std::any_of(e.keys.begin(), e.keys.end(), [](const KeyValue& k) { return k.key.starts_with("_vehicle"); })) return true;
    for (const char* name : {"script_mover", "func_tramcar", "path_corner_2", "info_train_spline_main", "info_train_spline_control"}) if (iequals(e.classname(), name)) return true;
    return false;
}

// Whether the two sides of the model are in front and behind instead of left
// and right, as with command posts, which look to their right.
bool sideways(const Model& model) {
    std::set<std::array<long, 3>> places;
    const auto key = [](double x, double y, double z) { return std::array<long, 3>{std::lround(x / 2), std::lround(y / 2), std::lround(z / 2)}; };
    std::size_t count = 0;
    for (const auto& s : model.surfaces) count += s.vertices.size();
    const std::size_t step = count / 3000 + 1;
    for (const auto& s : model.surfaces) for (const auto& v : s.vertices) places.insert(key(v.position[0], v.position[1], v.position[2]));
    std::size_t across_x = 0, across_y = 0, n = 0;
    const auto there = [&](double x, double y, double z) {
        for (const double a : {0.0, -1.0, 1.0}) for (const double b : {0.0, -1.0, 1.0}) if (places.contains(key(x + a, y + b, z))) return true;
        return false;
    };
    for (const auto& s : model.surfaces) {
        for (const auto& v : s.vertices) {
            if (n++ % step != 0) continue;
            across_x += there(-v.position[0], v.position[1], v.position[2]);
            across_y += there(v.position[0], -v.position[1], v.position[2]);
        }
    }
    return static_cast<double>(across_x) > static_cast<double>(across_y) * 1.1;
}

void turn_entity(Entity& e, const SymmetrySpec& spec, const Transform& change, bool side_model) {
    const bool point = e.primitives.empty();
    if (const std::string* text = e.find("origin")) {
        Vec3 origin;
        if (parse_vector(*text, origin)) {
            origin = change.apply(origin);
            for (int i = 0; i < 3; ++i) origin[i] = std::round(origin[i] * 1000) / 1000 + 0.0;
            set_value(e, "origin", format_vector(origin));
        }
    }
    if (const std::string* place = e.find("_prefab_at")) if (const auto now = moved_prefab_place(*place, change)) set_value(e, "_prefab_at", *now);
    const std::string kind = ascii_lower(e.classname());
    const int flags = std::atoi(value_of(e, "spawnflags").c_str());
    if (kind == "func_door_rotating") {
        // "angle" is how far it opens there. REVERSE 16, X_AXIS 4, Y_AXIS 8, see SP_func_door_rotating in g_mover.c.
        const int hinge = flags & 4 ? 0 : flags & 8 ? 1 : 2;
        const bool reversed = spec.turned ? hinge != 2 : hinge != spec.axis;
        if (reversed) set_value(e, "spawnflags", std::to_string(flags ^ 16));
        return;
    }
    const bool has_angles = e.find("angles") != nullptr;
    const std::string angle = value_of(e, "angle");
    // Up and down, see G_SetMovedir in g_utils.c.
    if (!has_angles && (angle == "-1" || angle == "-2")) return;
    const bool moves = kind == "func_door" || kind == "func_button" || kind == "func_secret" || kind == "trigger_push";
    const bool plain = kind.starts_with("light") || kind.starts_with("target_") || kind.starts_with("path_") || kind == "info_null" || kind == "info_notnull";
    if (!has_angles && angle.empty() && (plain || !(point || moves))) return;
    const Transform old = entity_transform(e);
    Transform plane = change;
    plane.origin = {};
    Vec3 ahead = plane.direction(normalized(old.column(0))), left = plane.direction(normalized(old.column(1)));
    const Vec3 up = plane.direction(normalized(old.column(2)));
    if (!spec.turned) {
        // Nothing can be a mirror image in the game. So the symmetrical side of it is exchanged.
        if (side_model) ahead = ahead * -1.0;
        else left = left * -1.0;
    }
    Transform now;
    for (int r = 0; r < 3; ++r) now.rows[static_cast<std::size_t>(r)] = {ahead[r], left[r], up[r]};
    const Vec3 angles = angles_of(now);
    if (has_angles || angles.x != 0 || angles.z != 0) set_value(e, "angles", format_vector(angles));
    else if (!angle.empty() || angles.y != 0) {
        const std::string all = format_vector({angles.y, 0, 0});
        set_value(e, "angle", all.substr(0, all.find(' ')));
    }
}

bool is_same(const Brush& brush, const Transform& change) {
    Brush other = brush;
    transform(other, change, false);
    for (const Face& f : other.faces) {
        const Plane p = f.plane();
        if (std::none_of(brush.faces.begin(), brush.faces.end(), [&](const Face& g) {
                const Plane q = g.plane();
                return g.shader == f.shader && dot(p.normal, q.normal) > 1 - 1e-6 && std::abs(p.dist - q.dist) < near;
            })) return false;
    }
    return true;
}
bool is_same(const Patch& patch, const Transform& change) {
    const auto has = [&](Vec3 p) { return std::any_of(patch.points.begin(), patch.points.end(), [&](const PatchPoint& q) { return length(q.position - p) < near; }); };
    return std::all_of(patch.points.begin(), patch.points.end(), [&](const PatchPoint& p) { return has(change.apply(p.position)); });
}

// Whether there are blocks on all sides. A thing outside is a hole for the compiler.
bool enclosed(const MapContent& map, Vec3 p) {
    bool hit[6] = {};
    for (const Entity& e : map.entities) {
        if (&e != &map.entities[0] && !iequals(e.classname(), "func_group")) continue;
        for (const PrimitivePtr& part : e.primitives) {
            const Brush* brush = part->brush();
            if (!brush) continue;
            for (int way = 0; way < 6; ++way) {
                if (hit[way]) continue;
                Vec3 along;
                along[way / 2] = way % 2 ? 1 : -1;
                double in = 0, out = 1e30;
                for (const Face& f : brush->faces) {
                    const Plane plane = f.plane();
                    const double away = plane.distance_to(p), speed = dot(plane.normal, along);
                    if (std::abs(speed) < 1e-9) {
                        if (away > 0) in = 1, out = 0;
                    } else if (speed < 0) in = std::max(in, -away / speed);
                    else out = std::min(out, -away / speed);
                }
                if (in >= out) continue;
                if (in <= 0) return false; // in the middle of a block
                hit[way] = true;
            }
        }
    }
    return std::all_of(std::begin(hit), std::end(hit), [](bool h) { return h; });
}

// For the side where a block was cut. Water and areas need their own there,
// because the compiler does not like mixed blocks.
ShaderId inner_shader(const Brush& brush, const MapContent& map, MapEdit& edit) {
    const ShaderId first = brush.faces.front().shader;
    if (std::all_of(brush.faces.begin(), brush.faces.end(), [&](const Face& f) { return f.shader == first; })) {
        const std::string name = ascii_lower(map.shaders.name(first));
        if (name.starts_with("common/") || name.find("water") != std::string::npos || name.find("liquid") != std::string::npos) return first;
    }
    for (const Face& f : brush.faces) {
        const std::string name = ascii_lower(map.shaders.name(f.shader));
        if (name.starts_with("common/") && !is_hidden_surface(name)) return f.shader;
    }
    return edit.shader(hidden_surface);
}

} // namespace

Transform SymmetrySpec::change() const {
    Vec3 factor{1, 1, 1};
    if (turned) factor.x = factor.y = -1;
    else factor[axis] = -1;
    return Transform::scale(factor, {middle.x, middle.y, 0});
}

bool swap_team(Entity& e, const Catalogue& catalogue) {
    const std::string kind(e.classname());
    bool changed = false;
    const auto set = [&](std::string_view key, const std::string& value) {
        if (value_of(e, key) == value) return;
        set_value(e, key, value);
        changed = true;
    };
    for (const auto& [a, b] : {std::pair("team_CTF_redspawn", "team_CTF_bluespawn"), std::pair("team_CTF_redplayer", "team_CTF_blueplayer"), std::pair("team_CTF_redflag", "team_CTF_blueflag")}) {
        if (iequals(kind, a)) set("classname", b);
        else if (iequals(kind, b)) set("classname", a);
    }
    if (const EntityClass* known = catalogue.find(kind)) {
        // Such as AXIS_ONLY and ALLIED_ONLY. X_AXIS has no partner.
        const int flags = std::atoi(value_of(e, "spawnflags").c_str());
        int now = flags;
        for (std::size_t i = 0; i < known->flags.size() && i < 31; ++i) {
            if (known->flags[i].find("AXIS") == std::string::npos) continue;
            const auto other = std::find_if(known->flags.begin(), known->flags.end(), [&](const std::string& f) { return f == replaced(known->flags[i], "AXIS", "ALLIED") || f == replaced(known->flags[i], "AXIS", "ALLIES"); });
            if (other == known->flags.end() || other - known->flags.begin() >= 31) continue;
            const int a = 1 << i, b = 1 << (other - known->flags.begin());
            now = (now & ~(a | b)) | (flags & a ? b : 0) | (flags & b ? a : 0);
        }
        if (now != flags) set("spawnflags", std::to_string(now));
    }
    // "axis" and "allies" with commas between them, see G_CallSpawn in g_spawn.c.
    if (const std::string* teams = e.find("allowteams")) {
        const std::string low = ascii_lower(*teams);
        const bool axis = low.find("axis") != std::string::npos, allies = low.find("allies") != std::string::npos;
        if (axis != allies) set("allowteams", axis ? replaced(low, "axis", "allies") : replaced(low, "allies", "axis"));
    }
    for (const char* key : {"description", "track", "shortname", "_group", "_base"}) if (const std::string* text = e.find(key)) set(key, other_words(*text));
    return changed;
}

std::optional<Patch> cut_patch(const Patch& patch, const Plane& plane) {
    const int sizes[2] = {patch.width, patch.height};
    if (patch.width < 3 || patch.height < 3 || patch.points.size() != static_cast<std::size_t>(patch.width) * static_cast<std::size_t>(patch.height)) return std::nullopt;
    const auto blend = blend_of(patch);
    for (const int along : {0, 1}) {
        const int count = sizes[along], lines = sizes[1 - along];
        const auto index = [&](int i, int line) { return along == 0 ? static_cast<std::size_t>(i) * static_cast<std::size_t>(patch.height) + static_cast<std::size_t>(line) : static_cast<std::size_t>(line) * static_cast<std::size_t>(patch.height) + static_cast<std::size_t>(i); };
        const auto far = [&](int i, int line) { return plane.distance_to(patch.points[index(i, line)].position); };
        // Each three points are one curve, whose ends lie on it.
        const bool from_start = far(0, 0) > far(count - 1, 0);
        int piece = -1;
        for (int i = 0; i + 2 < count; i += 2) if ((far(i, 0) > 0) != (far(i + 2, 0) > 0)) piece = piece < 0 ? i : count;
        if (piece < 0 || piece >= count) continue;
        const auto at = [&](double t) { return (1 - t) * (1 - t) * far(piece, 0) + 2 * t * (1 - t) * far(piece + 1, 0) + t * t * far(piece + 2, 0); };
        double low = 0, high = 1;
        for (int n = 0; n < 60; ++n) ((at((low + high) / 2) > 0) == (far(piece, 0) > 0) ? low : high) = (low + high) / 2;
        double t = (low + high) / 2;
        const double long_ = std::abs(far(piece, 0) - far(piece + 2, 0));
        if (t * long_ < near * 2) t = 0;
        if ((1 - t) * long_ < near * 2) t = 1;
        // The lines that stay, as places between two points: index, next one, share of the next.
        struct Column { int i; int kind; }; // 0 as it is, 1 the handle of the new curve, 2 the new end
        std::vector<Column> columns;
        if (from_start) {
            for (int i = 0; i <= piece; ++i) columns.push_back({i, 0});
            if (t == 1) columns.push_back({piece + 1, 0}), columns.push_back({piece + 2, 0});
            else if (t > 0) columns.push_back({piece, 1}), columns.push_back({piece, 2});
        } else {
            if (t == 0) columns.push_back({piece, 0}), columns.push_back({piece + 1, 0});
            else if (t < 1) columns.push_back({piece, 2}), columns.push_back({piece + 1, 1});
            for (int i = piece + 2; i < count; ++i) columns.push_back({i, 0});
        }
        if (columns.size() < 3) return std::nullopt;
        Patch out = patch;
        (along == 0 ? out.width : out.height) = static_cast<int>(columns.size());
        out.points.assign(columns.size() * static_cast<std::size_t>(lines), {});
        std::vector<std::uint8_t> on(out.points.size());
        const std::size_t edge = from_start ? columns.size() - 1 : 0;
        bool fits = true;
        for (std::size_t c = 0; c < columns.size() && fits; ++c) {
            for (int line = 0; line < lines; ++line) {
                const auto mix = [&](const PatchPoint& a, const PatchPoint& b) {
                    PatchPoint p;
                    p.position = a.position * (1 - t) + b.position * t, p.s = a.s * (1 - t) + b.s * t, p.t = a.t * (1 - t) + b.t * t;
                    return p;
                };
                const auto point = [&](int i) -> const PatchPoint& { return patch.points[index(i, line)]; };
                const Column& column = columns[c];
                PatchPoint p = column.kind == 0 ? point(column.i) : column.kind == 1 ? mix(point(column.i), point(column.i + 1)) : mix(mix(point(piece), point(piece + 1)), mix(point(piece + 1), point(piece + 2)));
                const double away = plane.distance_to(p.position);
                if (c == edge) {
                    fits &= std::abs(away) < 0.5;
                    p.position = p.position - plane.normal * away;
                } else fits &= away > -0.5;
                if (!fits) break;
                const std::size_t to = along == 0 ? c * static_cast<std::size_t>(out.height) + static_cast<std::size_t>(line) : static_cast<std::size_t>(line) * static_cast<std::size_t>(out.height) + c;
                out.points[to] = p;
                if (blend) on[to] = blend->on[index(column.kind == 0 ? column.i : column.kind == 1 ? column.i + (t > 0.5 ? 1 : 0) : piece + static_cast<int>(std::lround(t * 2)), line)];
            }
        }
        if (!fits) continue;
        if (blend) set_blend(out, PatchBlend{blend->textures, std::move(on)});
        return out;
    }
    return std::nullopt;
}

SymmetrySpec guess_symmetry(const MapContent& map) {
    SymmetrySpec out;
    Aabb all;
    std::vector<Aabb> boxes;
    for (const Entity& e : map.entities) {
        for (const PrimitivePtr& p : e.primitives) if (const Aabb b = bounds_of(*p); !b.empty()) boxes.push_back(b), all.add(b);
        Vec3 origin;
        if (const std::string* text = e.find("origin"); text && e.primitives.empty() && parse_vector(*text, origin)) boxes.push_back({origin, origin});
    }
    if (all.empty()) return out;
    double best = -1;
    for (const int axis : {0, 1}) {
        // The zero line, or the edge when everything is on one side of it.
        const double middle = all.min[axis] > 0 ? all.min[axis] : all.max[axis] < 0 ? all.max[axis] : 0;
        double low = 0, high = 0;
        for (const Aabb& b : boxes) (b.center()[axis] < middle ? low : high) += 1;
        out.middle[axis] = middle;
        if (const double uneven = std::abs(low - high); uneven > best + 0.5) best = uneven, out.axis = axis, out.keep_high = high > low;
    }
    return out;
}

Result<SymmetryResult> make_symmetrical(const SymmetrySpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph, const ModelOf& model_of) {
    SPLINE_ZONE("make_symmetrical");
    if (!is_finite(spec.middle) || spec.axis < 0 || spec.axis > 1) return Error{ErrorCode::invalid_argument, "the middle line is not a place in the map.", "", ""};
    const MapContent& map = document.content();
    const Transform change = spec.change();
    Vec3 normal;
    normal[spec.axis] = spec.keep_high ? 1 : -1;
    const Plane ahead{normal, spec.middle[spec.axis] * normal[spec.axis]}, behind{normal * -1.0, -ahead.dist}; // ahead points into the finished half
    enum class Where { kept, gone, both };
    const auto where = [&](const Aabb& b) {
        const double low = spec.keep_high ? b.min[spec.axis] - spec.middle[spec.axis] : spec.middle[spec.axis] - b.max[spec.axis];
        const double high = spec.keep_high ? b.max[spec.axis] - spec.middle[spec.axis] : spec.middle[spec.axis] - b.min[spec.axis];
        return low >= -near ? Where::kept : high <= near ? Where::gone : Where::both;
    };
    SymmetryResult out;
    std::vector<Vec3> seam; // of turned ground at the middle
    const auto mirrored = [&](Data data) {
        if (auto* brush = std::get_if<Brush>(&data)) transform(*brush, change, true);
        else if (auto* patch = std::get_if<Patch>(&data)) transform(*patch, change);
        return data;
    };

    // ---- What happens to each thing. Only looking, the map changes afterwards.
    struct Cut { ObjectId id; std::vector<Data> data; };
    struct Fresh { ObjectId entity; int layer; std::vector<Data> data; };
    std::vector<Cut> cuts;
    std::vector<Fresh> fresh;
    std::vector<ObjectId> gone, whole;
    // Of an entity that reaches over the middle, and of the world.
    const auto both_halves = [&](const Entity& e) {
        std::map<int, std::vector<Data>> made;
        for (const PrimitivePtr& p : e.primitives) {
            if (std::holds_alternative<RawBlock>(p->data)) {
                out.left.push_back(p->id);
                continue;
            }
            const Aabb box = bounds_of(*p);
            if (box.empty()) { // a block without volume
                continue;
            }
            const Where at = where(box);
            if (at == Where::gone) gone.push_back(p->id);
            else if (at == Where::kept) made[p->layer].push_back(mirrored(p->data));
            else if (const Brush* brush = p->brush()) {
                if (is_same(*brush, change)) continue;
                auto half = cut(*brush, behind, inner_shader(*brush, map, edit));
                if (!half) { // hardly anything of it is in the finished half
                    gone.push_back(p->id);
                    continue;
                }
                Data other = mirrored(*half);
                cuts.push_back({p->id, {std::move(*half), std::move(other)}});
            } else if (const Patch* patch = p->patch()) {
                if (is_same(*patch, change)) continue;
                auto half = cut_patch(*patch, ahead);
                if (!half) {
                    out.left.push_back(p->id);
                    continue;
                }
                if (spec.turned) for (const PatchPoint& q : half->points) if (std::abs(ahead.distance_to(q.position)) < near) seam.push_back(q.position);
                Data other = mirrored(*half);
                cuts.push_back({p->id, {std::move(*half), std::move(other)}});
            }
        }
        for (auto& [layer, data] : made) fresh.push_back({e.id, layer, std::move(data)});
    };
    // Parts that only work together go together.
    std::map<std::string, Aabb> posts;
    std::set<std::string> vehicles;
    const auto box_of = [&](const Entity& e) {
        Aabb box;
        for (const PrimitivePtr& p : e.primitives) if (const Aabb b = bounds_of(*p); !b.empty()) box.add(b);
        Vec3 origin;
        if (const std::string* text = e.find("origin"); text && box.empty() && parse_vector(*text, origin)) box.add(origin);
        return box;
    };
    for (const Entity& e : map.entities) {
        const std::string group = value_of(e, "_group");
        if (group.empty()) continue;
        if (of_vehicle(e)) vehicles.insert(group);
        if (e.find("_post")) if (const Aabb b = box_of(e); !b.empty()) posts[group].add(b);
    }
    std::set<std::string> moving;
    std::vector<ObjectId> alone; // in the other half, whose walls go
    for (std::size_t i = 0; i < map.entities.size(); ++i) {
        const Entity& e = map.entities[i];
        if (i == 0) {
            both_halves(e);
            continue;
        }
        const std::string group = value_of(e, "_group");
        if (of_vehicle(e) || vehicles.contains(group)) {
            if (iequals(e.classname(), "script_mover") || e.find("_vehicle")) moving.insert(group.empty() ? std::to_string(e.id) : group);
            continue;
        }
        if (stays_alone(e.classname())) {
            if (Vec3 at; where(box_of(e)) == Where::gone && parse_vector(value_of(e, "origin"), at) && enclosed(map, at)) alone.push_back(e.id);
            continue;
        }
        const bool post = e.find("_post") && posts.contains(group);
        const Aabb box = post ? posts[group] : box_of(e);
        if (box.empty()) continue;
        Where at = where(box);
        if (e.primitives.empty() && !post && std::abs(spec.side(box.min)) < 0.5) at = Where::both; // exactly in the middle
        if (at == Where::gone) gone.push_back(e.id);
        else if (at == Where::kept) whole.push_back(e.id);
        else if (const std::string kind = ascii_lower(e.classname()); kind == "func_group" && !post) both_halves(e);
        else if (kind.starts_with("trigger_") && !post) both_halves(e);
        else if (Aabb turned; !e.primitives.empty() && !post) {
            for (const Vec3 corner : {box.min, box.max}) turned.add(change.apply(corner));
            if (length(turned.min - box.min) > 1 || length(turned.max - box.max) > 1) out.left.push_back(e.id);
        }
    }
    out.vehicles = moving.size();
    if (whole.empty() && fresh.empty() && cuts.empty()) return Error{ErrorCode::invalid_argument, "there is nothing in the finished half that could be mirrored.", "", "Choose the other half, or move the middle line."};

    // ---- The copies, before anything goes
    MapContent copy = copy_objects(map, whole);
    std::vector<int> layers;
    std::vector<std::pair<std::string, PostSpec>> wanted; // by the group of the original
    for (const Entity& e : map.entities) {
        if (!e.find("_post") || std::find(whole.begin(), whole.end(), e.id) == whole.end()) continue;
        const std::string group = value_of(e, "_group");
        if (std::any_of(wanted.begin(), wanted.end(), [&](const auto& w) { return w.first == group; })) continue;
        if (const auto post = find_post(document, graph, e.id)) wanted.emplace_back(group, post->spec);
    }
    std::vector<std::string> first_group; // of each copied entity
    std::set<std::string> blocks;
    for (const Graph::NodePtr& n : graph.nodes) if (n->kind == NodeKind::event) blocks.insert(ascii_lower(n->block));
    for (std::size_t i = 1; i < copy.entities.size(); ++i) {
        Entity& e = copy.entities[i];
        const auto at = document.locate(e.id);
        const Entity& original = map.entities[at.entity];
        layers.push_back(original.layer > 0 ? original.layer : original.primitives.empty() ? 0 : original.primitives[0]->layer);
        first_group.push_back(e.find("_post") ? value_of(e, "_group") : std::string());
        if (first_group.back().empty() && blocks.contains(ascii_lower(value_of(e, "scriptname")))) ++out.scripted;
        for (PrimitivePtr& p : e.primitives) {
            auto now = std::make_shared<Primitive>(*p);
            now->data = mirrored(std::move(now->data)), now->raw = {};
            p = std::move(now);
        }
        const Model* model = e.primitives.empty() && model_of && !spec.turned ? model_of(e.id) : nullptr;
        turn_entity(e, spec, change, model && sideways(*model));
        if (spec.swap_teams) swap_team(e, catalogue);
    }

    // ---- Now the map
    std::vector<FoundPost> old_posts;
    std::set<std::string> seen;
    for (const ObjectId id : gone) {
        const auto at = document.locate(id);
        if (at.is_primitive() || !map.entities[at.entity].find("_post") || !seen.insert(value_of(map.entities[at.entity], "_group")).second) continue;
        if (auto post = find_post(document, graph, id)) old_posts.push_back(std::move(*post));
    }
    for (Cut& c : cuts) {
        if (const auto made = edit.replace(c.id, std::move(c.data)); !made) return made.error();
        else if (document.locate(c.id).entity == 0) out.objects.insert(out.objects.end(), made->begin() + 1, made->end());
    }
    out.cut = cuts.size();
    for (Fresh& f : fresh) {
        const auto made = edit.add_primitives(f.entity, std::move(f.data), f.layer);
        if (!made) return made.error();
        if (f.entity == map.entities[0].id) out.objects.insert(out.objects.end(), made->begin(), made->end());
        else if (std::find(out.objects.begin(), out.objects.end(), f.entity) == out.objects.end()) out.objects.push_back(f.entity);
    }
    out.removed = gone.size();
    if (!gone.empty()) if (auto s = edit.remove(gone); !s) return s.error();
    for (const FoundPost& p : old_posts) out.script_changed |= remove_post_script(p, document, graph);
    const auto made = edit.insert(copy, {});
    if (!made) return made.error();
    // Nothing of the world is in the copy, so these are its entities in their order.
    std::unordered_map<std::string, ObjectId> new_post; // by the group of the original
    std::map<int, std::vector<ObjectId>> by_layer;
    for (std::size_t i = 0; i < made->size() && i < layers.size(); ++i) {
        if (layers[i] > 0) by_layer[layers[i]].push_back((*made)[i]);
        if (!first_group[i].empty()) new_post.try_emplace(first_group[i], (*made)[i]);
    }
    for (const auto& [layer, ids] : by_layer) if (auto s = edit.set_layer(ids, layer); !s) return s.error();
    out.objects.insert(out.objects.end(), made->begin(), made->end());

    for (const ObjectId id : alone) {
        Vec3 at;
        if (parse_vector(value_of(map.entities[document.locate(id).entity], "origin"), at) && enclosed(map, at)) continue;
        // To something that is certainly inside.
        for (const ObjectId other : whole) {
            const Entity& e = map.entities[document.locate(other).entity];
            if (!e.primitives.empty() || !parse_vector(value_of(e, "origin"), at) || !enclosed(map, at)) continue;
            if (auto s = edit.set_key(id, "origin", format_vector(at)); !s) return s.error();
            out.moved.push_back(id);
            break;
        }
    }

    // The names of spawn areas are in a list for the players, so each one is another.
    std::set<std::string> names;
    for (const Entity& e : map.entities) if (iequals(e.classname(), "team_WOLF_objective") && std::find(made->begin(), made->end(), e.id) == made->end()) names.insert(value_of(e, "description"));
    for (const ObjectId id : *made) {
        const Entity& e = map.entities[document.locate(id).entity];
        if (!iequals(e.classname(), "team_WOLF_objective") || !e.find("description")) continue;
        const std::string wish = value_of(e, "description");
        std::string name = wish;
        for (int n = 2; names.contains(name); ++n) name = wish + " " + std::to_string(n);
        names.insert(name);
        if (name != wish) if (auto s = edit.set_key(id, "description", name); !s) return s.error();
    }

    // Command posts and nests get a script of their own for the other team.
    for (const auto& [group, was] : wanted) {
        const auto at = new_post.find(group);
        auto post = at == new_post.end() ? std::nullopt : find_post(document, graph, at->second);
        if (!post) continue;
        PostSpec now = was;
        if (spec.swap_teams) {
            if (was.who != Builders::both) now.who = was.who == Builders::axis ? Builders::allies : Builders::axis;
            now.name = other_words(was.name);
        }
        post->spec.yaw = spec.turned ? was.yaw + 180 : spec.axis == 0 ? 180 - was.yaw : -was.yaw;
        post->spec.place = change.apply(was.place);
        post->base.clear(); // names of its own
        const auto fixed = change_post(*post, now, document, edit, catalogue, graph);
        if (!fixed) return fixed.error();
        ++out.posts;
        out.script_changed |= !fixed->events.empty();
        out.objects.insert(out.objects.end(), fixed->objects.begin(), fixed->objects.end());
    }
    std::unordered_set<ObjectId> once;
    std::erase_if(out.objects, [&](ObjectId id) { return !document.locate(id).found() || !once.insert(id).second; });

    // Turned ground only meets when its edge is the same from both ends.
    const int across = 1 - spec.axis;
    std::sort(seam.begin(), seam.end(), [&](const auto& a, const auto& b) { return a[across] < b[across]; });
    for (const Vec3& p : seam) {
        const double there = 2 * spec.middle[across] - p[across];
        const auto next = std::lower_bound(seam.begin(), seam.end(), there, [&](const auto& a, double v) { return a[across] < v; });
        if (next == seam.end()) continue;
        const Vec3 b = *next, a = next == seam.begin() ? b : *(next - 1);
        const double wide = b[across] - a[across], share = wide > near ? (there - a[across]) / wide : 1;
        out.step = std::max(out.step, std::abs(a.z + (b.z - a.z) * share - p.z));
    }
    return out;
}

} // namespace spline
