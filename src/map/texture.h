#pragma once
// Moves, turns, fits and carries textures over surfaces. Every map format goes
// through TextureProjection, so the tools work the same for all of them.
#include "map/brush_geometry.h"
#include "map/mesh.h"

#include <span>

namespace spline {

struct TextureSize { // in pixels
    double width = 128, height = 128;
};

// Gives a side this projection. The old quake format cannot store a sheared
// texture, so there the anchor, a point on the side, is what stays exact.
// From the classic format, with the texture in exactly the same place.
void to_valve220(Face& face);
void set_projection(Face& face, FaceFormat format, const TextureProjection& projection, Vec3 anchor);

// The projection that shows the same picture on a surface that was moved.
TextureProjection moved(const TextureProjection& projection, const Transform& transform);

using Polygon = std::span<const Vec3>; // the outline of the side

void reset_texture(Face& face, FaceFormat format, TextureSize size, double scale = 0.5);
void fit_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, double repeat_x = 1, double repeat_y = 1);
void shift_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, double pixels_x, double pixels_y);
void turn_texture(Face& face, FaceFormat format, Polygon outline, double degrees);               // around the middle
void scale_texture(Face& face, FaceFormat format, Polygon outline, double factor_x, double factor_y); // around the middle, negative mirrors
enum class TextureEdge { left, right, top, bottom, middle };
void align_texture(Face& face, FaceFormat format, Polygon outline, TextureSize size, TextureEdge edge);
// Continues the texture of one side around the corner to the other.
void wrap_texture(const Face& from, Face& to, FaceFormat format, Polygon outline);

// The outline in texture repeats, for the texture panel. Same order as the outline.
std::vector<std::array<double, 2>> texture_outline(const Face& face, FaceFormat format, Polygon outline, TextureSize size);

} // namespace spline
