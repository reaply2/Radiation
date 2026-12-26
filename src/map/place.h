#pragma once
// A map of a real place: its ground, buildings, roads, water, trees and walls,
// in the right size and at the right spot.
#include "map/geo.h"
#include "map/landform.h"
#include "map/polygon.h"

namespace spline {

struct PlacePicture { // a part of a texture, such as the window in a wall of stones
    std::string texture;
    double u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};
struct PlaceLook { // textures without "textures/". Empty ones are left out, or the ground is used
    std::string ground, steep, road, path, paved, field, sand, rail;
    std::string bed = {};                     // below the water. Empty takes the steep one
    std::vector<std::string> walls;
    std::string roof, tiles;             // flat and pitched
    std::string stone, wood, hedge;      // of walls, fences and hedges beside the streets
    std::string floor, inside;           // of buildings that one can enter
    std::vector<PlacePicture> windows, doors;
    std::string water, sky;
};
struct PlaceSpec {
    Vec3 middle;                         // where the middle of the place comes to be
    double width = 300, depth = 300;     // metres of the real place, before it is turned
    double east = 0, north = 0;          // metres from the middle of the data
    double scale = 39.37;                // units for one metre. 39.37 is the true size, one unit is an inch
    double turn = 0;                     // degrees, against the clock
    // The ground
    double relief = 1;                   // 1 is true, 0 is flat
    double smooth = 8;                   // metres over which bumps are evened out
    double spacing = 0;                  // units between its points. 0 chooses by the size
    bool roads = true, water = true, barriers = true;
    // Buildings
    bool buildings = true;
    double storey = 3;                   // metres
    double storeys = 2;                  // where the data does not say
    double tidy = 0.3;                   // corners that matter less than this many metres are left out
    bool pitched = true;                 // roofs of small houses, where the data does not say
    bool windows = true;
    int open = 3;                        // this many buildings beside the middle can be entered
    int most = 600;                      // buildings
    // Plants
    double growth = 0.5;                 // of woods and parks. Single trees of the data always come
    std::vector<LandPlant> plants;
    unsigned seed = 1;
    PlaceLook look;
};
struct PlaceResult {
    std::vector<ObjectId> objects;       // the ground first
    std::size_t buildings = 0, left_out = 0, open = 0, trees = 0, bridges = 0, brushes = 0;
    double size_x = 0, size_y = 0;       // units
    double lowest = 0, highest = 0;      // metres above the sea, of the ground
    double highest_top = 0;              // units, of everything
    bool wet = false, flat = false;      // flat: heights were not known
    std::array<Vec3, 2> bases{};         // two places on roads that are far from each other
};
constexpr double max_place_units = 32768;
constexpr std::size_t max_place_brushes = 12000; // of the 16384 that q3map2 and the game take, MAX_MAP_BRUSHES
std::string place_problem(const PlaceSpec& spec); // empty when it can be made
double place_spacing(const PlaceSpec& spec);
Result<PlaceResult> make_place(MapDocument& document, MapEdit& edit, const PlaceData& data, const PlaceSpec& spec);

// From the coordinates of the data to those of the map, without the height.
class PlaceFrame {
public:
    PlaceFrame(const PlaceData& data, const PlaceSpec& spec);
    Flat to_map(GeoPoint p) const;
    GeoPoint to_place(Flat p) const;

private:
    LocalFrame local_;
    double cos_, sin_, scale_, east_, north_;
    Flat middle_;
};
// The turn that brings most walls onto the lines of the grid, from -45 to 45 degrees.
double straight_turn(const PlaceData& data);

} // namespace spline
