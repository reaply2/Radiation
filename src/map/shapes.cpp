#include "map/shapes.h"

#include "map/terrain.h"
#include "map/texture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace spline {
namespace {

constexpr double epsilon = 0.01;

bool same_point(Vec3 a, Vec3 b, double tolerance = 0.05) { return std::abs(a.x - b.x) < tolerance && std::abs(a.y - b.y) < tolerance && std::abs(a.z - b.z) < tolerance; }

// Numbers that are almost round become round, so that repeated cuts stay on the grid.
Vec3 tidy(Vec3 p) {
    for (int i = 0; i < 3; ++i) {
        const double near = std::round(p[i] * 8) / 8;
        if (std::abs(p[i] - near) < 1e-4) p[i] = near;
    }
    return p;
}

// Three points far apart from each other, in the order that makes the normal
// point this way.
std::array<Vec3, 3> three_of(std::span<const Vec3> polygon, Vec3 normal) {
    std::array<Vec3, 3> best{polygon[0], polygon[1], polygon[2]};
    double most = 0;
    for (std::size_t i = 1; i + 1 < polygon.size(); ++i) {
        for (std::size_t j = i + 1; j < polygon.size(); ++j) {
            const double area = length(cross(polygon[i] - polygon[0], polygon[j] - polygon[0]));
            if (area > most * 1.0001) most = area, best = {polygon[0], polygon[i], polygon[j]};
        }
    }
    if (dot(Plane::from_points(best[0], best[1], best[2]).normal, normal) < 0) std::swap(best[1], best[2]);
    return best;
}

std::array<Vec3, 3> three_on(const Plane& plane) {
    const Vec3 n = plane.normal, u = normalized(cross(n, std::abs(n.z) < 0.7 ? Vec3{0, 0, 1} : Vec3{1, 0, 0})), v = cross(n, u), a = n * plane.dist;
    return {a, a + v * 64, a + u * 64};
}

// The direction in which the shape goes up, and the one to its left.
Transform heading_turn(Heading heading) { return Transform::rotate({0, 0, 1}, 90 * static_cast<int>(heading), {}); }

// Builds a shape in a box whose first axis points along the heading.
struct Local {
    Transform turn;
    Vec3 low, size;
    Local(const Aabb& box, Heading heading) : turn(heading_turn(heading)), size(box.size()) {
        if (heading == Heading::north || heading == Heading::south) std::swap(size.x, size.y);
        Aabb turned;
        turned.add(turn.direction({}));
        turned.add(turn.direction(size));
        low = box.min - turned.min;
    }
    Vec3 at(double x, double y, double z) const { return tidy(turn.direction({x, y, z}) + low); }
};

void hull_into(std::vector<Brush>& out, const std::vector<Vec3>& points, const ShapeSpec& spec) {
    if (auto brush = make_hull(points, spec.shader, spec.format)) out.push_back(std::move(*brush));
}

// Corners are rounded to an eighth of a unit. That keeps files short, and the
// sides stay flat because each is defined by its own three points.
double eighth(double v) { return std::round(v * 8) / 8; }

} // namespace

std::vector<Vec3> corners_of(const BrushShape& shape) {
    std::vector<Vec3> out;
    for (const auto& side : shape.sides) {
        for (const Vec3& p : side) {
            if (std::none_of(out.begin(), out.end(), [&](Vec3 q) { return same_point(p, q); })) out.push_back(p);
        }
    }
    return out;
}

double volume(const BrushShape& shape) {
    if (!shape.usable()) return 0;
    // The middle of a box around a slanted solid can lie outside of it, but the
    // average of its corners cannot.
    Vec3 inside;
    double corners = 0;
    for (const auto& side : shape.sides) {
        for (const Vec3& p : side) inside = inside + p, ++corners;
    }
    inside = inside * (1 / std::max(corners, 1.0));
    double total = 0;
    for (const auto& side : shape.sides) {
        for (std::size_t i = 1; i + 1 < side.size(); ++i) total += std::abs(dot(side[0] - inside, cross(side[i] - inside, side[i + 1] - inside))) / 6;
    }
    return total;
}

