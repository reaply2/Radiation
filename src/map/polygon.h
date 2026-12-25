#pragma once
// Flat shapes seen from above, such as the outline of a house.
#include <optional>
#include <vector>

namespace spline {

struct Flat { double x = 0, y = 0; friend bool operator==(Flat, Flat) = default; };
using Ring = std::vector<Flat>; // without the first point again at the end

double area_of(const Ring& ring);              // positive when it turns to the left
bool contains(const Ring& ring, Flat p);
bool contains(const std::vector<Ring>& shape, Flat p); // the first is the outside, the others are holes
// Leaves out points that change the shape by less than this, and those on a line.
Ring simplified(const Ring& ring, double tolerance);
Ring hull_of(std::vector<Flat> points);        // turns to the left
Ring clipped(const Ring& convex, double x0, double y0, double x1, double y1);
// The shape as convex pieces that turn to the left and do not overlap. The points
// should be whole numbers. Nothing when the outline crosses itself badly.
std::vector<Ring> convex_parts(const std::vector<Ring>& shape);
// The ring moved inwards by this. Nothing when it is too narrow for that.
std::optional<Ring> inset(const Ring& ring, double distance);
struct FlatBox { Flat corners[4]; double length = 0, width = 0; }; // the first side is a long one
FlatBox smallest_box(const Ring& ring);

} // namespace spline
