#include "map/fence.h"

#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/mesh.h"
#include "map/stairs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <sstream>

namespace spline {
namespace {

constexpr std::size_t most_posts = 512, most_corners = 128;
constexpr double sunk = 8; // posts reach into the ground, so that no gap shows on a slope
constexpr const char* words[] = {"fence", "wall", "railing", "planks"};

double eighth(double v) { return std::round(v * 8) / 8; }
Vec3 eighth(Vec3 v) { return {eighth(v.x), eighth(v.y), eighth(v.z)}; }
double flat(Vec3 v) { return std::hypot(v.x, v.y); }

using Data = std::vector<std::variant<Brush, Patch, RawBlock>>;

double post_width(FenceKind kind) { return kind == FenceKind::railing ? 4 : kind == FenceKind::wall ? 16 : 8; }

// A beam between two places, with its lower and upper edge above each of them.
std::optional<Brush> beam(Vec3 a, Vec3 b, double width, double low, double high, ShaderId shader, FaceFormat format) {
    const Vec3 way = b - a;
    const double size = flat(way);
    if (size < 0.5) return std::nullopt;
    const Vec3 side{-way.y / size * width / 2, way.x / size * width / 2, 0};
    std::vector<Vec3> p;
    for (const Vec3 at : {a, b}) for (const double z : {low, high}) for (const double s : {-1.0, 1.0}) p.push_back(eighth(at + side * s + Vec3{0, 0, z}));
    return make_hull(p, shader, format);
}

// Always the same number from -1 to 1 for a board. Not from the standard
// library, because each has its own.
double chance(const Fence& f, std::size_t section, std::size_t board, std::uint64_t what) {
    std::uint64_t x = f.seed * 0x9E3779B97F4A7C15ull + section * 0xD1B54A32D192ED03ull + board * 0x94D049BB133111EBull + what * 0xBF58476D1CE4E5B9ull;
    for (int i = 0; i < 2; ++i) x ^= x >> 30, x *= 0xBF58476D1CE4E5B9ull, x ^= x >> 27, x *= 0x94D049BB133111EBull, x ^= x >> 31;
    return static_cast<double>(x >> 11) / 4503599627370496.0 - 1; // 2^52
}

std::vector<Brush> brushes_of(const Fence& f, const FenceLine& line, ShaderId shader, FaceFormat format) {
    std::vector<Brush> out;
    const auto& at = line.posts;
    if (at.size() < 2) return out;
    const bool uneven = f.random && f.has_boards();
    const double up = uneven ? f.random_height : 0, wide = uneven ? f.random_width / 100 : 0, gone = uneven ? f.random_missing / 100 : 0;
    const auto missing = [&](std::size_t section, std::size_t board) { return (chance(f, section, board, 0) + 1) / 2 < gone; };
    const double w = post_width(f.kind), top = f.kind == FenceKind::railing ? f.height - 2 : f.kind == FenceKind::wall ? f.height + 4 : f.height;
    for (std::size_t i = 0; i < at.size(); ++i) {
        // Posts look the way the line goes on.
        const Vec3 way = i + 1 < at.size() ? at[i + 1] - at[i] : at[i] - at[i - 1];
        const Vec3 half = Vec3{way.x, way.y, 0} * (w / 2 / std::max(flat(way), 0.01));
        if (auto post = beam(at[i] - half, at[i] + half, w, -sunk, i ? top + std::abs(chance(f, i, 0, 9)) * up / 2 : top, shader, format)) out.push_back(std::move(*post));
    }
    if (out.size() != at.size()) return {};
    double whole = 0;
    for (std::size_t i = 0; i + 1 < at.size(); ++i) whole += flat(at[i + 1] - at[i]);
    const double pitch = std::max(11.5, whole / 3000); // of planks. A very long fence gets wider ones, not endless blocks
    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
        const auto add = [&](double width, double low, double high) { if (auto b = beam(at[i], at[i + 1], width, low, high, shader, format)) out.push_back(std::move(*b)); };
        if (f.kind == FenceKind::planks) {
            for (const double part : {0.15, 0.7}) add(4, f.height * part, f.height * part + 5);
            const Vec3 way = at[i + 1] - at[i];
            const double size = flat(way), open = size - w, gap = 1.5;
            if (open < 4) continue;
            const auto count = static_cast<std::size_t>(std::max(1.0, std::round(open / pitch)));
            std::vector<double> widths(count);
            double sum = 0;
            for (std::size_t k = 0; k < count; ++k) sum += widths[k] = 1 + chance(f, i, k, 1) * wide;
            double from = w / 2 + gap / 2;
            for (std::size_t k = 0; k < count; ++k) {
                const double room = widths[k] / sum * (open - gap), to = from + room - gap;
                const Vec3 a = at[i] + way * (from + gap / 2) * (1 / size), b = at[i] + way * (to + gap / 2) * (1 / size);
                from += room;
                if (missing(i, k)) continue;
                const double high = std::max(f.height - 2 + chance(f, i, k, 2) * up, f.height / 2);
                if (auto plank = beam(a, b, 2, 2, high, shader, format)) out.push_back(std::move(*plank));
            }
        } else if (f.kind == FenceKind::fence && uneven) {
            const bool no_lower = missing(i, 0), no_upper = missing(i, 1) && !no_lower; // something always stays
            for (const std::size_t k : {std::size_t{0}, std::size_t{1}}) {
                if (k ? no_upper : no_lower) continue;
                const double low = f.height * (k ? 0.8 : 0.35), size = 8 * (1 + chance(f, i, k, 1) * wide);
                // Each end was nailed on by itself.
                const Vec3 a{0, 0, chance(f, i, k, 2) * up}, b{0, 0, chance(f, i, k, 3) * up};
                if (auto board = beam(at[i] + a, at[i + 1] + b, 4, std::max(low, up + 1), std::max(low, up + 1) + size, shader, format)) out.push_back(std::move(*board));
            }
        } else if (f.kind == FenceKind::wall) add(8, -sunk, f.height);
        else if (f.kind == FenceKind::railing) add(4, f.height - 4, f.height);
        else add(4, f.height * 0.35, f.height * 0.35 + 8), add(4, f.height * 0.8, f.height * 0.8 + 8);
    }
    return out;
}

std::string write(const Fence& f, const FenceLine& line, std::size_t parts) {
    char text[256];
    std::snprintf(text, sizeof text, "%s height %.6g spacing %.6g ground %d fit %d random %d up %.6g wide %.6g missing %.6g seed %u parts %zu corners", words[static_cast<int>(f.kind)], f.height, f.spacing, f.ground, f.fit, f.random, f.random_height, f.random_width, f.random_missing, f.seed, parts);
    std::string out = text;
    for (const int c : line.corners) out += " " + std::to_string(c);
    return out;
}

struct Recipe {
    Fence fence;
    std::size_t parts = 0;
    std::vector<int> corners;
};
// Anything can be written there by hand.
std::optional<Recipe> read(const std::string& text) {
    std::istringstream in(text);
    std::string word;
    Recipe r;
    in >> word;
    const auto kind = std::find(std::begin(words), std::end(words), word);
    if (kind == std::end(words)) return std::nullopt;
    r.fence.kind = static_cast<FenceKind>(kind - std::begin(words));
    const auto real = [&](double& v, double low, double high) {
        std::string t;
        in >> t;
        double n = 0;
        if (std::sscanf(t.c_str(), "%lf", &n) == 1 && std::isfinite(n)) v = std::clamp(n, low, high);
    };
    while (in >> word) {
        double n = 0;
        if (word == "height") real(r.fence.height, 8, 1024);
        else if (word == "spacing") real(r.fence.spacing, 8, 1024);
        else if (word == "ground") real(n, 0, 1), r.fence.ground = n > 0.5;
        else if (word == "fit") real(n, 0, 1), r.fence.fit = n > 0.5;
        else if (word == "random") real(n, 0, 1), r.fence.random = n > 0.5;
        else if (word == "up") real(r.fence.random_height, 0, most_random_height);
        else if (word == "wide") real(r.fence.random_width, 0, most_random_width);
        else if (word == "missing") real(r.fence.random_missing, 0, most_random_missing);
        else if (word == "seed") real(n, 0, 4e9), r.fence.seed = static_cast<unsigned>(n);
        else if (word == "parts") real(n, 0, 1e5), r.parts = static_cast<std::size_t>(n);
        else if (word == "corners") {
            int c = 0;
            while (r.corners.size() < most_corners && in >> c) r.corners.push_back(c);
            break;
        }
    }
    const auto& c = r.corners;
    if (c.size() < 2 || c[0] != 0 || c.back() >= static_cast<int>(most_posts)) return std::nullopt;
    for (std::size_t i = 1; i < c.size(); ++i) if (c[i] <= c[i - 1]) return std::nullopt;
    return r;
}

const Entity* entity_at(const MapDocument& document, ObjectId id) {
    const auto at = document.locate(id);
    return at.found() && !at.is_primitive() && at.entity != 0 ? &document.content().entities[at.entity] : nullptr;
}

} // namespace