std::optional<Brush> make_hull(std::span<const Vec3> points, ShaderId shader, FaceFormat format) {
    if (points.size() < 4 || points.size() > 256) return std::nullopt;
    struct Side {
        Plane plane;
        std::vector<Vec3> points;
    };
    std::vector<Side> sides;
    for (std::size_t i = 0; i < points.size(); ++i) {
        for (std::size_t j = i + 1; j < points.size(); ++j) {
            for (std::size_t k = j + 1; k < points.size(); ++k) {
                if (length(cross(points[j] - points[i], points[k] - points[i])) < epsilon) continue;
                Plane plane = Plane::from_points(points[i], points[j], points[k]);
                bool front = false, behind = false;
                for (const Vec3& p : points) {
                    const double d = plane.distance_to(p);
                    front |= d > epsilon;
                    behind |= d < -epsilon;
                    if (front && behind) break;
                }
                if (front == behind) continue; // points on both sides, or all on this plane
                if (front) plane = {-plane.normal, -plane.dist};
                if (std::any_of(sides.begin(), sides.end(), [&](const Side& s) { return dot(s.plane.normal, plane.normal) > 1 - 1e-7 && std::abs(s.plane.dist - plane.dist) < epsilon * 2; })) continue;
                Side side{plane, {}};
                for (const Vec3& p : points) {
                    if (std::abs(plane.distance_to(p)) <= epsilon) side.points.push_back(p);
                }
                sides.push_back(std::move(side));
            }
        }
    }
    if (sides.size() < 4) return std::nullopt;
    Brush brush;
    brush.format = format;
    for (const Side& side : sides) {
        const auto p = three_of(side.points, side.plane.normal);
        brush.faces.push_back(make_face(p[0], p[1], p[2], shader, format));
    }
    if (!remove_unused_sides(brush)) return std::nullopt;
    return brush;
}

bool remove_unused_sides(Brush& brush) {
    // Without a side its neighbours meet, and that can leave another one unused.
    for (int round = 0;; ++round) {
        const BrushShape shape = build_shape(brush);
        if (!shape.usable() || round > 20) return false;
        if (shape.problem != BrushProblem::unused_side) break;
        std::vector<std::uint32_t> removed_before(brush.faces.size() + 1);
        for (std::size_t i = 0; i < brush.faces.size(); ++i) removed_before[i + 1] = removed_before[i] + shape.sides[i].empty();
        for (auto& [face, text] : brush.comments) face -= removed_before[std::min<std::size_t>(face, brush.faces.size())];
        std::size_t i = 0;
        std::erase_if(brush.faces, [&](const Face&) { return shape.sides[i++].empty(); });
    }
    return brush.faces.size() >= 4;
}

void transform(Brush& brush, const Transform& change, bool lock) {
    const bool mirrored = change.determinant() < 0;
    std::optional<BrushShape> shape;
    if (lock) shape = build_shape(brush);
    for (std::size_t i = 0; i < brush.faces.size(); ++i) {
        Face& face = brush.faces[i];
        const TextureProjection old = texture_projection(face, brush.format);
        Vec3 anchor = face.points[0];
        if (lock && !shape->sides.empty() && !shape->sides[i].empty()) {
            Aabb box;
            for (const Vec3& p : shape->sides[i]) box.add(p);
            anchor = box.center();
        }
        for (Vec3& p : face.points) p = tidy(change.apply(p));
        if (mirrored) std::swap(face.points[1], face.points[2]);
        if (lock) set_projection(face, brush.format, moved(old, change), change.apply(anchor));
    }
}

std::optional<Brush> cut(const Brush& brush, const Plane& plane, ShaderId shader) {
    const BrushShape shape = build_shape(brush);
    if (!shape.usable()) return std::nullopt;
    double nearest = Aabb::inf, farthest = -Aabb::inf;
    for (const auto& side : shape.sides) {
        for (const Vec3& p : side) nearest = std::min(nearest, plane.distance_to(p)), farthest = std::max(farthest, plane.distance_to(p));
    }
    if (nearest > -0.1) return std::nullopt; // only a sliver would remain
    if (farthest <= epsilon) return brush;
    Brush out = brush;
    const auto p = three_on(plane);
    Face face = make_face(p[0], p[1], p[2], shader, brush.format);
    face.flags = brush.faces.front().flags;
    face.has_flags = brush.faces.front().has_flags;
    out.faces.push_back(face);
    const BrushShape result = build_shape(out);
    if (!result.usable() || result.sides.back().size() < 3) return std::nullopt;
    // Corners of the brush are better points than any others: they are on the grid.
    std::vector<Vec3> polygon = result.sides.back();
    for (Vec3& q : polygon) q = tidy(q);
    const auto best = three_of(polygon, plane.normal);
    if (const Plane check = Plane::from_points(best[0], best[1], best[2]); check.valid() && dot(check.normal, plane.normal) > 1 - 1e-6) out.faces.back().points = best;
    reset_texture(out.faces.back(), out.format, {});
    if (!remove_unused_sides(out)) return std::nullopt;
    return out;
}

