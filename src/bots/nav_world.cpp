#include "bots/nav_world.h"

#include "map/brush_geometry.h"
#include "map/mesh.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace spline {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

constexpr double touch = 0.05; // things that only touch do not collide

} // namespace

SurfaceKind surface_by_name(std::string_view shader) {
    const std::string name = lower(shader);
    const auto has = [&](std::string_view part) { return name.find(part) != std::string::npos; };
    SurfaceKind out;
    if (has("ladder")) out.ladder = true;
    if (name.find("common/") == std::string::npos) {
        if (has("water") || has("liquid")) out = {false, true, false};
        else if (has("fog")) out.solid = false;
        return out;
    }
    for (const char* part : {"trigger", "hint", "skip", "areaportal", "clusterportal", "origin", "lightgrid", "donotenter", "clipshot", "clipmonster", "nonsolid", "fog", "watercaulk"}) {
        if (has(part)) out.solid = false;
    }
    if (has("water")) out = {false, true, false};
    return out;
}

SurfaceLookup surfaces_of(std::shared_ptr<const ShaderIndex> shaders) {
    if (!shaders) return surface_by_name;
    return [shaders](std::string_view shader) {
        const ShaderIndex::Entry* e = shaders->find(shader);
        if (!e) return surface_by_name(shader);
        // surfaceParms in q3map2's shaders.c and game_et.h
        const std::string text = lower(e->def.text);
        SurfaceKind out;
        bool clip = false, other_clip = false;
        for (std::size_t at = text.find("surfaceparm"); at != std::string::npos; at = text.find("surfaceparm", at)) {
            const std::size_t line = text.rfind('\n', at);
            const bool comment = text.substr(line == std::string::npos ? 0 : line, at - (line == std::string::npos ? 0 : line)).find("//") != std::string::npos;
            at += 11;
            const std::size_t from = text.find_first_not_of(" \t", at), to = text.find_first_of(" \t\r\n}", from == std::string::npos ? text.size() : from);
            if (comment || from == std::string::npos) continue;
            const std::string_view parm = std::string_view(text).substr(from, to - from);
            if (parm == "nonsolid" || parm == "trigger" || parm == "origin" || parm == "areaportal" || parm == "fog") out.solid = false;
            else if (parm == "water" || parm == "slime" || parm == "lava") out.water = true;
            else if (parm == "ladder") out.ladder = true;
            else if (parm == "playerclip") clip = true;
            else if (parm == "clipshot" || parm == "clipmissile" || parm == "monsterclip" || parm == "donotenter" || parm == "clusterportal") other_clip = true;
        }
        if (clip) out.solid = true;
        else if (other_clip || out.water) out.solid = false;
        return out;
    };
}

void NavWorld::add(std::span<const Plane> planes, const Aabb& box, SolidKind kind, ObjectId entity, ObjectId object) {
    Solid s;
    s.first = static_cast<std::uint32_t>(planes_.size());
    s.box = box;
    s.kind = kind;
    s.entity = entity;
    s.object = object;
    planes_.insert(planes_.end(), planes.begin(), planes.end());
    // The sides of its box, as the game adds them for boxes that move (CM_AddFacetBevels, q3map2 AddBrushBevels).
    for (int axis = 0; axis < 3; ++axis) {
        for (const double sign : {-1.0, 1.0}) {
            Plane p;
            p.normal[axis] = sign;
            p.dist = sign > 0 ? box.max[axis] : -box.min[axis];
            planes_.push_back(p);
        }
    }
    s.count = static_cast<std::uint32_t>(planes_.size()) - s.first;
    solids_.push_back(s);
    bounds_.add(box);
}