const char* to_string(FenceKind kind) { return kind == FenceKind::wall ? "Wall" : kind == FenceKind::railing ? "Railing" : kind == FenceKind::planks ? "Planks" : "Fence"; }

Fence usual_fence(FenceKind kind) {
    Fence f;
    f.kind = kind;
    if (kind == FenceKind::wall) f.height = 96, f.spacing = 192;
    if (kind == FenceKind::railing) f.height = 40, f.spacing = 32;
    if (kind == FenceKind::planks) f.height = 72, f.spacing = 128;
    return f;
}

GroundAt ground_of(const MapContent& map, ObjectId without) {
    struct Solid {
        std::size_t end = 0;                                // of its planes
        double x0 = -1e9, y0 = -1e9, x1 = 1e9, y1 = 1e9;    // from the straight sides, to pass by quickly
        bool hidden = false;                                // caulk on all sides
    };
    struct Sheet {
        PrimitivePtr patch;
        Aabb box;
        std::vector<Vec3> triangles; // made when somebody asks there
        bool ready = false;
    };
    struct Ground {
        std::vector<Plane> planes;
        std::vector<Solid> solids;
        std::vector<Sheet> sheets;
    };
    const auto all = std::make_shared<Ground>();
    for (const Entity& e : map.entities) {
        // The same things that a click finds, see Editor::can_drive_on.
        if (e.id == without || e.find(fence_key) || e.find("_vehicle_of") || (&e != &map.entities[0] && !ascii_lower(e.classname()).starts_with("func_"))) continue;
        for (const PrimitivePtr& p : e.primitives) {
            const auto no_ground = [&](ShaderId shader) {
                const std::string name = ascii_lower(map.shaders.name(shader));
                return (name.starts_with("common/") && name != "common/caulk") || name.starts_with("liquids") || name.starts_with("fog");
            };
            if (const Patch* patch = p->patch()) {
                if (no_ground(patch->shader)) continue;
                Aabb box;
                for (const PatchPoint& point : patch->points) box.add(point.position);
                all->sheets.push_back({p, box, {}, false});
            }
            const Brush* b = p->brush();
            // Clip, hints, water and the like are no ground. Caulk is as solid as any wall.
            if (!b || std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return no_ground(f.shader); })) continue;
            Solid s;
            s.hidden = std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return iequals(map.shaders.name(f.shader), hidden_surface); });
            for (const Face& f : b->faces) {
                const Plane plane = f.plane();
                all->planes.push_back(plane);
                if (plane.normal.x > 0.9999999) s.x1 = std::min(s.x1, plane.dist + 0.1);
                if (plane.normal.x < -0.9999999) s.x0 = std::max(s.x0, -plane.dist - 0.1);
                if (plane.normal.y > 0.9999999) s.y1 = std::min(s.y1, plane.dist + 0.1);
                if (plane.normal.y < -0.9999999) s.y0 = std::max(s.y0, -plane.dist - 0.1);
            }
            s.end = all->planes.size();
            all->solids.push_back(s);
        }
    }
    return [all](double x, double y, double near) -> std::optional<double> {
        struct Part { double low, high; bool hidden; };
        std::vector<Part> column;
        double sheet = -1e9; // the highest painted ground here
        for (Sheet& s : all->sheets) {
            if (x < s.box.min.x || x > s.box.max.x || y < s.box.min.y || y > s.box.max.y) continue;
            if (!s.ready) {
                Mesh mesh;
                build_mesh(*s.patch, mesh);
                for (const std::uint32_t i : mesh.indices) {
                    const float* v = mesh.vertices[i].position;
                    s.triangles.push_back({static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2])});
                }
                s.ready = true;
            }
            for (std::size_t i = 0; i + 2 < s.triangles.size(); i += 3) {
                const Vec3 &a = s.triangles[i], &b = s.triangles[i + 1], &c = s.triangles[i + 2];
                const double whole = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
                if (std::abs(whole) < 1e-6) continue; // upright
                const double u = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / whole, v = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / whole;
                if (u < -1e-6 || v < -1e-6 || u + v > 1 + 1e-6) continue;
                const double z = a.z + u * (b.z - a.z) + v * (c.z - a.z);
                column.push_back({z, z, false}), sheet = std::max(sheet, z);
            }
        }
        std::size_t i = 0;
        for (const Solid& s : all->solids) {
            double low = -1e9, high = 1e9;
            bool inside = x >= s.x0 && x <= s.x1 && y >= s.y0 && y <= s.y1;
            for (; inside && i < s.end; ++i) {
                const Plane& p = all->planes[i];
                const double rest = p.dist - p.normal.x * x - p.normal.y * y;
                if (p.normal.z > 1e-6) high = std::min(high, rest / p.normal.z);
                else if (p.normal.z < -1e-6) low = std::max(low, rest / p.normal.z);
                else if (rest < -0.01) inside = false;
                if (low >= high) inside = false;
            }
            i = s.end;
            if (inside && low > -1e8 && high < 1e8) column.push_back({low, high, s.hidden});
        }
        std::optional<double> best;
        for (const Part& part : column) {
            // Not the hidden floor below painted ground, and not where something else stands on it.
            if (part.hidden && part.high < sheet) continue;
            if (std::any_of(column.begin(), column.end(), [&](const Part& c) { return c.low < part.high + 0.5 && c.high > part.high + 0.5; })) continue;
            if (!best || std::abs(part.high - near) < std::abs(*best - near)) best = part.high;
        }
        return best;
    };
}