bool overlap(const Brush& a, const Brush& b) {
    std::optional<Brush> rest = a;
    for (const Face& face : b.faces) {
        rest = cut(*rest, face.plane(), 0);
        if (!rest) return false;
    }
    return true;
}

std::vector<Brush> subtract(const Brush& brush, const Brush& hole, ShaderId shader) {
    if (!overlap(brush, hole)) return {brush};
    std::vector<Plane> planes;
    for (const Face& face : hole.faces) planes.push_back(face.plane());
    // Upright cuts first. A doorway then gets two tall pieces and one above it.
    std::stable_sort(planes.begin(), planes.end(), [](const Plane& a, const Plane& b) { return std::abs(a.normal.z) < std::abs(b.normal.z) - 0.01; });
    std::vector<Brush> out;
    std::optional<Brush> rest = brush;
    for (const Plane& plane : planes) {
        if (auto outside = cut(*rest, {-plane.normal, -plane.dist}, shader)) out.push_back(std::move(*outside));
        rest = cut(*rest, plane, shader);
        if (!rest) break;
    }
    return out;
}

Result<std::vector<Brush>> hollow(const Brush& brush, double thickness) {
    const BrushShape shape = build_shape(brush);
    if (!shape.usable()) return Error{ErrorCode::invalid_argument, "this brush is damaged and cannot be made hollow.", "", "Repair it first. The Problems panel shows how."};
    if (!(thickness >= 0.125)) return Error{ErrorCode::invalid_argument, "the walls are too thin.", "", ""};
    std::vector<std::pair<Plane, ShaderId>> sides;
    for (std::size_t i = 0; i < brush.faces.size(); ++i) {
        if (!shape.sides[i].empty()) sides.push_back({brush.faces[i].plane(), brush.faces[i].shader});
    }
    // Floor and ceiling first, so they reach under the walls and close the corners.
    std::stable_sort(sides.begin(), sides.end(), [](const auto& a, const auto& b) { return std::abs(a.first.normal.z) > std::abs(b.first.normal.z) + 0.01; });
    std::vector<Brush> out;
    std::optional<Brush> rest = brush;
    for (const auto& [plane, shader] : sides) {
        const Plane inner{plane.normal, plane.dist - thickness};
        auto wall = cut(*rest, {-inner.normal, -inner.dist}, shader);
        rest = cut(*rest, inner, shader);
        if (!rest) return Error{ErrorCode::invalid_argument, "the walls would fill the whole brush.", "", "Choose thinner walls or a larger brush."};
        if (wall) out.push_back(std::move(*wall));
    }
    return out;
}

Result<Brush> merge(std::span<const Brush* const> brushes) {
    const auto fail = [](const char* text, const char* hint) { return Error{ErrorCode::invalid_argument, text, "", hint}; };
    if (brushes.size() < 2) return fail("merging needs at least two brushes.", "Select them with Ctrl+click.");
    std::vector<Vec3> points;
    for (const Brush* brush : brushes) {
        const BrushShape shape = build_shape(*brush);
        if (!shape.usable()) return fail("one of these brushes is damaged.", "Repair it first. The Problems panel shows how.");
        for (const Vec3& p : corners_of(shape)) {
            if (std::none_of(points.begin(), points.end(), [&](Vec3 q) { return same_point(p, q); })) points.push_back(p);
        }
    }
    if (points.size() > 128) return fail("together these brushes have too many corners.", "Merge fewer at a time.");
    auto hull = make_hull(points, brushes[0]->faces[0].shader, brushes[0]->format);
    if (!hull) return fail("these brushes do not make a solid together.", "");
    // The hull is only right when nothing is left of it without the brushes.
    std::vector<Brush> rest{*hull};
    for (const Brush* brush : brushes) {
        std::vector<Brush> next;
        for (const Brush& piece : rest) {
            for (Brush& part : subtract(piece, *brush, 0)) next.push_back(std::move(part));
        }
        rest = std::move(next);
        if (rest.size() > 1000) break;
    }
    if (!rest.empty()) return fail("together these brushes have a hollow or a corner that points inwards, and one brush cannot have that.", "Group them instead, or merge only those that make a simple shape.");
    // Outer sides keep their texture.
    for (Face& face : hull->faces) {
        const Plane plane = face.plane();
        for (const Brush* brush : brushes) {
            const auto same = std::find_if(brush->faces.begin(), brush->faces.end(), [&](const Face& f) { return dot(f.plane().normal, plane.normal) > 1 - 1e-6 && std::abs(f.plane().dist - plane.dist) < 0.05; });
            if (same == brush->faces.end()) continue;
            face.shader = same->shader;
            face.tex = same->tex;
            break;
        }
        face.flags = brushes[0]->faces[0].flags;
        face.has_flags = brushes[0]->faces[0].has_flags;
    }
    hull->keys = brushes[0]->keys;
    return std::move(*hull);
}

