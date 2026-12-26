#pragma once
// What the tools of the editor and spline-mcp do to a map, each as part of one
// undo step. Ids may name brushes, patches or whole entities.
#include "map/catalogue.h"
#include "map/edit.h"
#include "map/shapes.h"

namespace spline {

struct Surfaces { // texture names without "textures/"
    std::string wall, floor, ceiling;
};
constexpr const char* hidden_surface = "common/caulk";
bool is_hidden_surface(std::string_view shader); // the sides that nobody sees in the game

// Brushes and patches, those inside entities included.
std::vector<ObjectId> primitives_of(const MapContent& map, const MapDocument& document, std::span<const ObjectId> ids);
Aabb bounds_of(const MapDocument& document, std::span<const ObjectId> ids);

// Shapes of several brushes become a func_group, which the compiler treats as
// part of the world. The result is what to select.
Result<std::vector<ObjectId>> add_shape(MapDocument& document, MapEdit& edit, ShapeSpec spec, const Surfaces& surfaces);
Result<std::vector<ObjectId>> add_curve(MapDocument& document, MapEdit& edit, CurveKind kind, const Aabb& box, Heading heading, const std::string& surface, bool caps);
Result<ObjectId> add_point_entity(MapEdit& edit, const Catalogue& catalogue, std::string_view classname, Vec3 origin, double angle = 0);
// A lit room with a spawn point for both teams, ready to walk in.
Result<std::vector<ObjectId>> add_ready_room(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const Surfaces& surfaces);

// Takes the solids out of the brushes. The new sides get the shader, or the
// texture of the brush when it is empty. Counts the brushes that changed.
Result<std::size_t> carve(MapDocument& document, MapEdit& edit, std::span<const Brush> holes, std::span<const ObjectId> brushes, const std::string& shader = {});

// How thick the solid behind this surface point is, through all brushes that
// touch each other. 0 when there is none.
double wall_thickness(const MapDocument& document, std::span<const ObjectId> brushes, Vec3 surface, Vec3 inwards);

enum class Keep { both, front, back }; // front is where the normal points
Result<std::vector<ObjectId>> split(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Plane& plane, Keep keep);

Result<std::vector<ObjectId>> hollow_out(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, double thickness);
Result<ObjectId> join(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids);

// Moves one side of the box around the objects. Rooms get longer walls instead
// of thicker ones. Stairs get more steps, see stairs.h. All other shapes are scaled.
Status resize(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, int axis, bool upper, double offset, bool lock);

// Turns brushes into an entity such as a door, or back into world geometry with "worldspawn".
Result<ObjectId> make_entity(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, std::string_view classname);
// Puts the texture on all sides that are not drawn. Tool brushes stay as they are.
Status make_visible(MapEdit& edit, ObjectId object, std::string_view texture);
struct Repeat {
    int count = 5;        // with the first one
    bool circle = false;
    Vec3 offset{128, 0, 0};
    double radius = 256, degrees = 360;
    bool turn = true;
};
Status repeat_objects(MapDocument& document, MapEdit& edit, std::span<const ObjectId> ids, const Repeat& repeat, bool lock);
Status set_detail(MapEdit& edit, std::span<const ObjectId> ids, bool detail);

// Gives the second entity a name when it has none, and points the first one at it.
Status connect(MapDocument& document, MapEdit& edit, ObjectId from, ObjectId to);
std::string unused_name(const MapContent& map, std::string_view base);

} // namespace spline
