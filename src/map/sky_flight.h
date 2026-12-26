#pragma once
// What a mortar shell needs to fly above the sky and to come down again.
//
// ET: Legacy lets a shell go through the sky, and deletes it as soon as it is
// outside of the area that mapcoordsmins and mapcoordsmaxs of the worldspawn
// give. Without these keys the area is 256 units wide (G_RunMissile in
// g_missile.c, SP_worldspawn in g_spawn.c), so nearly every shell is lost. It
// also deletes one below or above something solid that is not sky.
// The original game asks a picture of heights, maps/<name>_tracemap.tga. Without
// it a shell ends at the sky (tracemapLoaded in the same function).
#include "core/math.h"
#include "core/result.h"
#include "map/document.h"

#include <string>
#include <string_view>
#include <vector>

namespace spline {

// The upper left and the lower right corner, seen from above, as in the map file.
struct MapArea {
    double left = 0, top = 0, right = 0, bottom = 0;
    bool valid() const { return right > left && top > bottom; }
};
MapArea area_around(const Aabb& map); // a square with a small margin. Also what the picture of the command map shows
struct MapAreaKeys {
    std::string mins, maxs; // "left top" and "right bottom"
};
MapAreaKeys keys_of(const MapArea& area);
std::optional<MapArea> area_of(const Entity& worldspawn); // nothing unless both keys are there
Aabb solid_bounds(const MapContent& map);
// For the copy of a map that goes to the compiler. A map that has an area keeps it.
bool add_map_area(MapContent& map);

// The heights of a compiled map from above, on a grid of size x size.
struct SkyHeights {
    static constexpr int size = 256; // TRACEMAP_SIZE in bg_tracemap.c
    static constexpr float none = 1e9f;
    // [row * size + column]. Row 0 is the upper edge. `none` where there is nothing.
    std::vector<float> sky, ground, sky_ground;
    std::size_t covered = 0, open = 0; // columns with something solid above the sky, and columns with a sky
    Vec3 cover;                        // one of these solid things
};
// Hostile input: every number is checked. An error when the map gives no area.
Result<SkyHeights> read_sky_heights(std::string_view bsp);
std::string write_tracemap(const SkyHeights& heights); // a TGA that both games read

} // namespace spline