NavWorld NavWorld::build(const MapContent& map, const SurfaceLookup& surfaces) {
    NavWorld out;
    std::vector<SurfaceKind> kinds(map.shaders.size());
    for (std::size_t i = 0; i < kinds.size(); ++i) kinds[i] = surfaces(map.shaders.name(static_cast<ShaderId>(i)));
    Mesh mesh;
    std::vector<Plane> planes;
    for (const Entity& e : map.entities) {
        const std::string name = lower(e.classname());
        SolidKind kind = SolidKind::solid;
        if (name == "func_door" || name == "func_door_rotating") kind = SolidKind::door;
        else if (name == "func_explosive") kind = SolidKind::wall;
        else if (name == "func_constructible") kind = SolidKind::built;
        else if (name == "trigger_hurt") kind = SolidKind::hurt;
        else if (name != "worldspawn" && name != "func_group" && name != "func_static" && name != "func_button" && name != "misc_model") continue;
        for (const PrimitivePtr& p : e.primitives) {
            if (const Brush* b = p->brush()) {
                const BrushShape shape = build_shape(*b);
                if (!shape.usable() || b->faces.empty()) continue;
                bool ladder = false;
                for (const Face& f : b->faces) ladder = ladder || kinds[f.shader].ladder;
                const SurfaceKind first = kinds[b->faces.front().shader];
                planes.clear();
                double up = 0.5;
                bool hidden = false;
                for (std::size_t i = 0; i < b->faces.size(); ++i) {
                    if (shape.sides[i].size() < 3) continue;
                    planes.push_back(Plane::from_points(b->faces[i].points[0], b->faces[i].points[1], b->faces[i].points[2]));
                    if (planes.back().normal.z > up) up = planes.back().normal.z, hidden = lower(map.shaders.name(b->faces[i].shader)).ends_with("common/caulk");
                }
                if (ladder) out.add(planes, shape.bounds, SolidKind::ladder, e.id, p->id);
                if (kind == SolidKind::hurt) out.add(planes, shape.bounds, kind, e.id, p->id);
                else if (first.water) out.add(planes, shape.bounds, SolidKind::water, e.id, p->id);
                else if (first.solid) out.add(planes, shape.bounds, kind, e.id, p->id), out.solids_.back().hidden = hidden;
            } else if (const Patch* patch = p->patch()) {
                if (!kinds[patch->shader].solid || kind == SolidKind::hurt) continue;
                build_mesh(*p, mesh);
                for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    Vec3 v[3];
                    Aabb box;
                    for (std::size_t k = 0; k < 3; ++k) {
                        const float* f = mesh.vertices[mesh.indices[i + k]].position;
                        v[k] = {f[0], f[1], f[2]};
                        box.add(v[k]);
                    }
                    // Counter-clockwise from outside, so this points to the front.
                    const Vec3 n = normalized(cross(v[1] - v[0], v[2] - v[0]));
                    if (dot(n, n) < 0.5) continue;
                    planes.clear();
                    planes.push_back({n, dot(n, v[0])});
                    planes.push_back({-n, -dot(n, v[0]) + 1}); // a plate one unit thick
                    for (std::size_t k = 0; k < 3; ++k) {
                        const Vec3 side = normalized(cross(v[(k + 1) % 3] - v[k], n));
                        planes.push_back({side, dot(side, v[k])});
                    }
                    for (int a = 0; a < 3; ++a) {
                        if (n[a] > 0) box.min[a] -= n[a];
                        else box.max[a] -= n[a];
                    }
                    out.add(planes, box, kind, e.id, p->id);
                }
            }
        }
    }
    out.sort_into_tiles();
    return out;
}

void NavWorld::sort_into_tiles() {
    if (solids_.empty()) return;
    const auto count = [](double size) { return std::clamp(static_cast<int>(size / tile) + 1, 1, 1100); };
    tiles_x_ = count(bounds_.max.x - bounds_.min.x);
    tiles_y_ = count(bounds_.max.y - bounds_.min.y);
    const auto each = [&](const Solid& s, auto&& f) {
        const auto cell = [](double v, int n) { return std::clamp(static_cast<int>(std::floor(v / tile)), 0, n - 1); };
        const int x0 = cell(s.box.min.x - player::half_width - bounds_.min.x, tiles_x_), x1 = cell(s.box.max.x + player::half_width - bounds_.min.x, tiles_x_);
        const int y0 = cell(s.box.min.y - player::half_width - bounds_.min.y, tiles_y_), y1 = cell(s.box.max.y + player::half_width - bounds_.min.y, tiles_y_);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) f(static_cast<std::size_t>(y) * static_cast<std::size_t>(tiles_x_) + static_cast<std::size_t>(x));
        }
    };
    tile_first_.assign(static_cast<std::size_t>(tiles_x_) * static_cast<std::size_t>(tiles_y_) + 1, 0);
    for (const Solid& s : solids_) each(s, [&](std::size_t t) { ++tile_first_[t + 1]; });
    for (std::size_t i = 1; i < tile_first_.size(); ++i) tile_first_[i] += tile_first_[i - 1];
    tile_items_.resize(tile_first_.back());
    std::vector<std::uint32_t> at(tile_first_.begin(), tile_first_.end() - 1);
    for (std::uint32_t i = 0; i < solids_.size(); ++i) each(solids_[i], [&](std::size_t t) { tile_items_[at[t]++] = i; });
}