Status move_side(Brush& brush, std::size_t side, double distance, bool lock) {
    if (side >= brush.faces.size()) return Error{ErrorCode::invalid_argument, "this brush has no such side.", "", ""};
    Brush changed = brush;
    Face& face = changed.faces[side];
    const Vec3 offset = face.plane().normal * distance;
    const TextureProjection old = texture_projection(face, brush.format);
    const Vec3 anchor = face.points[0];
    for (Vec3& p : face.points) p = tidy(p + offset);
    if (lock) set_projection(face, brush.format, moved(old, Transform::move(offset)), anchor + offset);
    const BrushShape shape = build_shape(changed);
    if (!shape.usable() || shape.sides[side].empty() || shape.bounds.size().x < 0.1 || shape.bounds.size().y < 0.1 || shape.bounds.size().z < 0.1) {
        return Error{ErrorCode::invalid_argument, "the brush would have no volume left.", "", ""};
    }
    if (!remove_unused_sides(changed)) return Error{ErrorCode::invalid_argument, "the brush would have no volume left.", "", ""};
    brush = std::move(changed);
    return {};
}

Status move_corners(Brush& brush, std::span<const Vec3> which, Vec3 offset, bool lock) {
    const BrushShape shape = build_shape(brush);
    if (!shape.usable()) return Error{ErrorCode::invalid_argument, "this brush is damaged.", "", "Repair it first. The Problems panel shows how."};
    const std::vector<Vec3> before = corners_of(shape);
    std::vector<Vec3> after = before;
    for (Vec3& p : after) {
        if (std::any_of(which.begin(), which.end(), [&](Vec3 q) { return same_point(p, q); })) p = tidy(p + offset);
    }
    auto hull = make_hull(after, brush.faces[0].shader, brush.format);
    const Status flat = Error{ErrorCode::invalid_argument, "the brush would have no volume left.", "", ""};
    if (!hull) return flat;
    if (const Vec3 size = build_shape(*hull).bounds.size(); size.x < 0.1 || size.y < 0.1 || size.z < 0.1) return flat;
    // Each new side takes the texture of the old side it shares most corners with.
    for (Face& face : hull->faces) {
        const Plane plane = face.plane();
        std::size_t best = 0;
        double best_score = -1;
        for (std::size_t i = 0; i < brush.faces.size(); ++i) {
            if (shape.sides[i].empty()) continue;
            double score = 0;
            for (std::size_t c = 0; c < after.size(); ++c) {
                if (std::abs(plane.distance_to(after[c])) > 0.05) continue;
                score += std::any_of(shape.sides[i].begin(), shape.sides[i].end(), [&](Vec3 q) { return same_point(before[c], q); });
            }
            score += (dot(brush.faces[i].plane().normal, plane.normal) + 1) * 0.45;
            if (score > best_score) best_score = score, best = i;
        }
        const Face& old = brush.faces[best];
        const Plane was = old.plane();
        const std::array<Vec3, 3> points = face.points;
        face = old;
        face.points = points;
        if (dot(was.normal, plane.normal) > 1 - 1e-9 && std::abs(was.dist - plane.dist) < 1e-6) {
            face.points = old.points;
            continue;
        }
        if (lock) {
            // Keep the picture still at a corner that did not move.
            Vec3 anchor = points[0];
            for (std::size_t c = 0; c < after.size(); ++c) {
                if (before[c] == after[c] && std::abs(plane.distance_to(after[c])) <= 0.05) anchor = after[c];
            }
            set_projection(face, brush.format, texture_projection(old, brush.format), anchor);
        }
    }
    hull->keys = brush.keys;
    for (const auto& comment : brush.comments) hull->comments.push_back({static_cast<std::uint32_t>(std::min<std::size_t>(comment.first, hull->faces.size())), comment.second});
    brush = std::move(*hull);
    return {};
}

