#pragma once
// Makes new solids and curves, and cuts, joins and bends existing ones. All
// functions work on plain values. MapEdit puts the results into a map.
#include "map/brush_geometry.h"
#include "core/result.h"

#include <span>

namespace spline {

enum class ShapeKind { block, room, ramp, stairs, cylinder, cone, arch, ball, rock };
enum class CurveKind { sheet, pipe, quarter, end_cap, cone };

// Which way ramps and stairs go up, and which way an arch or quarter faces.
enum class Heading { east, north, west, south };

struct ShapeSpec {
    ShapeKind kind = ShapeKind::block;
    Aabb box; // of the solid. For a room, of the space inside.
    Heading heading = Heading::east;
    int sides = 16;    // of cylinders, cones and arches
    unsigned seed = 1; // of rocks
    double wall = 16;  // thickness for rooms and arches
    double step = 16;  // height of one stair. Players climb at most 18, see STEPSIZE in bg_public.h.
    ShaderId shader = 0, floor = 0, ceiling = 0; // floor and ceiling only for rooms
    ShaderId hidden = 0; // for surfaces that nobody sees, such as the outside of a room
    FaceFormat format = FaceFormat::quake;
};
// Empty when the box has no volume.
std::vector<Brush> make_shape(const ShapeSpec& spec);

// ---- Brushes

// The smallest solid around these points. Nothing when they are all on one plane.
std::optional<Brush> make_hull(std::span<const Vec3> points, ShaderId shader, FaceFormat format);

// Every corner once.
std::vector<Vec3> corners_of(const BrushShape& shape);

// With lock the texture moves along with the surface.
void transform(Brush& brush, const Transform& change, bool lock);

// The part behind the plane, closed with this shader. Nothing when no part is there.
std::optional<Brush> cut(const Brush& brush, const Plane& plane, ShaderId shader);

// What is left of a brush when another one is taken out of it. Gives the brush
// itself back when they do not touch.
std::vector<Brush> subtract(const Brush& brush, const Brush& hole, ShaderId shader);
bool overlap(const Brush& a, const Brush& b);

// Walls along the sides of a solid. The new inner sides get the texture of the outer ones.
Result<std::vector<Brush>> hollow(const Brush& brush, double thickness);

// One brush in place of several. An error when they are not convex together.
Result<Brush> merge(std::span<const Brush* const> brushes);

// Moves one side along its normal. Outwards is positive.
Status move_side(Brush& brush, std::size_t side, double distance, bool lock);

// Moves these corners, and makes new sides where the old ones would bend.
Status move_corners(Brush& brush, std::span<const Vec3> corners, Vec3 offset, bool lock);

// Removes sides that touch nothing. False when no solid is left.
bool remove_unused_sides(Brush& brush);

double volume(const BrushShape& shape);

// ---- Patches

Patch make_curve(CurveKind kind, const Aabb& box, Heading heading, ShaderId shader);
void transform(Patch& patch, const Transform& change);
void turn_inside_out(Patch& patch);
// Closes the open ends of a curve with flat patches.
std::vector<Patch> make_caps(const Patch& patch);
// The other side and the edges, so that a curve becomes a thick wall.
std::vector<Patch> thicken(const Patch& patch, double thickness);
enum class PatchLines { columns, rows };
Status add_lines(Patch& patch, PatchLines which);    // two more, without changing the shape
Status remove_lines(Patch& patch, PatchLines which); // two fewer, at the end
// The same texture size everywhere. Size of one repeat in units.
void spread_texture(Patch& patch, double width, double height);
void fit_texture(Patch& patch, double repeat_x, double repeat_y);

constexpr int max_patch_size = 31; // odd sizes up to MAX_PATCH_SIZE 32 in qfiles.h

} // namespace spline