FenceLine posts_of(const Fence& f, const GroundAt& ground) {
    FenceLine out;
    std::vector<Vec3> corners;
    for (const Vec3& c : f.corners) {
        if (corners.size() < most_corners && std::isfinite(c.x + c.y + c.z) && (corners.empty() || flat(c - corners.back()) >= post_width(f.kind) + 1)) corners.push_back(c);
    }
    if (corners.size() < 2) return out;
    const auto height = [&](Vec3 p, double near, double reach) -> std::optional<double> {
        if (!f.ground || !ground) return std::nullopt;
        const auto z = ground(p.x, p.y, near);
        return z && std::abs(*z - near) <= reach ? z : std::nullopt;
    };
    for (Vec3& c : corners) c.z = height(c, c.z, 128).value_or(c.z);
    out.posts.push_back(corners[0]), out.corners.push_back(0);
    for (std::size_t i = 1; i < corners.size(); ++i) {
        const Vec3 a = corners[i - 1], b = corners[i];
        const std::size_t kept = corners.size() - i, left = most_posts > out.posts.size() + kept ? most_posts - out.posts.size() - kept : 1;
        const double size = flat(b - a);
        const int count = static_cast<int>(std::clamp(std::ceil(size / std::max(f.spacing, 8.0) - 1e-6), 1.0, static_cast<double>(left)));
        std::vector<Vec3> side{a};
        for (int k = 1; k < count; ++k) {
            Vec3 p = a + (b - a) * (static_cast<double>(k) / count);
            // The ground goes on from the last post, up or down a hill that the corners know nothing about.
            p.z = height(p, side.back().z, size / count * 2 + 32).value_or(p.z);
            side.push_back(p);
        }
        side.push_back(b);
        // The boards are straight, and a hill between two posts would cover them. One
        // more post goes where the ground is furthest away from them.
        const double shortest = std::max(post_width(f.kind) * 3, 16.0), most = f.kind == FenceKind::planks || f.kind == FenceKind::wall ? 6 : 12;
        for (std::size_t k = 0; f.ground && ground && k + 1 < side.size();) {
            const Vec3 from = side[k], way = side[k + 1] - from;
            const double length = flat(way);
            double worst = most;
            std::optional<Vec3> post;
            for (double d = shortest; side.size() <= left && d <= length - shortest + 1e-6; d += 8) {
                Vec3 p = from + way * (d / length);
                const auto z = height(p, p.z, length + 32);
                if (!z || std::abs(*z - p.z) <= worst) continue;
                worst = std::abs(*z - p.z), p.z = *z, post = p;
            }
            if (post) side.insert(side.begin() + static_cast<std::ptrdiff_t>(k) + 1, *post);
            else ++k;
        }
        out.posts.insert(out.posts.end(), side.begin() + 1, side.end());
        out.corners.push_back(static_cast<int>(out.posts.size()) - 1);
    }
    for (Vec3& p : out.posts) p = eighth(p);
    return out;
}

