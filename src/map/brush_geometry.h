#pragma once
// Turns brush planes into polygons.
#include "map/document.h"

namespace spline {

enum class BrushProblem {
    none,
    bad_plane, // the three points of a side are on one line
    open,      // the sides do not enclose a finite space
    empty,     // the sides leave no space at all
    unused_side, // a side touches nothing. The brush still works.
};
const char* to_string(BrushProblem problem);

struct BrushShape {
    std::vector<std::vector<Vec3>> sides; // one polygon per face, empty when unused
    Aabb bounds;
    BrushProblem problem = BrushProblem::none;

    bool usable() const { return problem == BrushProblem::none || problem == BrushProblem::unused_side; }
};

BrushShape build_shape(const Brush& brush);

Aabb bounds_of(const Primitive& primitive); // empty when the block has no usable shape

// Points in the order the format needs, so the normal faces out.
Brush make_box(Vec3 min, Vec3 max, ShaderId shader, FaceFormat format = FaceFormat::quake);
// A side with default texture alignment.
Face make_face(Vec3 a, Vec3 b, Vec3 c, ShaderId shader, FaceFormat format);

constexpr double max_world = 65536; // MAX_WORLD_COORD / 2 in q3map2.h

} // namespace spline
