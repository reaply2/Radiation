#pragma once
// The script of a vehicle that players escort. One event has the way from point
// to point, so other nodes can stand between two parts of it.
#include "map/vehicle.h"
#include "script/graph.h"

namespace spline {

// A roadblock on the way. The vehicle asks for it after this many parts of the way.
struct DriveBlock {
    std::string base;
    int number = 1;
    std::size_t leg = 0;
};
struct VehicleDrive {
    std::string base;
    std::string name = "Truck"; // shown to players
    std::size_t legs = 0;       // how many parts the way has
    double speed = 120;         // units per second
    bool escorted = true;       // it stands still while nobody is near. Otherwise it only waits for the first one
    bool damage = false;        // explosives stop it until engineers have repaired it
    int crates = 0;             // what has to be in it before it leaves
    std::string crate_name = "Gold Crate";
    std::vector<DriveBlock> blocks;
};
constexpr double slowest_vehicle = 30, fastest_vehicle = 300;

// Events of its body, its parts and its area. Gives the new ones.
std::vector<NodeId> add_vehicle_script(Graph& graph, const VehicleKind& kind, const VehicleDrive& drive);
// Writes the event with the way again, after the way in the map has changed.
// Nodes that somebody put between two parts of it stay after the same part.
Status set_vehicle_legs(Graph& graph, const VehicleKind& kind, const VehicleDrive& drive);
// What the script does now. Nothing when there is no such script.
std::optional<VehicleDrive> find_vehicle_drive(const Graph& graph, const std::string& base);

// Other settings or another kind. Every event that the editor wrote is written
// again, and what somebody added to it or took out of it stays that way.
Status change_vehicle_script(Graph& graph, const VehicleKind& old_kind, const VehicleKind& kind, const VehicleDrive& drive);

// ---- Changes of the map and the script together
struct VehicleWork {
    MapDocument& document;
    MapEdit& edit;
    Graph& graph;
    const Catalogue& catalogue;
    Floor floor;
};
struct VehicleSettings {
    std::string kind = "truck", name = "Truck";
    double speed = 120;
    bool escorted = true;
    int health = 0; // 0 when nothing can damage it
    bool gun = false; // on top, for players. A new kind that has one gets it
};
std::optional<VehicleSettings> vehicle_settings(const Vehicle& vehicle, const Graph& graph);
// With corners it gets a new way. Without them it stays where it is.
Status change_vehicle(const VehicleWork& work, const Vehicle& vehicle, const VehicleSettings& settings, std::span<const Vec3> corners = {});
// At the place of the way that is closest. The defenders build it, and the vehicle stops until it is blown up.
Result<Roadblock> block_vehicle(const VehicleWork& work, const Vehicle& vehicle, const RoadblockSpec& spec);
Status unblock_vehicle(const VehicleWork& work, const Vehicle& vehicle, int number);
// The vehicle does not leave before all of these are in it. 0 takes them away.
Status load_vehicle(const VehicleWork& work, const Vehicle& vehicle, int crates, Vec3 place, const std::string& name);

} // namespace spline