std::vector<Brush> make_shape(const ShapeSpec& spec) {
    std::vector<Brush> out;
    const Vec3 size = spec.box.size();
    if (!(size.x > 0 && size.y > 0 && size.z > 0)) return out;
    const Local local(spec.box, spec.heading);
    const double x = local.size.x, y = local.size.y, z = local.size.z;
    const int sides = std::clamp(spec.sides, 3, 64);
    // Points on the ellipse in the box, starting so that sides of 4, 8, 16...
    // lie flat against the box.
    const auto around = [&](int i, double inset) {
        const double angle = (i + 0.5) * 2 * std::numbers::pi / sides, stretch = sides % 4 == 0 ? 1 / std::cos(std::numbers::pi / sides) : 1;
        const double rx = std::max(size.x / 2 - inset, 0.0), ry = std::max(size.y / 2 - inset, 0.0);
        const Vec3 c = spec.box.center();
        return Vec3{eighth(c.x + std::cos(angle) * stretch * rx), eighth(c.y + std::sin(angle) * stretch * ry), 0};
    };
    switch (spec.kind) {
    case ShapeKind::block: out.push_back(make_box(spec.box.min, spec.box.max, spec.shader, spec.format)); break;
    case ShapeKind::room: {
        const Vec3 w{spec.wall, spec.wall, spec.wall};
        auto walls = hollow(make_box(spec.box.min - w, spec.box.max + w, spec.shader, spec.format), spec.wall);
        if (!walls) return out;
        out = std::move(*walls);
        for (Brush& wall : out) {
            for (Face& face : wall.faces) {
                // Only what can be seen from inside gets a real texture.
                const Plane plane = face.plane();
                const bool inside = plane.distance_to(spec.box.center()) > 0 && std::abs(plane.distance_to(spec.box.center()) - std::abs(dot(plane.normal, size)) / 2) < 0.01;
                face.shader = !inside ? spec.hidden : plane.normal.z > 0.5 ? spec.floor : plane.normal.z < -0.5 ? spec.ceiling : spec.shader;
            }
        }
        break;
    }
    case ShapeKind::ramp:
        hull_into(out, {local.at(0, 0, 0), local.at(x, 0, 0), local.at(x, y, 0), local.at(0, y, 0), local.at(x, 0, z), local.at(x, y, z)}, spec);
        break;
    case ShapeKind::stairs: {
        const int steps = std::clamp(static_cast<int>(std::ceil(z / std::max(spec.step, 1.0) - 1e-9)), 1, 128);
        for (int i = 0; i < steps; ++i) {
            const Vec3 a = local.at(eighth(x * i / steps), 0, 0), b = local.at(eighth(x * (i + 1) / steps), y, eighth(z * (i + 1) / steps));
            Aabb box;
            box.add(a);
            box.add(b);
            if (const Vec3 s = box.size(); s.x > 0 && s.y > 0 && s.z > 0) out.push_back(make_box(box.min, box.max, spec.shader, spec.format));
        }
        break;
    }
    case ShapeKind::cylinder:
    case ShapeKind::cone: {
        std::vector<Vec3> points;
        for (int i = 0; i < sides; ++i) {
            Vec3 p = around(i, 0);
            p.z = spec.box.min.z;
            points.push_back(p);
            p.z = spec.box.max.z;
            if (spec.kind == ShapeKind::cylinder) points.push_back(p);
        }
        if (spec.kind == ShapeKind::cone) points.push_back({spec.box.center().x, spec.box.center().y, spec.box.max.z});
        hull_into(out, points, spec);
        break;
    }
    case ShapeKind::ball: {
        // Rings of points from the bottom to the top. Each side is flat.
        const int rings = std::clamp(sides / 2, 2, 8), across = std::clamp(sides, 4, 16);
        const Vec3 c = spec.box.center(), half = spec.box.size() * 0.5;
        std::vector<Vec3> points{{c.x, c.y, spec.box.min.z}, {c.x, c.y, spec.box.max.z}};
        for (int r = 1; r < rings; ++r) {
            const double up = std::numbers::pi * r / rings;
            for (int i = 0; i < across; ++i) {
                const double turn = 2 * std::numbers::pi * (i + 0.5) / across;
                points.push_back({c.x + std::sin(up) * std::cos(turn) * half.x, c.y + std::sin(up) * std::sin(turn) * half.y, c.z - std::cos(up) * half.z});
            }
        }
        hull_into(out, points, spec);
        break;
    }
    case ShapeKind::rock: {
        // Points in every direction, some nearer than others, on whole numbers.
        std::uint32_t state = spec.seed * 2654435761u + 12345u;
        const auto random = [&] { state ^= state << 13, state ^= state >> 17, state ^= state << 5; return (state >> 8) / 16777216.0; };
        const Vec3 c = spec.box.center(), half = spec.box.size() * 0.5;
        const int count = std::clamp(sides + 6, 10, 40);
        std::vector<Vec3> points;
        for (int i = 0; i < count; ++i) {
            const double up = 1 - 2 * (i + 0.5) / count, ring = std::sqrt(1 - up * up), turn = i * 2.39996 + random() * 0.9, far = 0.72 + 0.28 * random();
            // The foot is wide, so that it lies there and does not roll.
            const double low = up < -0.55 ? 1 : 0;
            const Vec3 p{c.x + std::cos(turn) * std::max(ring, low * 0.7) * far * half.x, c.y + std::sin(turn) * std::max(ring, low * 0.7) * far * half.y, low > 0 ? spec.box.min.z : c.z + up * far * half.z};
            points.push_back({std::round(p.x), std::round(p.y), std::round(p.z)});
        }
        hull_into(out, points, spec);
        break;
    }
    case ShapeKind::arch: {
        // Half a ring that stands on the ground and is open along the heading.
        const int pieces = std::clamp(sides / 2, 2, 32);
        const double wall = std::min({spec.wall, y / 2 - 1, z - 1});
        if (wall <= 0) return out;
        const auto ring = [&](int i, double inset, double depth) {
            const double angle = std::numbers::pi * i / pieces;
            return local.at(depth, eighth(y / 2 - std::cos(angle) * (y / 2 - inset)), eighth(std::sin(angle) * (z - inset)));
        };
        for (int i = 0; i < pieces; ++i) hull_into(out, {ring(i, 0, 0), ring(i + 1, 0, 0), ring(i, wall, 0), ring(i + 1, wall, 0), ring(i, 0, x), ring(i + 1, 0, x), ring(i, wall, x), ring(i + 1, wall, x)}, spec);
        break;
    }
    }
    return out;
}

