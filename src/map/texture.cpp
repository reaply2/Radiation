#include "map/texture.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

int main_axis(Vec3 v) { return v.x != 0 ? 0 : v.y != 0 ? 1 : 2; }

Vec3 middle(Polygon outline, const Face& face) {
    Aabb box;
    for (const Vec3& p : outline) box.add(p);
    return box.empty() ? face.points[0] : box.center();
}

struct Range {
    double low = Aabb::inf, high = -Aabb::inf;
    void add(double v) { low = std::min(low, v), high = std::max(high, v); }
    double size() const { return high - low; }
};

// The part of an axis that can be seen on the surface. The rest only shifts.
void flatten(Vec3& axis, double& offset, const Plane& plane) {
    const double off = dot(axis, plane.normal);
    axis = axis - plane.normal * off;
    offset += off * plane.dist;
}

Vec3 transposed_inverse(const Transform& t, Vec3 v) {
    // The rows of the inverse transpose are cross products of the columns.
    const Vec3 a = t.column(0), b = t.column(1), c = t.column(2);
    const double det = t.determinant();
    if (std::abs(det) < 1e-12) return v;
    return (cross(b, c) * v.x + cross(c, a) * v.y + cross(a, b) * v.z) * (1 / det);
}

} // namespace

void set_projection(Face& face, FaceFormat format, const TextureProjection& wanted, Vec3 anchor) {
    const Plane plane = face.plane();
    const double u = dot(wanted.s, anchor) + wanted.s0, v = dot(wanted.t, anchor) + wanted.t0;
    TextureProjection p = wanted;
    if (format == FaceFormat::brush_primitives) {
        flatten(p.s, p.s0, plane);
        flatten(p.t, p.t0, plane);
        // Read the two base axes back from the function that defines them.
        Face base = face;
        base.tex = {1, 0, 0, 0, 1, 0};
        const TextureProjection axes = texture_projection(base, format);
        face.tex = {dot(p.s, axes.s), dot(p.s, axes.t), p.s0, dot(p.t, axes.s), dot(p.t, axes.t), p.t0};
        return;
    }
    if (format == FaceFormat::valve220) {
        flatten(p.s, p.s0, plane);
        flatten(p.t, p.t0, plane);
        const double ls = length(p.s), lt = length(p.t);
        if (ls < 1e-9 || lt < 1e-9) return;
        const Vec3 s = p.s * (1 / ls), t = p.t * (1 / lt);
        face.tex = {s.x, s.y, s.z, p.s0, t.x, t.y, t.z, p.t0, 0, 1 / ls, 1 / lt};
        return;
    }
    Face base = face;
    base.tex = {0, 0, 0, 1, 1};
    const TextureProjection axes = texture_projection(base, format);
    const int sv = main_axis(axes.s), tv = main_axis(axes.t), off = 3 - sv - tv;
    // Slide both axes along the normal until they lie in the plane that the
    // format projects from. On the surface nothing changes.
    for (Vec3* axis : {&p.s, &p.t}) *axis = *axis - plane.normal * ((*axis)[off] / plane.normal[off]);
    const double flip_s = axes.s[sv], flip_t = axes.t[tv];
    const double size = std::hypot(p.s[sv], p.s[tv]);
    if (size < 1e-9) return;
    const double angle = std::atan2(flip_s * p.s[tv], flip_s * p.s[sv]);
    const double along = p.t[sv] * (-flip_t * std::sin(angle)) + p.t[tv] * (flip_t * std::cos(angle));
    double degrees = angle * 180 / std::numbers::pi;
    if (std::abs(degrees - std::round(degrees)) < 1e-6) degrees = std::round(degrees) + 0.0;
    const auto tidy = [](double x) { return std::abs(x - std::round(x * 1024) / 1024) < 1e-9 ? std::round(x * 1024) / 1024 : x; };
    face.tex = {0, 0, degrees, tidy(1 / size), tidy(std::abs(along) < 1e-9 ? 1 / size : 1 / along)};
    const TextureProjection now = texture_projection(face, format);
    face.tex[0] = tidy(u - dot(now.s, anchor));
    face.tex[1] = tidy(v - dot(now.t, anchor));
}

void to_valve220(Face& face) {
    const TextureProjection p = texture_projection(face, FaceFormat::quake);
    // The classic axes are never without length, because a scale of 0 counts as 1.
    // They stay as they are and not flat on the side, so the numbers of a straight wall stay short.
    const double s = 1 / length(p.s), t = 1 / length(p.t);
    face.tex = {p.s.x * s + 0.0, p.s.y * s + 0.0, p.s.z * s + 0.0, p.s0, p.t.x * t + 0.0, p.t.y * t + 0.0, p.t.z * t + 0.0, p.t0, 0, s, t};
}

TextureProjection moved(const TextureProjection& p, const Transform& transform) {
    TextureProjection out = p;
    out.s = transposed_inverse(transform, p.s);
    out.t = transposed_inverse(transform, p.t);
    out.s0 = p.s0 - dot(out.s, transform.origin);
    out.t0 = p.t0 - dot(out.t, transform.origin);
    return out;
}