// Calls f(solid) for everything whose tile the area touches. A solid can come more than once.
template <class F>
void NavWorld::around(double x0, double y0, double x1, double y1, F&& f) const {
    if (solids_.empty()) return;
    const auto cell = [](double v) { return static_cast<int>(std::floor(v / tile)); };
    const int tx0 = std::max(cell(x0 - bounds_.min.x), 0), tx1 = std::min(cell(x1 - bounds_.min.x), tiles_x_ - 1);
    const int ty0 = std::max(cell(y0 - bounds_.min.y), 0), ty1 = std::min(cell(y1 - bounds_.min.y), tiles_y_ - 1);
    for (int y = ty0; y <= ty1; ++y) {
        for (int x = tx0; x <= tx1; ++x) {
            const std::size_t t = static_cast<std::size_t>(y) * static_cast<std::size_t>(tiles_x_) + static_cast<std::size_t>(x);
            for (std::uint32_t i = tile_first_[t]; i < tile_first_[t + 1]; ++i) f(tile_items_[i]);
        }
    }
}

void NavWorld::column(double x, double y, std::vector<Span>& out, double w) const {
    out.clear();
    around(x, y, x, y, [&](std::uint32_t index) {
        const Solid& s = solids_[index];
        if (x <= s.box.min.x - w || x >= s.box.max.x + w || y <= s.box.min.y - w || y >= s.box.max.y + w) return;
        Span span{{-Aabb::inf, -Aabb::inf, -Aabb::inf}, Aabb::inf, 0, index};
        for (std::uint32_t i = s.first; i < s.first + s.count; ++i) {
            const Plane& p = planes_[i];
            // The box touches the inside of this side when dot(normal, feet) < room.
            const double room = p.dist + w * (std::abs(p.normal.x) + std::abs(p.normal.y)) - p.normal.x * x - p.normal.y * y;
            if (p.normal.z > 1e-6) {
                const double z = room / p.normal.z;
                if (z < span.high - 1e-6 || (z < span.high + 1e-6 && p.normal.z > span.slope)) {
                    span.high = z;
                    span.slope = p.normal.z;
                }
            } else if (p.normal.z < -1e-6) {
                for (std::size_t h = 0; h < 3; ++h) span.low[h] = std::max(span.low[h], room / p.normal.z - player::heights[h]);
            } else if (room <= touch) {
                return;
            }
        }
        if (span.high > span.low[0]) out.push_back(span);
    });
}