// ---- Patches

namespace {

PatchPoint& at(Patch& p, int x, int y) { return p.points[static_cast<std::size_t>(x) * static_cast<std::size_t>(p.height) + static_cast<std::size_t>(y)]; }

Patch empty_patch(int width, int height, ShaderId shader) {
    Patch p;
    p.width = width;
    p.height = height;
    p.shader = shader;
    p.points.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    return p;
}

PatchPoint mix(const PatchPoint& a, const PatchPoint& b) { return {(a.position + b.position) * 0.5, (a.s + b.s) / 2, (a.t + b.t) / 2}; }

void swap_axes(Patch& patch) {
    Patch out = patch;
    out.width = patch.height;
    out.height = patch.width;
    for (int x = 0; x < patch.width; ++x) {
        for (int y = 0; y < patch.height; ++y) at(out, y, x) = patch.at(x, y);
    }
    patch = std::move(out);
}

bool closed(const Patch& p, PatchLines ends) {
    const int n = ends == PatchLines::columns ? p.height : p.width;
    for (int i = 0; i < n; ++i) {
        const Vec3 a = ends == PatchLines::columns ? p.at(0, i).position : p.at(i, 0).position;
        const Vec3 b = ends == PatchLines::columns ? p.at(p.width - 1, i).position : p.at(i, p.height - 1).position;
        if (!same_point(a, b)) return false;
    }
    return true;
}

} // namespace

Patch make_curve(CurveKind kind, const Aabb& box, Heading heading, ShaderId shader) {
    const Local local(box, heading);
    const double x = local.size.x, y = local.size.y, z = local.size.z;
    // Outlines seen from above, turning left so that the outside is the front.
    // The middle point of each three pulls the curve towards the corner.
    std::vector<std::array<double, 2>> line;
    switch (kind) {
    case CurveKind::sheet: {
        Patch p = empty_patch(3, 3, shader);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) at(p, i, j).position = local.at(x * i / 2, y * j / 2, z);
        }
        spread_texture(p, 64, 64);
        return p;
    }
    case CurveKind::pipe:
    case CurveKind::cone: line = {{1, 0.5}, {1, 1}, {0.5, 1}, {0, 1}, {0, 0.5}, {0, 0}, {0.5, 0}, {1, 0}, {1, 0.5}}; break;
    case CurveKind::quarter: line = {{1, 0}, {1, 1}, {0, 1}}; break;
    case CurveKind::end_cap: line = {{0, 0}, {1, 0}, {1, 0.5}, {1, 1}, {0, 1}}; break;
    }
    Patch p = empty_patch(static_cast<int>(line.size()), 3, shader);
    for (int i = 0; i < p.width; ++i) {
        const auto [u, v] = line[static_cast<std::size_t>(i)];
        for (int j = 0; j < 3; ++j) {
            const double keep = kind == CurveKind::cone ? 1 - j / 2.0 : 1;
            at(p, i, j).position = local.at((0.5 + (u - 0.5) * keep) * x, (0.5 + (v - 0.5) * keep) * y, z * j / 2);
        }
    }
    spread_texture(p, 64, 64);
    return p;
}

