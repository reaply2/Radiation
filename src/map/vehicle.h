#pragma once
// Vehicles that players escort: a truck or a tank made of models of the game,
// and the way that it drives. The way is planned from a few corners, on which
// somebody clicked. Between them come as many points as the ground needs.
#include "map/building.h"

#include <functional>
#include <optional>
#include <span>

namespace spline {

struct VehiclePart { // a model of its own, such as a wheel or a turret
    const char* model;
    const char* tag; // of the body, or of the part before it
    bool on_part;    // the tag belongs to the part before it
    Vec3 at;         // from the origin of the body
    double radius;   // of a wheel. 0 when it does not turn
};
struct VehicleKind {
    const char *id, *name;
    const char* model;
    double length;    // it always points at the place this far ahead on its way
    double height;    // of its origin above the ground
    std::span<const Aabb> solid;
    const char* area_tag; // the area around it hangs here
    Vec3 area_at;
    double area;      // from the middle of the area to each side
    std::span<const VehiclePart> parts;
    const char *idle, *move; // sounds
    // Textures of tracks: at rest, and while it drives.
    std::span<const std::pair<const char*, const char*>> tracks;
};
std::span<const VehicleKind> vehicle_kinds();
const VehicleKind* find_vehicle_kind(std::string_view id);

// Gives how high the ground is at this place. It looks down from z.
using Floor = std::function<std::optional<double>(double x, double y, double z)>;

struct RoutePoint {
    Vec3 at;         // on the ground
    int corner = -1; // which corner it stands for
};
struct Route {
    std::vector<RoutePoint> points;
    std::size_t stop = 0; // the point where the vehicle stops, so that its front is at the last corner
    double length = 0;    // all of the way
};
constexpr std::size_t max_route_corners = 64, max_route_points = 240;
Result<Route> plan_route(std::span<const Vec3> corners, const VehicleKind& kind, const Floor& floor = {});
// How it stands at the start: pitch, yaw, roll.
Vec3 start_angles(const Route& route, const VehicleKind& kind);

struct VehicleSpec {
    std::string kind = "truck";
    std::string base; // its targetname
    bool allies = true; // who escorts it
    std::vector<Vec3> corners; // on the ground
    Floor floor;
};
struct VehicleMade {
    std::vector<ObjectId> objects;
    std::size_t legs = 0; // from one point to the next, until it stops
};
Result<VehicleMade> add_vehicle(const VehicleSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);

struct Vehicle {
    const VehicleKind* kind = nullptr;
    std::string base;
    bool allies = true;
    ObjectId body = 0, area = 0;
    std::vector<ObjectId> points, objects; // objects has all of it
    std::vector<Vec3> corners;
};
// Any part of it finds it.
std::optional<Vehicle> find_vehicle(const MapContent& map, ObjectId part);
Result<VehicleMade> change_vehicle_route(const Vehicle& vehicle, std::span<const Vec3> corners, const Floor& floor, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);

// Where the game puts the origin of brushes: the middle of the brush with common/origin.
std::optional<Vec3> origin_of_brushes(const MapContent& map, const Entity& entity);

} // namespace spline