std::vector<FoundFence> find_fences(const MapDocument& document, std::span<const ObjectId> ids) {
    std::vector<FoundFence> out;
    for (const ObjectId id : ids) {
        const Entity* e = entity_at(document, id);
        const std::string* key = e ? e->find(fence_key) : nullptr;
        if (!key) continue;
        auto recipe = read(*key);
        if (!recipe || static_cast<std::size_t>(recipe->corners.back()) >= e->primitives.size()) continue;
        FoundFence f{id, recipe->fence, {}, true};
        std::vector<Aabb> now;
        double height = 0;
        for (const PrimitivePtr& p : e->primitives) {
            const BrushShape shape = p->brush() ? build_shape(*p->brush()) : BrushShape{};
            if (!p->brush() || !shape.usable()) {
                now.clear();
                break;
            }
            if (now.size() <= static_cast<std::size_t>(recipe->corners.back())) {
                Vec3 middle;
                int count = 0;
                for (const Vec3& c : corners_of(shape)) if (c.z < shape.bounds.min.z + 0.5) middle = middle + c, ++count;
                middle = middle * (1.0 / std::max(count, 1));
                f.line.posts.push_back({middle.x, middle.y, shape.bounds.min.z + sunk});
                if (now.empty()) height = shape.bounds.max.z - shape.bounds.min.z;
            }
            now.push_back(shape.bounds);
        }
        if (now.empty()) continue;
        f.line.corners = recipe->corners;
        for (const int c : f.line.corners) f.fence.corners.push_back(f.line.posts[static_cast<std::size_t>(c)]);
        // Is it still what the recipe makes at these places?
        const std::vector<Brush> made = brushes_of(f.fence, f.line, 0, document.content().brush_format);
        f.as_made = made.size() == now.size();
        for (std::size_t i = 0; f.as_made && i < now.size(); ++i) {
            const Aabb b = build_shape(made[i]).bounds;
            for (int a = 0; a < 3; ++a) f.as_made &= std::abs(b.min[a] - now[i].min[a]) < 0.5 && std::abs(b.max[a] - now[i].max[a]) < 0.5;
        }
        // Stretched, while the switch was off.
        if (!f.as_made && now.size() == recipe->parts) f.fence.height = std::clamp(eighth(height - sunk + (f.fence.kind == FenceKind::railing ? 2 : f.fence.kind == FenceKind::wall ? -4 : 0)), 8.0, 1024.0);
        out.push_back(std::move(f));
    }
    return out;
}