void transform(Patch& patch, const Transform& change) {
    for (PatchPoint& p : patch.points) p.position = tidy(change.apply(p.position));
    if (change.determinant() < 0) turn_inside_out(patch);
}

void turn_inside_out(Patch& patch) {
    // What is painted on the ground turns along.
    if (auto blend = blend_of(patch); blend && patch.height > 0) {
        for (std::size_t x = 0; x + static_cast<std::size_t>(patch.height) <= blend->on.size(); x += static_cast<std::size_t>(patch.height)) std::reverse(blend->on.begin() + static_cast<std::ptrdiff_t>(x), blend->on.begin() + static_cast<std::ptrdiff_t>(x) + patch.height);
        set_blend(patch, blend);
    }
    for (int x = 0; x < patch.width; ++x) std::reverse(&at(patch, x, 0), &at(patch, x, 0) + patch.height);
}

std::vector<Patch> make_caps(const Patch& patch) {
    std::vector<Patch> out;
    if (patch.width < 3 || patch.height < 3) return out;
    for (const bool top : {false, true}) {
        const int row = top ? patch.height - 1 : 0;
        // A fan from the middle: of the whole ring when it is closed, else of
        // the straight line between the two ends.
        const Vec3 first = patch.at(0, row).position, last = patch.at(patch.width - 1, row).position;
        Vec3 center = (first + last) * 0.5;
        if (same_point(first, last)) {
            Aabb box;
            for (int x = 0; x < patch.width; ++x) box.add(patch.at(x, row).position);
            center = box.center();
        }
        Patch cap = empty_patch(patch.width, 3, patch.shader);
        double reach = 0;
        for (int x = 0; x < patch.width; ++x) {
            const Vec3 edge = patch.at(x, row).position;
            reach = std::max(reach, length(edge - center));
            at(cap, x, 0).position = edge;
            at(cap, x, 1).position = (edge + center) * 0.5;
            at(cap, x, 2).position = center;
        }
        if (reach < 0.1) continue; // the tip of a cone
        if (!top) turn_inside_out(cap);
        // A flat picture, not one that runs around the fan.
        Vec3 normal;
        for (int x = 0; x + 1 < cap.width; ++x) normal = normal + cross(patch.at(x, row).position - center, patch.at(x + 1, row).position - center);
        normal = normalized(normal);
        const Vec3 u = std::abs(normal.z) > 0.7 ? Vec3{1, 0, 0} : normalized(cross({0, 0, 1}, normal)), v = cross(normal, u);
        for (PatchPoint& p : cap.points) p.s = dot(p.position, u) / 64, p.t = -dot(p.position, v) / 64;
        out.push_back(std::move(cap));
    }
    return out;
}

std::vector<Patch> thicken(const Patch& patch, double thickness) {
    std::vector<Patch> out;
    if (patch.width < 3 || patch.height < 3 || thickness == 0) return out;
    const bool ring = closed(patch, PatchLines::columns), tube = closed(patch, PatchLines::rows);
    Patch back = patch;
    const auto next = [](int i, int step, int n, bool around) { return around ? (i + step + n - 1) % (n - 1) : std::clamp(i + step, 0, n - 1); };
    for (int x = 0; x < patch.width; ++x) {
        for (int y = 0; y < patch.height; ++y) {
            const Vec3 dx = patch.at(next(x, 1, patch.width, ring), y).position - patch.at(next(x, -1, patch.width, ring), y).position;
            const Vec3 dy = patch.at(x, next(y, 1, patch.height, tube)).position - patch.at(x, next(y, -1, patch.height, tube)).position;
            at(back, x, y).position = tidy(patch.at(x, y).position - normalized(cross(dx, dy)) * thickness);
        }
    }
    // The edges between both sides, where the curve is open.
    const auto strip = [&](PatchLines along, int line, bool flip) {
        const int n = along == PatchLines::columns ? patch.height : patch.width;
        Patch s = empty_patch(n, 3, patch.shader);
        for (int i = 0; i < n; ++i) {
            const PatchPoint& a = along == PatchLines::columns ? patch.at(line, i) : patch.at(i, line);
            const PatchPoint& b = along == PatchLines::columns ? back.at(line, i) : back.at(i, line);
            at(s, i, 0) = a;
            at(s, i, 1) = mix(a, b);
            at(s, i, 2) = b;
        }
        if (flip) turn_inside_out(s);
        spread_texture(s, 64, 64);
        out.push_back(std::move(s));
    };
    if (!ring) strip(PatchLines::columns, 0, false), strip(PatchLines::columns, patch.width - 1, true);
    if (!tube) strip(PatchLines::rows, 0, true), strip(PatchLines::rows, patch.height - 1, false);
    turn_inside_out(back);
    out.insert(out.begin(), std::move(back));
    return out;
}

