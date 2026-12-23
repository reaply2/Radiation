#include "map/brush_geometry.h"

#include <algorithm>
#include <cmath>

namespace spline {
namespace {

constexpr double epsilon = 0.01;
constexpr double huge = max_world * 4; // larger than any legal brush, so open brushes reach it

std::vector<Vec3> base_polygon(const Plane& plane) {
    const Vec3 n = plane.normal;
    const Vec3 up = std::abs(n.z) < 0.7 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    const Vec3 right = normalized(cross(up, n));
    const Vec3 top = cross(n, right);
    const Vec3 center = n * plane.dist;
    const Vec3 r = right * (huge * 2), t = top * (huge * 2);
    return {center - r + t, center + r + t, center + r - t, center - r - t};
}

// Keeps the part behind the plane. Both buffers are reused by the caller.
void clip(std::vector<Vec3>& polygon, const Plane& plane, std::vector<Vec3>& scratch) {
    scratch.clear();
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec3 a = polygon[i], b = polygon[(i + 1) % polygon.size()];
        const double da = plane.distance_to(a), db = plane.distance_to(b);
        if (da <= epsilon) scratch.push_back(a);
        if ((da > epsilon && db < -epsilon) || (da < -epsilon && db > epsilon)) {
            scratch.push_back(a + (b - a) * (da / (da - db)));
        }
    }
    if (scratch.size() < 3) scratch.clear();
    polygon.swap(scratch);
}

} // namespace

const char* to_string(BrushProblem problem) {
    switch (problem) {
    case BrushProblem::none: return "none";
    case BrushProblem::bad_plane: return "bad_plane";
    case BrushProblem::open: return "open";
    case BrushProblem::empty: return "empty";
    case BrushProblem::unused_side: return "unused_side";
    }
    return "none";
}

BrushShape build_shape(const Brush& brush) {
    BrushShape shape;
    shape.sides.resize(brush.faces.size());
    std::vector<Plane> planes;
    planes.reserve(brush.faces.size());
    for (const Face& face : brush.faces) {
        planes.push_back(face.plane());
        if (!planes.back().valid()) {
            shape.problem = BrushProblem::bad_plane;
            return shape;
        }
    }
    std::vector<Vec3> scratch;
    std::size_t used = 0;
    for (std::size_t i = 0; i < planes.size(); ++i) {
        // Of two equal planes only the first counts.
        const bool repeated = std::any_of(planes.begin(), planes.begin() + static_cast<std::ptrdiff_t>(i), [&](const Plane& p) {
            return dot(p.normal, planes[i].normal) > 1 - 1e-9 && std::abs(p.dist - planes[i].dist) < epsilon;
        });
        if (repeated) continue;
        std::vector<Vec3> polygon = base_polygon(planes[i]);
        for (std::size_t j = 0; j < planes.size() && !polygon.empty(); ++j) {
            if (j != i && !(dot(planes[j].normal, planes[i].normal) > 1 - 1e-9 && std::abs(planes[j].dist - planes[i].dist) < epsilon)) {
                clip(polygon, planes[j], scratch);
            }
        }
        for (const Vec3& p : polygon) shape.bounds.add(p);
        used += !polygon.empty();
        shape.sides[i] = std::move(polygon);
    }
    const auto outside = [](Vec3 p) { return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) > max_world * 2; };
    if (used == 0) shape.problem = BrushProblem::empty;
    else if (outside(shape.bounds.min) || outside(shape.bounds.max)) shape.problem = BrushProblem::open;
    else if (used < 4) shape.problem = BrushProblem::empty;
    else if (used < planes.size()) shape.problem = BrushProblem::unused_side;
    return shape;
}

Aabb bounds_of(const Primitive& primitive) {
    if (const Brush* brush = primitive.brush()) {
        const BrushShape shape = build_shape(*brush);
        return shape.usable() ? shape.bounds : Aabb{};
    }
    Aabb bounds;
    if (const Patch* patch = primitive.patch()) {
        for (const PatchPoint& p : patch->points) bounds.add(p.position);
    }
    return bounds;
}

Face make_face(Vec3 a, Vec3 b, Vec3 c, ShaderId shader, FaceFormat format) {
    Face face;
    face.points = {a, b, c};
    face.shader = shader;
    if (format == FaceFormat::quake) {
        face.tex = {0, 0, 0, 0.5, 0.5};
    } else if (format == FaceFormat::brush_primitives) {
        face.tex = {1.0 / 64, 0, 0, 0, 1.0 / 64, 0}; // a 128 pixel texture at scale 0.5
    } else {
        const Vec3 n = face.plane().normal;
        const double x = std::abs(n.x), y = std::abs(n.y), z = std::abs(n.z);
        const Vec3 s = x > y && x > z ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
        const Vec3 t = z >= x && z >= y ? Vec3{0, -1, 0} : Vec3{0, 0, -1};
        face.tex = {s.x, s.y, s.z, 0, t.x, t.y, t.z, 0, 0, 0.5, 0.5};
    }
    return face;
}

Brush make_box(Vec3 min, Vec3 max, ShaderId shader, FaceFormat format) {
    Brush brush;
    brush.format = format;
    for (int axis = 0; axis < 3; ++axis) {
        for (const bool positive : {true, false}) {
            const Vec3 a = positive ? max : min;
            Vec3 u = a, v = a;
            u[(axis + 1) % 3] += 64;
            v[(axis + 2) % 3] += 64;
            brush.faces.push_back(positive ? make_face(a, v, u, shader, format) : make_face(a, u, v, shader, format));
        }
    }
    return brush;
}

} // namespace spline
