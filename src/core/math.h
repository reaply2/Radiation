#pragma once
// Small math types. Map geometry uses double, because ET maps span 64k units
// and brush planes are rebuilt from three points many times.
#include <array>
#include <cmath>
#include <limits>

namespace spline {

struct Vec3 {
    double x = 0, y = 0, z = 0;

    constexpr double& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    constexpr double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
    friend constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend constexpr Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
    friend constexpr Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
    friend constexpr Vec3 operator*(double s, Vec3 a) { return a * s; }
    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
};

constexpr double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline bool is_finite(Vec3 a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

// Returns the zero vector when the input has no usable direction.
inline Vec3 normalized(Vec3 a) {
    const double len = length(a);
    return len > 0 && std::isfinite(len) ? a * (1.0 / len) : Vec3{};
}

// Points p on the plane satisfy dot(normal, p) == dist.
struct Plane {
    Vec3 normal;
    double dist = 0;

    double distance_to(Vec3 p) const { return dot(normal, p) - dist; }
    bool valid() const { return dot(normal, normal) > 0.5; }

    // Same winding as the .map format: clockwise points seen from outside, so
    // the normal points out of the brush (q3map2 map.cpp, MapPlaneFromPoints).
    static Plane from_points(Vec3 a, Vec3 b, Vec3 c) {
        const Vec3 n = normalized(cross(c - a, b - a));
        return {n, dot(a, n)};
    }
};

struct Aabb {
    static constexpr double inf = std::numeric_limits<double>::infinity();
    Vec3 min{inf, inf, inf};
    Vec3 max{-inf, -inf, -inf};

    bool empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }
    Vec3 size() const { return empty() ? Vec3{} : max - min; }
    Vec3 center() const { return empty() ? Vec3{} : (min + max) * 0.5; }
    void add(Vec3 p) {
        for (int i = 0; i < 3; ++i) {
            if (p[i] < min[i]) min[i] = p[i];
            if (p[i] > max[i]) max[i] = p[i];
        }
    }
    void add(const Aabb& b) {
        if (!b.empty()) {
            add(b.min);
            add(b.max);
        }
    }
    bool intersects(const Aabb& b) const {
        return !empty() && !b.empty() && min.x <= b.max.x && max.x >= b.min.x && min.y <= b.max.y &&
               max.y >= b.min.y && min.z <= b.max.z && max.z >= b.min.z;
    }
};

// Rotation and scale in rows, then the position.
struct Transform {
    std::array<std::array<double, 3>, 3> rows{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Vec3 origin;

    Vec3 apply(Vec3 p) const { return direction(p) + origin; }
    Vec3 direction(Vec3 d) const {
        return {rows[0][0] * d.x + rows[0][1] * d.y + rows[0][2] * d.z, rows[1][0] * d.x + rows[1][1] * d.y + rows[1][2] * d.z,
                rows[2][0] * d.x + rows[2][1] * d.y + rows[2][2] * d.z};
    }
    Vec3 column(std::size_t i) const { return {rows[0][i], rows[1][i], rows[2][i]}; }
    double determinant() const { return dot(column(0), cross(column(1), column(2))); }

    static Transform move(Vec3 offset) {
        Transform t;
        t.origin = offset;
        return t;
    }
    static Transform scale(Vec3 factor, Vec3 center) {
        Transform t;
        for (std::size_t i = 0; i < 3; ++i) t.rows[i][i] = factor[static_cast<int>(i)];
        t.origin = center - t.direction(center);
        return t;
    }
    // Counter-clockwise when the axis points at you. Quarter turns are exact.
    static Transform rotate(Vec3 axis, double degrees, Vec3 center) {
        const Vec3 a = normalized(axis);
        const double turn = std::remainder(degrees, 360.0), angle = turn * 3.14159265358979323846 / 180;
        const double s = turn == 90 ? 1 : turn == -90 ? -1 : std::abs(turn) == 180 ? 0 : std::sin(angle);
        const double c = std::abs(turn) == 90 ? 0 : std::abs(turn) == 180 ? -1 : std::cos(angle);
        const double k = 1 - c;
        Transform t;
        t.rows = {{{c + a.x * a.x * k, a.x * a.y * k - a.z * s, a.x * a.z * k + a.y * s},
                   {a.y * a.x * k + a.z * s, c + a.y * a.y * k, a.y * a.z * k - a.x * s},
                   {a.z * a.x * k - a.y * s, a.z * a.y * k + a.x * s, c + a.z * a.z * k}}};
        t.origin = center - t.direction(center);
        return t;
    }
};

} // namespace spline