void NavWorld::floors(const std::vector<Span>& column, std::vector<Floor>& out, bool on_walls) const {
    out.clear();
    for (const Span& s : column) {
        const SolidKind kind = solids_[s.solid].kind;
        if (s.slope < player::walkable || (kind != SolidKind::solid && kind != SolidKind::built && !(on_walls && kind == SolidKind::wall))) continue;
        Floor f;
        f.z = static_cast<float>(s.high);
        if (kind == SolidKind::built) f.marks = built;
        for (const Span& o : column) {
            if (o.high <= s.high + touch) continue;
            const double z = s.high + touch;
            switch (solids_[o.solid].kind) {
            case SolidKind::solid:
                while (f.stance < 3 && o.low[f.stance] < z) ++f.stance;
                break;
            case SolidKind::door: f.marks |= o.low[0] < z ? door : 0; break;
            case SolidKind::wall:
            case SolidKind::built: f.marks |= o.low[0] < z ? wall : 0; break;
            case SolidKind::hurt: f.marks |= o.low[0] < z ? hurt : 0; break;
            case SolidKind::water:
                if (o.low[2] + player::heights[2] < z + 36 && o.high > z + 36) f.marks |= water; // up to the waist
                if (o.high > z + 60) f.marks |= deep_water;                                       // up to the eyes
                break;
            case SolidKind::ladder: break;
            }
        }
        if (f.stance < 3) out.push_back(f);
    }
    std::sort(out.begin(), out.end(), [](const Floor& a, const Floor& b) { return a.z != b.z ? a.z < b.z : a.marks < b.marks; });
    // Two brushes with the same top are one floor.
    out.erase(std::unique(out.begin(), out.end(), [](Floor& a, const Floor& b) {
                  if (b.z - a.z > 1) return false;
                  a = {b.z, std::max(a.stance, b.stance), static_cast<std::uint8_t>((a.marks & b.marks & built) | ((a.marks | b.marks) & ~built))};
                  return true;
              }), out.end());
}

bool NavWorld::floor_below(Vec3 feet, double depth, Floor& out) const {
    std::vector<Span> spans;
    std::vector<Floor> all;
    column(feet.x, feet.y, spans);
    floors(spans, all);
    for (auto f = all.rbegin(); f != all.rend(); ++f) {
        if (f->z > feet.z + player::step) continue;
        if (f->z < feet.z - depth) return false;
        out = *f;
        return true;
    }
    return false;
}

NavWorld::Walk NavWorld::walk(Vec3 from, Vec3 to) const {
    thread_local std::vector<Span> spans;
    thread_local std::vector<Floor> all;
    Walk out;
    const double dx = to.x - from.x, dy = to.y - from.y;
    const int steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(dx * dx + dy * dy) / 8)));
    double z = from.z;
    for (int i = 0; i <= steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        column(from.x + dx * t, from.y + dy * t, spans);
        floors(spans, all);
        const Floor* best = nullptr;
        for (const Floor& f : all) {
            if (std::abs(f.z - z) <= player::step + touch && (!best || f.z > best->z)) best = &f;
        }
        if (!best) return {};
        z = best->z;
        out.stance = std::max(out.stance, best->stance);
        out.marks |= best->marks;
    }
    out.ok = std::abs(z - to.z) <= player::step;
    return out;
}

bool NavWorld::there(const Solid& s, const State& state) const {
    switch (s.kind) {
    case SolidKind::solid: return true;
    case SolidKind::wall: return !state.contains(s.entity);
    case SolidKind::built: return state.contains(s.entity);
    default: return false;
    }
}

double NavWorld::trace(Vec3 from, Vec3 to, Vec3 low, Vec3 high, const State& state, const Solid** hit) const {
    double nearest = 1;
    if (hit) *hit = nullptr;
    const Vec3 d = to - from;
    around(std::min(from.x, to.x), std::min(from.y, to.y), std::max(from.x, to.x), std::max(from.y, to.y), [&](std::uint32_t index) {
        const Solid& s = solids_[index];
        if (!there(s, state)) return;
        for (int a = 0; a < 3; ++a) {
            if (std::max(from[a], to[a]) + high[a] <= s.box.min[a] || std::min(from[a], to[a]) + low[a] >= s.box.max[a]) return;
        }
        double enter = 0, leave = 1;
        for (std::uint32_t i = s.first; i < s.first + s.count; ++i) {
            const Plane& p = planes_[i];
            double room = p.dist - touch;
            for (int a = 0; a < 3; ++a) room -= p.normal[a] * (p.normal[a] > 0 ? low[a] : high[a]);
            const double start = dot(p.normal, from) - room, move = dot(p.normal, d); // inside while start + move * t < 0
            if (std::abs(move) < 1e-9) {
                if (start >= 0) return;
            } else if (move < 0) {
                enter = std::max(enter, -start / move);
            } else {
                leave = std::min(leave, -start / move);
            }
            if (enter >= leave) return;
        }
        if (enter < nearest) {
            nearest = enter;
            if (hit) *hit = &s;
        }
    });
    return nearest;
}

} // namespace spline