Result<ObjectId> add_fence(MapDocument& document, MapEdit& edit, const Fence& fence, const std::string& surface) {
    const FenceLine line = posts_of(fence, fence.ground ? ground_of(document.content()) : GroundAt{});
    Data data;
    for (Brush& b : brushes_of(fence, line, edit.shader(surface.empty() ? hidden_surface : surface), document.content().brush_format)) {
        for (Face& f : b.faces) f.flags[0] |= contents_detail; // much too small to hide anything
        data.push_back(std::move(b));
    }
    if (data.empty()) return Error{ErrorCode::invalid_argument, "this line is too short.", "", "Click at least two places that are further apart."};
    const std::size_t parts = data.size();
    const auto entity = edit.add_entity("func_group");
    if (!entity) return entity;
    if (auto made = edit.add_primitives(*entity, std::move(data)); !made) return made.error();
    if (auto s = edit.set_key(*entity, fence_key, write(fence, line, parts)); !s) return s.error();
    return entity;
}

Status change_fence(MapDocument& document, MapEdit& edit, ObjectId entity, const Fence& fence, bool make_new) {
    const Entity* e = entity_at(document, entity);
    const std::string* key = e ? e->find(fence_key) : nullptr;
    const auto old = key ? read(*key) : std::nullopt;
    if (!old || e->primitives.empty()) return Error{ErrorCode::not_found, "this fence is gone.", "", ""};
    if (!make_new) return edit.set_key(entity, fence_key, write(fence, {{}, old->corners}, old->parts));
    const FenceLine line = posts_of(fence, fence.ground ? ground_of(document.content(), entity) : GroundAt{});
    const Brush *post = nullptr, *board = nullptr;
    for (std::size_t i = 0; i < e->primitives.size(); ++i) {
        const Brush* b = e->primitives[i]->brush();
        if (b && !post) post = b;
        if (b && i > static_cast<std::size_t>(old->corners.back()) && !board) board = b;
    }
    if (!post) return Error{ErrorCode::not_found, "this fence has no posts any more.", "", "Draw a new one."};
    const Brush looks[]{*post, board ? *board : *post};
    std::vector<Brush> made = brushes_of(fence, line, looks[0].faces[0].shader, looks[0].format);
    if (made.empty()) return Error{ErrorCode::invalid_argument, "this fence would be too short.", "", "Make it longer."};
    Data data;
    for (std::size_t i = 0; i < made.size(); ++i) wear_look(made[i], looks[i < line.posts.size() ? 0 : 1]), data.push_back(std::move(made[i]));
    const std::size_t parts = data.size();
    std::vector<ObjectId> before;
    for (const PrimitivePtr& p : e->primitives) before.push_back(p->id);
    if (auto fresh = edit.replace(before[0], std::move(data)); !fresh) return fresh.error();
    if (before.size() > 1) if (auto s = edit.remove_primitives(std::span(before).subspan(1)); !s) return s;
    return edit.set_key(entity, fence_key, write(fence, line, parts));
}

} // namespace spline
