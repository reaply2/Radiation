#include "map/fence.h"

#include "core/platform.h"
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
constexpr const char* words[] = {"fence", "wall", "railing"};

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

std::vector<Brush> brushes_of(const Fence& f, const FenceLine& line, ShaderId shader, FaceFormat format) {
    std::vector<Brush> out;
    const auto& at = line.posts;
    if (at.size() < 2) return out;
    const double w = post_width(f.kind), top = f.kind == FenceKind::railing ? f.height - 2 : f.kind == FenceKind::wall ? f.height + 4 : f.height;
    for (std::size_t i = 0; i < at.size(); ++i) {
        // Posts look the way the line goes on.
        const Vec3 way = i + 1 < at.size() ? at[i + 1] - at[i] : at[i] - at[i - 1];
        const Vec3 half = Vec3{way.x, way.y, 0} * (w / 2 / std::max(flat(way), 0.01));
        if (auto post = beam(at[i] - half, at[i] + half, w, -sunk, top, shader, format)) out.push_back(std::move(*post));
    }
    if (out.size() != at.size()) return {};
    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
        const auto add = [&](double width, double low, double high) { if (auto b = beam(at[i], at[i + 1], width, low, high, shader, format)) out.push_back(std::move(*b)); };
        if (f.kind == FenceKind::wall) add(8, -sunk, f.height);
        else if (f.kind == FenceKind::railing) add(4, f.height - 4, f.height);
        else add(4, f.height * 0.35, f.height * 0.35 + 8), add(4, f.height * 0.8, f.height * 0.8 + 8);
    }
    return out;
}

std::string write(const Fence& f, const FenceLine& line, std::size_t parts) {
    char text[160];
    std::snprintf(text, sizeof text, "%s height %.6g spacing %.6g ground %d fit %d parts %zu corners", words[static_cast<int>(f.kind)], f.height, f.spacing, f.ground, f.fit, parts);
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

const char* to_string(FenceKind kind) { return kind == FenceKind::wall ? "Wall" : kind == FenceKind::railing ? "Railing" : "Fence"; }

Fence usual_fence(FenceKind kind) {
    Fence f;
    f.kind = kind;
    if (kind == FenceKind::wall) f.height = 96, f.spacing = 192;
    if (kind == FenceKind::railing) f.height = 40, f.spacing = 32;
    return f;
}

GroundAt ground_of(const MapContent& map, ObjectId without) {
    struct Solids {
        std::vector<Plane> planes;
        std::vector<std::size_t> ends;
    };
    const auto all = std::make_shared<Solids>();
    for (const Entity& e : map.entities) {
        if (e.id == without || (&e != &map.entities[0] && !iequals(e.classname(), "func_group"))) continue;
        for (const PrimitivePtr& p : e.primitives) {
            const Brush* b = p->brush();
            if (!b) continue;
            // Clip, hints and the like are no ground. Caulk is as solid as any wall.
            if (std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { const std::string name = ascii_lower(map.shaders.name(f.shader)); return name.starts_with("common/") && name != "common/caulk"; })) continue;
            for (const Face& f : b->faces) all->planes.push_back(f.plane());
            all->ends.push_back(all->planes.size());
        }
    }
    return [all](double x, double y, double near) -> std::optional<double> {
        std::vector<std::pair<double, double>> column; // from, to
        std::size_t i = 0;
        for (const std::size_t end : all->ends) {
            double low = -1e9, high = 1e9;
            bool inside = true;
            for (; i < end; ++i) {
                const Plane& p = all->planes[i];
                const double rest = p.dist - p.normal.x * x - p.normal.y * y;
                if (p.normal.z > 1e-6) high = std::min(high, rest / p.normal.z);
                else if (p.normal.z < -1e-6) low = std::max(low, rest / p.normal.z);
                else if (rest < -0.01) inside = false;
                if (!inside || low >= high) break;
            }
            i = end;
            if (inside && low < high && low > -1e8 && high < 1e8) column.emplace_back(low, high);
        }
        std::optional<double> best;
        for (const auto& [low, high] : column) {
            // Not where something else stands on it.
            if (std::any_of(column.begin(), column.end(), [&, top = high](const auto& c) { return c.first < top + 0.5 && c.second > top + 0.5; })) continue;
            if (!best || std::abs(high - near) < std::abs(*best - near)) best = high;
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
    const auto on_ground = [&](Vec3 p, double near, double reach) {
        if (f.ground && ground) if (const auto z = ground(p.x, p.y, near); z && std::abs(*z - near) <= reach) p.z = *z;
        return p;
    };
    out.posts.push_back(on_ground(corners[0], corners[0].z, 128)), out.corners.push_back(0);
    for (std::size_t i = 1; i < corners.size(); ++i) {
        const Vec3 a = corners[i - 1], b = corners[i];
        const double size = flat(b - a), left = static_cast<double>(most_posts - out.posts.size() - (corners.size() - i));
        const int count = static_cast<int>(std::clamp(std::ceil(size / std::max(f.spacing, 8.0) - 1e-6), 1.0, std::max(left, 1.0)));
        for (int k = 1; k <= count; ++k) {
            const Vec3 p = a + (b - a) * (static_cast<double>(k) / count);
            // The ground goes on from the last post, up or down a hill that the corners know nothing about.
            const double near = f.ground ? out.posts.back().z : p.z;
            out.posts.push_back(k == count ? on_ground(p, p.z, 128) : on_ground(p, near, size / count * 2 + 32));
        }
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