Status add_lines(Patch& patch, PatchLines which) {
    if ((which == PatchLines::columns ? patch.width : patch.height) + 2 > max_patch_size) return Error{ErrorCode::invalid_argument, "a patch can have at most 31 points in one direction.", "", "Use two patches beside each other."};
    if (which == PatchLines::rows) swap_axes(patch);
    // Split the last curve in two halves, which together have the same shape.
    Patch out = empty_patch(patch.width + 2, patch.height, patch.shader);
    out.extra = patch.extra, out.keys = patch.keys, out.comments = patch.comments;
    const int n = patch.width;
    for (int y = 0; y < patch.height; ++y) {
        for (int x = 0; x < n - 2; ++x) at(out, x, y) = patch.at(x, y);
        const PatchPoint a = patch.at(n - 3, y), b = patch.at(n - 2, y), c = patch.at(n - 1, y), ab = mix(a, b), bc = mix(b, c);
        at(out, n - 2, y) = ab;
        at(out, n - 1, y) = mix(ab, bc);
        at(out, n, y) = bc;
        at(out, n + 1, y) = c;
    }
    patch = std::move(out);
    if (which == PatchLines::rows) swap_axes(patch);
    return {};
}

Status remove_lines(Patch& patch, PatchLines which) {
    if ((which == PatchLines::columns ? patch.width : patch.height) <= 3) return Error{ErrorCode::invalid_argument, "a patch needs at least 3 points in each direction.", "", ""};
    if (which == PatchLines::rows) swap_axes(patch);
    Patch out = empty_patch(patch.width - 2, patch.height, patch.shader);
    out.extra = patch.extra, out.keys = patch.keys, out.comments = patch.comments;
    for (int y = 0; y < patch.height; ++y) {
        for (int x = 0; x < out.width - 1; ++x) at(out, x, y) = patch.at(x, y);
        at(out, out.width - 1, y) = patch.at(patch.width - 1, y); // the far end stays where it is
    }
    patch = std::move(out);
    if (which == PatchLines::rows) swap_axes(patch);
    return {};
}

void spread_texture(Patch& patch, double width, double height) {
    if (width == 0 || height == 0) return;
    // The longest line in each direction sets the scale for all.
    double wide = 0, high = 0;
    for (int x = 1; x < patch.width; ++x) {
        double most = 0;
        for (int y = 0; y < patch.height; ++y) most = std::max(most, length(patch.at(x, y).position - patch.at(x - 1, y).position));
        wide += most;
        for (int y = 0; y < patch.height; ++y) at(patch, x, y).s = wide / width;
    }
    for (int y = 1; y < patch.height; ++y) {
        double most = 0;
        for (int x = 0; x < patch.width; ++x) most = std::max(most, length(patch.at(x, y).position - patch.at(x, y - 1).position));
        high += most;
        for (int x = 0; x < patch.width; ++x) at(patch, x, y).t = -high / height;
    }
    for (int x = 0; x < patch.width; ++x) at(patch, x, 0).t = 0;
    for (int y = 0; y < patch.height; ++y) at(patch, 0, y).s = 0;
}

void fit_texture(Patch& patch, double repeat_x, double repeat_y) {
    if (patch.width < 2 || patch.height < 2) return;
    for (int x = 0; x < patch.width; ++x) {
        for (int y = 0; y < patch.height; ++y) at(patch, x, y).s = repeat_x * x / (patch.width - 1), at(patch, x, y).t = -repeat_y * y / (patch.height - 1);
    }
}

} // namespace spline
