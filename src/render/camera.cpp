#include "render/camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spline {
namespace {

constexpr double radians = std::numbers::pi / 180;
constexpr double near_distance = 1;
constexpr double flat_depth = 262144; // flat views show everything within this distance

void set_row(std::array<float, 16>& m, std::size_t row, Vec3 v, double w) {
    m[row] = static_cast<float>(v.x);
    m[4 + row] = static_cast<float>(v.y);
    m[8 + row] = static_cast<float>(v.z);
    m[12 + row] = static_cast<float>(w);
}

Plane plane_through(Vec3 point, Vec3 outward) {
    const Vec3 n = normalized(outward);
    return {n, dot(n, point)};
}

void flat_axes(ViewKind kind, Vec3& right, Vec3& up) {
    right = kind == ViewKind::side ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
    up = kind == ViewKind::top ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
}

} // namespace

Vec3 Camera::forward() const { return {std::cos(pitch * radians) * std::cos(yaw * radians), std::cos(pitch * radians) * std::sin(yaw * radians), std::sin(pitch * radians)}; }
Vec3 Camera::right() const { return {std::sin(yaw * radians), -std::cos(yaw * radians), 0}; }

void Camera::turn(double yaw_change, double pitch_change) {
    yaw = std::remainder(yaw + yaw_change, 360);
    pitch = std::clamp(pitch + pitch_change, -89.0, 89.0);
}

void Camera::orbit(Vec3 target, double yaw_change, double pitch_change) {
    // Keep the target at the same place on the screen.
    const Vec3 offset = target - position, f = forward(), r = right(), u = cross(r, f);
    const double along = dot(offset, f), aside = dot(offset, r), above = dot(offset, u);
    turn(yaw_change, pitch_change);
    const Vec3 f2 = forward(), r2 = right(), u2 = cross(r2, f2);
    position = target - f2 * along - r2 * aside - u2 * above;
}

void Camera::look_at(Vec3 target) {
    const Vec3 d = target - position;
    if (length(d) < 1e-6) return;
    pitch = std::clamp(std::atan2(d.z, std::hypot(d.x, d.y)) / radians, -89.0, 89.0);
    if (std::hypot(d.x, d.y) > 1e-6) yaw = std::atan2(d.y, d.x) / radians;
}

void Camera::frame(const Aabb& box, double aspect) {
    if (box.empty()) return;
    const double radius = std::max(length(box.size()) / 2, 16.0);
    const double half = std::atan(std::tan(fov * radians / 2) * std::min(1.0, aspect));
    position = box.center() - forward() * (radius / std::sin(half) * 1.05);
}

View Camera::view(int width, int height) const {
    View v;
    v.width = std::max(width, 1);
    v.height = std::max(height, 1);
    v.eye = position;
    v.forward = forward();
    v.right = right();
    v.up = cross(v.right, v.forward);
    v.scale = std::tan(fov * radians / 2);
    const double aspect = static_cast<double>(v.width) / v.height, sx = 1 / (v.scale * aspect), sy = 1 / v.scale;
    set_row(v.matrix, 0, v.right * sx, -dot(v.right, position) * sx);
    set_row(v.matrix, 1, v.up * sy, -dot(v.up, position) * sy);
    set_row(v.matrix, 2, {}, near_distance);
    set_row(v.matrix, 3, v.forward, -dot(v.forward, position));
    const double half_x = v.scale * aspect;
    v.frustum.planes[0] = plane_through(position, v.right - v.forward * half_x);
    v.frustum.planes[1] = plane_through(position, -v.right - v.forward * half_x);
    v.frustum.planes[2] = plane_through(position, v.up - v.forward * v.scale);
    v.frustum.planes[3] = plane_through(position, -v.up - v.forward * v.scale);
    v.frustum.planes[4] = plane_through(position + v.forward * near_distance, -v.forward);
    v.frustum.count = 5;
    return v;
}

void FlatCamera::pan(double pixels_x, double pixels_y) {
    Vec3 right, up;
    flat_axes(kind, right, up);
    center = center - right * (pixels_x * units_per_pixel) + up * (pixels_y * units_per_pixel);
}

void FlatCamera::zoom(double factor, double pixel_x, double pixel_y, int width, int height) {
    const double before = units_per_pixel;
    units_per_pixel = std::clamp(units_per_pixel * factor, 1.0 / 64, 512.0);
    Vec3 right, up;
    flat_axes(kind, right, up);
    const double change = before - units_per_pixel;
    center = center + right * ((pixel_x - width / 2.0) * change) - up * ((pixel_y - height / 2.0) * change);
}

void FlatCamera::frame(const Aabb& box, int width, int height) {
    if (box.empty()) return;
    Vec3 right, up;
    flat_axes(kind, right, up);
    center = box.center();
    units_per_pixel = std::clamp(1.1 * std::max({dot(box.size(), right) / std::max(width, 1), dot(box.size(), up) / std::max(height, 1), 0.05}), 1.0 / 64, 512.0);
}

View FlatCamera::view(int width, int height) const {
    View v;
    v.kind = kind;
    v.width = std::max(width, 1);
    v.height = std::max(height, 1);
    v.scale = units_per_pixel;
    flat_axes(kind, v.right, v.up);
    v.forward = cross(v.up, v.right);
    v.center = center;
    v.eye = center - v.forward * flat_depth;
    const double half_x = v.width * units_per_pixel / 2, half_y = v.height * units_per_pixel / 2;
    set_row(v.matrix, 0, v.right * (1 / half_x), -dot(v.right, center) / half_x);
    set_row(v.matrix, 1, v.up * (1 / half_y), -dot(v.up, center) / half_y);
    set_row(v.matrix, 2, v.forward * (-0.5 / flat_depth), 0.5 + dot(v.forward, center) * 0.5 / flat_depth);
    set_row(v.matrix, 3, {}, 1);
    v.frustum.planes[0] = plane_through(center + v.right * half_x, v.right);
    v.frustum.planes[1] = plane_through(center - v.right * half_x, -v.right);
    v.frustum.planes[2] = plane_through(center + v.up * half_y, v.up);
    v.frustum.planes[3] = plane_through(center - v.up * half_y, -v.up);
    v.frustum.count = 4;
    return v;
}

Ray View::ray(double pixel_x, double pixel_y) const {
    const double x = pixel_x - width / 2.0, y = height / 2.0 - pixel_y;
    if (kind != ViewKind::perspective) return {eye + right * (x * scale) + up * (y * scale), forward};
    const double unit = 2 * scale / height;
    return {eye, normalized(forward + right * (x * unit) + up * (y * unit))};
}

bool View::project(Vec3 point, double& pixel_x, double& pixel_y) const {
    const Vec3 offset = point - eye;
    double x = dot(offset, right), y = dot(offset, up);
    if (kind == ViewKind::perspective) {
        const double depth = dot(offset, forward);
        if (depth < near_distance) return false;
        const double unit = 2 * scale / height * depth;
        x /= unit, y /= unit;
    } else {
        x /= scale, y /= scale;
    }
    pixel_x = width / 2.0 + x;
    pixel_y = height / 2.0 - y;
    return true;
}

} // namespace spline
