#pragma once
// The script of a vehicle that players escort. One event has the way from point
// to point, so other nodes can stand between two parts of it.
#include "map/vehicle.h"
#include "script/graph.h"

namespace spline {

struct VehicleDrive {
    std::string base;
    std::string name = "Truck"; // shown to players
    std::size_t legs = 0;       // how many parts the way has
    double speed = 120;         // units per second
    bool escorted = true;       // it stands still while nobody is near. Otherwise it only waits for the first one
};
constexpr double slowest_vehicle = 30, fastest_vehicle = 300;

// Events of its body, its parts and its area. Gives the new ones.
std::vector<NodeId> add_vehicle_script(Graph& graph, const VehicleKind& kind, const VehicleDrive& drive);
// Writes the event with the way again, after the way in the map has changed.
// Nodes that somebody put between two parts of it stay after the same part.
Status set_vehicle_legs(Graph& graph, const VehicleKind& kind, const VehicleDrive& drive);
// What the script does now. Nothing when there is no such script.
std::optional<VehicleDrive> find_vehicle_drive(const Graph& graph, const std::string& base);

} // namespace spline
