#pragma once
// Cameras and the math between the screen and the map. No OpenGL calls here.
#include "map/bvh.h"

#include <array>

namespace spline {

enum class ViewKind { perspective, top, front, side };

// What one picture shows. Depth is reversed: near is 1 and far is 0.
struct View {
    std::array<float, 16> matrix{}; // map to clip space, column by column
    Vec3 eye, forward, right, up;
    Vec3 center; // flat views only
    ViewKind kind = ViewKind::perspective;
    int width = 1, height = 1;
    double scale = 1; // tangent of half the vertical angle, or units per pixel in a flat view
    Frustum frustum;

    Ray ray(double pixel_x, double pixel_y) const; // from the top left
    // False when the point is behind the camera.
    bool project(Vec3 point, double& pixel_x, double& pixel_y) const;
};

struct Camera {
    Vec3 position{-512, -512, 384};
    double yaw = 45, pitch = -25; // degrees. Positive pitch looks up
    double fov = 75;              // vertical, degrees

    Vec3 forward() const;
    Vec3 right() const;
    void turn(double yaw_change, double pitch_change);
    void orbit(Vec3 target, double yaw_change, double pitch_change);
    void look_at(Vec3 target);
    // Backs off along the current direction until the box fits.
    void frame(const Aabb& box, double aspect);
    View view(int width, int height) const;
};

struct FlatCamera {
    ViewKind kind = ViewKind::top;
    Vec3 center;
    double units_per_pixel = 2;

    void pan(double pixels_x, double pixels_y);
    void zoom(double factor, double pixel_x, double pixel_y, int width, int height); // keeps the point under the mouse
    void frame(const Aabb& box, int width, int height);
    View view(int width, int height) const;
};

} // namespace spline
