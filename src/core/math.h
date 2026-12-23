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

} // namespace spline
