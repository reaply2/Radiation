#pragma once
// Larger things for the ground: hills, craters, roads, ditches, tunnels and
// holes. Each changes the heights of the ground, paints it, and where needed
// takes a part of it away and puts walls there. See docs/adr/0013-ground-shapes.md.
#include "map/terrain.h"

namespace spline {

enum class GroundShape { hill, crater, plateau, rough, hole, road, ditch, ridge, tunnel };
bool follows_path(GroundShape shape); // it has two or more points, and the others one

struct GroundSpec {
    GroundShape shape = GroundShape::hill;
    std::vector<Vec3> points; // on the ground: the middle, or the way
    double width = 256;       // across: of the road, of the passage inside, of the whole hill
    double height = 128;      // or the depth
    double edge = 128;        // how far the sides reach into the ground around it
    double even = 0.5;        // of roads: 0 follows every bump, 1 is level or one slope
    std::string paint;        // painted over it, empty for none
    double paint_more = 0;    // units that the paint reaches beyond the width
    // Of tunnels and holes
    std::string wall, floor;  // textures
    double thick = 24;
    double deeper = 0;        // how far a tunnel goes below the line from one end to the other
    bool above = false;       // a tunnel stays at the height of the ground, and gets a mountain where it needs one
    double rock = 192;        // of that mountain, above the ceiling
    double slope = 448;       // how far its sides reach
    std::string rock_paint;   // over the mountain, empty for none
    bool round = true;        // an arch as the ceiling, or a round hole
    bool lined = true;        // a hole gets walls and a floor. Round ones always do
    bool lamps = true;
    unsigned seed = 1;        // of rough ground, and of the mountain
};
struct GroundResult {
    std::vector<ObjectId> objects; // new walls and lamps
    std::string note;              // for the user, or empty
};
Result<GroundResult> add_ground_shape(MapDocument& document, MapEdit& edit, const GroundSpec& spec);
// The way as it will be built, smooth through all points. For the preview too.
std::vector<Vec3> smooth_way(const std::vector<Vec3>& points, double step = 32);

// Paints all ground that is steeper than this, in degrees. Gives the number of points.
Result<std::size_t> paint_steep(MapDocument& document, MapEdit& edit, double degrees, const std::string& texture);
// Twice as many points in each direction, without a change of the shape.
Status refine_ground(MapDocument& document, MapEdit& edit);

// The height of the ground at a place seen from above.
class GroundHeight {
public:
    explicit GroundHeight(const MapContent& map);
    std::optional<double> at(double x, double y) const;
    bool empty() const { return cells_.empty(); }

private:
    struct Triangle { Vec3 a, b, c; };
    static constexpr double cell = 128;
    std::map<std::pair<int, int>, std::vector<Triangle>> cells_;
};

} // namespace spline
