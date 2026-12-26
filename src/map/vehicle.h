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
    // As the maps of the game show a damaged one. Its smoke comes out of this tag of the body, or of its first part.
    const char *broken_model, *broken_sound, *smoke_tag;
    bool smoke_on_part;
    Vec3 smoke_at;
    int health;
    const char* map_icon;
    std::span<const VehiclePart> cargo; // where something can be loaded. Only the truck has room
    // Textures of tracks: at rest, and while it drives.
    std::span<const std::pair<const char*, const char*>> tracks;
    const char* gun = ""; // for players, on the first part: "mg42" or "browning". Nothing when it has none
};
std::span<const VehicleKind> vehicle_kinds();
const VehicleKind* find_vehicle_kind(std::string_view id);

// Gives how high the ground is at this place. It looks down from z.
using Floor = std::function<std::optional<double>(double x, double y, double z)>;

// Where a roadblock stands on the way, and where the vehicle waits before it.
struct RouteBlock {
    Vec3 at;             // on the ground, in the middle of the way
    double yaw = 0;      // where the vehicle comes from is behind it
    std::size_t leg = 0; // the point where it waits, so after this many parts of the way
};
struct RoutePoint {
    Vec3 at;         // on the ground
    int corner = -1; // which corner it stands for
};
struct Route {
    std::vector<RoutePoint> points;
    std::size_t stop = 0; // the point where the vehicle stops, so that its front is at the last corner
    double length = 0;    // all of the way
    std::vector<RouteBlock> blocks; // in the order of the places that were asked for
};
constexpr std::size_t max_route_corners = 64, max_route_points = 240;
Result<Route> plan_route(std::span<const Vec3> corners, const VehicleKind& kind, const Floor& floor = {}, std::span<const Vec3> blocks = {}, bool fit = false);
// How it stands at the start: pitch, yaw, roll.
Vec3 start_angles(const Route& route, const VehicleKind& kind);

struct VehicleSpec {
    std::string kind = "truck";
    std::string base; // its targetname
    bool allies = true; // who escorts it
    std::vector<Vec3> corners; // on the ground
    std::string name = "Truck"; // shown to players
    int health = 0;             // 0 when nothing can damage it
    std::vector<Vec3> blocks;   // roadblocks that are there already
    bool gun = true;            // players can use the gun on top, when this kind has one
    Floor floor;
};
struct VehicleMade {
    std::vector<ObjectId> objects;
    std::size_t legs = 0; // from one point to the next, until it stops
    std::vector<RouteBlock> blocks;
};
Result<VehicleMade> add_vehicle(const VehicleSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);

// The defenders build it in the way of a vehicle, and the attackers blow it up.
struct Roadblock {
    std::string base, name;
    int number = 1;   // for the script of the vehicle, from 1
    Vec3 at;          // on the ground, in the middle of the way
    double yaw = 0;
    double width = 0;
    ObjectId built = 0;
    std::vector<ObjectId> objects; // all of it, with its crates and its area
};
constexpr int max_roadblocks = 8;

struct Vehicle {
    const VehicleKind* kind = nullptr;
    std::string base;
    bool allies = true;
    ObjectId body = 0, area = 0;
    std::vector<ObjectId> points, objects; // objects has all of it
    std::vector<Vec3> corners;
    std::string name; // empty when an older version of the editor made it
    int health = 0;   // 0 when nothing can damage it
    bool gun = false; // players can use the gun on top
    // What has to be loaded before it leaves: how many, what players call it, and the thing itself in the map.
    int crates = 0;
    std::string crate_name;
    std::vector<ObjectId> crate_objects;
    std::vector<Roadblock> blocks; // by their number
};
// Any part of it finds it.
std::optional<Vehicle> find_vehicle(const MapContent& map, ObjectId part);
// Another model on the same way. Everything else about it stays.
Result<VehicleMade> change_vehicle_kind(const Vehicle& vehicle, const VehicleKind& kind, const Floor& floor, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);
Status set_vehicle_health(const Vehicle& vehicle, int health, const std::string& name, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);
// Trucks of older versions had no walls around the back. This gives them to a copy of the map that is
// compiled. False when it has them, or when somebody changed the brushes.
bool renew_truck_body(MapContent& map, Entity& body);
// The game lets nobody at the gun of a vehicle without health (G_TankIsMountable in g_cmds.c).
Status set_vehicle_gun(const Vehicle& vehicle, bool gun, MapEdit& edit);
// Boxes to steal at this place, and room for them on the vehicle. 0 takes them away.
Status set_vehicle_cargo(const Vehicle& vehicle, int crates, Vec3 place, const std::string& name, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);

struct RoadblockSpec {
    std::string base, name = "Roadblock";
    Vec3 at;             // near the way
    double width = 224;
    bool other_side = false; // the crates stand on the right of the way instead of the left
    Floor floor;
};
Result<Roadblock> add_roadblock(const Vehicle& vehicle, const RoadblockSpec& spec, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);
Status remove_roadblock(const Roadblock& block, MapEdit& edit);
Status move_roadblock(const Roadblock& block, const RouteBlock& to, const Floor& floor, MapDocument& document, MapEdit& edit);

Result<VehicleMade> change_vehicle_route(const Vehicle& vehicle, std::span<const Vec3> corners, const Floor& floor, MapDocument& document, MapEdit& edit, const Catalogue& catalogue);

// Where the game puts the origin of brushes: the middle of the brush with common/origin.
std::optional<Vec3> origin_of_brushes(const MapContent& map, const Entity& entity);

} // namespace spline