void reset_texture(Face& face, FaceFormat format, TextureSize size, double scale) {
    const Face plain = make_face(face.points[0], face.points[1], face.points[2], face.shader, format);
    face.tex = plain.tex;
    if (format == FaceFormat::quake) face.tex[3] = face.tex[4] = scale;
    else if (format == FaceFormat::valve220) face.tex[9] = face.tex[10] = scale;
    else face.tex[0] = 1 / (size.width * scale), face.tex[4] = 1 / (size.height * scale);
}

void fit_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, double repeat_x, double repeat_y) {
    TextureProjection p = texture_projection(face, format);
    Range s, t;
    for (const Vec3& v : outline) s.add(dot(p.s, v)), t.add(dot(p.t, v));
    if (!(s.size() > 1e-9) || !(t.size() > 1e-9)) return;
    const double wide = repeat_x * (p.in_pixels ? size.width : 1), high = repeat_y * (p.in_pixels ? size.height : 1);
    p.s = p.s * (wide / s.size());
    p.t = p.t * (high / t.size());
    p.s0 = -s.low * wide / s.size();
    p.t0 = -t.low * high / t.size();
    set_projection(face, format, p, middle(outline, face));
}

void shift_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, double x, double y) {
    TextureProjection p = texture_projection(face, format);
    p.s0 += p.in_pixels ? x : x / size.width;
    p.t0 += p.in_pixels ? y : y / size.height;
    set_projection(face, format, p, middle(outline, face));
}

void turn_texture(Face& face, FaceFormat format, Polygon outline, double degrees) {
    const Vec3 center = middle(outline, face);
    const Transform turn = Transform::rotate(face.plane().normal, degrees, center);
    set_projection(face, format, moved(texture_projection(face, format), turn), center);
}

void scale_texture(Face& face, FaceFormat format, Polygon outline, double x, double y) {
    if (x == 0 || y == 0) return;
    const Vec3 center = middle(outline, face);
    TextureProjection p = texture_projection(face, format);
    const double u = dot(p.s, center) + p.s0, v = dot(p.t, center) + p.t0;
    p.s = p.s * (1 / x);
    p.t = p.t * (1 / y);
    p.s0 = u - dot(p.s, center);
    p.t0 = v - dot(p.t, center);
    set_projection(face, format, p, center);
}

void align_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, TextureEdge edge) {
    TextureProjection p = texture_projection(face, format);
    Range s, t;
    for (const Vec3& v : outline) s.add(dot(p.s, v) + p.s0), t.add(dot(p.t, v) + p.t0);
    if (s.size() < 0 || t.size() < 0) return;
    const double wide = p.in_pixels ? size.width : 1, high = p.in_pixels ? size.height : 1;
    // Move by less than one repeat, so that the numbers stay small.
    const auto to_edge = [](double at, double repeat) { return std::round(at / repeat) * repeat - at; };
    switch (edge) {
    case TextureEdge::left: p.s0 += to_edge(s.low, wide); break;
    case TextureEdge::right: p.s0 += to_edge(s.high, wide); break;
    case TextureEdge::top: p.t0 += to_edge(t.low, high); break;
    case TextureEdge::bottom: p.t0 += to_edge(t.high, high); break;
    case TextureEdge::middle:
        p.s0 += to_edge((s.low + s.high - wide) / 2, wide);
        p.t0 += to_edge((t.low + t.high - high) / 2, high);
        break;
    }
    set_projection(face, format, p, middle(outline, face));
}

void wrap_texture(const Face& from, Face& to, FaceFormat format, Polygon outline) {
    const Plane a = from.plane(), b = to.plane();
    TextureProjection p = texture_projection(from, format);
    const Vec3 edge = cross(a.normal, b.normal);
    const double sine = length(edge);
    if (sine > 1e-6) {
        flatten(p.s, p.s0, a);
        flatten(p.t, p.t0, a);
        // A point on both planes, and the turn around their common line.
        const Vec3 on_both = (cross(b.normal, edge) * a.dist + cross(edge, a.normal) * b.dist) * (1 / (sine * sine));
        const double degrees = std::atan2(sine, dot(a.normal, b.normal)) * 180 / std::numbers::pi;
        p = moved(p, Transform::rotate(edge, degrees, on_both));
    }
    set_projection(to, format, p, middle(outline, to));
}

std::vector<std::array<double, 2>> texture_outline(const Face& face, FaceFormat format, Polygon outline, TextureSize size) {
    const TextureProjection p = texture_projection(face, format);
    std::vector<std::array<double, 2>> out;
    for (const Vec3& v : outline) {
        out.push_back({(dot(p.s, v) + p.s0) / (p.in_pixels ? size.width : 1), (dot(p.t, v) + p.t0) / (p.in_pixels ? size.height : 1)});
    }
    return out;
}

} // namespace spline
